#pragma once

#include <algorithm>
#include <array>
#include <string_view>

#include "auth/capability.hpp"
#include "auth/session_data.hpp"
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
		photos,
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
	inline constexpr std::array<screen_info, 12> admin_screens{{
	  {screen::dashboard, "/admin", "Overview", true},
	  {screen::pages, "/admin/pages", "Pages", true},
	  {screen::robots, "/admin/robots", "Robots", true},
	  {screen::sponsors, "/admin/sponsors", "Sponsors", true},
	  {screen::events, "/admin/events", "Events", true},
	  {screen::media, "/admin/media", "Media", true},
	  // The photo tray (drafts spec §1): open to anyone who may upload photos.
	  {screen::photos, "/admin/photos", "Photos", true},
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
		drafts,
	};

	struct worklist_info
	{
		worklist         id;
		std::string_view path;
		// The page's <h1>.
		std::string_view title;
	};

	inline constexpr std::array<worklist_info, 6> worklists{{
	  {worklist::missing, "/admin/worklists/missing", "Missing images"},
	  {worklist::unlisted, "/admin/worklists/unlisted", "Unlisted files"},
	  {worklist::unused, "/admin/worklists/unused", "Unused images"},
	  {worklist::needs_input, "/admin/worklists/needs-input", "Needs input"},
	  {worklist::problems, "/admin/worklists/problems", "Image list problems"},
	  {worklist::drafts, "/admin/worklists/drafts", "Drafts waiting for review"},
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

	// What a viewer may reach under /admin (drafts spec §1). `full` is every
	// screen, as administer_site always was; a drafter sees the overview,
	// Pages, Robots, Sponsors, Events and Photos; an uploader sees Photos alone; anyone else gets the
	// site's ordinary 404 for all of /admin.
	enum class admin_access
	{
		none,
		uploader,
		drafter,
		full,
	};

	inline admin_access access_of(const auth::session_data& s)
	{
		if(auth::can(s.capabilities, auth::capability::administer_site))
		{
			return admin_access::full;
		}
		if(auth::can(s.capabilities, auth::capability::draft_content))
		{
			return admin_access::drafter;
		}
		if(auth::can(s.capabilities, auth::capability::upload_photos))
		{
			return admin_access::uploader;
		}
		return admin_access::none;
	}

	// A viewer who reaches /admin by a grant rather than administer_site (a
	// drafter or an uploader): their screens show only what the grant covers.
	// `none` never reaches a screen (the route gate answers the 404), so it is
	// not limited here.
	constexpr bool is_limited(admin_access access)
	{
		return access == admin_access::drafter || access == admin_access::uploader;
	}

	// May this viewer open this /admin path at all? The one table: the route
	// gate, the tab bar and the member nav's Admin link all ask it. Accounts
	// has its own capability and is routed before it; `full` answers true for
	// the rest, so a path no screen answers is still the 404 that
	// render_admin_screen gives.
	constexpr bool may_open(admin_access access, std::string_view path)
	{
		switch(access)
		{
			case admin_access::none:
			{
				return false;
			}
			case admin_access::full:
			{
				return true;
			}
			case admin_access::uploader:
			{
				return path == "/admin/photos";
			}
			case admin_access::drafter:
			{
				if(path == "/admin" || path == "/admin/photos" || path == "/admin/worklists/drafts")
				{
					return true;
				}
				// The four content screens, each list and each item's editor
				// and preview: an item's slug or id, optionally followed by
				// /preview or /preview/unsaved (their own unsaved copy) and
				// nothing else. Publish, unpublish and delete
				// stay with administer_site (each editor asks publish_refusal
				// at the press as well).
				constexpr std::array<std::string_view, 4> lists{"/admin/pages", "/admin/robots", "/admin/sponsors",
				                                                "/admin/events"};
				for(const auto list: lists)
				{
					if(path == list)
					{
						return true;
					}
					if(!path.starts_with(list) || path.size() <= list.size() || path[list.size()] != '/')
					{
						continue;
					}
					auto rest = path.substr(list.size() + 1);
					if(rest.empty())
					{
						return false;
					}
					if(const auto slash = rest.find('/'); slash != std::string_view::npos)
					{
						return slash != 0 && (rest.substr(slash) == "/preview" || rest.substr(slash) == "/preview/unsaved");
					}
					return true;
				}
				return false;
			}
		}
		return false;
	}
} // namespace admin
