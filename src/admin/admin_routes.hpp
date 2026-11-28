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
		people,
		accounts,
		terminals,
		history,
		inbox,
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

	// The tab bar's order (layout overhaul spec §7): Overview, the four
	// content screens, Media and People, then Accounts and Terminals, then
	// History, and Inbox last, set apart at the end of the bar.
	inline constexpr std::array<screen_info, 11> admin_screens{{
	  {screen::dashboard, "/admin", "Overview", true},
	  {screen::pages, "/admin/pages", "Pages", true},
	  {screen::robots, "/admin/robots", "Robots", true},
	  {screen::sponsors, "/admin/sponsors", "Sponsors", true},
	  {screen::events, "/admin/events", "Events", true},
	  {screen::media, "/admin/media", "Media", true},
	  // Under /admin/media in the URL, its own tab in the bar.
	  {screen::people, "/admin/media/people", "People", true},
	  // Gated on manage_users rather than administer_site, and routed by
	  // northtown_app ahead of render_admin_screen (admin/accounts_view.cpp);
	  // every role that reaches the admin frame holds both.
	  {screen::accounts, paths::accounts_path, "Accounts", true},
	  // Not under /admin at all: admin-only by ROLE and routed by
	  // northtown_app's attendance branch. The shell drops the tab for a
	  // viewer who is not an admin (admin_shell::set_viewer), since a coach
	  // following it would get the site's 404.
	  {screen::terminals, paths::attendance_terminals_path, "Terminals", true},
	  {screen::history, "/admin/history", "History", true},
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

	// The overview's worklists, each a page of its own reached from its tile
	// (layout overhaul spec §7). Gated as every other /admin path is, on
	// administer_site, and drawn in the frame with Overview current.
	enum class worklist
	{
		missing,
		unlisted,
		unused,
		needs_input,
		problems,
	};

	struct worklist_info
	{
		worklist         id;
		std::string_view path;
		// The page's <h1>.
		std::string_view title;
	};

	inline constexpr std::array<worklist_info, 5> worklists{{
	  {worklist::missing, "/admin/worklists/missing", "Missing images"},
	  {worklist::unlisted, "/admin/worklists/unlisted", "Unlisted files"},
	  {worklist::unused, "/admin/worklists/unused", "Unused images"},
	  {worklist::needs_input, "/admin/worklists/needs-input", "Needs input"},
	  {worklist::problems, "/admin/worklists/problems", "Image list problems"},
	}};

	constexpr const worklist_info& worklist_for(worklist id)
	{
		// Every enumerator is in the table (tests/test_admin_routes.cpp).
		return *std::ranges::find(worklists, id, &worklist_info::id);
	}

	constexpr std::string_view worklist_path(worklist id)
	{
		return worklist_for(id).path;
	}

	// Exact match only, as find_screen: /admin/worklists/missing/x is a 404.
	constexpr const worklist_info* find_worklist(std::string_view path)
	{
		const auto found = std::ranges::find(worklists, path, &worklist_info::path);
		return found == worklists.end() ? nullptr : &*found;
	}
} // namespace admin
