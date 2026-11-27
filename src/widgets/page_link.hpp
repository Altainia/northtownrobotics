#pragma once

#include <Wt/WApplication.h>
#include <Wt/WLink.h>

#include <string>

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
} // namespace ui
