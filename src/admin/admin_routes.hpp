#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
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
		documents,
		accounts,
		terminals,
		history,
		inbox,
	};

	// Which row of the admin bar a screen's tab sits in. The top row is
	// Overview, Content, Accounts, Terminals, History and Inbox; Content is
	// not a screen but the group of the eight content screens, whose tabs
	// make a second row drawn only inside one of them (navigation spec, "The
	// admin bar: six tabs and a Content row").
	enum class tab_group
	{
		top,
		content,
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
		bool      implemented;
		tab_group group;
	};

	// The tab bar's order: Overview, then the content group in its row's
	// order (Pages, Robots, Sponsors, Events, Photos, Media, People,
	// Documents), whose
	// place in the top row the Content tab takes, then Accounts and
	// Terminals, then History, and Inbox last, set apart at the end of the
	// top row.
	inline constexpr std::array<screen_info, 13> admin_screens{{
	  {screen::dashboard, "/admin", "Overview", true, tab_group::top},
	  {screen::pages, "/admin/pages", "Pages", true, tab_group::content},
	  {screen::robots, "/admin/robots", "Robots", true, tab_group::content},
	  {screen::sponsors, "/admin/sponsors", "Sponsors", true, tab_group::content},
	  {screen::events, "/admin/events", "Events", true, tab_group::content},
	  // The photo tray (drafts spec §1): open to anyone who may upload photos.
	  {screen::photos, "/admin/photos", "Photos", true, tab_group::content},
	  {screen::media, "/admin/media", "Media", true, tab_group::content},
	  // Under /admin/media in the URL, its own tab in the bar.
	  {screen::people, "/admin/media/people", "People", true, tab_group::content},
	  // The team documents (spec 2026-12-07-team-documents-design.md):
	  // administer_site's alone. may_open's `full` is the only access that
	  // answers true for it, so a drafter or an uploader never sees the tab
	  // and gets the site's 404 at every path under it.
	  {screen::documents, "/admin/documents", "Documents", true, tab_group::content},
	  // Gated on manage_users rather than administer_site, and routed by
	  // northtown_app ahead of render_admin_screen (admin/accounts_view.cpp);
	  // every role that reaches the admin frame holds both.
	  {screen::accounts, paths::accounts_path, "Accounts", true, tab_group::top},
	  // Not under /admin at all: admin-only by ROLE and routed by
	  // northtown_app's attendance branch. The shell drops the tab for a
	  // viewer who is not an admin (admin_shell::set_viewer), since a coach
	  // following it would get the site's 404.
	  {screen::terminals, paths::attendance_terminals_path, "Terminals", true, tab_group::top},
	  {screen::history, "/admin/history", "History", true, tab_group::top},
	  {screen::inbox, "/admin/inbox", "Inbox", true, tab_group::top},
	}};

	// The group a screen's tab sits in.
	constexpr tab_group group_of(screen id)
	{
		const auto found = std::ranges::find(admin_screens, id, &screen_info::id);
		return found == admin_screens.end() ? tab_group::top : found->group;
	}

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
		descriptions,
	};

	struct worklist_info
	{
		worklist         id;
		std::string_view path;
		// The page's <h1>.
		std::string_view title;
	};

	inline constexpr std::array<worklist_info, 7> worklists{{
	  {worklist::missing, "/admin/worklists/missing", "Missing images"},
	  {worklist::unlisted, "/admin/worklists/unlisted", "Unlisted files"},
	  {worklist::unused, "/admin/worklists/unused", "Unused images"},
	  {worklist::needs_input, "/admin/worklists/needs-input", "Needs input"},
	  {worklist::problems, "/admin/worklists/problems", "Image list problems"},
	  {worklist::drafts, "/admin/worklists/drafts", "Drafts waiting for review"},
	  {worklist::descriptions, "/admin/worklists/descriptions", "Missing descriptions"},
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

	// An album photo's own page without JavaScript (the album editor spec):
	// /admin/pages/<slug>/album/<section>/<n> and /admin/robots/<id>/album/<n>.
	// `section` is the gallery section's id as its placement key spells it
	// ("12", or "new-1" for a section a draft added), empty for a robot; `n`
	// is the photo's place in the album as the copy has it, from 1.
	struct album_photo_ref
	{
		std::string section;
		std::size_t n{0};
	};

	namespace detail
	{
		// A positive number in its one spelling: digits, no leading zero,
		// at most nine of them.
		constexpr std::optional<std::size_t> positive(std::string_view digits)
		{
			if(digits.empty() || digits.size() > 9 || digits.front() == '0')
			{
				return std::nullopt;
			}
			std::size_t value = 0;
			for(const char c: digits)
			{
				if(c < '0' || c > '9')
				{
					return std::nullopt;
				}
				value = value * 10 + static_cast<std::size_t>(c - '0');
			}
			return value;
		}
	} // namespace detail

	// A page section as an address spells it: "12", or "new-1" for the one a
	// draft added with id -1. True only for that one spelling.
	constexpr bool is_section_ref(std::string_view section)
	{
		constexpr std::string_view added = "new-";
		return section.starts_with(added) ? detail::positive(section.substr(added.size())).has_value()
		                                  : detail::positive(section).has_value();
	}

	// What follows "/album/": "<section>/<n>" for a page (`with_section`),
	// "<n>" for a robot. Anything else, nullopt (the ordinary 404).
	constexpr std::optional<album_photo_ref> parse_album_photo(std::string_view tail, const bool with_section)
	{
		if(!with_section)
		{
			const auto n = detail::positive(tail);
			return n.has_value() ? std::optional<album_photo_ref>{album_photo_ref{.section = {}, .n = *n}}
			                     : std::nullopt;
		}
		const auto slash = tail.find('/');
		if(slash == std::string_view::npos)
		{
			return std::nullopt;
		}
		const auto section = tail.substr(0, slash);
		const auto n       = detail::positive(tail.substr(slash + 1));
		if(!n.has_value() || !is_section_ref(section))
		{
			return std::nullopt;
		}
		return album_photo_ref{.section = std::string{section}, .n = *n};
	}

	inline std::string page_album_photo_path(std::string_view slug, std::string_view section, const std::size_t n)
	{
		return "/admin/pages/" + std::string{slug} + "/album/" + std::string{section} + "/" + std::to_string(n);
	}

	inline std::string robot_album_photo_path(const long long id, const std::size_t n)
	{
		return "/admin/robots/" + std::to_string(id) + "/album/" + std::to_string(n);
	}

	// The changes view (draft changes and review spec, call 1): what an item's
	// draft changes, at /admin/<pages/<slug>|robots/<id>|sponsors/<id>|
	// events/<id>> followed by /changes (the viewer's own working copy, else
	// the draft), /changes/draft (the shared draft) or /changes/submission/<n>
	// (the n-th Submit for review as it was).
	enum class changes_of
	{
		mine,
		draft,
		submission,
	};

	struct changes_which
	{
		changes_of of{changes_of::mine};
		// The submission's number, from 1; 0 for the other two.
		int number{0};

		bool operator==(const changes_which&) const = default;
	};

	// What follows an item's slug or id: "/changes", "/changes/draft" or
	// "/changes/submission/<n>" (n in its one spelling). Anything else,
	// nullopt (the ordinary 404).
	constexpr std::optional<changes_which> parse_changes_tail(std::string_view tail)
	{
		constexpr std::string_view base = "/changes";
		if(!tail.starts_with(base))
		{
			return std::nullopt;
		}
		const auto rest = tail.substr(base.size());
		if(rest.empty())
		{
			return changes_which{.of = changes_of::mine, .number = 0};
		}
		if(rest == "/draft")
		{
			return changes_which{.of = changes_of::draft, .number = 0};
		}
		constexpr std::string_view submission = "/submission/";
		if(!rest.starts_with(submission))
		{
			return std::nullopt;
		}
		const auto n = detail::positive(rest.substr(submission.size()));
		if(!n.has_value())
		{
			return std::nullopt;
		}
		return changes_which{.of = changes_of::submission, .number = static_cast<int>(*n)};
	}

	// A page's editor with one section drawn open: /admin/pages/<slug>/open/
	// <section>, the way back from a gallery photo's own page, so the
	// gallery is open without JavaScript too (a browser opening a closed
	// <details> for a fragment inside it is not relied on). What follows
	// "/open/" is a section as is_section_ref spells it; anything else is the
	// ordinary 404.
	inline std::string page_open_section_path(std::string_view slug, std::string_view section)
	{
		return "/admin/pages/" + std::string{slug} + "/open/" + std::string{section};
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
			// /preview (their own working copy, else the draft) or
			// /preview/draft (the shared draft) and nothing else.
			// Publish, unpublish and delete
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
					if(slash == 0)
					{
						return false;
					}
					// A gallery photo's own page: a page's (by section) and a
					// robot's.
					constexpr std::string_view album = "/album/";
					if(const auto tail = rest.substr(slash); tail.starts_with(album))
					{
						const bool page = list == "/admin/pages";
						return (page || list == "/admin/robots") &&
						       parse_album_photo(tail.substr(album.size()), page).has_value();
					}
					// A page's editor with a section drawn open.
					constexpr std::string_view open = "/open/";
					if(const auto tail = rest.substr(slash); tail.starts_with(open))
					{
						return list == "/admin/pages" && is_section_ref(tail.substr(open.size()));
					}
					// The changes view, with the same access as Preview.
					return rest.substr(slash) == "/preview" || rest.substr(slash) == "/preview/draft" ||
					       parse_changes_tail(rest.substr(slash)).has_value();
				}
				return true;
			}
			return false;
		}
		}
		return false;
	}

	// Where the Content tab leads this viewer: the first content screen, in
	// the table's order, they may open. Pages for a coach or a drafter,
	// Photos for someone who may only upload photos, and none for a viewer
	// who may open no content screen (who then has no Content tab).
	constexpr std::optional<std::string_view> content_landing(admin_access access)
	{
		for(const auto& info: admin_screens)
		{
			if(info.group == tab_group::content && info.implemented && may_open(access, info.path))
			{
				return info.path;
			}
		}
		return std::nullopt;
	}
} // namespace admin
