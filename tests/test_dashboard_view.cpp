#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"
#include "admin_test_fixture.hpp"
#include "attendance/attendance_db.hpp"
#include "auth/display_name.hpp"
#include "auth/role.hpp"
#include "display/date_format.hpp"
#include "temp_path.hpp"

// The /admin overview (layout overhaul spec §7): its tiles, Recent changes,
// and Export; and the two worklist pages that have no review popups, Needs
// input and Image list problems. The image lists' pages and their popups
// are driven in test_admin_shell.cpp.
namespace
{
	std::string html_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const found = find_by_id<Wt::WWidget>(root, id);
		return found == nullptr ? std::string{} : render(*found);
	}

	int occurrences(const std::string& haystack, const std::string& needle)
	{
		int found = 0;
		for(auto at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + needle.size()))
		{
			++found;
		}
		return found;
	}

	std::unique_ptr<Wt::WWidget> overview(render_context& ctx)
	{
		auto screen = admin::render_admin_screen("/admin", ctx);
		REQUIRE(screen != nullptr);
		return screen;
	}
} // namespace

TEST_CASE("the Needs input tile counts every marker and leads to its page", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-needs-input"};

	robot_entry robot;
	robot.year   = 2020;
	robot.name   = "Tim";
	robot.slug   = "tim-2020";
	robot.specs  = "NEEDS-INPUT: specifications";
	robot.awards = "NEEDS-INPUT: awards";
	const auto robot_id = fixture.content.add_robot(robot);
	const auto page_id  = fixture.add_page("frc", true);
	section_entry section;
	section.page_id = page_id;
	section.ordinal = 1;
	section.type    = "text";
	section.body    = "NEEDS-INPUT: history";
	fixture.content.add_section(section);

	auto       ctx    = fixture.context();
	const auto screen = overview(ctx);
	CHECK(text_of(*screen, "count-needs-input") == "3");
	auto* const tile = find_by_id<Wt::WAnchor>(*screen, "tile-needs-input");
	REQUIRE(tile != nullptr);
	CHECK(tile->link().url().ends_with("admin/worklists/needs-input"));
	const auto tile_html = render(*tile);
	CHECK(tile_html.find(">Needs input<") != std::string::npos);
	CHECK(tile_html.find(">Text still marked NEEDS-INPUT<") != std::string::npos);
	CHECK(tile_html.find(">See where<") != std::string::npos);

	// The page lists each place, how many, and a link to its editor.
	const auto page = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::needs_input)}, ctx);
	REQUIRE(page != nullptr);
	const auto list = html_of(*page, "dashboard-needs-input");
	CHECK(occurrences(list, "<li") == 2);
	CHECK(list.find(">Robot: Tim (2020)<") != std::string::npos);
	CHECK(list.find(">2 markers<") != std::string::npos);
	CHECK(list.find(">Page: Title frc, section 1<") != std::string::npos);
	CHECK(list.find(">1 marker<") != std::string::npos);
	CHECK(list.find("href=\"admin/robots/" + std::to_string(robot_id) + "\"") != std::string::npos);
	CHECK(list.find("href=\"admin/pages/frc\"") != std::string::npos);
	// Each Edit is told apart by its hidden words.
	CHECK(list.find(">Edit<") != std::string::npos);
	CHECK(list.find("class=\"visually-hidden\"> Robot: Tim (2020)<") != std::string::npos);
	// Its own tile is the current one, and the count agrees.
	CHECK(text_of(*page, "count-needs-input") == "3");
	auto* const current = find_by_id<Wt::WAnchor>(*page, "tile-needs-input");
	REQUIRE(current != nullptr);
	CHECK(current->attributeValue("aria-current") == "page");
}

TEST_CASE("the Needs input page says so when nothing is marked", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-needs-input-empty"};
	fixture.add_page("frc", true);

	auto       ctx  = fixture.context();
	const auto page = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::needs_input)}, ctx);
	REQUIRE(page != nullptr);
	CHECK(text_of(*page, "dashboard-needs-input-empty") == "Nothing on the site is marked NEEDS-INPUT.");
	CHECK(find_by_id<Wt::WWidget>(*page, "count-needs-input") == nullptr);
}

TEST_CASE("the Unhandled messages tile counts the inbox and is gone with none", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-unhandled"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();
	CHECK(find_by_id<Wt::WWidget>(*overview(ctx), "tile-unhandled") == nullptr);

	contact_submission_entry entry;
	entry.name        = "A Parent";
	entry.email       = "parent@example.com";
	entry.subject     = "Question";
	entry.body        = "text";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 5, 1}, Wt::WTime{12, 0}};
	entry.source_ip   = "203.0.113.7";
	fixture.contact_store.record(entry);
	fixture.contact_store.record(entry);

	const auto screen = overview(ctx);
	CHECK(text_of(*screen, "count-unhandled") == "2");
	const auto tile = html_of(*screen, "tile-unhandled");
	CHECK(tile.find(">Unhandled messages<") != std::string::npos);
	CHECK(tile.find(">From the contact form<") != std::string::npos);
	CHECK(tile.find(">Open the inbox<") != std::string::npos);
	CHECK(tile.find("href=\"admin/inbox\"") != std::string::npos);
}

TEST_CASE("Refused terminal entries counts the last 7 days, for an admin only", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-refused"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	attendance::attendance_db store{fixture.db_path.string()};
	const auto                terminal = store.register_terminal("Front door");
	const auto now   = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
	const auto day   = std::chrono::hours{24};
	store.refuse_malformed(terminal.id, "a", "12", std::nullopt, now - std::chrono::hours{1});
	store.refuse_malformed(terminal.id, "b", "12", std::nullopt, now - 6 * day);
	// Older than the week: not counted.
	store.refuse_malformed(terminal.id, "c", "12", std::nullopt, now - 8 * day);
	CHECK(store.refused_since(now - 7 * day) == 2);
	CHECK(store.refused_since(now) == 0);
	CHECK(store.refused_since(now - 9 * day) == 3);

	SECTION("an admin sees the tile")
	{
		fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
		auto ctx       = fixture.context();
		ctx.attendance = &store;
		const auto screen = overview(ctx);
		CHECK(text_of(*screen, "count-refused") == "2");
		const auto tile = html_of(*screen, "tile-refused");
		CHECK(tile.find(">Refused terminal entries<") != std::string::npos);
		CHECK(tile.find(">In the last 7 days<") != std::string::npos);
		CHECK(tile.find(">Check terminals<") != std::string::npos);
		CHECK(tile.find("href=\"attendance/terminals\"") != std::string::npos);
	}
	SECTION("a coach, who cannot open the terminals screen, does not")
	{
		fixture.sign_in_as(auth::role::coach, "coach", "Coach");
		auto ctx       = fixture.context();
		ctx.attendance = &store;
		const auto screen = overview(ctx);
		CHECK(find_by_id<Wt::WWidget>(*screen, "tile-refused") == nullptr);
		CHECK(text_of(*screen, "dashboard-glance-empty") == "Nothing needs attention right now.");
	}
}

TEST_CASE("the terminals section has left the overview for its own tab", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-terminals"};
	fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	auto ctx = fixture.context();

	const auto html = render(*overview(ctx));
	CHECK(html.find("dashboard-terminals-link") == std::string::npos);
	CHECK(html.find("Manage attendance terminals") == std::string::npos);
	CHECK(html.find(">Terminals</span>") != std::string::npos);
}

TEST_CASE("Recent changes shows the last five with names, the reader's times and All history", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-recent"};

	const auto ben     = fixture.users.create_user("ben", "Ben Tarrow", auth::role::coach, auth::actor::system())->user_id;
	const auto page_id = fixture.add_page("frc", true);
	for(int i = 1; i <= 6; ++i)
	{
		fixture.revisions.record(admin::entity_kind::page, page_id, "{}", ben, "Change number " + std::to_string(i));
	}
	// An account removed since: its row still says what happened.
	fixture.revisions.record(admin::entity_kind::page, page_id, "{}", 99999, "Changed the title");

	fixture.formats = display::date_format{.order = display::date_order::day_first, .clock_24h = true};
	auto       ctx    = fixture.context();
	const auto screen = overview(ctx);

	const auto recent = html_of(*screen, "dashboard-recent");
	REQUIRE_FALSE(recent.empty());
	CHECK(recent.find(">Recent changes</h2>") != std::string::npos);
	CHECK(occurrences(recent, "<li") == 5);
	// Newest first: the removed member's change, then numbers 6 to 3.
	CHECK(recent.find(">" + std::string{auth::removed_member_name} + "</strong>") != std::string::npos);
	CHECK(recent.find(">Ben Tarrow</strong>") != std::string::npos);
	CHECK(recent.find(": Change number 6 (Page frc)") != std::string::npos);
	CHECK(recent.find("Change number 3") != std::string::npos);
	CHECK(recent.find("Change number 2") == std::string::npos);
	// The stored id never shows.
	CHECK(recent.find("99999") == std::string::npos);

	// The time in the reader's order and clock (day first, 24-hour), never
	// the database's yyyy-MM-dd.
	const auto now   = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
	const auto today = std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(now)};
	CHECK(recent.find(display::short_date(today, fixture.formats, false)) != std::string::npos);
	CHECK(recent.find(std::format("{:%Y-%m-%d}", now)) == std::string::npos);

	auto* const all = find_by_id<Wt::WAnchor>(*screen, "dashboard-history-link");
	REQUIRE(all != nullptr);
	CHECK(all->text().toUTF8() == "All history");
	CHECK(all->link().url().ends_with("admin/history"));
}

TEST_CASE("Export's copy names no server path", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	const auto approot = test_support::unique_temp_path("ntr-dashboard-export-copy");
	std::filesystem::create_directories(approot);
	env.setAppRoot(approot.string());
	Wt::WApplication app{env};

	editor_fixture fixture{"dashboard-export-copy"};
	auto           ctx    = fixture.context();
	const auto     screen = overview(ctx);

	const auto section = html_of(*screen, "dashboard-export");
	REQUIRE_FALSE(section.empty());
	CHECK(section.find(">Export the site's text</h2>") != std::string::npos);
	CHECK(section.find(approot.string()) == std::string::npos);
	CHECK(section.find("content/") == std::string::npos);
	REQUIRE(find_by_id<Wt::WWidget>(*screen, "export-content") != nullptr);

	std::filesystem::remove_all(approot);
}

TEST_CASE("the Image list problems page says what is wrong, and leads to Media", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-problems"};
	const std::string          problems{admin::worklist_path(admin::worklist::problems)};

	SECTION("nothing wrong")
	{
		REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
		auto       ctx  = fixture.context();
		const auto page = admin::render_admin_screen(problems, ctx);
		REQUIRE(page != nullptr);
		CHECK(text_of(*page, "dashboard-problems-empty") == "The image list has no problems.");
		CHECK(find_by_id<Wt::WWidget>(*overview(ctx), "count-problems") == nullptr);
	}
	SECTION("unreadable")
	{
		std::ofstream{fixture.media_root / "manifest.json", std::ios::binary} << "{ this is not json";
		auto       ctx  = fixture.context();
		const auto page = admin::render_admin_screen(problems, ctx);
		REQUIRE(page != nullptr);
		CHECK(text_of(*page, "dashboard-images-unreadable").find("could not be read") != std::string::npos);
		CHECK(html_of(*page, "dashboard-problems-media").find("href=\"admin/media\"") != std::string::npos);
		CHECK(text_of(*page, "count-problems") == "1");
	}
	SECTION("failing validation, each error listed")
	{
		fixture.write_media_file("img/present.png");
		std::ofstream{fixture.media_root / "manifest.json", std::ios::binary}
		  << R"({ "assets": [ { "key": "robot.hero", "file": "img/present.png", "alt": "" } ] })";
		auto       ctx  = fixture.context();
		const auto page = admin::render_admin_screen(problems, ctx);
		REQUIRE(page != nullptr);
		CHECK_FALSE(text_of(*page, "dashboard-images-invalid").empty());
		CHECK(occurrences(html_of(*page, "dashboard-problems-list"), "<li") >= 1);
		CHECK(find_by_id<Wt::WWidget>(*page, "dashboard-problems-media") != nullptr);
		auto* const current = find_by_id<Wt::WAnchor>(*page, "glance-images-invalid");
		REQUIRE(current != nullptr);
		CHECK(current->attributeValue("aria-current") == "page");
	}
}
