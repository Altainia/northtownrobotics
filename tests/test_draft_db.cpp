#include <catch2/catch_test_macros.hpp>

#include "admin/draft_db.hpp"
#include "temp_path.hpp"

namespace
{
	admin::draft_db make_db()
	{
		return admin::draft_db{test_support::unique_temp_path("draft-db").string() + ".sqlite3"};
	}

	admin::draft_payload payload(const std::string& snapshot, std::vector<admin::placement> placements = {})
	{
		admin::draft_payload p;
		p.snapshot_json = snapshot;
		p.placements    = std::move(placements);
		return p;
	}
} // namespace

TEST_CASE("save with no expected version creates; find returns it at version 1", "[draft_db]")
{
	auto db = make_db();
	CHECK_FALSE(db.find(admin::entity_kind::page, 3).has_value());

	REQUIRE(db.save(admin::entity_kind::page, 3, payload("{\"a\":1}"), std::nullopt, 7, 4) == admin::draft_save::saved);
	const auto d = db.find(admin::entity_kind::page, 3);
	REQUIRE(d.has_value());
	CHECK(d->version == 1);
	CHECK(d->kind == admin::entity_kind::page);
	CHECK(d->entity_id == 3);
	CHECK(d->payload.snapshot_json == "{\"a\":1}");
	CHECK(d->based_on_revision == 4);
	CHECK(d->created_by == 7);
	CHECK(d->saved_by == 7);
	CHECK(d->created_at.isValid());
	CHECK(d->saved_at.isValid());
	CHECK(d->id > 0);
}

TEST_CASE("save with the loaded version updates and bumps it", "[draft_db]")
{
	auto db = make_db();
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("one"), std::nullopt, 7, 4) == admin::draft_save::saved);
	const auto first = db.find(admin::entity_kind::page, 3);
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("two", {{"section:1", "k", "a", "", "", true}}), 1, 9, 4) ==
	        admin::draft_save::saved);
	const auto d = db.find(admin::entity_kind::page, 3);
	REQUIRE(d.has_value());
	CHECK(d->version == 2);
	CHECK(d->payload.snapshot_json == "two");
	REQUIRE(d->payload.placements.size() == 1);
	CHECK(d->saved_by == 9);
	CHECK(d->created_by == 7);
	CHECK(d->id == first->id);
}

TEST_CASE("save with a stale version returns stale and changes nothing", "[draft_db]")
{
	auto db = make_db();
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("one"), std::nullopt, 7, 4) == admin::draft_save::saved);
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("two"), 1, 7, 4) == admin::draft_save::saved);
	CHECK(db.save(admin::entity_kind::page, 3, payload("three"), 1, 8, 4) == admin::draft_save::stale);
	const auto d = db.find(admin::entity_kind::page, 3);
	CHECK(d->version == 2);
	CHECK(d->payload.snapshot_json == "two");
	CHECK(d->saved_by == 7);
	// A version for a draft that does not exist is stale too.
	CHECK(db.save(admin::entity_kind::robot, 1, payload("x"), 1, 7, 0) == admin::draft_save::stale);
}

TEST_CASE("save with nullopt when a draft now exists returns stale", "[draft_db]")
{
	auto db = make_db();
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("one"), std::nullopt, 7, 4) == admin::draft_save::saved);
	CHECK(db.save(admin::entity_kind::page, 3, payload("other"), std::nullopt, 8, 4) == admin::draft_save::stale);
	CHECK(db.find(admin::entity_kind::page, 3)->payload.snapshot_json == "one");
	// Another entity of another kind with the same id is its own draft.
	CHECK(db.save(admin::entity_kind::robot, 3, payload("r"), std::nullopt, 8, 0) == admin::draft_save::saved);
}

TEST_CASE("discard removes it", "[draft_db]")
{
	auto db = make_db();
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("one"), std::nullopt, 7, 4) == admin::draft_save::saved);
	CHECK(db.discard(admin::entity_kind::page, 3));
	CHECK_FALSE(db.find(admin::entity_kind::page, 3).has_value());
	CHECK_FALSE(db.discard(admin::entity_kind::page, 3));
	CHECK(db.save(admin::entity_kind::page, 3, payload("again"), std::nullopt, 7, 4) == admin::draft_save::saved);
	CHECK(db.find(admin::entity_kind::page, 3)->version == 1);
}

TEST_CASE("all lists newest saved first", "[draft_db]")
{
	auto db = make_db();
	db.save(admin::entity_kind::page, 1, payload("a"), std::nullopt, 7, 0);
	db.save(admin::entity_kind::page, 2, payload("b"), std::nullopt, 7, 0);
	const auto v = db.all();
	REQUIRE(v.size() == 2);
	CHECK(v[0].entity_id == 2);
}

TEST_CASE("tray_keys_in_use is the union over drafts of from_tray placements", "[draft_db]")
{
	auto db = make_db();
	admin::draft_payload a = payload("a", {{"section:1", "photo.1", "x", "", "", true}, {"section:2", "site.key", "x", "", "", false}});
	admin::draft_payload b = payload("b", {{"robot-hero", "photo.2", "x", "", "", true}, {"section:1", "photo.1", "x", "", "", true}});
	b.album_changes.push_back({"frc", "photo.3", true, ""});
	db.save(admin::entity_kind::page, 1, a, std::nullopt, 7, 0);
	db.save(admin::entity_kind::robot, 1, b, std::nullopt, 7, 0);

	CHECK(db.tray_keys_in_use() == std::set<std::string>{"photo.1", "photo.2"});
	CHECK(db.keys_in_use() == std::set<std::string>{"photo.1", "photo.2", "photo.3", "site.key"});
}

TEST_CASE("image_keys_of: a page snapshot's image sections, every placement, album adds and never a removal",
          "[draft_db]")
{
	admin::page_snapshot snap;
	snap.page.slug  = "frc";
	snap.page.title = "FRC";
	section_entry text_section;
	text_section.id        = 4;
	text_section.type      = "text";
	text_section.asset_key = "site.text-image";
	section_entry gallery;
	gallery.id        = 5;
	gallery.type      = "gallery";
	gallery.asset_key = "an-album";
	section_entry empty;
	empty.id   = 6;
	empty.type = "text";
	snap.sections = {text_section, gallery, empty};

	admin::draft_entry page_draft;
	page_draft.kind                  = admin::entity_kind::page;
	page_draft.payload.snapshot_json = admin::to_json(snap);
	page_draft.payload.placements    = {{"section:new-1", "photo.1", "alt", "", "", true},
	                                    {"album:an-album", "", "alt", "", "", false}};
	page_draft.payload.album_changes = {{"an-album", "photo.2", true, ""}, {"an-album", "site.removed", false, ""}};

	CHECK(admin::image_keys_of(page_draft) == std::set<std::string>{"photo.1", "photo.2", "site.text-image"});

	// Another kind's snapshot is not read as a page: its placements and adds.
	admin::draft_entry robot_draft;
	robot_draft.kind                  = admin::entity_kind::robot;
	robot_draft.payload.snapshot_json = admin::to_json(snap);
	robot_draft.payload.placements    = {{"robot-hero", "photo.3", "alt", "", "", true}};
	CHECK(admin::image_keys_of(robot_draft) == std::set<std::string>{"photo.3"});

	// A snapshot that does not parse: the placements alone.
	admin::draft_entry broken;
	broken.payload.snapshot_json = "{not json";
	broken.payload.placements    = {{"section:1", "photo.4", "alt", "", "", true}};
	CHECK(admin::image_keys_of(broken) == std::set<std::string>{"photo.4"});
}

TEST_CASE("keys_in_use is image_keys_of over every draft", "[draft_db]")
{
	auto          db = make_db();
	admin::page_snapshot snap;
	snap.page.slug  = "frc";
	snap.page.title = "FRC";
	section_entry hero;
	hero.id        = 1;
	hero.type      = "hero";
	hero.asset_key = "site.hero";
	snap.sections  = {hero};
	admin::draft_payload a = payload(admin::to_json(snap), {{"section:1", "photo.1", "x", "", "", true}});
	a.album_changes.push_back({"frc", "site.gone", false, ""});
	db.save(admin::entity_kind::page, 1, a, std::nullopt, 7, 0);
	CHECK(db.keys_in_use() == std::set<std::string>{"photo.1", "site.hero"});
}

TEST_CASE("image_keys_of counts a robot draft's hero and a sponsor draft's logo", "[draft_db]")
{
	robot_entry robot;
	robot.name           = "Dennis";
	robot.slug           = "dennis";
	robot.hero_asset_key = "robot.hero";
	admin::draft_entry robot_draft;
	robot_draft.kind                  = admin::entity_kind::robot;
	robot_draft.payload.snapshot_json = admin::to_json(robot);
	robot_draft.payload.placements    = {{"robot-hero", "photo.1", "alt", "", "", true}};
	CHECK(admin::image_keys_of(robot_draft) == std::set<std::string>{"photo.1", "robot.hero"});

	sponsor_entry sponsor;
	sponsor.name           = "Atlas";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "sponsor.logo";
	admin::draft_entry sponsor_draft;
	sponsor_draft.kind                  = admin::entity_kind::sponsor;
	sponsor_draft.payload.snapshot_json = admin::to_json(sponsor);
	CHECK(admin::image_keys_of(sponsor_draft) == std::set<std::string>{"sponsor.logo"});

	// An empty key is no key, and an event has no image of its own.
	robot.hero_asset_key              = "";
	robot_draft.payload.snapshot_json = admin::to_json(robot);
	robot_draft.payload.placements    = {};
	CHECK(admin::image_keys_of(robot_draft).empty());
	event_entry event;
	event.title = "Kickoff";
	admin::draft_entry event_draft;
	event_draft.kind                  = admin::entity_kind::event;
	event_draft.payload.snapshot_json = admin::to_json(event);
	CHECK(admin::image_keys_of(event_draft).empty());
}
