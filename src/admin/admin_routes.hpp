#pragma once

#include <array>
#include <string_view>

#include "paths.hpp"

namespace admin
{
	enum class screen
	{
		dashboard,
		pages,
		robots,
		sponsors,
		events,
		media,
		inbox,
		history,
	};

	struct screen_info
	{
		screen           id;
		std::string_view path;
		std::string_view label;
		// False for screens Part B builds. They are declared here so
		// routing and Part B agree on their paths from the start, but a
		// sub-nav link to a screen that 404s is worse than no link, so the
		// shell filters on this.
		bool             implemented;
	};

	inline constexpr std::array<screen_info, 8> admin_screens{{
	  {screen::dashboard, "/admin", "Overview", true},
	  {screen::pages, "/admin/pages", "Pages", true},
	  {screen::robots, "/admin/robots", "Robots", true},
	  {screen::sponsors, "/admin/sponsors", "Sponsors", true},
	  {screen::events, "/admin/events", "Events", true},
	  {screen::history, "/admin/history", "History", true},
	  {screen::media, "/admin/media", "Media", false},
	  {screen::inbox, "/admin/inbox", "Inbox", false},
	}};

	// Exact match only. Editors that take an identifier (/admin/pages/frc)
	// match their list path as a prefix themselves; routing resolves the
	// list screen first, so a traversal-looking path resolves to nothing
	// and becomes the site's 404.
	constexpr const screen_info* find_screen(std::string_view path)
	{
		for(const auto& info: admin_screens)
		{
			if(info.path == path)
			{
				return &info;
			}
		}
		return nullptr;
	}
} // namespace admin
