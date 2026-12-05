#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WLink.h>
#include <Wt/WString.h>
#include <Wt/WWebWidget.h>

#include <initializer_list>

#include <string>
#include <string_view>

#include "build_version.hpp"
#include "paths.hpp"

namespace ui
{
	// A link to one of the site's own paths that works as a page load: in a
	// new tab, without JavaScript, or bookmarked. bookmarkUrl, never an
	// InternalPath link or url(): in a session without cookies those carry
	// this tab's ?wtd= session id, which another tab is refused (403).
	//
	// bookmarkUrl encodes every character of the path a URL gives a meaning
	// to but '#' (Wt keeps it for fragment-style internal paths, which this
	// site does not use), so one in a path would end the path there and the
	// rest would be a fragment. bookmark_url encodes that one too: no path
	// handed to it carries a fragment, which callers append to its result.
	inline std::string bookmark_url(const std::string& path)
	{
		auto        url = Wt::WApplication::instance()->bookmarkUrl(path);
		std::string out;
		out.reserve(url.size());
		for(const char c: url)
		{
			if(c == '#')
			{
				out += "%23";
			}
			else
			{
				out += c;
			}
		}
		return out;
	}

	inline Wt::WLink page_link(const std::string& path) { return Wt::WLink{Wt::LinkType::Url, bookmark_url(path)}; }

	// Whether `path` may be navigated to in session: one of this site's own
	// paths and nothing else — it starts with one "/", and carries no scheme,
	// host, query, fragment, backslash or control character. The browser
	// sends it, so northtown_app checks it before setInternalPath. The rule
	// is paths::is_site_path, which is_return_path shares.
	inline bool is_in_session_path(std::string_view path) { return paths::is_site_path(path); }

	// Marks a page link (ui::page_link(path) on `anchor`) to move this session
	// to `path` in place on a plain click, keeping the page's scroll position:
	// for a link that changes only what is below it (a filter chip, a tab, a
	// range). resources/js/in_session.js answers the click; Ctrl-, Cmd-,
	// Shift-, Alt- and middle clicks, and a visitor without JavaScript, still
	// follow the href. Focus returns to the anchor (by its id, so give it a
	// stable one) after the update, or to `focus_fallback`'s element when the
	// update removed the anchor.
	//
	// A path the server would refuse (is_in_session_path: a search typed with
	// '?' or a backslash ends up in a chip's path) is left unmarked, so the
	// click is the page link's own, encoded href rather than a press the
	// script swallows and the server ignores.
	inline void in_session(Wt::WAnchor* anchor, const std::string& path, const std::string& focus_fallback = {})
	{
		if(!is_in_session_path(path))
		{
			return;
		}
		anchor->setAttributeValue("data-in-session", Wt::WString::fromUTF8(path));
		if(!focus_fallback.empty())
		{
			anchor->setAttributeValue("data-in-session-focus", Wt::WString::fromUTF8(focus_fallback));
		}
		if(auto* const app = Wt::WApplication::instance())
		{
			app->require("/js/in_session.js?v=" BUILD_VERSION);
		}
	}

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
		Wt::WApplication::instance()->doJavaScript(
		  "(function(){var ids=[" + list +
		  "];for(var i=0;i<ids.length;++i){"
		  "var e=document.getElementById(ids[i]);if(!e){continue;}"
		  "if(!e.matches('a[href],button,input,select,textarea,[tabindex]')){e.setAttribute('tabindex','-1');}"
		  "e.focus({preventScroll:true});return;}})();");
	}

	// focus_in_place's rule for a page's own heading, when the control that
	// held the focus has gone and no control stands in for it (the mail icon
	// hiding with no bell beside it): the first <h1> inside the element
	// `container_id` names (the site's <main>, "main-content"), or that
	// element itself when it holds none, made focusable with tabindex -1.
	// Never <body>. Looked up in the browser, after the update has drawn the
	// screen, so it finds the heading of the page this response shows.
	inline void focus_heading_in_place(std::string_view container_id)
	{
		Wt::WApplication::instance()->doJavaScript(
		  "(function(){var c=document.getElementById(" + Wt::WWebWidget::jsStringLiteral(std::string{container_id}) +
		  ");if(!c){return;}var e=c.querySelector('h1')||c;"
		  "if(!e.matches('a[href],button,input,select,textarea,[tabindex]')){e.setAttribute('tabindex','-1');}"
		  "e.focus({preventScroll:true});})();");
	}

	// Marks a link whose plain click a server handler answers in place (the
	// attendance table's sort headers): in_session.js prevents only that
	// click's default, so a Ctrl-, Cmd-, Shift- or Alt-click still follows
	// the href (a new tab). The handler must ignore a modified click itself
	// (WMouseEvent::modifiers()), because Wt reports every click.
	inline void in_place(Wt::WAnchor* anchor)
	{
		anchor->setAttributeValue("data-in-place", "");
		if(auto* const app = Wt::WApplication::instance())
		{
			app->require("/js/in_session.js?v=" BUILD_VERSION);
		}
	}
} // namespace ui
