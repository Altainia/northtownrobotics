#pragma once

#include <Wt/WApplication.h>
#include <Wt/WWebWidget.h>
#include <Wt/WWidget.h>

#include <initializer_list>
#include <string>
#include <string_view>

// Moving the focus in the same response that rebuilt what held it. A control
// rebuilt under the focus is refocused here, never with Wt's setFocus: see
// focus_in_place. A header control leaving the page under the focus goes
// through widgets/member_area_focus.hpp, which ends here.
namespace ui
{
	namespace detail
	{
		// What the browser focuses as it is; anything else is given
		// tabindex -1 first. A <summary> is a disclosure's own button.
		inline constexpr std::string_view focusable_selector =
		  "a[href],button,input,select,textarea,summary,[tabindex]";
		// The guard of an update nobody pressed for: returns while the focus
		// is on an element still in the page, anything but <body>.
		inline constexpr std::string_view focus_still_lost = "var a=document.activeElement;"
		                                                     "if(a&&a!==document.body&&a.isConnected){return;}";
		// focus_in_place's script, after `guard` (a statement that may return).
		inline void focus_first(std::initializer_list<std::string_view> ids, std::string_view guard)
		{
			std::string list;
			for(const auto id: ids)
			{
				if(!id.empty())
				{
					list += (list.empty() ? "" : ",") + Wt::WWebWidget::jsStringLiteral(std::string{id});
				}
			}
			if(list.empty())
			{
				return;
			}
			Wt::WApplication::instance()->doJavaScript("(function(){" + std::string{guard} + "var ids=[" + list +
			                                           "];for(var i=0;i<ids.length;++i){"
			                                           "var e=document.getElementById(ids[i]);if(!e){continue;}"
			                                           "if(!e.matches('" +
			                                           std::string{detail::focusable_selector} +
			                                           "')){e.setAttribute('tabindex','-1');}"
			                                           "e.focus({preventScroll:true});return;}})();");
		}
	} // namespace detail

	// Focuses the first of `ids` on the page, without scrolling to it, in the
	// same response that rebuilt it: for a control an update removed and
	// built again under the same id (a sort header, a tab, a chip).
	//
	// Never Wt's setFocus for that. When the focused element is removed,
	// Wt.js (focusFallbackElement) focuses the last element in its focus
	// history still on the page, on a timeout; a link pressed to get here
	// (the member area's, a tab bar's) sits at the top, so the page jumped
	// there, and setFocus, applied after that timeout, scrolled back. Focus
	// given here runs inside the update itself, so the removed element is
	// no longer Wt's last focus by the time its observer looks, and no
	// fallback is scheduled.
	//
	// Each id must be one this site gave a control; the caller checks any
	// the browser sent (northtown_app's plain_id).
	inline void focus_in_place(std::initializer_list<std::string_view> ids)
	{
		detail::focus_first(ids, "");
	}

	// focus_in_place for an update nobody pressed for (a live tick, spec
	// 2026-12-15-dynamic-updates-design.md): the browser said where the focus
	// was when it sent the tick, and this response removed that element, so
	// the first of `ids` takes it. Only while the focus is still lost (on
	// <body>, or on an element no longer in the page): anything the person
	// focused while the tick was on its way keeps it.
	inline void focus_in_place_if_lost(std::initializer_list<std::string_view> ids)
	{
		detail::focus_first(ids, detail::focus_still_lost);
	}

	// focus_in_place's rule for a page's own heading, when the control that
	// held the focus has gone and no control stands in for it (the mail icon
	// hiding with no bell beside it, a member link gone with a demotion): the
	// first <h1> inside the element `container_id` names (the site's <main>,
	// "main-content"), or that element itself when it holds none, made
	// focusable with tabindex -1. Never <body>. Looked up in the browser,
	// after the update has drawn the screen, so it finds the heading of the
	// page this response shows.
	inline void focus_heading_in_place(std::string_view container_id, std::string_view guard = "")
	{
		Wt::WApplication::instance()->doJavaScript("(function(){" + std::string{guard} +
		                                           "var c=document.getElementById(" +
		                                           Wt::WWebWidget::jsStringLiteral(std::string{container_id}) +
		                                           ");if(!c){return;}var e=c.querySelector('h1')||c;"
		                                           "if(!e.matches('" +
		                                           std::string{detail::focusable_selector} +
		                                           "')){e.setAttribute('tabindex','-1');}"
		                                           "e.focus({preventScroll:true});})();");
	}

	// focus_heading_in_place for an update nobody pressed for: only while the
	// focus is still lost, as focus_in_place_if_lost.
	inline void focus_heading_in_place_if_lost(std::string_view container_id)
	{
		focus_heading_in_place(container_id, detail::focus_still_lost);
	}

	// focus_in_place's rule for an element no id names: the first that
	// `selector` matches (a <summary> drawn in template markup, which cannot
	// keep an id), focused without scrolling in the same update. Queued on
	// `carrier` when given, so it runs once that widget is drawn (a section
	// rebuilt in this update), else on the application. `selector` is a code
	// constant or built from ids this site gave, never text from a request;
	// it is written as a string literal. Nothing for an empty selector.
	inline void focus_selector_in_place(std::string_view selector, Wt::WWidget* carrier = nullptr)
	{
		if(selector.empty())
		{
			return;
		}
		const auto script = "(function(){var e=document.querySelector(" +
		                    Wt::WWebWidget::jsStringLiteral(std::string{selector}) +
		                    ");if(!e){return;}if(!e.matches('" + std::string{detail::focusable_selector} +
		                    "')){e.setAttribute('tabindex','-1');}e.focus({preventScroll:true});})();";
		if(carrier != nullptr)
		{
			carrier->doJavaScript(script);
		}
		else
		{
			Wt::WApplication::instance()->doJavaScript(script);
		}
	}
} // namespace ui
