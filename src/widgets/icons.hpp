#pragma once

// Icon drawings are Lucide's, lucide-static v0.460.0, copied verbatim from
// https://unpkg.com/lucide-static@0.460.0/icons/<name>.svg (mail, eye,
// eye-off, bell, external-link, x, ellipsis, user, and for ui::md_editor's
// toolbar bold, italic, link, heading-3, list, list-ordered, quote, code; clipboard,
// clipboard-check; circle-help; chevron-left, chevron-right, chevron-up, chevron-down;
// grip-vertical). Only the drawing elements are taken; the
// <svg> wrapper is ours, because it carries the accessibility attributes
// below.
//
// ISC License
//
// Copyright (c) for portions of Lucide are held by Cole Bemis 2013-2022 as
// part of Feather (MIT). All other copyright (c) for Lucide are held by
// Lucide Contributors 2022.
//
// Permission to use, copy, modify, and/or distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

#include "build_version.hpp"
#include "widgets/form_field.hpp"

#include <Wt/Utils.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLabel.h>
#include <Wt/WLink.h>
#include <Wt/WLogger.h>
#include <Wt/WPushButton.h>
#include <Wt/WString.h>
#include <Wt/WText.h>

#include <cassert>
#include <memory>
#include <string>
#include <string_view>

// The site's icons, and the only way an icon-only control gets built.
//
// Three rules, each the reason this header exists rather than a <svg> pasted
// beside each control:
//
//   * XHTML, never UnsafeXHTML. Every drawing below survives Wt's XHTML filter
//     intact — tests/test_icons.cpp renders each one through it and checks
//     every path, rect and circle attribute comes out the other side, which is
//     what makes the safe format sufficient. A control that "needs" the unsafe
//     one is a control that has stopped using this header.
//
//   * An icon is never the name. The <svg> is aria-hidden; the accessible
//     name is a visually-hidden span of plain text, and a second, aria-hidden
//     span carries the same words (or, for a link, different ones) as the
//     visible tooltip. A screen reader hears the name once.
//
//   * No `title` attribute. It is the tooltip everyone reaches for and it is
//     wrong on all three counts that matter here: it never appears on
//     keyboard focus, it cannot be dismissed with Escape (WCAG 1.4.13), and
//     on a control that already has a name it is either read twice or not at
//     all depending on the screen reader. The tooltip is CSS
//     (resources/scss/_icons.scss), shown on :hover and :focus-visible, and
//     resources/js/tooltip.js adds Escape-to-dismiss without moving focus.
//
// Header-only and inline, for ui_text.hpp's reason: tests/CMakeLists.txt
// lists each target's sources by hand, and a new translation unit would have
// to be added to every target that builds an icon to buy nothing.
namespace ui
{
	enum class icon
	{
		envelope, // Lucide "mail"
		eye,
		eye_off,
		bell,
		external_link,
		close,    // Lucide "x"
		ellipsis, // "⋯": a card's Move menu
		person,   // Lucide "user": a person with no letters to draw (ui::initials_of)
		// ui::md_editor's toolbar.
		bold,
		italic,
		link,
		heading,       // Lucide "heading-3": the toolbar inserts a third-level heading
		bulleted_list, // Lucide "list"
		numbered_list, // Lucide "list-ordered"
		quote,
		code,
		clipboard,       // Lucide "clipboard": the claim link's Copy
		clipboard_check, // Lucide "clipboard-check": the same, once copied
		help,            // Lucide "circle-help": ui::add_help_button
		chevron_left,    // Lucide "chevron-left": a gallery strip's Previous
		chevron_right,   // Lucide "chevron-right": a gallery strip's Next
		chevron_up,      // Lucide "chevron-up": a document's or a heading's Move up
		chevron_down,    // Lucide "chevron-down": a document's or a heading's Move down
		grip_vertical,   // Lucide "grip-vertical": a document's drag handle
	};

	// The full <svg>…</svg> for an icon. Constant markup — no input reaches
	// it — so it is safe to hand to a widget in TextFormat::XHTML.
	//
	// width/height="24" stay on the element as the size without a stylesheet;
	// _icons.scss overrides them. stroke="currentColor" is what lets an icon
	// follow the text colour of its control, including under forced-colors.
	inline std::string_view icon_svg(icon i)
	{
#define NTR_ICON_SVG_OPEN \
	R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" )" \
	R"(stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" )" \
	R"(aria-hidden="true" focusable="false">)"

		switch(i)
		{
		case icon::envelope:
			return NTR_ICON_SVG_OPEN R"(<rect width="20" height="16" x="2" y="4" rx="2" />)"
			                         R"(<path d="m22 7-8.97 5.7a1.94 1.94 0 0 1-2.06 0L2 7" />)"
			                         "</svg>";
		case icon::eye:
			return NTR_ICON_SVG_OPEN
			  R"(<path d="M2.062 12.348a1 1 0 0 1 0-.696 10.75 10.75 0 0 1 19.876 0 1 1 0 0 1 0 .696 10.75 10.75 0 0 1-19.876 0" />)"
			  R"(<circle cx="12" cy="12" r="3" />)"
			  "</svg>";
		case icon::eye_off:
			return NTR_ICON_SVG_OPEN
			  R"(<path d="M10.733 5.076a10.744 10.744 0 0 1 11.205 6.575 1 1 0 0 1 0 .696 10.747 10.747 0 0 1-1.444 2.49" />)"
			  R"(<path d="M14.084 14.158a3 3 0 0 1-4.242-4.242" />)"
			  R"(<path d="M17.479 17.499a10.75 10.75 0 0 1-15.417-5.151 1 1 0 0 1 0-.696 10.75 10.75 0 0 1 4.446-5.143" />)"
			  R"(<path d="m2 2 20 20" />)"
			  "</svg>";
		case icon::bell:
			return NTR_ICON_SVG_OPEN R"(<path d="M6 8a6 6 0 0 1 12 0c0 7 3 9 3 9H3s3-2 3-9" />)"
			                         R"(<path d="M10.3 21a1.94 1.94 0 0 0 3.4 0" />)"
			                         "</svg>";
		case icon::external_link:
			return NTR_ICON_SVG_OPEN R"(<path d="M15 3h6v6" />)"
			                         R"(<path d="M10 14 21 3" />)"
			                         R"(<path d="M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6" />)"
			                         "</svg>";
		case icon::close:
			return NTR_ICON_SVG_OPEN R"(<path d="M18 6 6 18" />)"
			                         R"(<path d="m6 6 12 12" />)"
			                         "</svg>";
		case icon::ellipsis:
			return NTR_ICON_SVG_OPEN R"(<circle cx="12" cy="12" r="1" />)"
			                         R"(<circle cx="19" cy="12" r="1" />)"
			                         R"(<circle cx="5" cy="12" r="1" />)"
			                         "</svg>";
		case icon::chevron_left:
			return NTR_ICON_SVG_OPEN R"(<path d="m15 18-6-6 6-6" />)"
			                         "</svg>";
		case icon::chevron_right:
			return NTR_ICON_SVG_OPEN R"(<path d="m9 18 6-6-6-6" />)"
			                         "</svg>";
		case icon::chevron_up:
			return NTR_ICON_SVG_OPEN R"(<path d="m18 15-6-6-6 6" />)"
			                         "</svg>";
		case icon::chevron_down:
			return NTR_ICON_SVG_OPEN R"(<path d="m6 9 6 6 6-6" />)"
			                         "</svg>";
		case icon::grip_vertical:
			return NTR_ICON_SVG_OPEN R"(<circle cx="9" cy="12" r="1" />)"
			                         R"(<circle cx="9" cy="5" r="1" />)"
			                         R"(<circle cx="9" cy="19" r="1" />)"
			                         R"(<circle cx="15" cy="12" r="1" />)"
			                         R"(<circle cx="15" cy="5" r="1" />)"
			                         R"(<circle cx="15" cy="19" r="1" />)"
			                         "</svg>";
		case icon::person:
			return NTR_ICON_SVG_OPEN R"(<path d="M19 21v-2a4 4 0 0 0-4-4H9a4 4 0 0 0-4 4v2" />)"
			                         R"(<circle cx="12" cy="7" r="4" />)"
			                         "</svg>";
		case icon::bold:
			return NTR_ICON_SVG_OPEN
			  R"(<path d="M6 12h9a4 4 0 0 1 0 8H7a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1h7a4 4 0 0 1 0 8" />)"
			  "</svg>";
		case icon::italic:
			return NTR_ICON_SVG_OPEN R"(<line x1="19" x2="10" y1="4" y2="4" />)"
			                         R"(<line x1="14" x2="5" y1="20" y2="20" />)"
			                         R"(<line x1="15" x2="9" y1="4" y2="20" />)"
			                         "</svg>";
		case icon::link:
			return NTR_ICON_SVG_OPEN R"(<path d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71" />)"
			                         R"(<path d="M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71" />)"
			                         "</svg>";
		case icon::heading:
			return NTR_ICON_SVG_OPEN R"(<path d="M4 12h8" />)"
			                         R"(<path d="M4 18V6" />)"
			                         R"(<path d="M12 18V6" />)"
			                         R"(<path d="M17.5 10.5c1.7-1 3.5 0 3.5 1.5a2 2 0 0 1-2 2" />)"
			                         R"(<path d="M17 17.5c2 1.5 4 .3 4-1.5a2 2 0 0 0-2-2" />)"
			                         "</svg>";
		case icon::bulleted_list:
			return NTR_ICON_SVG_OPEN R"(<path d="M3 12h.01" />)"
			                         R"(<path d="M3 18h.01" />)"
			                         R"(<path d="M3 6h.01" />)"
			                         R"(<path d="M8 12h13" />)"
			                         R"(<path d="M8 18h13" />)"
			                         R"(<path d="M8 6h13" />)"
			                         "</svg>";
		case icon::numbered_list:
			return NTR_ICON_SVG_OPEN R"(<path d="M10 12h11" />)"
			                         R"(<path d="M10 18h11" />)"
			                         R"(<path d="M10 6h11" />)"
			                         R"(<path d="M4 10h2" />)"
			                         R"(<path d="M4 6h1v4" />)"
			                         R"(<path d="M6 18H4c0-1 2-2 2-3s-1-1.5-2-1" />)"
			                         "</svg>";
		case icon::quote:
			return NTR_ICON_SVG_OPEN
			  R"(<path d="M16 3a2 2 0 0 0-2 2v6a2 2 0 0 0 2 2 1 1 0 0 1 1 1v1a2 2 0 0 1-2 2 1 1 0 0 0-1 1v2a1 1 0 0 0 1 1 6 6 0 0 0 6-6V5a2 2 0 0 0-2-2z" />)"
			  R"(<path d="M5 3a2 2 0 0 0-2 2v6a2 2 0 0 0 2 2 1 1 0 0 1 1 1v1a2 2 0 0 1-2 2 1 1 0 0 0-1 1v2a1 1 0 0 0 1 1 6 6 0 0 0 6-6V5a2 2 0 0 0-2-2z" />)"
			  "</svg>";
		case icon::code:
			return NTR_ICON_SVG_OPEN R"(<polyline points="16 18 22 12 16 6" />)"
			                         R"(<polyline points="8 6 2 12 8 18" />)"
			                         "</svg>";
		case icon::clipboard:
			return NTR_ICON_SVG_OPEN
			  R"(<rect width="8" height="4" x="8" y="2" rx="1" ry="1" />)"
			  R"(<path d="M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2" />)"
			  "</svg>";
		case icon::clipboard_check:
			return NTR_ICON_SVG_OPEN
			  R"(<rect width="8" height="4" x="8" y="2" rx="1" ry="1" />)"
			  R"(<path d="M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2" />)"
			  R"(<path d="m9 14 2 2 4-4" />)"
			  "</svg>";
		case icon::help:
			return NTR_ICON_SVG_OPEN R"(<circle cx="12" cy="12" r="10" />)"
			                         R"(<path d="M9.09 9a3 3 0 0 1 5.83 1c0 2-3 3-3 3" />)"
			                         R"(<path d="M12 17h.01" />)"
			                         "</svg>";
		}
#undef NTR_ICON_SVG_OPEN
		return {};
	}

	namespace detail
	{
		// Escape-to-dismiss for every tooltip on the page. require() is
		// idempotent per URL, so each helper calls it rather than trusting
		// some other widget to have done so first. The ?v= stamp is the same
		// content hash nav.js is loaded with; write_build_version.cmake hashes
		// every script in resources/js/, this one included.
		inline void require_tooltip_script()
		{
			if(auto* const app = Wt::WApplication::instance())
			{
				app->require("/js/tooltip.js?v=" BUILD_VERSION);
			}
		}

		// The markup inside an icon control: drawing, name, tooltip, and an
		// optional count. Every piece of text is HTML-encoded here, because a
		// WPushButton is not a container — its content can only be set as one
		// string, so ui::set_plain_text has nothing to attach to. The XHTML
		// filter then runs over the whole string as well.
		// The name and tooltip spans, without a drawing.
		inline std::string name_and_tooltip_markup(const std::string& name, const std::string& tooltip)
		{
			return R"(<span class="visually-hidden">)" + Wt::Utils::htmlEncode(name) + "</span>" +
			       R"(<span class="icon-tooltip" aria-hidden="true">)" + Wt::Utils::htmlEncode(tooltip) + "</span>";
		}

		inline std::string icon_control_markup(icon i, const std::string& name, const std::string& tooltip,
		                                       const std::string& count)
		{
			std::string markup{icon_svg(i)};
			markup += name_and_tooltip_markup(name, tooltip);
			if(!count.empty())
			{
				markup +=
				  R"(<span class="notification-count" aria-hidden="true">)" + Wt::Utils::htmlEncode(count) + "</span>";
			}
			return markup;
		}

		template<class Widget>
		void set_icon_markup(Widget* widget, const std::string& markup)
		{
			// Format before text, for ui_text.hpp's reason: setText()
			// sanitises against the format current at that instant.
			widget->setTextFormat(Wt::TextFormat::XHTML);
			widget->setText(Wt::WString::fromUTF8(markup));
		}
	} // namespace detail

	// A decorative icon beside text that already says what it means. Hidden
	// from assistive technology; never the only thing a control carries.
	inline Wt::WText* add_icon(Wt::WContainerWidget* parent, icon i)
	{
		auto* const text = parent->addNew<Wt::WText>();
		text->setStyleClass("icon");
		detail::set_icon_markup(text, std::string{icon_svg(i)});
		return text;
	}

	// (Re)builds an icon button's whole content: `label` is both its
	// accessible name and its tooltip, and `count`, when non-empty, is shown
	// as a badge. The count is aria-hidden — the label must already say it
	// ("Notifications: 3 unread"), or a screen reader hears it twice.
	//
	// Call this again to change any of the three; it replaces, never appends.
	inline void set_icon_button(Wt::WPushButton* button, icon i, const std::string& label,
	                            const std::string& count = {})
	{
		detail::set_icon_markup(button, detail::icon_control_markup(i, label, label, count));
	}

	namespace detail
	{
		// add_icon_button's button, not yet placed, so a caller can insert it
		// where it belongs (ui::add_field_help: right after a label).
		inline std::unique_ptr<Wt::WPushButton> make_icon_button(icon i, const std::string& label,
		                                                         const std::string& tooltip)
		{
			auto button = std::make_unique<Wt::WPushButton>();
			button->setStyleClass("icon-button");
			// Explicit, so a button that lands inside a <form> never submits it.
			button->setAttributeValue("type", "button");
			if(tooltip.empty())
			{
				set_icon_button(button.get(), i, label);
			}
			else
			{
				set_icon_markup(button.get(), icon_control_markup(i, label, tooltip, {}));
			}
			require_tooltip_script();
			return button;
		}
	} // namespace detail

	// `tooltip`, when given, is what a sighted user sees instead of the
	// label: a card's "⋯" is named "Move Chassis mount" and shows "Move",
	// because the card it sits on already says which.
	inline Wt::WPushButton* add_icon_button(Wt::WContainerWidget* parent, icon i, const std::string& label,
	                                        const std::string& tooltip = {})
	{
		return parent->addWidget(detail::make_icon_button(i, label, tooltip));
	}

	// An icon-only link. `label` is the accessible name; `tooltip` is what a
	// sighted pointer or keyboard user sees, and may say something different
	// — a name that says which item, and a shorter tooltip beside it.
	inline Wt::WAnchor* add_icon_link(Wt::WContainerWidget* parent, Wt::WLink link, icon i, const std::string& label,
	                                  const std::string& tooltip)
	{
		auto* const anchor = parent->addNew<Wt::WAnchor>(std::move(link));
		anchor->setStyleClass("icon-link");
		detail::set_icon_markup(anchor, detail::icon_control_markup(i, label, tooltip, {}));
		detail::require_tooltip_script();
		return anchor;
	}
	// A link drawn as a shape rather than words or an icon — a calendar
	// square — whose `label` is both its hidden name and its tooltip, by the
	// same rules as an icon link: no title attribute, and the tooltip shown
	// on hover and keyboard focus and dismissed with Escape. The shape is the
	// caller's CSS (the "tooltip-link" class carries the tooltip rules).
	inline Wt::WAnchor* add_tooltip_link(Wt::WContainerWidget* parent, Wt::WLink link, const std::string& label)
	{
		auto* const anchor = parent->addNew<Wt::WAnchor>(std::move(link));
		anchor->setStyleClass("tooltip-link");
		detail::set_icon_markup(anchor, detail::name_and_tooltip_markup(label, label));
		detail::require_tooltip_script();
		return anchor;
	}

	namespace detail
	{
		// The help button and its described-by copy, inserted at `index` of
		// `parent` (the copy right after the button).
		inline Wt::WPushButton* insert_help_button(Wt::WContainerWidget* parent, int index,
		                                           const std::string& field_id, const std::string& field_name,
		                                           const std::string& help)
		{
			auto* const button = parent->insertWidget(index, make_icon_button(icon::help, "About " + field_name, help));
			button->setId(field_id + "-help-button");
			button->setAttributeValue("aria-expanded", "false");
			button->setAttributeValue("data-help-button", "");

			// The same words for a screen reader, which the field names in its
			// aria-describedby. A widget rather than markup inside the button,
			// because Wt's XHTML filter strips the id a description needs.
			// aria-hidden as well: a description still reads a hidden element
			// it names, and browsing past the button, or a header cell's name
			// ("Set up"), does not hear the help a second time.
			auto* const text = parent->insertWidget(index + 1, std::make_unique<Wt::WText>());
			text->setInline(true);
			text->setId(field_id + "-help-text");
			text->setStyleClass("visually-hidden");
			text->setAttributeValue("aria-hidden", "true");
			text->setTextFormat(Wt::TextFormat::Plain);
			text->setText(Wt::WString::fromUTF8(help));
			button->setAttributeValue("aria-describedby", text->id());
			return button;
		}
	} // namespace detail

	// A circled "?" after a field's label (or a column header's words) that
	// explains the field: shown on hover and keyboard focus like any tooltip,
	// and pinned open by a press (a click or a tap, so a phone can read it),
	// aria-expanded saying which, until it is pressed again, Escape, a press
	// elsewhere or another help button opening (resources/js/tooltip.js,
	// keyed on data-help-button; no server round trip). While shown, the
	// script places the bubble position: fixed inside the viewport, so a
	// scrolling box neither clips it nor scrolls for it; without JavaScript
	// the stylesheet's hover and focus placement stands.
	//
	// Its id is `<field_id>-help-button` and its name "About <field_name>";
	// `<field_id>-help-text` holds the help for the field's aria-describedby
	// (ui::add_field_help adds it), so a screen reader hears it with the
	// field and never needs the button. (`<field_id>-help` is already some
	// fields' visible help paragraph.)
	inline Wt::WPushButton* add_help_button(Wt::WContainerWidget* parent, const std::string& field_id,
	                                        const std::string& field_name, const std::string& help)
	{
		return detail::insert_help_button(parent, parent->count(), field_id, field_name, help);
	}

	// add_help_button for a form_field: right after the field's <label> in
	// its group (the control's parent), keyed on the control's id, whose
	// aria-describedby gains `<id>-help-text`.
	inline Wt::WPushButton* add_field_help(const form_field& field, const std::string& field_name,
	                                       const std::string& help)
	{
		auto* const group = dynamic_cast<Wt::WContainerWidget*>(field.control->parent());
		if(group == nullptr)
		{
			// A missing button would go unnoticed: say so, loudly.
			Wt::log("error") << "add_field_help: the control " << field.control->id() << " has no container parent";
			assert(false && "add_field_help: the control has no container parent");
			return nullptr;
		}
		int after = -1;
		for(int i = 0; i < group->count(); ++i)
		{
			if(dynamic_cast<Wt::WLabel*>(group->widget(i)) != nullptr)
			{
				after = i;
				break;
			}
		}
		const auto  id     = field.control->id();
		auto* const button = detail::insert_help_button(group, after + 1, id, field_name, help);
		const auto  before = field.control->attributeValue("aria-describedby").toUTF8();
		field.control->setAttributeValue(
		  "aria-describedby",
		  Wt::WString::fromUTF8(before.empty() ? id + "-help-text" : before + " " + id + "-help-text"));
		return button;
	}

	// Badges drawn for the eye — a task card's initials — named in words:
	// `label` is the group's accessible name (role="img", labelled by a
	// visually hidden copy of it, so focus announces it and browse mode reads
	// it once, the badges inside being presentational) and its tooltip for
	// everyone else. One keyboard stop for the whole group (tabindex 0),
	// however many badges it holds; the tooltip is shown on hover and
	// keyboard focus and dismissed with Escape, with no title attribute. The
	// caller fills the returned span with the badges, which should be
	// aria-hidden; the tooltip is positioned under it by the stylesheet
	// (.tooltip-group).
	inline Wt::WContainerWidget* add_tooltip_group(Wt::WContainerWidget* parent, const std::string& label)
	{
		auto* const span = parent->addNew<Wt::WContainerWidget>();
		span->setHtmlTagName("span");
		span->setStyleClass("tooltip-group");
		span->setAttributeValue("tabindex", "0");
		span->setAttributeValue("role", "img");
		auto* const name = span->addNew<Wt::WText>();
		name->setInline(true);
		name->setStyleClass("visually-hidden");
		name->setTextFormat(Wt::TextFormat::Plain);
		name->setText(Wt::WString::fromUTF8(label));
		span->setAttributeValue("aria-labelledby", name->id());
		auto* const tip = span->addNew<Wt::WText>();
		tip->setInline(true);
		tip->setStyleClass("icon-tooltip");
		tip->setAttributeValue("aria-hidden", "true");
		tip->setTextFormat(Wt::TextFormat::Plain);
		tip->setText(Wt::WString::fromUTF8(label));
		detail::require_tooltip_script();
		return span;
	}

	// The whole of a name a control shows cut short (a person card's one
	// line): its tooltip, held by `holder`, the container that holds the
	// control and, beside it, this tooltip (the control itself clips what
	// overflows it). Shown while the holder is hovered or has the focus
	// within it, dismissed with Escape, and aria-hidden, since the control's
	// own name already says the words. Never a title attribute.
	inline Wt::WText* add_tooltip_beside(Wt::WContainerWidget* holder, const std::string& text)
	{
		holder->addStyleClass("tooltip-holder");
		auto* const tip = holder->addNew<Wt::WText>();
		tip->setInline(true);
		tip->setStyleClass("icon-tooltip");
		tip->setAttributeValue("aria-hidden", "true");
		tip->setTextFormat(Wt::TextFormat::Plain);
		tip->setText(Wt::WString::fromUTF8(text));
		detail::require_tooltip_script();
		return tip;
	}
} // namespace ui
