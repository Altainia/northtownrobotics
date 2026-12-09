#include <catch2/catch_test_macros.hpp>

#include "paths.hpp"

TEST_CASE("take_segment consumes leading segment and strips slashes")
{
	std::string_view sv{"/robots/tim-v2-2019"};
	REQUIRE(paths::take_segment(sv) == "robots");
	REQUIRE(sv == "tim-v2-2019");
	REQUIRE(paths::take_segment(sv) == "tim-v2-2019");
	REQUIRE(sv.empty());
	REQUIRE(paths::take_segment(sv).empty());
}

TEST_CASE("slugify lowercases and hyphenates")
{
	REQUIRE(paths::slugify("Dennis Copperbottom '17") == "dennis-copperbottom-17");
	REQUIRE(paths::slugify("Louis The XVI.V '24") == "louis-the-xvi-v-24");
	REQUIRE(paths::slugify("Win-Nguyen '23") == "win-nguyen-23");
}

TEST_CASE("slugify collapses runs and trims edges")
{
	REQUIRE(paths::slugify("  Tim   V2  ") == "tim-v2");
	REQUIRE(paths::slugify("---Robbie---") == "robbie");
	REQUIRE(paths::slugify("") == "");
	REQUIRE(paths::slugify("!!!") == "");
}

TEST_CASE("the claim prefix is a distinct path segment")
{
	// It must not collide with a page slug, and it must have a trailing slash
	// so take_segment splits it the same way the robot prefix does.
	CHECK(paths::claim_prefix == "/claim/");
	CHECK(paths::claim_prefix.front() == '/');
	CHECK(paths::claim_prefix.back() == '/');
	CHECK(paths::claim_prefix != paths::media_prefix);
	CHECK(paths::claim_prefix != paths::robot_prefix);
}

TEST_CASE("every claimed prefix contributes exactly one reserved slug")
{
	const auto reserved = paths::reserved_slugs();

	// The point of the table: nothing is reserved that is not declared, and
	// nothing declared is missed. The old hand-written set drifted out of
	// sync with paths::media_prefix once already, and a literal is how it
	// drifted.
	CHECK(reserved.size() == paths::claimed_prefixes.size() + paths::legacy_robot_paths.size());

	for(const auto claimed: paths::claimed_prefixes)
	{
		std::string_view sv{claimed};
		const auto       segment = paths::take_segment(sv);
		INFO("claimed prefix: " << claimed);
		CHECK(reserved.contains(std::string{segment}));
	}
}

TEST_CASE("the reserved set covers every prefix the app and docroot claim")
{
	const auto reserved = paths::reserved_slugs();

	// Application-mounted: a page slugged any of these is unreachable,
	// because Wt's httpd answers under a mounted resource's prefix before
	// the request reaches the application at all.
	CHECK(reserved.contains("asset"));
	CHECK(reserved.contains("claim"));
	CHECK(reserved.contains("robots"));
	CHECK(reserved.contains("admin"));

	// Served straight from the docroot allow-list documented in README.md.
	CHECK(reserved.contains("css"));
	CHECK(reserved.contains("js"));
	CHECK(reserved.contains("fonts"));
	CHECK(reserved.contains("wt-resources"));
}

TEST_CASE("admin paths agree with the admin prefix")
{
	// admin_path is what a link points at; admin_prefix is what routing
	// matches. A mismatch would make the sub-nav link to a 404.
	std::string_view sv{paths::admin_prefix};
	CHECK(paths::take_segment(sv) == "admin");
	CHECK(paths::admin_path == "/admin");
}

TEST_CASE("a retired robot path is reserved, so no page is shadowed by its redirect")
{
	// main() mounts a 301 at each; a page slugged "tim-16" was saved, listed
	// in the navigation and never reachable (review #29).
	const auto reserved = paths::reserved_slugs();
	CHECK(reserved.contains("tim-16"));
	CHECK(reserved.contains("unnamed-robot-25-1"));
	CHECK_FALSE(reserved.contains("tim-2016"));
}

TEST_CASE("the tasks prefix reserves its slug")
{
	const auto reserved = paths::reserved_slugs();
	CHECK(reserved.contains("tasks"));

	// The reservation is derived, not hand-written. If someone adds a prefix
	// to claimed_prefixes and this count is not updated, that is the reminder
	// that seed_loader's refusal list just changed.
	CHECK(paths::claimed_prefixes.size() == 19);
}

TEST_CASE("the attachment prefix reserves its slug")
{
	// Task attachments are the tenth claimed prefix. A page slugged
	// "attachment" would be permanently unreachable once the resource is
	// mounted at /attachment/ — see attachment_prefix's comment.
	const auto reserved = paths::reserved_slugs();
	CHECK(reserved.contains("attachment"));
	CHECK(paths::attachment_prefix == "/attachment/");
	CHECK(paths::attachment_prefix.front() == '/');
	CHECK(paths::attachment_prefix.back() == '/');
}

TEST_CASE("verify is a reserved prefix, so no page can take that slug")
{
	// seed_loader.cpp fails loudly when a page slug collides with one of
	// these, and /verify/<token> is dispatched before page lookup — so a page
	// at that slug would be unreachable in a way nobody would diagnose
	// quickly.
	CHECK(paths::claimed_prefixes.size() == 19);
	CHECK(paths::reserved_slugs().contains("verify"));
}

TEST_CASE("attendance is a claimed prefix, so no page can take that slug")
{
	// /attendance/terminal is a mounted resource (the door terminal's
	// endpoint) and the screens under /attendance are routed ahead of page
	// lookup, so a page slugged "attendance" would be unreachable.
	CHECK(paths::reserved_slugs().contains("attendance"));
	CHECK(paths::attendance_prefix == "/attendance/");
	CHECK(paths::attendance_terminal_path.starts_with(paths::attendance_prefix));
	CHECK(paths::attendance_terminals_path.starts_with(paths::attendance_prefix));
	CHECK(paths::attendance_terminal_path != paths::attendance_terminals_path);
}

TEST_CASE("is_return_path accepts the site's own paths and refuses the sign-in and claim pages")
{
	CHECK(paths::is_return_path("/tasks/12"));
	CHECK(paths::is_return_path("/admin/inbox"));
	CHECK(paths::is_return_path("/"));
	CHECK_FALSE(paths::is_return_path("/members"));
	CHECK_FALSE(paths::is_return_path("/members/"));
	CHECK_FALSE(paths::is_return_path("/claim/abc"));
	CHECK_FALSE(paths::is_return_path("/verify/abc"));
	CHECK_FALSE(paths::is_return_path("//evil.org/x"));
	CHECK_FALSE(paths::is_return_path("https://evil.org/"));
	CHECK_FALSE(paths::is_return_path("/tasks?x=1"));
	CHECK_FALSE(paths::is_return_path(""));
}

TEST_CASE("is_site_path is the in-session rule: one leading slash, no query, fragment or control character")
{
	CHECK(paths::is_site_path("/attendance/"));
	CHECK_FALSE(paths::is_site_path("tasks"));
	CHECK_FALSE(paths::is_site_path("/a#b"));
	CHECK_FALSE(paths::is_site_path("/a\\b"));
	CHECK_FALSE(paths::is_site_path("/a\nb"));
}

TEST_CASE("account is a claimed prefix, so no page can take that slug")
{
	// /account/password is routed ahead of page lookup: a page slugged
	// "account" would be unreachable.
	CHECK(paths::reserved_slugs().contains("account"));
	CHECK(paths::change_password_path.starts_with(paths::account_prefix));
}

TEST_CASE("claimed_prefixes holds notifications")
{
	// /notifications is routed ahead of page lookup (the notifications page,
	// moved out of /tasks): a page slugged "notifications" would be
	// unreachable.
	CHECK(paths::claimed_prefixes.size() == 19);
	CHECK(paths::reserved_slugs().contains("notifications"));
	CHECK(paths::notifications_prefix == "/notifications/");
}

TEST_CASE("is_signed_in_path names the paths whose page depends on who is signed in")
{
	// Each answers a signed-out visitor differently from a member: the 404
	// (tasks, admin, attendance, account) or the sign-in form (members).
	for(const auto* path: {"/tasks", "/tasks/42", "/tasks/timeline/mine", "/admin", "/admin/inbox", "/attendance/",
	                       "/attendance/me", "/account/password", "/members", "/notifications",
	                       "/notifications/before/42"})
	{
		CAPTURE(path);
		CHECK(paths::is_signed_in_path(path));
	}
	// Public pages, single-use links and look-alikes are not.
	for(const auto* path: {"/", "/schedule", "/robots/tim", "/claim/abc", "/verify/abc", "/tasksforce", "/administrivia",
	                       "/membership", "/accounting", "/attendance", "/notificationsx", ""})
	{
		CAPTURE(path);
		CHECK_FALSE(paths::is_signed_in_path(path));
	}
}

TEST_CASE("documents and document are claimed prefixes, so no page can take those slugs")
{
	// /documents is the team documents page, routed ahead of page lookup, and
	// /document/<id> is the download, a mounted resource: two first segments
	// so the resource never stops Wt's httpd handing a bare /documents to the
	// app (the /attendance trap).
	const auto reserved = paths::reserved_slugs();
	CHECK(reserved.contains("documents"));
	CHECK(reserved.contains("document"));
	CHECK(paths::documents_path == "/documents");
	CHECK(paths::documents_prefix == "/documents/");
	CHECK(paths::document_prefix == "/document/");
}

TEST_CASE("oauth2callback is a claimed prefix, so no page can take that slug")
{
	// Google's redirect endpoint: Wt mounts its OAuth callback resource at this
	// path, so a page slugged "oauth2callback" would be unreachable, and the
	// Caddyfile must send it to the app.
	CHECK(paths::reserved_slugs().contains("oauth2callback"));
	CHECK(paths::oauth_redirect_path == "/oauth2callback");
	CHECK(paths::oauth_prefix == "/oauth2callback/");
}
