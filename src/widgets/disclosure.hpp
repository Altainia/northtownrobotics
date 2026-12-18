#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WString.h>
#include <Wt/WTemplate.h>
#include <Wt/WText.h>

#include <memory>
#include <stdexcept>
#include <string>

#include "widgets/ui_text.hpp"

// A real disclosure: <details> and <summary>, which open and close in the
// browser with no JavaScript and no server round trip, and which a screen
// reader announces as expandable.
//
// Not WContainerWidget::setHtmlTagName("details"): Wt (4.15) creates a custom
// tag in an Ajax update only from its own allow-list (DomElement.C's
// safeElementNames_), which has neither details nor summary. Outside the list
// it emits document.createElement(''), the browser throws, and the REST OF
// THAT UPDATE IS LOST — every widget after it in the response silently
// missing. The first, plain-HTML response renders it fine, which is why it
// passes until something is rebuilt in an event. A WTemplate's markup is set
// as HTML instead, so its tags never go through that list; the summary text
// and the body are widgets bound into it.
//
// Header-only, for ui_text.hpp's reason.
namespace ui
{
	namespace detail
	{
		// A class name written into template markup must be nothing but a
		// class name: htmlEncode leaves '"' alone (so a quote would end the
		// attribute) and "${" would be read by WTemplate as a variable.
		inline bool plain_class_name(const std::string& style)
		{
			if(style.empty())
			{
				return false;
			}
			for(const char c: style)
			{
				if(!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
				{
					return false;
				}
			}
			return true;
		}
	} // namespace detail

	namespace detail
	{
		// The disclosure's markup, its class the template's ${style} (bound
		// once by add_disclosure, already checked), and the hidden suffix's
		// slot only when there is one (an unbound ${suffix} would render as
		// an error marker).
		inline Wt::WString disclosure_markup(bool open, bool has_suffix)
		{
			return Wt::WString::fromUTF8(std::string{R"(<details class="${style}")"} + (open ? R"( open="open")" : "") +
			                             R"(><summary class="${style}-summary">${summary})" +
			                             (has_suffix ? "${suffix}" : "") + R"(</summary>${body}</details>)");
		}
	} // namespace detail

	// Adds <div id="id"><details class="style"[ open]><summary>summary
	// </summary>…</details></div> to `parent` and returns the container its
	// content goes in. The id is the wrapper's, not the <details>'s: Wt's
	// XHTML filter strips an id from template markup (and UnsafeXHTML is not
	// a door this project opens), so "#id details" is the disclosure.
	// `style` is a code constant, never input, and is refused
	// (std::invalid_argument) unless it is lower-case letters, digits and
	// hyphens; `summary` is plain text. `hidden_suffix`, when not empty, is
	// plain text too, read after the summary but not shown: a
	// <span class="visually-hidden"> inside the <summary>. The wrapper is
	// the returned container's parent().
	inline Wt::WContainerWidget* add_disclosure(Wt::WContainerWidget* parent, const std::string& id,
	                                            const std::string& style, const std::string& summary, bool open,
	                                            const std::string& hidden_suffix = {})
	{
		if(!detail::plain_class_name(style))
		{
			throw std::invalid_argument("ui::add_disclosure: \"" + style + "\" is not a plain class name");
		}
		auto* const holder = parent->addNew<Wt::WTemplate>();
		holder->setId(id);
		holder->setStyleClass(style + "-holder");
		holder->setTemplateText(detail::disclosure_markup(open, !hidden_suffix.empty()), Wt::TextFormat::XHTML);
		holder->bindString("style", Wt::WString::fromUTF8(style), Wt::TextFormat::Plain);
		auto text = std::make_unique<Wt::WText>();
		set_plain_text(text.get(), summary);
		holder->bindWidget("summary", std::move(text));
		if(!hidden_suffix.empty())
		{
			auto suffix = std::make_unique<Wt::WText>();
			set_plain_text(suffix.get(), hidden_suffix);
			suffix->setStyleClass("visually-hidden");
			holder->bindWidget("suffix", std::move(suffix));
		}
		return holder->bindWidget("body", std::make_unique<Wt::WContainerWidget>());
	}

	// The summary's words of the disclosure whose content is `body`
	// (add_disclosure's result), for a caller that draws them as more than
	// text: a heading (setHtmlTagName("h2"), setInline(false)) with an id of
	// its own, as /admin/documents' headings are. A heading is allowed in a
	// <summary>; a control never is (it would toggle the disclosure in some
	// browsers, and a screen reader flattens what a summary holds), so
	// controls go beside the disclosure. nullptr when `body` is not one.
	inline Wt::WText* disclosure_summary(Wt::WContainerWidget* body)
	{
		auto* const holder = body != nullptr ? dynamic_cast<Wt::WTemplate*>(body->parent()) : nullptr;
		return holder != nullptr ? dynamic_cast<Wt::WText*>(holder->resolveWidget("summary")) : nullptr;
	}

	// The summary's suffix of the disclosure whose content is `body`, for a
	// caller that shows it rather than only reading it out (/documents' count
	// of a heading's documents): its class set again, which drops
	// visually-hidden. nullptr when there is none.
	inline Wt::WText* disclosure_suffix(Wt::WContainerWidget* body)
	{
		auto* const holder = body != nullptr ? dynamic_cast<Wt::WTemplate*>(body->parent()) : nullptr;
		return holder != nullptr ? dynamic_cast<Wt::WText*>(holder->resolveWidget("suffix")) : nullptr;
	}

	// The suffix slot of the disclosure whose content is `body`, given to a
	// container the caller fills with more than words (a schedule's At risk
	// counts, each a pill): shown, inline (a <span>). The disclosure must have
	// been made with a hidden suffix, which only reserves the slot: its words
	// are dropped. nullptr when there is none.
	inline Wt::WContainerWidget* disclosure_suffix_box(Wt::WContainerWidget* body)
	{
		auto* const holder = body != nullptr ? dynamic_cast<Wt::WTemplate*>(body->parent()) : nullptr;
		if(holder == nullptr || holder->resolveWidget("suffix") == nullptr)
		{
			return nullptr;
		}
		auto box = std::make_unique<Wt::WContainerWidget>();
		box->setInline(true);
		return holder->bindWidget("suffix", std::move(box));
	}

	// Draws the disclosure whose content is `body` (add_disclosure's
	// result) open or closed from now on: its markup set again, the summary
	// and the content kept. For a page without JavaScript, whose next
	// response draws the whole page; with scripts, a browser's own open or
	// close is never undone by this, but a redraw of the wrapper would be,
	// so open one there with doJavaScript instead.
	inline void set_disclosure_open(Wt::WContainerWidget* body, bool open)
	{
		auto* const holder = dynamic_cast<Wt::WTemplate*>(body->parent());
		if(holder == nullptr)
		{
			return;
		}
		const bool has_suffix = holder->resolveWidget("suffix") != nullptr;
		// The markup only: ${style}, ${summary}, ${suffix} and ${body} stay
		// bound.
		holder->setTemplateText(detail::disclosure_markup(open, has_suffix), Wt::TextFormat::XHTML);
	}
} // namespace ui
