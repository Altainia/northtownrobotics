#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WLink.h>
#include <Wt/WString.h>

#include <string>
#include <string_view>

#include "build_version.hpp"

namespace ui
{
	// A link to one of the site's own paths that works as a page load: in a
	// new tab, without JavaScript, or bookmarked. bookmarkUrl, never an
	// InternalPath link or url(): in a session without cookies those carry
	// this tab's ?wtd= session id, which another tab is refused (403). The
	// rule attendance_view.cpp's sort links follow.
	inline Wt::WLink page_link(const std::string& path)
	{
		return Wt::WLink{Wt::LinkType::Url, Wt::WApplication::instance()->bookmarkUrl(path)};
	}

	// Whether `path` may be navigated to in session: one of this site's own
	// paths and nothing else — it starts with one "/", and carries no scheme,
	// host, query, fragment, backslash or control character. The browser
	// sends it, so northtown_app checks it before setInternalPath.
	inline bool is_in_session_path(std::string_view path)
	{
		if(path.empty() || path.front() != '/' || path.starts_with("//"))
		{
			return false;
		}
		for(const char c: path)
		{
			const auto u = static_cast<unsigned char>(c);
			if(u < 0x20 || u == 0x7f || c == '\\' || c == '?' || c == '#')
			{
				return false;
			}
		}
		return true;
	}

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
