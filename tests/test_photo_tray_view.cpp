#include <Wt/WFileUpload.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WPushButton.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>

#include "admin/draft_db.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/photo_tray_view.hpp"
#include "widgets/modal_dialog.hpp"
#include "admin_test_fixture.hpp"
#include "attendance/team_clock.hpp"
#include "widgets/date_text.hpp"
#include "zone_scope.hpp"
#include "request_limit_guard.hpp"
#include "put_copy.hpp"

namespace
{
	struct tray_fixture
	{
		editor_fixture fixture{"photo-tray-view"};
		long long      ada{0};
		long long      ben{0};
		long long      coach{0};

		tray_fixture()
		{
			const auto a = fixture.users.create_user("ada", "Ada Nguyen", auth::role::student, auth::actor::system());
			const auto b = fixture.users.create_user("ben", "Ben Ortiz", auth::role::student, auth::actor::system());
			const auto c = fixture.users.create_user("cass", "Cass Reyes", auth::role::coach, auth::actor::system());
			REQUIRE((a && b && c));
			ada             = a->user_id;
			ben             = b->user_id;
			coach           = c->user_id;
			const auto boss = fixture.users.create_user("boss", "The Boss", auth::role::admin, auth::actor::system());
			REQUIRE(boss.has_value());
			const auto by = auth::actor::user(boss->user_id);
			REQUIRE(fixture.users.set_photo_uploader(by, ada, true));
			REQUIRE(fixture.users.set_photo_uploader(by, ben, true));
		}

		void sign_in(long long id) { REQUIRE(sign_in_for_test(fixture.users, id, fixture.session)); }

		// A row and its file, as accept_tray_upload leaves them.
		long long add_photo(const std::string& name, long long by, int day)
		{
			std::filesystem::create_directories(fixture.media_root / "tray");
			std::ofstream{fixture.media_root / "tray" / (name + ".jpg"), std::ios::binary} << "x";
			media::tray_photo p;
			p.key           = "photo." + name;
			p.file          = name + ".jpg";
			p.original_name = "private-name.jpg";
			p.uploaded_by   = by;
			p.uploaded_at   = Wt::WDateTime{Wt::WDate{2026, 11, day}, Wt::WTime{12, 20}};
			p.width         = 40;
			p.height        = 30;
			const auto id   = fixture.tray.add(p);
			REQUIRE(id != 0);
			return id;
		}

		void draft_uses(const std::string& key, const std::string& page_title)
		{
			page_entry page;
			page.slug                    = "frc";
			page.title                   = page_title;
			page.nav_label               = page_title;
			page.published               = true;
			const auto           page_id = fixture.content.add_page(page);
			admin::draft_payload payload;
			payload.placements.push_back({"section:1", key, "alt", "", "", true});
			REQUIRE(fixture.drafts.save(admin::entity_kind::page, page_id, payload, std::nullopt, coach, 0) ==
			        admin::draft_save::saved);
		}

		std::unique_ptr<Wt::WWidget> open()
		{
			auto ctx    = fixture.context();
			auto widget = admin::make_photo_tray_view(ctx);
			REQUIRE(widget != nullptr);
			return widget;
		}
	};

	bool has_button(Wt::WWidget& root, const std::string& id)
	{
		return find_by_id<Wt::WPushButton>(root, id) != nullptr;
	}
} // namespace

TEST_CASE("lists tray photos newest first with uploader name and date", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	team_zone_in_scope         zone{"UTC"};

	tray_fixture f;
	f.add_photo("2026-11-19-1", f.ada, 19);
	f.add_photo("2026-11-25-1", f.ben, 25);
	f.sign_in(f.ada);

	auto       widget = f.open();
	const auto html   = render(*widget);

	const auto newer = html.find("2026-11-25-1.jpg");
	const auto older = html.find("2026-11-19-1.jpg");
	REQUIRE(newer != std::string::npos);
	REQUIRE(older != std::string::npos);
	CHECK(newer < older);
	CHECK(html.find("Ben Ortiz") != std::string::npos);
	CHECK(html.find("Ada Nguyen") != std::string::npos);
	const auto when = ui::short_when(Wt::WDateTime{Wt::WDate{2026, 11, 19}, Wt::WTime{12, 20}}, f.fixture.formats,
	                                 attendance::team_zone().value_or(nullptr));
	CHECK(html.find(when) != std::string::npos);
	CHECK(html.find("/unlisted/tray/2026-11-25-1.jpg") != std::string::npos);
	CHECK(html.find("Uploaded photo 1") != std::string::npos);
	CHECK(html.find("Uploaded photo 2") != std::string::npos);
	CHECK(html.find("lazy") != std::string::npos);
	// The name the file arrived under is never shown.
	CHECK(html.find("private-name") == std::string::npos);
}

TEST_CASE("Delete is offered on one's own unused photo", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   mine = f.add_photo("2026-11-19-1", f.ada, 19);
	f.sign_in(f.ada);

	auto widget = f.open();
	CHECK(has_button(*widget, "photo-delete-" + std::to_string(mine)));
}

TEST_CASE("Delete is not offered on someone else's photo, for an uploader", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   theirs = f.add_photo("2026-11-19-1", f.ben, 19);
	f.sign_in(f.ada);

	auto widget = f.open();
	CHECK_FALSE(has_button(*widget, "photo-delete-" + std::to_string(theirs)));
}

TEST_CASE("Delete is offered on anyone's photo, for a coach", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   theirs = f.add_photo("2026-11-19-1", f.ben, 19);
	f.sign_in(f.coach);

	auto widget = f.open();
	CHECK(has_button(*widget, "photo-delete-" + std::to_string(theirs)));
}

TEST_CASE("a photo a draft uses has no Delete and names the draft", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   mine = f.add_photo("2026-11-19-1", f.ada, 19);
	f.draft_uses("photo.2026-11-19-1", "FRC");
	f.sign_in(f.coach);

	auto widget = f.open();
	CHECK_FALSE(has_button(*widget, "photo-delete-" + std::to_string(mine)));
	CHECK(render(*widget).find("Used in the draft of the FRC page") != std::string::npos);
}

TEST_CASE("a photo a robot's draft uses names it as every other screen does", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	f.add_photo("2026-11-19-1", f.ada, 19);
	robot_entry robot;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.year           = 2016;
	robot.id             = f.fixture.content.add_robot(robot);
	robot.hero_asset_key = "photo.2026-11-19-1";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(robot);
	payload.placements.push_back({"robot-hero", "photo.2026-11-19-1", "alt", "", "", true});
	REQUIRE(f.fixture.drafts.save(admin::entity_kind::robot, robot.id, payload, std::nullopt, f.coach, 0) ==
	        admin::draft_save::saved);
	f.sign_in(f.coach);

	auto widget = f.open();
	CHECK(render(*widget).find("Used in the draft of the robot Tim") != std::string::npos);
}

TEST_CASE("a photo only someone's working copy uses has no Delete, and the copy's owner is not named",
          "[photo_tray_view][unsaved]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   mine = f.add_photo("2026-11-19-1", f.ada, 19);
	robot_entry  robot;
	robot.name = "Tim";
	robot.slug = "tim";
	robot.year = 2016;
	robot.id   = f.fixture.content.add_robot(robot);
	// Ben's copy, under a name of his own typing: neither is shown.
	robot.name = "Ben's secret rename";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(robot);
	payload.placements.push_back({"robot-hero", "photo.2026-11-19-1", "alt", "", "", true});
	REQUIRE(test_support::put_copy(f.fixture.drafts, f.ben, admin::entity_kind::robot, robot.id, payload));
	f.sign_in(f.ada);

	auto       widget = f.open();
	const auto html   = render(*widget);
	CHECK_FALSE(has_button(*widget, "photo-delete-" + std::to_string(mine)));
	CHECK(html.find("Used in someone's unsaved changes to the robot Tim") != std::string::npos);
	CHECK(html.find("secret rename") == std::string::npos);
	CHECK(html.find("Ben Ortiz") == std::string::npos);

	// Once discarded, the photo is Ada's to delete again.
	f.fixture.drafts.discard_unsaved(f.ben, admin::entity_kind::robot, robot.id);
	auto after = f.open();
	CHECK(has_button(*after, "photo-delete-" + std::to_string(mine)));
}

TEST_CASE("a confirmed Delete removes the row and the file", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   mine = f.add_photo("2026-11-19-1", f.ada, 19);
	f.sign_in(f.ada);

	auto widget = f.open();
	click(*widget, "photo-delete-" + std::to_string(mine));
	// Opening the confirmation deletes nothing; it asks in the screen's
	// popup, Cancel first.
	CHECK(f.fixture.tray.find(mine).has_value());
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "photo-tray-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Delete this photo?");
	CHECK(render(*dialog).find("This deletes the photo from the tray and from the server. It cannot be undone.") !=
	      std::string::npos);
	CHECK(find_by_id<Wt::WPushButton>(*widget, "photo-delete-safe")->text().toUTF8() == "Cancel");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "photo-delete-action")->hasStyleClass("button-destructive"));
	click(*widget, "photo-delete-safe");
	CHECK_FALSE(dialog->is_open());
	CHECK(f.fixture.tray.find(mine).has_value());

	click(*widget, "photo-delete-" + std::to_string(mine));
	click(*widget, "photo-delete-action");
	CHECK_FALSE(dialog->is_open());
	CHECK_FALSE(f.fixture.tray.find(mine).has_value());
	CHECK_FALSE(std::filesystem::exists(f.fixture.media_root / "tray" / "2026-11-19-1.jpg"));
}

TEST_CASE("without JavaScript a photo's Delete asks on its card, with the same ids", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};

	tray_fixture f;
	const auto   mine = f.add_photo("2026-11-19-1", f.ada, 19);
	f.sign_in(f.ada);

	auto widget = f.open();
	click(*widget, "photo-delete-" + std::to_string(mine));
	CHECK(f.fixture.tray.find(mine).has_value());
	auto* const box = find_by_id<Wt::WWidget>(*widget, "photo-delete-box-" + std::to_string(mine));
	REQUIRE(box != nullptr);
	CHECK(text_of(*box, "photo-delete-question") == "Delete this photo?");
	CHECK(find_by_id<Wt::WPushButton>(*box, "photo-delete-safe") != nullptr);

	click(*widget, "photo-delete-safe");
	CHECK(find_by_id<Wt::WWidget>(*widget, "photo-delete-box-" + std::to_string(mine)) == nullptr);
	CHECK(f.fixture.tray.find(mine).has_value());

	click(*widget, "photo-delete-" + std::to_string(mine));
	click(*widget, "photo-delete-action");
	CHECK_FALSE(f.fixture.tray.find(mine).has_value());
}

TEST_CASE("a draft that took the photo since the page rendered refuses the press", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   mine = f.add_photo("2026-11-19-1", f.ada, 19);
	f.sign_in(f.ada);

	auto widget = f.open();
	click(*widget, "photo-delete-" + std::to_string(mine));
	f.draft_uses("photo.2026-11-19-1", "FRC");
	click(*widget, "photo-delete-action");
	CHECK(f.fixture.tray.find(mine).has_value());
	CHECK(render(*widget).find("Used in the draft of the FRC page") != std::string::npos);
}

TEST_CASE("a working copy that took the photo since the page rendered refuses the press, naming nobody",
          "[photo_tray_view][unsaved]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   mine = f.add_photo("2026-11-19-1", f.ada, 19);
	f.sign_in(f.ada);

	auto widget = f.open();
	click(*widget, "photo-delete-" + std::to_string(mine));
	admin::draft_payload payload;
	payload.placements.push_back({"section:1", "photo.2026-11-19-1", "alt", "", "", true});
	REQUIRE(test_support::put_copy(f.fixture.drafts, f.ben, admin::entity_kind::page, 1, payload));
	click(*widget, "photo-delete-action");
	CHECK(f.fixture.tray.find(mine).has_value());
	const auto html = render(*widget);
	CHECK(html.find("Nothing was deleted. Someone's unsaved changes use it; it can be removed once they save or "
	                "discard them.") != std::string::npos);
	CHECK(html.find("Ben Ortiz") == std::string::npos);
}

TEST_CASE("the upload control accepts several files", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	f.sign_in(f.ada);

	auto widget = f.open();
	CHECK(render(*widget).find("multiple") != std::string::npos);
}

TEST_CASE("a draft is named by the title it holds, and a key only its snapshot names counts", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	tray_fixture f;
	const auto   mine = f.add_photo("2026-11-19-1", f.ada, 19);
	page_entry   page;
	page.slug                    = "frc";
	page.title                   = "FRC";
	page.nav_label               = "FRC";
	page.published               = true;
	const auto           page_id = f.fixture.content.add_page(page);
	admin::page_snapshot snap;
	snap.page       = page;
	snap.page.title = "FRC, renamed in the draft";
	section_entry hero;
	hero.type      = "hero";
	hero.asset_key = "photo.2026-11-19-1";
	snap.sections  = {hero};
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(snap);
	REQUIRE(f.fixture.drafts.save(admin::entity_kind::page, page_id, payload, std::nullopt, f.coach, 0) ==
	        admin::draft_save::saved);
	f.sign_in(f.coach);

	auto widget = f.open();
	CHECK_FALSE(has_button(*widget, "photo-delete-" + std::to_string(mine)));
	CHECK(render(*widget).find("Used in the draft of the FRC, renamed in the draft page") != std::string::npos);
}

TEST_CASE("a file the server refused on the Photos tab names the server's limit", "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(20LL * 1024 * 1024);

	tray_fixture t;
	t.sign_in(t.ada);
	auto widget = t.open();

	auto* const upload = find_by_id<Wt::WFileUpload>(*widget, "photo-tray-file");
	REQUIRE(upload != nullptr);
	upload->fileTooLarge().emit(21LL * 1024 * 1024);
	CHECK(render(*widget).find("That file is larger than the server accepts (20 MB). Nothing was uploaded.") !=
	      std::string::npos);
}

TEST_CASE("the Photos tab's help says each photo's limit and, apart, what one upload takes in all",
          "[photo_tray_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(100LL * 1024 * 1024);

	tray_fixture t;
	t.sign_in(t.ada);
	auto widget = t.open();

	CHECK(text_of(*widget, "photo-tray-rules") ==
	      "Photos uploaded here wait until a page that uses them is published. Each photo can be up to 40 MB, and "
	      "large photos are made smaller. The photos you choose at once are sent together, up to 98 MB in all.");
}

TEST_CASE("a tray key is never one the image list's places or entries still name", "[photo_tray][descriptions]")
{
	// A place left naming a key whose image was removed (one whose removal
	// failed) must not
	// hand its old words to the next tray photo given that neutral key.
	editor_fixture           fx{"tray-taken-places"};
	media::manifest_document doc;
	doc.places.push_back(media::place_entry{.key       = {.kind = media::place_kind::section, .id = 7},
	                                        .image_key = "photo.2026-12-08-1",
	                                        .words = {.alt_text = "Old words", .credit = {}, .decorative = false}});
	staff_entry coach;
	coach.name      = "Gone Photo Coach";
	coach.asset_key = "photo.2026-12-08-2";
	doc.staff.push_back(coach);
	REQUIRE(fx.seed_manifest(doc).ok);

	const auto taken = admin::tray_taken_keys(fx.manifest, fx.drafts, fx.content);
	CHECK(taken.contains("photo.2026-12-08-1"));
	CHECK(taken.contains("photo.2026-12-08-2"));
}

TEST_CASE("a tray key is never one live content still names, listed or not", "[photo_tray][descriptions]")
{
	// A section, robot or sponsor whose photo.* entry was deleted still names
	// the key: a tray photo given it would become that image once published.
	editor_fixture fx{"tray-taken-content"};
	REQUIRE(fx.seed_manifest(media::manifest_document{}).ok);
	const auto    page = fx.add_page("frc", true);
	section_entry section;
	section.page_id   = page;
	section.ordinal   = 1;
	section.type      = "hero";
	section.asset_key = "photo.2026-12-08-3";
	fx.content.add_section(section);
	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Rex";
	robot.slug           = "rex";
	robot.hero_asset_key = "photo.2026-12-08-4";
	fx.content.add_robot(robot);
	sponsor_entry sponsor;
	sponsor.name           = "Acme";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "photo.2026-12-08-5";
	fx.content.add_sponsor(sponsor);

	const auto taken = admin::tray_taken_keys(fx.manifest, fx.drafts, fx.content);
	CHECK(taken.contains("photo.2026-12-08-3"));
	CHECK(taken.contains("photo.2026-12-08-4"));
	CHECK(taken.contains("photo.2026-12-08-5"));
}
