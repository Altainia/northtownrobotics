#pragma once

#include <algorithm>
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
		accounts,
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

	inline constexpr std::array<screen_info, 9> admin_screens{{
	  {screen::dashboard, "/admin", "Overview", true},
	  {screen::pages, "/admin/pages", "Pages", true},
	  {screen::robots, "/admin/robots", "Robots", true},
	  {screen::sponsors, "/admin/sponsors", "Sponsors", true},
	  {screen::events, "/admin/events", "Events", true},
	  // Gated on manage_users rather than administer_site, and routed by
	  // northtown_app ahead of render_admin_screen (admin/accounts_view.cpp);
	  // every role that reaches the admin frame holds both.
	  {screen::accounts, paths::accounts_path, "Accounts", true},
	  {screen::history, "/admin/history", "History", true},
	  {screen::media, "/admin/media", "Media", true},
	  {screen::inbox, "/admin/inbox", "Inbox", true},
	}};

	// A screen's own path, from the one table that declares it.
	//
	// The four editor_path helpers used to spell their list path a second time
	// ("/admin/robots/" + std::to_string(id)) while this array held it already.
	// paths.hpp records what that costs: its own reserved-slug list "drifted
	// out of sync twice" before it was made the single source, and this is the
	// same shape of duplication one level down.
	constexpr std::string_view path_for(screen id)
	{
		const auto found = std::ranges::find(admin_screens, id, &screen_info::id);
		return found == admin_screens.end() ? std::string_view{} : found->path;
	}

	// Exact match only. Editors that take an identifier (/admin/pages/frc)
	// match their list path as a prefix themselves; routing resolves the
	// list screen first, so a traversal-looking path resolves to nothing
	// and becomes the site's 404.
	constexpr const screen_info* find_screen(std::string_view path)
	{
		const auto found = std::ranges::find(admin_screens, path, &screen_info::path);
		return found == admin_screens.end() ? nullptr : &*found;
	}
} // namespace admin
