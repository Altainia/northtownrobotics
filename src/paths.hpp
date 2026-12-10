#pragma once

#include <array>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "text.hpp"

namespace paths
{
	// ── Fixed paths ───────────────────────────────────────────────────────────
	inline constexpr std::string_view home_path     = "/";
	inline constexpr std::string_view contact_path  = "/contact";
	inline constexpr std::string_view schedule_path = "/schedule";
	inline constexpr std::string_view alumni_path   = "/alumni";
	inline constexpr std::string_view members_path  = "/members";

	// ── Prefixes (include trailing slash) ─────────────────────────────────────
	inline constexpr std::string_view robot_prefix = "/robots/";
	// The robot slug a link names ("/robots/tim-2016#specs" names
	// "tim-2016"), or nullopt for a link that is not to a robot's page. A
	// relative-to-the-site link only, the form "Our robots" is written in.
	inline std::optional<std::string_view> robot_slug_in(std::string_view url)
	{
		if(!url.starts_with(robot_prefix))
		{
			return std::nullopt;
		}
		const auto slug = url.substr(robot_prefix.size());
		return slug.substr(0, slug.find_first_of("/?#"));
	}
	inline constexpr std::string_view claim_prefix  = "/claim/";
	inline constexpr std::string_view verify_prefix = "/verify/";
	// Must never be "/media/": that is one of the 19 real, indexed URLs from
	// the live site being recreated here (the "Media" gallery page), and
	// Wt's httpd claims whatever path prefix a resource is mounted at before
	// a request ever reaches the application — so a resource mounted at
	// "/media/" makes a page at that same path permanently unreachable,
	// silently, with no redirect. That is worse than the retired-URL 404s
	// this project 301s away from. "/asset/" is not a page slug anywhere in
	// content/pages.json and is reserved as such in seed_loader.cpp.
	inline constexpr std::string_view media_prefix = "/asset/";

	inline constexpr std::string_view admin_path   = "/admin";
	inline constexpr std::string_view admin_prefix = "/admin/";
	// The account list and Create account, for manage_users. Under /admin,
	// so no prefix of its own, but gated on manage_users rather than on
	// administer_site (northtown_app::try_admin_path).
	inline constexpr std::string_view accounts_path = "/admin/accounts";

	inline constexpr std::string_view tasks_path   = "/tasks";
	inline constexpr std::string_view tasks_prefix = "/tasks/";

	// Task attachments. Must not collide with any of the 19 real indexed
	// URLs from the live site — see media_prefix's comment for the full
	// mechanism: Wt's httpd answers under a mounted resource's prefix before
	// the request reaches the application, so a page with this slug would be
	// permanently unreachable with no redirect.
	inline constexpr std::string_view attachment_prefix = "/attachment/";

	// The no-JavaScript theme switch: /theme/<dark|auto|light>?return=<path>
	// sets a cookie and answers 303. Dispatched by a mounted resource before
	// page lookup, so a page slugged "theme" would be unreachable.
	inline constexpr std::string_view theme_prefix = "/theme/";

	// The admin-only preview of an image file no image-list entry names
	// (media/unlisted_resource.hpp). Mounted, so a page slugged "unlisted"
	// would be unreachable; and it must reach the app through Caddy rather
	// than be file-served, or its administer_site check never runs.
	inline constexpr std::string_view unlisted_prefix = "/unlisted/";

	// Attendance (attendance spec §4-5). The door terminal's endpoint is a
	// mounted resource (attendance/terminal_resource.hpp), answered before
	// any session exists; the screens under the same prefix are routed by
	// northtown_app ahead of page lookup. Like /attachment/, the endpoint
	// must reach the app through Caddy and never be file-served, or its key
	// check never runs.
	inline constexpr std::string_view attendance_path           = "/attendance";
	inline constexpr std::string_view attendance_prefix         = "/attendance/";
	inline constexpr std::string_view attendance_terminal_path  = "/attendance/terminal";
	inline constexpr std::string_view attendance_terminals_path = "/attendance/terminals";

	// A signed-in member's own account pages beyond /members. Routed by
	// northtown_app ahead of page lookup: signed in, the page; otherwise the
	// site's ordinary 404, as /tasks.
	inline constexpr std::string_view account_prefix       = "/account/";
	inline constexpr std::string_view change_password_path = "/account/password";
	inline constexpr std::string_view change_name_path     = "/account/name";
	// My account's ways in without JavaScript (spec 2026-12-08-google-sign-in):
	// link and unlink Google, remove the password. The ordinary 404 signed
	// out, and while Google is off.
	inline constexpr std::string_view google_link_path     = "/account/google/link";
	inline constexpr std::string_view google_unlink_path   = "/account/google/unlink";
	inline constexpr std::string_view remove_password_path = "/account/password/remove";

	// The notifications page (tasks::notifications_root) and its older pages
	// without JavaScript. Routed by northtown_app ahead of page lookup, for
	// use_task_board, and the site's ordinary 404 for anyone else, as /tasks.
	inline constexpr std::string_view notifications_path   = "/notifications";
	inline constexpr std::string_view notifications_prefix = "/notifications/";

	// Team documents. /documents is the page, routed by northtown_app ahead
	// of page lookup (the ordinary 404 signed out or for anyone a document is
	// not for); /document/<id> is the download, a mounted resource. Two first
	// segments on purpose: a resource mounted under /documents/ would stop
	// Wt's httpd handing a bare /documents to the app (the /attendance trap),
	// so nothing may be mounted under documents_prefix. Like /attachment/,
	// /document/ must reach the app through Caddy and never be file-served,
	// or its role check never runs.
	inline constexpr std::string_view documents_path   = "/documents";
	inline constexpr std::string_view documents_prefix = "/documents/";
	inline constexpr std::string_view document_prefix  = "/document/";

	// Google's redirect endpoint (spec 2026-12-08-google-sign-in), the path of
	// wt_config.xml's google-oauth2-redirect-endpoint. Wt's OAuthService
	// mounts its callback resource here (auth::google_sign_in::from_config
	// mounts it at startup), so a page slugged "oauth2callback" would be
	// unreachable. Like /attachment/, it must reach the app through Caddy
	// (the Caddyfile's own handle block), never be file-served.
	inline constexpr std::string_view oauth_redirect_path = "/oauth2callback";
	inline constexpr std::string_view oauth_prefix        = "/oauth2callback/";
	// Under it (Task 3 fix round 1): the site's own callback answers the
	// redirect path itself, Wt's per-service resource is moved to "/wt"
	// beneath it and undeployed at once (the callback's 404 answers there),
	// and "/finish" is where only the presser's
	// browser (its nonce cookie) takes a Google sign-in.
	inline constexpr std::string_view oauth_wt_suffix     = "/wt";
	inline constexpr std::string_view oauth_finish_suffix = "/finish";

	// Every path prefix something other than a content page answers on.
	//
	// Two sources, one list. The first fifteen are mounted or routed by the
	// application (the media resource, claim links, robot pages, the admin
	// surface, tasks, task attachments, the theme switch, the unlisted-file
	// preview, attendance, the account pages, notifications, the documents
	// page, a document's download and Google's redirect endpoint); the last four are served straight from the docroot
	// allow-list README.md documents. Both kinds fail the same way: Wt's
	// built-in httpd answers under a mounted resource's or a static
	// directory's prefix before the request reaches the application, so a
	// page seeded with a colliding slug is unreachable by URL, silently,
	// with no redirect.
	//
	// This list exists because seed_loader.cpp used to hold the same
	// information as a hand-written set of literals, and that set drifted out
	// of sync twice — once with paths::media_prefix, once by omitting
	// wt-resources until a final review caught it. Adding a static prefix or
	// mounting a resource means adding one line here and nothing else.
	inline constexpr std::array<std::string_view, 19> claimed_prefixes{
	  media_prefix,         // "/asset/"
	  claim_prefix,         // "/claim/"
	  verify_prefix,        // "/verify/"
	  robot_prefix,         // "/robots/"
	  admin_prefix,         // "/admin/"
	  tasks_prefix,         // "/tasks/"
	  attachment_prefix,    // "/attachment/"
	  theme_prefix,         // "/theme/"
	  unlisted_prefix,      // "/unlisted/"
	  attendance_prefix,    // "/attendance/"
	  account_prefix,       // "/account/"
	  notifications_prefix, // "/notifications/"
	  documents_prefix,     // "/documents/"
	  document_prefix,      // "/document/"
	  oauth_prefix,         // "/oauth2callback/"
	  "/css/",
	  "/js/",
	  "/fonts/",
	  "/wt-resources/",
	};

	// The retired GoDaddy robot paths, each a 301 mounted at "/<retired>" to
	// "/robots/<modern>" (main.cpp, through robots::legacy_redirects). Wt's
	// httpd answers them before any session, so a page slugged "tim-16" would
	// be shadowed by the redirect for good: reserved_slugs holds them too.
	// Pairs are (retired path segment, modern robot slug).
	inline constexpr std::array<std::pair<std::string_view, std::string_view>, 11> legacy_robot_paths{{
	  {"robbie-14", "robbie-2014"},
	  {"guido-15", "guido-2015"},
	  {"tim-16", "tim-2016"},
	  {"dennis-copperbottom-17", "dennis-copperbottom-2017"},
	  {"king-scott-18", "king-scott-2018"},
	  {"tim-v2-19-1", "tim-v2-2019"},
	  {"heckroot-copperbot-20", "heckroot-copperbot-2020"},
	  {"ritter-critter-22", "ritter-critter-2022"},
	  {"win-nguyen-23-1", "win-nguyen-2023"},
	  {"louis-the-xvi-v-24-1", "louis-the-xvi-v-2024"},
	  {"unnamed-robot-25-1", "unnamed-robot-2025"},
	}};

	// Consume the next slash-delimited segment from sv. Strips a leading '/'
	// first if present. Updates sv to the remainder (no leading slash).
	// Returns the consumed segment, empty if sv was empty.
	inline std::string_view take_segment(std::string_view& sv)
	{
		if(!sv.empty() && sv.front() == '/')
		{
			sv.remove_prefix(1);
		}
		const auto pos = sv.find('/');
		if(pos == std::string_view::npos)
		{
			const auto seg = sv;
			sv             = {};
			return seg;
		}
		const auto seg = sv.substr(0, pos);
		sv.remove_prefix(pos + 1);
		return seg;
	}

	// claimed_prefixes reduced to first path segments, and the retired robot
	// paths — the form a page slug is compared against.
	inline std::set<std::string> reserved_slugs()
	{
		std::set<std::string> out;
		for(const auto claimed: claimed_prefixes)
		{
			std::string_view sv{claimed};
			out.emplace(paths::take_segment(sv));
		}
		for(const auto& [retired, modern]: legacy_robot_paths)
		{
			out.emplace(retired);
		}
		return out;
	}

	// Lowercase, replace every run of non-alphanumeric characters with a single
	// hyphen, and trim hyphens from both ends. Used to derive page and robot
	// slugs from display names during content extraction.
	//
	// The rule itself lives in text.hpp, because media::filename_for needs the
	// identical rule for stored filenames and used to carry its own copy of it.
	// That copy sat under a comment saying "deliberately not paths::slugify …
	// the rule here is narrower", which was not true — the two loops were
	// character-for-character the same. The objection the comment raised WAS
	// real, though, and is what text.hpp answers: a module about uploaded image
	// bytes should not have to include a header about URL paths to ask a
	// question about strings.
	inline std::string slugify(std::string_view value)
	{
		return text::slugify(value);
	}

	// Whether `path` is one of this site's own paths and nothing else: it
	// starts with one "/", and carries no scheme, host, query, fragment,
	// backslash or control character. ui::is_in_session_path is this rule
	// (the browser sends that path, so northtown_app checks it before
	// setInternalPath); it lives here, free of Wt, so is_return_path below
	// can ask the same question without a second copy.
	inline bool is_site_path(std::string_view path)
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

	// Whether the page at `path` depends on who is signed in: the task board,
	// notifications, the admin screens, attendance and the account pages answer a signed-out
	// visitor with the ordinary 404, and /members with the sign-in form. Whole
	// segments only, so /tasksforce and /membership are not. The bare
	// /attendance is not either: Wt never hands it to the application.
	inline bool is_signed_in_path(std::string_view path)
	{
		const auto at_or_under = [path](std::string_view exact, std::string_view prefix) {
			return path == exact || path.starts_with(prefix);
		};
		return at_or_under(tasks_path, tasks_prefix) || at_or_under(admin_path, admin_prefix) ||
		       at_or_under(notifications_path, notifications_prefix) || path.starts_with(attendance_prefix) ||
		       path.starts_with(account_prefix) || path == members_path;
	}

	// Whether a tab that found its sign-in ended may be sent back to `path`
	// once it signs in again on /members: one of the site's own paths
	// (is_site_path), and never /members itself (signing in there IS the
	// return), a claim link or a verify link (single-use pages that a
	// successful sign-in must not replay).
	inline bool is_return_path(std::string_view path)
	{
		if(!is_site_path(path))
		{
			return false;
		}
		if(path == members_path || path.starts_with(std::string{members_path} + "/"))
		{
			return false;
		}
		return !path.starts_with(claim_prefix) && !path.starts_with(verify_prefix);
	}
} // namespace paths
