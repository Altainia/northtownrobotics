#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#include "content/seed_loader.hpp"
#include "paths.hpp"
#include "temp_path.hpp"

namespace
{
	std::filesystem::path make_content_dir(const std::string& name)
	{
		const auto dir = test_support::unique_temp_path("ntr-content-" + name);
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir);
		return dir;
	}

	void write_file(const std::filesystem::path& path, const std::string& contents)
	{
		std::ofstream out{path};
		out << contents;
	}
} // namespace

TEST_CASE("seeding loads pages with their sections")
{
	const auto dir = make_content_dir("pages");
	write_file(dir / "pages.json", R"({
	  "pages": [
	    {
	      "slug": "home", "title": "Northtown Robotics", "nav_label": "Home",
	      "nav_order": 1, "published": true, "meta_description": "Team 5098",
	      "sections": [
	        {"type": "hero", "heading": "Northtown Robotics", "asset_key": "logo.site"},
	        {"type": "text", "heading": "Welcome", "body": "We are **Team 5098**."}
	      ]
	    },
	    {"slug": "members", "title": "Members", "nav_label": "Members", "nav_order": 9, "published": false}
	  ]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.pages == 2);
	REQUIRE(result.sections == 2);

	const auto home = db.find_page("home");
	REQUIRE(home.has_value());
	REQUIRE(home->title == "Northtown Robotics");
	REQUIRE(home->published);

	const auto sections = db.load_sections(home->id);
	REQUIRE(sections.size() == 2);
	REQUIRE(sections[0].type == "hero");
	REQUIRE(sections[0].asset_key == "logo.site");
	REQUIRE(sections[1].heading == "Welcome");

	const auto members = db.find_page("members");
	REQUIRE(members.has_value());
	REQUIRE_FALSE(members->published);
}

TEST_CASE("seeding is idempotent — a populated database is left alone")
{
	const auto dir = make_content_dir("idempotent");
	write_file(dir / "pages.json", R"({
	  "pages": [{"slug":"home","title":"Home","nav_label":"Home","nav_order":1,"published":true}]
	})");

	content_db db{":memory:"};
	REQUIRE(content::seed_from_directory(db, dir).pages == 1);

	const auto second = content::seed_from_directory(db, dir);
	REQUIRE(second.pages == 0);
	REQUIRE(db.page_count() == 1);
}

TEST_CASE("seeding loads robots, sponsors, and events")
{
	const auto dir = make_content_dir("entities");
	write_file(dir / "pages.json", R"({"pages":[]})");
	write_file(dir / "robots.json", R"({
	  "robots": [{"year":2025,"name":"Unnamed Robot","slug":"unnamed-robot-2025",
	              "season":"Reefscape","description":"Our 2025 robot.","hero_asset_key":"robot.unnamed.hero"}]
	})");
	write_file(dir / "sponsors.json", R"({
	  "sponsors": [{"name":"Alpha Inc","tier":"Business","url":"https://example.com","sort_order":1}]
	})");
	write_file(dir / "events.json", R"({
	  "events": [{"title":"Kickoff","starts_at":"2026-01-10T09:00","ends_at":"2026-01-10T17:00",
	              "location":"NKCHS","season":2026,"kind":"competition"}]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.robots == 1);
	REQUIRE(result.sponsors == 1);
	REQUIRE(result.events == 1);

	const auto robot = db.find_robot("unnamed-robot-2025");
	REQUIRE(robot.has_value());
	REQUIRE(robot->season == "Reefscape");

	REQUIRE(db.load_sponsors_by_tier("Business").size() == 1);
	REQUIRE(db.load_events_by_season().size() == 1);
}

TEST_CASE("seed_loader reads an event's flags, and works them out when a fixture has none")
{
	const auto dir = make_content_dir("event-flags");
	write_file(dir / "pages.json", R"({"pages":[]})");
	write_file(dir / "robots.json", R"({"robots":[]})");
	write_file(dir / "sponsors.json", R"({"sponsors":[]})");
	write_file(dir / "events.json", R"({"events": [
	  {"title":"Regional","starts_at":"2099-04-03T16:00","ends_at":"2099-04-05T14:00","season":2099},
	  {"title":"Open house","starts_at":"2099-05-01T00:00","season":2099,
	   "all_day":true,"has_end_time":false,"has_end_date":false}]})");

	content_db db{":memory:"};
	REQUIRE(content::seed_from_directory(db, dir).errors.empty());
	const auto events = db.load_events_all();
	REQUIRE(events.size() == 2);
	for(const auto& event: events)
	{
		INFO(event.title);
		if(event.title == "Regional")
		{
			// An old export: an end on a later day keeps its date and time.
			CHECK_FALSE(event.all_day);
			CHECK(event.has_end_time);
			CHECK(event.has_end_date);
		}
		else
		{
			CHECK(event.all_day);
			CHECK_FALSE(event.has_end_time);
			CHECK_FALSE(event.has_end_date);
		}
	}
}

TEST_CASE("seed_loader reads published, and a fixture without it reads as published")
{
	// Every fixture in content/ predates the column and lists items that are
	// on the site, so an absent key is Live; an explicit false is Not on
	// site, for each of the three kinds.
	const auto dir = make_content_dir("published");
	write_file(dir / "pages.json", R"({"pages":[]})");
	write_file(dir / "robots.json", R"({"robots": [
	  {"year":2025,"name":"Old","slug":"old-robot"},
	  {"year":2026,"name":"Hidden","slug":"hidden-robot","published":false},
	  {"year":2024,"name":"Live","slug":"live-robot","published":true}]})");
	write_file(dir / "sponsors.json", R"({"sponsors": [
	  {"name":"Old Inc","tier":"Business","sort_order":1},
	  {"name":"Hidden Inc","tier":"Business","sort_order":2,"published":false}]})");
	write_file(dir / "events.json", R"({"events": [
	  {"title":"Old","starts_at":"2099-01-10T09:00","season":2099},
	  {"title":"Hidden","starts_at":"2099-02-10T09:00","season":2099,"published":false}]})");

	content_db db{":memory:"};
	REQUIRE(content::seed_from_directory(db, dir).errors.empty());

	CHECK(db.find_robot("old-robot").has_value());
	CHECK(db.find_robot("live-robot").has_value());
	CHECK_FALSE(db.find_robot("hidden-robot").has_value());
	REQUIRE(db.find_robot("hidden-robot", false).has_value());

	const auto sponsors = db.load_sponsors_by_tier("Business");
	REQUIRE(sponsors.size() == 1);
	CHECK(sponsors[0].name == "Old Inc");
	CHECK(db.load_sponsors_all().size() == 2);

	const auto seasons = db.load_events_by_season();
	REQUIRE(seasons.size() == 1);
	REQUIRE(seasons[0].second.size() == 1);
	CHECK(seasons[0].second[0].title == "Old");
	CHECK(db.load_events_all().size() == 2);
}

TEST_CASE("a malformed fixture is reported and leaves the database untouched")
{
	const auto dir = make_content_dir("malformed");
	write_file(dir / "pages.json", "{ this is not json");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE_FALSE(result.errors.empty());
	REQUIRE(result.errors[0].find("pages.json") != std::string::npos);
	REQUIRE(db.page_count() == 0);
}

TEST_CASE("one bad row seeds NOTHING, so a corrected fixture works on the next start")
{
	// The idempotence guard means a partially seeded database is permanent: the
	// next start sees page_count() > 0 and skips seeding, so the operator's fix
	// never lands and the only recovery is deleting the database file. Staging
	// before writing is what prevents that.
	const auto dir = make_content_dir("partial");
	write_file(dir / "pages.json", R"({
	  "pages": [
	    {"slug":"home","title":"Home","nav_label":"Home","nav_order":1,"published":true},
	    {"slug":"","title":"Broken","nav_order":2,"published":true},
	    {"slug":"frc","title":"FRC","nav_label":"FRC","nav_order":3,"published":true}
	  ]
	})");

	content_db db{":memory:"};
	const auto first = content::seed_from_directory(db, dir);

	REQUIRE_FALSE(first.errors.empty());
	REQUIRE(first.pages == 0);
	// Not 2. The valid rows either side of the bad one must not be committed.
	REQUIRE(db.page_count() == 0);

	// Operator fixes the fixture and restarts.
	write_file(dir / "pages.json", R"({
	  "pages": [
	    {"slug":"home","title":"Home","nav_label":"Home","nav_order":1,"published":true},
	    {"slug":"frc","title":"FRC","nav_label":"FRC","nav_order":3,"published":true}
	  ]
	})");

	const auto second = content::seed_from_directory(db, dir);
	REQUIRE(second.errors.empty());
	REQUIRE(second.pages == 2);
	REQUIRE(db.page_count() == 2);
}

TEST_CASE("a page with no title is rejected")
{
	// The title is the page's only <h1>. An empty one is an axe-core
	// empty-heading violation, and Task 20 runs axe with zero tolerance.
	const auto dir = make_content_dir("notitle");
	write_file(dir / "pages.json", R"({
	  "pages": [{"slug":"home","title":"","nav_label":"Home","nav_order":1,"published":true}]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE_FALSE(result.errors.empty());
	REQUIRE(result.errors[0].find("home") != std::string::npos);
	REQUIRE(db.page_count() == 0);
}

TEST_CASE("a page slug reserved for static/media routing is rejected")
{
	// Task 20's e2e suite found that a page seeded with a slug matching a
	// mounted resource's own path prefix is unreachable: Wt's built-in httpd
	// answers a bare request under that prefix with its own generic 404
	// before the request reaches the application. The media resource is
	// mounted at paths::media_prefix ("/asset/") specifically so that "media"
	// stays free for the real page at that slug — one of the 19 real,
	// indexed URLs on the live site this project recreates. "robots", "css",
	// "js", "fonts", and "wt-resources" are reserved the same way, by the
	// robot-page prefix and the docroot mounts respectively.
	const auto dir = make_content_dir("reservedslug");
	write_file(dir / "pages.json", R"({
	  "pages": [
	    {"slug":"asset","title":"Asset","nav_label":"Asset","nav_order":1,"published":true},
	    {"slug":"robots","title":"Robots","nav_label":"Robots","nav_order":2,"published":true},
	    {"slug":"wt-resources","title":"Wt Resources","nav_label":"Wt Resources","nav_order":3,"published":true},
	    {"slug":"media","title":"Media","nav_label":"Media","nav_order":4,"published":true}
	  ]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE(result.errors.size() == 3);
	REQUIRE(result.errors[0].find("asset") != std::string::npos);
	REQUIRE(result.errors[1].find("robots") != std::string::npos);
	REQUIRE(result.errors[2].find("wt-resources") != std::string::npos);
	// Staging semantics: nothing is written if anything at all was wrong, so
	// the one valid "media" row does not get committed either.
	REQUIRE(result.pages == 0);
	REQUIRE(db.page_count() == 0);
}

TEST_CASE("a page slug with a dot is rejected")
{
	// The Caddyfile answers any path whose first segment holds a dot with its
	// own 404 (no Wt session for /wp-login.php and the like), so a page
	// slugged "about.html" would be unreachable in production.
	const auto dir = make_content_dir("dottedslug");
	write_file(dir / "pages.json", R"({
	  "pages": [
	    {"slug":"about.html","title":"About","nav_label":"About","nav_order":1,"published":true},
	    {"slug":"media","title":"Media","nav_label":"Media","nav_order":2,"published":true}
	  ]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE(result.errors.size() == 1);
	CHECK(result.errors[0].find("about.html") != std::string::npos);
	CHECK(result.errors[0].find("dot") != std::string::npos);
	CHECK(result.pages == 0);
	CHECK(db.page_count() == 0);
}

TEST_CASE("a section with no type is rejected")
{
	// render_section returns nullptr for an unknown type, so an untyped section
	// would silently render nothing at all.
	const auto dir = make_content_dir("notype");
	write_file(dir / "pages.json", R"({
	  "pages": [{"slug":"home","title":"Home","nav_order":1,"published":true,
	             "sections":[{"heading":"Orphan"}]}]
	})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE_FALSE(result.errors.empty());
	REQUIRE(db.page_count() == 0);
}

TEST_CASE("a missing optional fixture is not an error")
{
	const auto dir = make_content_dir("partial");
	write_file(dir / "pages.json", R"({"pages":[]})");
	// No robots.json, sponsors.json, or events.json.

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.robots == 0);
}

TEST_CASE("a page slugged 'claim' is refused")
{
	// /claim/<token> is dispatched in northtown_app before page lookup, so a
	// page with this slug would be permanently unreachable. The reserved list
	// is hand-maintained and has drifted once already; this is what keeps it
	// honest.
	const auto dir = make_content_dir("claimslug");
	write_file(dir / "pages.json", R"({"pages":[{
	  "slug": "claim",
	  "title": "Claim",
	  "nav_label": "Claim",
	  "nav_order": 1,
	  "published": true,
	  "meta_description": "",
	  "sections": []
	}]})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	CHECK(result.pages == 0);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors.front().find("claim") != std::string::npos);
}

TEST_CASE("a page slugged 'attachment' is refused")
{
	// /attachment/<id> is the tenth claimed prefix, mounted the same way
	// /asset/ is: Wt's httpd answers under it before a request ever reaches
	// the application, so a page with this slug would be permanently
	// unreachable, silently, with no redirect.
	const auto dir = make_content_dir("attachmentslug");
	write_file(dir / "pages.json", R"({"pages":[{
	  "slug": "attachment",
	  "title": "Attachment",
	  "nav_label": "Attachment",
	  "nav_order": 1,
	  "published": true,
	  "meta_description": "",
	  "sections": []
	}]})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	CHECK(result.pages == 0);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors.front().find("attachment") != std::string::npos);
}

TEST_CASE("unlisted is reserved as a page slug")
{
	// /unlisted/<path> is the admin-only preview of files no image-list entry
	// names, mounted the same way /attachment/ is: Wt's httpd answers under it
	// before a request reaches the application, so a page with this slug
	// would be permanently unreachable. A literal, not the table, so the
	// prefix's removal from claimed_prefixes fails here.
	const auto dir = make_content_dir("unlistedslug");
	write_file(dir / "pages.json", R"({"pages":[{
	  "slug": "unlisted",
	  "title": "Unlisted",
	  "nav_label": "Unlisted",
	  "nav_order": 1,
	  "published": true,
	  "meta_description": "",
	  "sections": []
	}]})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	CHECK(result.pages == 0);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors.front().find("unlisted") != std::string::npos);
}

TEST_CASE("a page seeded with the slug notifications fails at seed time")
{
	// /notifications is the notifications page, routed ahead of page lookup,
	// so a page with this slug would be unreachable. A literal, not the
	// table, so the prefix's removal from claimed_prefixes fails here.
	const auto dir = make_content_dir("notificationsslug");
	write_file(dir / "pages.json", R"({"pages":[{
	  "slug": "notifications",
	  "title": "Notifications",
	  "nav_label": "Notifications",
	  "nav_order": 1,
	  "published": true,
	  "meta_description": "",
	  "sections": []
	}]})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	CHECK(result.pages == 0);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors.front().find("notifications") != std::string::npos);
}

TEST_CASE("a page slugged with any claimed prefix is refused")
{
	// Wt's httpd claims a whole path prefix for a mounted resource or a
	// static directory before a request ever reaches the application, so a
	// page seeded with one of these slugs is permanently and silently
	// unreachable no matter what published says. Driven from the table so a
	// prefix added later cannot be forgotten here.
	for(const auto claimed: paths::claimed_prefixes)
	{
		std::string_view  sv{claimed};
		const std::string slug{paths::take_segment(sv)};

		const std::string body = std::string{R"({"pages": [{"slug": ")"} + slug +
		                         R"(", "title": "Nope", "nav_label": "Nope", "nav_order": 1, "published": true}]})";

		const auto dir = make_content_dir("reserved-" + slug);
		write_file(dir / "pages.json", body);

		content_db db{":memory:"};
		const auto result = content::seed_from_directory(db, dir);

		INFO("slug: " << slug);
		CHECK_FALSE(result.errors.empty());
		CHECK(result.pages == 0);
	}
}
