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

	// Adds <div id="id"><details class="style"[ open]><summary>summary
	// </summary>…</details></div> to `parent` and returns the container its
	// content goes in. The id is the wrapper's, not the <details>'s: Wt's
	// XHTML filter strips an id from template markup (and UnsafeXHTML is not
	// a door this project opens), so "#id details" is the disclosure.
	// `style` is a code constant, never input, and is refused
	// (std::invalid_argument) unless it is lower-case letters, digits and
	// hyphens; `summary` is plain text.
	inline Wt::WContainerWidget* add_disclosure(Wt::WContainerWidget* parent,
	                                            const std::string&    id,
	                                            const std::string&    style,
	                                            const std::string&    summary,
	                                            bool                  open)
	{
		if(!detail::plain_class_name(style))
		{
			throw std::invalid_argument("ui::add_disclosure: \"" + style + "\" is not a plain class name");
		}
		auto* const holder = parent->addNew<Wt::WTemplate>();
		holder->setId(id);
		holder->setStyleClass(style + "-holder");
		holder->setTemplateText(Wt::WString::fromUTF8(R"(<details class=")" + style + R"(")" +
		                                              (open ? R"( open="open")" : "") + R"(><summary class=")" + style +
		                                              R"(-summary">${summary}</summary>${body}</details>)"),
		                        Wt::TextFormat::XHTML);
		auto text = std::make_unique<Wt::WText>();
		set_plain_text(text.get(), summary);
		holder->bindWidget("summary", std::move(text));
		return holder->bindWidget("body", std::make_unique<Wt::WContainerWidget>());
	}
} // namespace ui
