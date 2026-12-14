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
#include "attendance/team_clock.hpp"
#include "auth/display_name.hpp"
#include "auth/role.hpp"
#include "display/date_format.hpp"
#include "temp_path.hpp"
#include "widgets/date_text.hpp"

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
	robot.year             = 2020;
	robot.name             = "Tim";
	robot.slug             = "tim-2020";
	robot.specs            = "NEEDS-INPUT: specifications";
	robot.awards           = "NEEDS-INPUT: awards";
	const auto    robot_id = fixture.content.add_robot(robot);
	const auto    page_id  = fixture.add_page("frc", true);
	section_entry section;
	section.page_id       = page_id;
	section.ordinal       = 1;
	section.type          = "text";
	section.body          = "NEEDS-INPUT: history";
	const auto section_id = fixture.content.add_section(section);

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
	const auto page =
	  admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::needs_input)}, ctx);
	REQUIRE(page != nullptr);
	const auto list = html_of(*page, "dashboard-needs-input");
	CHECK(occurrences(list, "<li") == 2);
	CHECK(list.find(">Robot: Tim (2020)<") != std::string::npos);
	CHECK(list.find(">2 markers<") != std::string::npos);
	CHECK(list.find(">Page: Title frc, section 1<") != std::string::npos);
	CHECK(list.find(">1 marker<") != std::string::npos);
	CHECK(list.find("href=\"admin/robots/" + std::to_string(robot_id) + "\"") != std::string::npos);
	// A section's marker lands on that section; a robot's on the editor's top.
	CHECK(list.find("href=\"admin/pages/frc#section-" + std::to_string(section_id) + "\"") != std::string::npos);
	// Each Edit is told apart by its hidden words.
	CHECK(list.find(">Edit<") != std::string::npos);
	CHECK(list.find("class=\"visually-hidden\"> Robot: Tim (2020)<") != std::string::npos);
	// Its own tile is the current one, and the count agrees.
	CHECK(text_of(*page, "count-needs-input") == "3");
	auto* const current = find_by_id<Wt::WAnchor>(*page, "tile-needs-input");
	REQUIRE(current != nullptr);
	CHECK(current->attributeValue("aria-current") == "page");
}

TEST_CASE("the Needs input page's draft link lands where the signed-in viewer's own copy draws it", "[dashboard]")
{
	// The overview hands find_needs_input the session's own account: the
	// link follows that person's working copy, never another person's.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-needs-input-viewer"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	fixture.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto other =
	  fixture.users.create_user("ava", "Ava Quill", auth::role::coach, auth::actor::system())->user_id;
	const auto frc = fixture.add_page("frc", true);

	const auto marked = [](long long id) {
		return [id](admin::page_snapshot& snap) {
			section_entry s;
			s.id   = id;
			s.type = "text";
			s.body = "NEEDS-INPUT: new";
			snap.sections.push_back(s);
		};
	};
	save_page_draft(fixture, frc, marked(-1));
	const auto draft = fixture.drafts.find(admin::entity_kind::page, frc);
	REQUIRE(draft.has_value());
	const auto copy_of = [&](long long id) {
		auto page = fixture.content.find_page_by_id(frc);
		REQUIRE(page.has_value());
		admin::page_snapshot snap{*page, fixture.content.load_sections(frc)};
		marked(id)(snap);
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		return payload;
	};
	// Someone else's copy numbers the section -3; the viewer's own, -2.
	REQUIRE(
	  fixture.drafts.store_working(other, admin::entity_kind::page, frc, copy_of(-3), draft->payload, 0).outcome ==
	  admin::store_outcome::stored);

	auto ctx  = fixture.context();
	auto page = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::needs_input)}, ctx);
	REQUIRE(page != nullptr);
	auto list = html_of(*page, "dashboard-needs-input");
	// No copy of the viewer's: the draft's own numbering, never Ava's.
	CHECK(list.find("href=\"admin/pages/frc#section-new-1\"") != std::string::npos);
	CHECK(list.find("section-new-3") == std::string::npos);

	REQUIRE(fixture.drafts
	          .store_working(fixture.session.user_id, admin::entity_kind::page, frc, copy_of(-2), draft->payload, 0)
	          .outcome == admin::store_outcome::stored);
	page = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::needs_input)}, ctx);
	REQUIRE(page != nullptr);
	list = html_of(*page, "dashboard-needs-input");
	CHECK(list.find("href=\"admin/pages/frc#section-new-2\"") != std::string::npos);
	CHECK(list.find("section-new-3") == std::string::npos);
}

TEST_CASE("the Needs input page says so when nothing is marked", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-needs-input-empty"};
	fixture.add_page("frc", true);

	auto       ctx = fixture.context();
	const auto page =
	  admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::needs_input)}, ctx);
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
	const auto                now      = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
	const auto                day      = std::chrono::hours{24};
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
		auto ctx          = fixture.context();
		ctx.attendance    = &store;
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
		auto ctx          = fixture.context();
		ctx.attendance    = &store;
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

	const auto ben =
	  fixture.users.create_user("ben", "Ben Tarrow", auth::role::coach, auth::actor::system())->user_id;
	const auto page_id = fixture.add_page("frc", true);
	for(int i = 1; i <= 6; ++i)
	{
		fixture.revisions.record(admin::entity_kind::page, page_id, "{}", ben, "Change number " + std::to_string(i));
	}
	// An account removed since: its row still says what happened.
	fixture.revisions.record(admin::entity_kind::page, page_id, "{}", 99999, "Changed the title");

	fixture.formats   = display::date_format{.order = display::date_order::day_first, .clock_24h = true};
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
	const auto                 approot = test_support::unique_temp_path("ntr-dashboard-export-copy");
	std::filesystem::create_directories(approot);
	env.setAppRoot(approot.string());
	Wt::WApplication app{env};

	editor_fixture fixture{"dashboard-export-copy"};
	fixture.sign_in_as(auth::role::admin, "admin", "Admin");
	auto       ctx    = fixture.context();
	const auto screen = overview(ctx);

	const auto section = html_of(*screen, "dashboard-export");
	REQUIRE_FALSE(section.empty());
	CHECK(section.find(">Export the site's text</h2>") != std::string::npos);
	CHECK(section.find(approot.string()) == std::string::npos);
	CHECK(section.find("content/") == std::string::npos);
	REQUIRE(find_by_id<Wt::WWidget>(*screen, "export-content") != nullptr);

	std::filesystem::remove_all(approot);
}

TEST_CASE("Export is on an Admin's overview and not a coach's", "[dashboard]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-export-role"};

	SECTION("an admin has it")
	{
		fixture.sign_in_as(auth::role::admin, "admin", "Admin");
		auto ctx = fixture.context();
		CHECK(find_by_id<Wt::WWidget>(*overview(ctx), "dashboard-export") != nullptr);
		CHECK(find_by_id<Wt::WWidget>(*overview(ctx), "export-content") != nullptr);
	}
	SECTION("a coach does not")
	{
		fixture.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
		auto ctx = fixture.context();
		CHECK(find_by_id<Wt::WWidget>(*overview(ctx), "dashboard-export") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*overview(ctx), "export-content") == nullptr);
	}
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
		  << R"({ "assets": [ { "key": "robot.hero", "file": "img/present.png" } ], "places": [ { "place": "robot:1", "image": "robot.hero", "alt": "" } ] })";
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

// ── Drafts (drafts spec §9 "The overview") ────────────────────────────────────

namespace
{
	// A student holding the "May draft site content" grant, signed in.
	long long sign_in_content_drafter(editor_fixture& fx, const std::string& display_name = "Ava Quill")
	{
		const auto granter = fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
		REQUIRE(granter.has_value());
		const auto created = fx.users.create_user("drafter", display_name, auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(fx.users.set_content_drafter(auth::actor::user(granter->user_id), created->user_id, true));
		REQUIRE(sign_in_for_test(fx.users, created->user_id, fx.session));
		return created->user_id;
	}

	std::unique_ptr<Wt::WWidget> drafts_page(render_context& ctx)
	{
		auto screen = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::drafts)}, ctx);
		REQUIRE(screen != nullptr);
		return screen;
	}

	// The time a draft's row shows, as the row formats it.
	std::string saved_when(editor_fixture& fx, long long page_id)
	{
		const auto draft = fx.drafts.find(admin::entity_kind::page, page_id);
		REQUIRE(draft.has_value());
		return ui::short_when(draft->saved_at, fx.formats, attendance::team_zone().value_or(nullptr));
	}
} // namespace

TEST_CASE("the drafts tile appears with any draft and links to /admin/worklists/drafts", "[dashboard][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-drafts-tile"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	fixture.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto frc  = fixture.add_page("frc", true);
	const auto news = fixture.add_page("news", false);

	auto ctx = fixture.context();
	CHECK(find_by_id<Wt::WWidget>(*overview(ctx), "tile-drafts") == nullptr);

	save_page_draft(fixture, frc);
	save_page_draft(fixture, news);

	const auto screen = overview(ctx);
	CHECK(text_of(*screen, "count-drafts") == "2");
	auto* const tile = find_by_id<Wt::WAnchor>(*screen, "tile-drafts");
	REQUIRE(tile != nullptr);
	CHECK(tile->link().url().ends_with("admin/worklists/drafts"));
	const auto tile_html = render(*tile);
	CHECK(tile_html.find(">Drafts waiting for review<") != std::string::npos);
	// Among the coach's other tiles, and the overview's other cards.
	CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-recent") != nullptr);

	// Published or discarded, the tile goes.
	REQUIRE(fixture.drafts.discard(admin::entity_kind::page, frc));
	REQUIRE(fixture.drafts.discard(admin::entity_kind::page, news));
	CHECK(find_by_id<Wt::WWidget>(*overview(ctx), "tile-drafts") == nullptr);
}

TEST_CASE("the drafts list shows item, Live/Not on site, last saved by and when, tray photo count, NEEDS-INPUT "
          "count, each linking to its editor",
          "[dashboard][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-drafts-list"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	fixture.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto ava =
	  fixture.users.create_user("ava", "Ava Quill", auth::role::student, auth::actor::system())->user_id;
	const auto frc  = fixture.add_page("frc", true);
	const auto news = fixture.add_page("news", false);

	// The live page's draft: two tray photos (one placed twice) and a marker.
	save_page_draft(
	  fixture, frc, [](admin::page_snapshot& snap) { snap.page.meta_description = "NEEDS-INPUT: a description"; },
	  {{.where = "section:new-1", .key = "photo.2026-12-01-1", .alt_text = "A", .from_tray = true},
	   {.where = "album:2025", .key = "photo.2026-12-01-1", .alt_text = "A", .from_tray = true},
	   {.where = "section:new-2", .key = "photo.2026-12-01-2", .alt_text = "B", .from_tray = true},
	   {.where = "section:new-3", .key = "robot.listed", .alt_text = "C", .from_tray = false}},
	  {}, ava);
	// A new page's draft, last saved by someone since removed. It is named by
	// the title it holds, not the live row's.
	save_page_draft(
	  fixture, news, [](admin::page_snapshot& snap) { snap.page.title = "Outreach night"; }, {}, {}, 99999);

	auto       ctx  = fixture.context();
	const auto page = drafts_page(ctx);
	const auto list = html_of(*page, "dashboard-drafts");
	REQUIRE_FALSE(list.empty());
	CHECK(list.find("<caption") != std::string::npos);
	CHECK(list.find(">Every saved draft, newest first<") != std::string::npos);
	for(const auto* const column: {">Item<", ">Kind<", ">On the site<", ">Last saved by<", ">Saved<",
	                               ">Tray photos<", ">NEEDS-INPUT<", ">Preview<", ">Changes<"})
	{
		CHECK(list.find(column) != std::string::npos);
	}

	// Newest saved first: news, then frc.
	CHECK(list.find(">Outreach night<") < list.find(">Title frc<"));
	CHECK(list.find(">Title news<") == std::string::npos);

	const auto frc_row = html_of(*page, "draft-row-page-" + std::to_string(frc));
	CHECK(frc_row.find("href=\"admin/pages/frc\"") != std::string::npos);
	CHECK(frc_row.find(">Title frc<") != std::string::npos);
	CHECK(text_of(*page, "draft-kind-page-" + std::to_string(frc)) == "Page");
	CHECK(frc_row.find(">Live<") != std::string::npos);
	CHECK(frc_row.find(">Ava Quill<") != std::string::npos);
	CHECK(frc_row.find(">" + saved_when(fixture, frc) + "<") != std::string::npos);
	CHECK(text_of(*page, "draft-tray-page-" + std::to_string(frc)) == "2");
	CHECK(text_of(*page, "draft-needs-input-page-" + std::to_string(frc)) == "1");
	// The shared draft's own preview, never a person's working copy, named
	// by the item it previews.
	const auto frc_preview = html_of(*page, "draft-preview-page-" + std::to_string(frc));
	CHECK(frc_preview.find("href=\"admin/pages/frc/preview/draft\"") != std::string::npos);
	CHECK(frc_preview.find(">Preview<") != std::string::npos);
	CHECK(frc_preview.find("Title frc") != std::string::npos);
	const auto frc_changes = html_of(*page, "draft-changes-page-" + std::to_string(frc));
	CHECK(frc_changes.find("href=\"admin/pages/frc/changes/draft\"") != std::string::npos);
	CHECK(frc_changes.find(">Changes<") != std::string::npos);
	CHECK(frc_changes.find("Title frc") != std::string::npos);

	const auto news_row = html_of(*page, "draft-row-page-" + std::to_string(news));
	CHECK(news_row.find("href=\"admin/pages/news\"") != std::string::npos);
	CHECK(news_row.find(">Outreach night<") != std::string::npos);
	CHECK(news_row.find(">Not on site<") != std::string::npos);
	CHECK(news_row.find(">" + std::string{auth::removed_member_name} + "<") != std::string::npos);
	CHECK(text_of(*page, "draft-tray-page-" + std::to_string(news)) == "0");
	CHECK(text_of(*page, "draft-needs-input-page-" + std::to_string(news)) == "0");

	// Its tile is the current one.
	auto* const current = find_by_id<Wt::WAnchor>(*page, "tile-drafts");
	REQUIRE(current != nullptr);
	CHECK(current->attributeValue("aria-current") == "page");

	// None at all: a sentence, not an empty table.
	REQUIRE(fixture.drafts.discard(admin::entity_kind::page, frc));
	REQUIRE(fixture.drafts.discard(admin::entity_kind::page, news));
	const auto empty = drafts_page(ctx);
	CHECK(text_of(*empty, "dashboard-drafts-empty") == "No drafts are waiting for review.");
	CHECK(html_of(*empty, "dashboard-drafts").find("<table") == std::string::npos);
}

TEST_CASE("a drafter's overview shows only the drafts tile", "[dashboard][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-drafts-drafter"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	sign_in_content_drafter(fixture);

	// Work a coach would see a tile for: a marker, a missing image, a message.
	const auto    frc = fixture.add_page("frc", true);
	section_entry hero;
	hero.page_id   = frc;
	hero.ordinal   = 1;
	hero.type      = "hero";
	hero.heading   = "NEEDS-INPUT: a heading";
	hero.asset_key = "robot.missing";
	fixture.content.add_section(hero);
	contact_submission_entry entry;
	entry.name        = "A Parent";
	entry.email       = "parent@example.com";
	entry.subject     = "Question";
	entry.body        = "text";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 5, 1}, Wt::WTime{12, 0}};
	entry.source_ip   = "203.0.113.7";
	fixture.contact_store.record(entry);

	auto ctx = fixture.context();
	{
		const auto screen = overview(ctx);
		CHECK(text_of(*screen, "dashboard-glance-empty") == "No drafts are waiting for review.");
		CHECK(find_by_id<Wt::WWidget>(*screen, "tile-needs-input") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*screen, "tile-unhandled") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*screen, "tile-missing") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-recent") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-export") == nullptr);
	}

	// A draft placing a listed image the drafter may not see.
	save_page_draft(
	  fixture, frc, {},
	  {{.where = "section:new-1", .key = "staff.secret", .alt_text = "Coach Lee smiling", .from_tray = false}});

	const auto screen = overview(ctx);
	CHECK(text_of(*screen, "count-drafts") == "1");
	auto* const tile = find_by_id<Wt::WAnchor>(*screen, "tile-drafts");
	REQUIRE(tile != nullptr);
	CHECK(tile->link().url().ends_with("admin/worklists/drafts"));
	CHECK(find_by_id<Wt::WWidget>(*screen, "tile-needs-input") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "tile-unhandled") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "tile-missing") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-glance-empty") == nullptr);

	// The list holds titles, names, times and counts: never a key or an alt.
	const auto page = drafts_page(ctx);
	const auto html = render(*page);
	CHECK(html.find("draft-row-page-" + std::to_string(frc)) != std::string::npos);
	CHECK(html.find("staff.secret") == std::string::npos);
	CHECK(html.find("Coach Lee smiling") == std::string::npos);
	CHECK(html.find("robot.missing") == std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*page, "tile-needs-input") == nullptr);
}

TEST_CASE("the Missing tile names a draft as well as the site", "[dashboard][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-drafts-missing-tile"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	fixture.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto frc = fixture.add_page("frc", true);
	// A key only the draft names, which nothing holds.
	save_page_draft(fixture, frc, [](admin::page_snapshot& snap) {
		section_entry hero;
		hero.type      = "hero";
		hero.asset_key = "robot.only-in-a-draft";
		snap.sections.push_back(hero);
	});

	auto        ctx    = fixture.context();
	const auto  screen = overview(ctx);
	auto* const tile   = find_by_id<Wt::WAnchor>(*screen, "tile-missing");
	REQUIRE(tile != nullptr);
	CHECK(render(*tile).find("Named on the site or in a draft but not in the image list") != std::string::npos);
}

TEST_CASE("a drafter's read error does not mention an Export they never see", "[dashboard][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-drafts-read-error"};
	sign_in_content_drafter(fixture);
	fixture.add_page("frc", true);
	{
		std::ofstream out{fixture.db_path, std::ios::binary | std::ios::trunc};
		out << "this is not a database";
	}

	auto                         ctx = fixture.context();
	std::unique_ptr<Wt::WWidget> screen;
	REQUIRE_NOTHROW(screen = admin::render_admin_screen("/admin", ctx));
	REQUIRE(screen != nullptr);
	const auto message = text_of(*screen, "dashboard-read-error");
	CHECK(message.find("could not be read") != std::string::npos);
	CHECK(message.find("Export") == std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*screen, "export-content") == nullptr);
}

TEST_CASE("the Missing descriptions tile appears only with work in it, and its page links each place's editor",
          "[dashboard][descriptions]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"dashboard-descriptions"};
	const auto                 page_id           = fixture.add_page("frc", true);
	const auto                 described_section = fixture.add_section(page_id, 1, "hero");
	auto                       first             = fixture.content.load_sections(page_id).front();
	first.asset_key                              = "robot.hero";
	REQUIRE(fixture.content.update_section(first));
	REQUIRE(
	  fixture
	    .seed_described({"robot.hero"},
	                    {media::place_entry{.key = {.kind = media::place_kind::section, .id = described_section},
	                                        .image_key = "robot.hero",
	                                        .words = {.alt_text = "The pit", .credit = {}, .decorative = false}}})
	    .ok);

	auto ctx = fixture.context();
	{
		// Every place described: no tile, and the page says so.
		const auto screen = overview(ctx);
		CHECK(find_by_id<Wt::WWidget>(*screen, "tile-descriptions") == nullptr);
		const auto page =
		  admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::descriptions)}, ctx);
		REQUIRE(page != nullptr);
		CHECK(text_of(*page, "dashboard-descriptions-empty") == "Every image on the site is described.");
	}

	// A second section showing the image with no words.
	section_entry bare;
	bare.page_id       = page_id;
	bare.ordinal       = 2;
	bare.type          = "hero";
	bare.asset_key     = "robot.hero";
	const auto bare_id = fixture.content.add_section(bare);

	const auto screen = overview(ctx);
	CHECK(text_of(*screen, "count-undescribed") == "1");
	auto* const tile = find_by_id<Wt::WAnchor>(*screen, "tile-descriptions");
	REQUIRE(tile != nullptr);
	CHECK(tile->link().url().ends_with("admin/worklists/descriptions"));
	CHECK(render(*tile).find(">Missing descriptions<") != std::string::npos);

	const auto page =
	  admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::descriptions)}, ctx);
	REQUIRE(page != nullptr);
	const auto list = html_of(*page, "dashboard-descriptions");
	CHECK(occurrences(list, "<li") == 1);
	CHECK(list.find(">Page: Title frc, section 2<") != std::string::npos);
	CHECK(list.find(">No description<") != std::string::npos);
	CHECK(list.find(">robot.hero<") != std::string::npos);
	CHECK(list.find("href=\"admin/pages/frc#section-" + std::to_string(bare_id) + "\"") != std::string::npos);
	CHECK(list.find("class=\"visually-hidden\"> Page: Title frc, section 2, robot.hero<") != std::string::npos);
	auto* const current = find_by_id<Wt::WAnchor>(*page, "tile-descriptions");
	REQUIRE(current != nullptr);
	CHECK(current->attributeValue("aria-current") == "page");
}
