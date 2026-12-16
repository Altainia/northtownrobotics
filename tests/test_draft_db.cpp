#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include "admin/draft_db.hpp"
#include "db/migrator.hpp"
#include "db/open.hpp"
#include "held_write.hpp"
#include "temp_path.hpp"
#include "put_copy.hpp"

#include <algorithm>
#include <array>
#include <latch>
#include <set>
#include <thread>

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

	REQUIRE(db.save(admin::entity_kind::page, 3, payload("{\"a\":1}"), std::nullopt, 7, 4) ==
	        admin::draft_save::saved);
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
	CHECK(db.find(admin::entity_kind::page, 3)->version > 1);
}

// A draft's version never repeats for its item, across a discard and a new draft: a tab still holding the
// discarded draft's version must not pass the check against the new one (ABA).
TEST_CASE("a draft started after a discard never takes a version the discarded one had", "[draft_db]")
{
	auto db = make_db();
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("one"), std::nullopt, 7, 4) == admin::draft_save::saved);
	const int held = db.find(admin::entity_kind::page, 3)->version;
	REQUIRE(db.discard(admin::entity_kind::page, 3));
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("other"), std::nullopt, 8, 4) == admin::draft_save::saved);
	CHECK(db.find(admin::entity_kind::page, 3)->version != held);
	CHECK(db.save(admin::entity_kind::page, 3, payload("from the old tab"), held, 7, 4) == admin::draft_save::stale);
	CHECK(db.find(admin::entity_kind::page, 3)->payload.snapshot_json == "other");

	// Saved twice, discarded, saved twice again: no version seen before comes back.
	REQUIRE(db.save(admin::entity_kind::robot, 1, payload("a"), std::nullopt, 7, 0) == admin::draft_save::saved);
	std::set<int> seen{db.find(admin::entity_kind::robot, 1)->version};
	REQUIRE(db.save(admin::entity_kind::robot, 1, payload("b"), *seen.begin(), 7, 0) == admin::draft_save::saved);
	seen.insert(db.find(admin::entity_kind::robot, 1)->version);
	REQUIRE(db.discard(admin::entity_kind::robot, 1));
	REQUIRE(db.save(admin::entity_kind::robot, 1, payload("c"), std::nullopt, 7, 0) == admin::draft_save::saved);
	const int third = db.find(admin::entity_kind::robot, 1)->version;
	CHECK_FALSE(seen.contains(third));
	seen.insert(third);
	REQUIRE(db.save(admin::entity_kind::robot, 1, payload("d"), third, 7, 0) == admin::draft_save::saved);
	CHECK_FALSE(seen.contains(db.find(admin::entity_kind::robot, 1)->version));
}

TEST_CASE("a draft older than the item's revision never lets its version come back", "[draft_db]")
{
	// A draft saved before item_revision existed: its version is above the
	// revision the item has now.
	const auto      path = test_support::unique_temp_path("draft-db-legacy").string() + ".sqlite3";
	admin::draft_db db{path};
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("legacy"), std::nullopt, 7, 4) == admin::draft_save::saved);
	{
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		other.execute("update content_draft set draft_version = 5");
		other.execute("update item_revision set revision = 1");
		t.commit();
	}
	const int held = db.find(admin::entity_kind::page, 3)->version;
	REQUIRE(held == 5);

	std::set<int> seen{held};
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("tab b"), held, 7, 4) == admin::draft_save::saved);
	seen.insert(db.find(admin::entity_kind::page, 3)->version);
	REQUIRE(db.discard(admin::entity_kind::page, 3));
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("new"), std::nullopt, 8, 4) == admin::draft_save::saved);
	int now = db.find(admin::entity_kind::page, 3)->version;
	CHECK_FALSE(seen.contains(now));
	seen.insert(now);
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("new again"), now, 8, 4) == admin::draft_save::saved);
	now = db.find(admin::entity_kind::page, 3)->version;
	CHECK_FALSE(seen.contains(now));

	// The first tab, still holding version 5, cannot overwrite the new draft.
	CHECK(db.save(admin::entity_kind::page, 3, payload("from the old tab"), held, 7, 4) == admin::draft_save::stale);
	CHECK(db.find(admin::entity_kind::page, 3)->payload.snapshot_json == "new again");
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
	auto                 db = make_db();
	admin::draft_payload a =
	  payload("a", {{"section:1", "photo.1", "x", "", "", true}, {"section:2", "site.key", "x", "", "", false}});
	admin::draft_payload b =
	  payload("b", {{"robot-hero", "photo.2", "x", "", "", true}, {"section:1", "photo.1", "x", "", "", true}});
	b.album_states = {admin::album_state{.album = "frc", .base = {}, .photos = {{.key = "photo.3"}}}};
	db.save(admin::entity_kind::page, 1, a, std::nullopt, 7, 0);
	db.save(admin::entity_kind::robot, 1, b, std::nullopt, 7, 0);

	// An album photo carries no tray mark, and no tray holds photo.3.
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
	empty.id      = 6;
	empty.type    = "text";
	snap.sections = {text_section, gallery, empty};

	admin::draft_entry page_draft;
	page_draft.kind                  = admin::entity_kind::page;
	page_draft.payload.snapshot_json = admin::to_json(snap);
	page_draft.payload.placements    = {{"section:new-1", "photo.1", "alt", "", "", true},
	                                    {"album:an-album", "", "alt", "", "", false}};
	page_draft.payload.album_states  = {
    admin::album_state{.album = "an-album", .base = {{.key = "site.removed"}}, .photos = {{.key = "photo.2"}}}};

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

TEST_CASE("keys_in_use is keys_named_by over every draft, an album base's removed photo included", "[draft_db]")
{
	auto                 db = make_db();
	admin::page_snapshot snap;
	snap.page.slug  = "frc";
	snap.page.title = "FRC";
	section_entry hero;
	hero.id                = 1;
	hero.type              = "hero";
	hero.asset_key         = "site.hero";
	snap.sections          = {hero};
	admin::draft_payload a = payload(admin::to_json(snap), {{"section:1", "photo.1", "x", "", "", true}});
	a.album_states         = {admin::album_state{.album = "frc", .base = {{.key = "site.gone"}}, .photos = {}}};
	db.save(admin::entity_kind::page, 1, a, std::nullopt, 7, 0);
	// A removed photo's key waits in the base with its words: never a new
	// tray photo's.
	CHECK(db.keys_in_use() == std::set<std::string>{"photo.1", "site.gone", "site.hero"});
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

// ── Working copies ──────────────────────────────────────────────────────────

TEST_CASE("a stored copy reads back its payload, apart from drafts and other kinds", "[draft_db][unsaved]")
{
	auto db = make_db();
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::robot, 3).has_value());

	auto p         = payload("{\"name\":\"Tim\"}", {{"robot-hero", "photo.1", "A robot", "", "", true}});
	p.album_states = {
	  admin::album_state{.album = "tim", .base = {}, .photos = {{.key = "photo.2", .caption = "A caption"}}}};
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 3, p));

	const auto c = db.find_unsaved(7, admin::entity_kind::robot, 3);
	REQUIRE(c.has_value());
	CHECK(c->owner == 7);
	CHECK(c->kind == admin::entity_kind::robot);
	CHECK(c->entity_id == 3);
	CHECK(c->payload.snapshot_json == "{\"name\":\"Tim\"}");
	REQUIRE(c->payload.placements.size() == 1);
	CHECK(c->payload.placements[0].key == "photo.1");
	CHECK(c->payload.placements[0].from_tray);
	CHECK(c->payload.album_states == p.album_states);
	CHECK(c->saved_at.isValid());

	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::page, 3, payload("page")));
	// Another kind with the same id is another copy.
	CHECK(db.find_unsaved(7, admin::entity_kind::robot, 3)->payload.snapshot_json == "{\"name\":\"Tim\"}");
	// It is not a draft.
	CHECK_FALSE(db.find(admin::entity_kind::robot, 3).has_value());
	CHECK(db.all().empty());
}

TEST_CASE("storing twice keeps one row", "[draft_db][unsaved]")
{
	auto db = make_db();
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::page, 3, payload("one")));
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::page, 3, payload("two")));

	const auto all = db.all_unsaved();
	REQUIRE(all.size() == 1);
	CHECK(all[0].payload.snapshot_json == "two");
	CHECK(db.find_unsaved(7, admin::entity_kind::page, 3)->payload.snapshot_json == "two");
}

// saved_at is when the editor's note says the copy is from. The database keeps
// milliseconds, so two stores inside one millisecond must still read back as
// different times.
TEST_CASE("each store reads back a later saved_at than the one before", "[draft_db][unsaved]")
{
	auto db = make_db();
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 3, payload("0")));
	auto previous = db.find_unsaved(7, admin::entity_kind::robot, 3)->saved_at;
	for(int i = 1; i <= 50; ++i)
	{
		REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 3, payload(std::to_string(i))));
		const auto now = db.find_unsaved(7, admin::entity_kind::robot, 3)->saved_at;
		REQUIRE(previous < now);
		previous = now;
	}
}

// After a Submit or Publish the editor ends the copy: a delete while another
// session may hold the write lock. It waits its turn, rather than failing at
// once and leaving the copy behind.
TEST_CASE("discard_unsaved waits for another session's write", "[draft_db][unsaved]")
{
	const auto      path = test_support::unique_temp_path("draft-db-held").string() + ".sqlite3";
	admin::draft_db db{path};
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 3, payload("copy")));

	bool       discarded = false;
	const auto outcome =
	  run_under_held_write(path, [&] { discarded = db.discard_unsaved(7, admin::entity_kind::robot, 3); });
	INFO("discard: " << outcome.what);
	CHECK_FALSE(outcome.threw);
	CHECK(discarded);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::robot, 3).has_value());
}

TEST_CASE("two owners keep separate copies", "[draft_db][unsaved]")
{
	auto db = make_db();
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::sponsor, 3, payload("seven's")));
	REQUIRE(test_support::put_copy(db, 8, admin::entity_kind::sponsor, 3, payload("eight's")));

	CHECK(db.find_unsaved(7, admin::entity_kind::sponsor, 3)->payload.snapshot_json == "seven's");
	CHECK(db.find_unsaved(8, admin::entity_kind::sponsor, 3)->payload.snapshot_json == "eight's");
	CHECK(db.all_unsaved().size() == 2);

	db.discard_unsaved(7, admin::entity_kind::sponsor, 3);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::sponsor, 3).has_value());
	CHECK(db.find_unsaved(8, admin::entity_kind::sponsor, 3)->payload.snapshot_json == "eight's");
}

TEST_CASE("discard_unsaved_for_item removes only the item's copies", "[draft_db][unsaved]")
{
	auto db = make_db();
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 3, payload("7 robot 3")));
	REQUIRE(test_support::put_copy(db, 8, admin::entity_kind::robot, 3, payload("8 robot 3")));
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 4, payload("7 robot 4")));
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::event, 3, payload("7 event 3")));
	REQUIRE(test_support::put_copy(db, 9, admin::entity_kind::page, 1, payload("9 page 1")));
	REQUIRE(db.save(admin::entity_kind::robot, 3, payload("the draft"), std::nullopt, 7, 0) ==
	        admin::draft_save::saved);

	// The item: every owner's copy of robot 3, nothing of robot 4 or event 3,
	// and never the draft (its own discard is the editor's call).
	db.discard_unsaved_for_item(admin::entity_kind::robot, 3);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::robot, 3).has_value());
	CHECK_FALSE(db.find_unsaved(8, admin::entity_kind::robot, 3).has_value());
	CHECK(db.find_unsaved(7, admin::entity_kind::robot, 4).has_value());
	CHECK(db.find_unsaved(7, admin::entity_kind::event, 3).has_value());
	CHECK(db.find(admin::entity_kind::robot, 3).has_value());
	// An account's copies go with the account, inside its removal
	// (purge_unsaved_of, a removal hook: test_media_worklist.cpp).
}

TEST_CASE("a fresh draft domain is at its newest version with the unsaved_copy table and its photo flag",
          "[draft_db][unsaved]")
{
	const auto       path = test_support::unique_temp_path("draft-db-fresh").string() + ".sqlite3";
	admin::draft_db  db{path};
	Wt::Dbo::Session check;
	check.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
	CHECK(db::migrator::current_version(check, "draft") == admin::draft_schema_version);
	{
		Wt::Dbo::Transaction t{check};
		CHECK(check.query<int>("select count(*) from pragma_table_info('unsaved_copy') where name = 'photo_removed'")
		        .resultValue() == 1);
		// The constructor's unique indexes: one copy per owner per item, one
		// revision and one counter row per item.
		for(const char* index: {"idx_unsaved_copy_owner_item", "idx_item_revision_item", "idx_copy_counter_item"})
		{
			INFO(index);
			CHECK(check
			        .query<int>("select count(*) from sqlite_master where type = 'index' and name = ? and "
			                    "sql like '%UNIQUE%'")
			        .bind(std::string{index})
			        .resultValue() == 1);
		}
	}
	CHECK(test_support::put_copy(db, 1, admin::entity_kind::event, 1, payload("x")));
	CHECK_FALSE(db.find_unsaved(1, admin::entity_kind::event, 1)->photo_removed);
}

TEST_CASE("strip_key_from_unsaved marks the copies it changed, and a later store clears the mark",
          "[draft_db][unsaved]")
{
	auto        db = make_db();
	robot_entry robot;
	robot.name           = "Tim";
	robot.hero_asset_key = "coach.photo";
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 1, payload(admin::to_json(robot))));
	robot.hero_asset_key = "other.photo";
	REQUIRE(test_support::put_copy(db, 8, admin::entity_kind::robot, 1, payload(admin::to_json(robot))));

	REQUIRE(db.strip_key_from_unsaved("coach.photo"));
	CHECK(db.find_unsaved(7, admin::entity_kind::robot, 1)->photo_removed);
	CHECK_FALSE(db.find_unsaved(8, admin::entity_kind::robot, 1)->photo_removed);

	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 1, payload(admin::to_json(robot))));
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::robot, 1)->photo_removed);
}

TEST_CASE("keys_in_use counts a tray photo placed only in a copy", "[draft_db][unsaved]")
{
	auto db        = make_db();
	auto p         = payload("{not json", {{"section:new-1", "photo.2026-12-01-1", "A robot", "", "", true},
	                                       {"section:2", "site.key", "x", "", "", false}});
	p.album_states = {admin::album_state{.album = "frc", .base = {}, .photos = {{.key = "photo.2026-12-01-2"}}}};
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::page, 1, p));

	CHECK(db.keys_in_use() == std::set<std::string>{"photo.2026-12-01-1", "photo.2026-12-01-2", "site.key"});
	CHECK(db.tray_keys_in_use() == std::set<std::string>{"photo.2026-12-01-1"});

	// image_keys_of reads a copy by the draft's rule: a robot's hero.
	robot_entry robot;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = "robot.hero";
	admin::unsaved_copy copy;
	copy.kind                  = admin::entity_kind::robot;
	copy.payload.snapshot_json = admin::to_json(robot);
	CHECK(admin::image_keys_of(copy) == std::set<std::string>{"robot.hero"});

	// Discarded, it holds nothing.
	db.discard_unsaved(7, admin::entity_kind::page, 1);
	CHECK(db.keys_in_use().empty());
	CHECK(db.tray_keys_in_use().empty());
}

TEST_CASE("strip_key_from_unsaved clears the key from every copy and leaves drafts alone", "[draft_db][unsaved]")
{
	auto        db = make_db();
	robot_entry robot;
	robot.name              = "Typed name";
	robot.slug              = "tim";
	robot.hero_asset_key    = "coach.photo";
	auto robot_copy         = payload(admin::to_json(robot), {{"robot-hero", "coach.photo", "alt", "", "", false}});
	robot_copy.album_states = {admin::album_state{
	  .album = "tim", .base = {{.key = "coach.photo"}, {.key = "kept"}}, .photos = {{.key = "coach.photo"}}}};
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 1, robot_copy));

	sponsor_entry sponsor;
	sponsor.name           = "Atlas";
	sponsor.logo_asset_key = "coach.photo";
	REQUIRE(test_support::put_copy(db, 8, admin::entity_kind::sponsor, 2, payload(admin::to_json(sponsor))));

	sponsor.logo_asset_key = "logo.other";
	REQUIRE(test_support::put_copy(db, 9, admin::entity_kind::sponsor, 2, payload(admin::to_json(sponsor))));
	REQUIRE(db.save(admin::entity_kind::robot, 1, robot_copy, std::nullopt, 7, 0) == admin::draft_save::saved);

	REQUIRE(db.strip_key_from_unsaved("coach.photo"));

	const auto r = db.find_unsaved(7, admin::entity_kind::robot, 1);
	REQUIRE(r.has_value());
	CHECK(admin::image_keys_of(*r).empty());
	CHECK(admin::robot_from_json(r->payload.snapshot_json)->name == "Typed name");
	CHECK(r->payload.placements.empty());
	// The photo leaves the album's photos and its base, where its words
	// would wait for an Undo.
	REQUIRE(r->payload.album_states.size() == 1);
	CHECK(r->payload.album_states[0].photos.empty());
	CHECK(r->payload.album_states[0].base == std::vector<admin::album_photo>{{.key = "kept"}});
	CHECK(admin::sponsor_from_json(db.find_unsaved(8, admin::entity_kind::sponsor, 2)->payload.snapshot_json)
	        ->logo_asset_key.empty());
	CHECK(admin::sponsor_from_json(db.find_unsaved(9, admin::entity_kind::sponsor, 2)->payload.snapshot_json)
	        ->logo_asset_key == "logo.other");
	// The saved draft is a draft's business: kept as it was.
	CHECK(admin::image_keys_of(*db.find(admin::entity_kind::robot, 1)).contains("coach.photo"));
}

TEST_CASE("the unsaved-copy discards log a failure, never throw, and leave the store usable",
          "[draft_db][unsaved]")
{
	const auto      path = test_support::unique_temp_path("draft-db-discard").string() + ".sqlite3";
	admin::draft_db db{path};
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::page, 3, payload("copy")));
	{
		// Every delete from the table refused underneath: every discard fails.
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		other.execute("create trigger refuse_copy_delete before delete on unsaved_copy "
		              "begin select raise(abort, 'refused'); end");
		t.commit();
	}
	bool done = true;
	CHECK_NOTHROW(done = db.discard_unsaved(7, admin::entity_kind::page, 3));
	CHECK_FALSE(done);
	done = true;
	CHECK_NOTHROW(done = db.discard_unsaved_for_item(admin::entity_kind::page, 3));
	CHECK_FALSE(done);
	CHECK(db.find_unsaved(7, admin::entity_kind::page, 3).has_value());
}

TEST_CASE("strip_key_from_unsaved that fails part way changes no copy", "[draft_db][unsaved]")
{
	const auto      path = test_support::unique_temp_path("draft-db-strip-fails").string() + ".sqlite3";
	admin::draft_db db{path};
	robot_entry     robot;
	robot.name           = "Tim";
	robot.hero_asset_key = "coach.photo";
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 1, payload(admin::to_json(robot))));
	REQUIRE(test_support::put_copy(db, 8, admin::entity_kind::robot, 1, payload(admin::to_json(robot))));

	// The second copy's update is refused by the database, whichever copy
	// is flushed first: the first update goes through, then the flush fails.
	{
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		other.execute("create trigger refuse_second before update on unsaved_copy "
		              "when (select count(*) from unsaved_copy where photo_removed = 1) >= 1 "
		              "begin select raise(abort, 'refused'); end");
		t.commit();
	}

	CHECK_FALSE(db.strip_key_from_unsaved("coach.photo"));
	for(const long long owner: {7LL, 8LL})
	{
		INFO(owner);
		const auto copy = db.find_unsaved(owner, admin::entity_kind::robot, 1);
		REQUIRE(copy.has_value());
		CHECK_FALSE(copy->photo_removed);
		CHECK(admin::robot_from_json(copy->payload.snapshot_json)->hero_asset_key == "coach.photo");
	}
}

// ── The working copy and the item revision (working-copy spec) ─────────────

TEST_CASE("an item's revision starts at 0, and each raise is one more, per item", "[draft_db][working]")
{
	auto db = make_db();
	CHECK(db.item_revision(admin::entity_kind::robot, 3) == 0);
	db.raise_item_revision(admin::entity_kind::robot, 3);
	db.raise_item_revision(admin::entity_kind::robot, 3);
	CHECK(db.item_revision(admin::entity_kind::robot, 3) == 2);
	CHECK(db.item_revision(admin::entity_kind::robot, 4) == 0);
	CHECK(db.item_revision(admin::entity_kind::page, 3) == 0);
}

TEST_CASE("raise_item_revision_locked raises inside a transaction another session holds, and rolls back with it",
          "[draft_db][working]")
{
	const auto       path = test_support::unique_temp_path("draft-db-raise").string() + ".sqlite3";
	admin::draft_db  db{path};
	Wt::Dbo::Session other;
	other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
	{
		Wt::Dbo::Transaction t{other};
		admin::draft_db::raise_item_revision_locked(other, admin::entity_kind::event, 9);
		t.commit();
	}
	CHECK(db.item_revision(admin::entity_kind::event, 9) == 1);
	{
		Wt::Dbo::Transaction t{other};
		admin::draft_db::raise_item_revision_locked(other, admin::entity_kind::event, 9);
		t.rollback();
	}
	CHECK(db.item_revision(admin::entity_kind::event, 9) == 1);
}

TEST_CASE("a draft save and a draft discard each raise the item's revision; a stale save or no discard does not",
          "[draft_db][working]")
{
	auto db = make_db();
	REQUIRE(db.save(admin::entity_kind::page, 1, payload("a"), std::nullopt, 7, 0) == admin::draft_save::saved);
	CHECK(db.item_revision(admin::entity_kind::page, 1) == 1);
	REQUIRE(db.save(admin::entity_kind::page, 1, payload("b"), 1, 7, 0) == admin::draft_save::saved);
	CHECK(db.item_revision(admin::entity_kind::page, 1) == 2);
	REQUIRE(db.save(admin::entity_kind::page, 1, payload("c"), 1, 7, 0) == admin::draft_save::stale);
	CHECK(db.item_revision(admin::entity_kind::page, 1) == 2);
	REQUIRE(db.discard(admin::entity_kind::page, 1));
	CHECK(db.item_revision(admin::entity_kind::page, 1) == 3);
	REQUIRE_FALSE(db.discard(admin::entity_kind::page, 1));
	CHECK(db.item_revision(admin::entity_kind::page, 1) == 3);
	// Another item is untouched.
	CHECK(db.item_revision(admin::entity_kind::robot, 1) == 0);
}

TEST_CASE("store_working: nothing changed from the base writes nothing", "[draft_db][working]")
{
	auto       db   = make_db();
	const auto base = payload("live");
	const auto r    = db.store_working(7, admin::entity_kind::robot, 3, payload("live"), base, 0);
	CHECK(r.outcome == admin::store_outcome::unchanged);
	CHECK(r.copy_version == 0);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::robot, 3).has_value());
}

TEST_CASE("store_working: a first change stores a copy at version 1 from the item's revision now",
          "[draft_db][working]")
{
	auto db = make_db();
	db.raise_item_revision(admin::entity_kind::robot, 3);
	db.raise_item_revision(admin::entity_kind::robot, 3);
	auto typed                            = payload("typed");
	typed.raw_fields["event-starts-date"] = "2026-02-3";
	const auto r = db.store_working(7, admin::entity_kind::robot, 3, typed, payload("live"), 0);
	CHECK(r.outcome == admin::store_outcome::stored);
	CHECK(r.copy_version == 1);
	const auto copy = db.find_unsaved(7, admin::entity_kind::robot, 3);
	REQUIRE(copy.has_value());
	CHECK(copy->payload == typed);
	CHECK(copy->copy_version == 1);
	CHECK(copy->base_item_revision == 2);
	CHECK(copy->saved_at.isValid());
}

TEST_CASE("store_working: a further change bumps the copy version and keeps the base revision",
          "[draft_db][working]")
{
	auto       db   = make_db();
	const auto base = payload("live");
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("one"), base, 0).copy_version == 1);
	// A draft was submitted by someone else meanwhile: the copy keeps what it started from.
	db.raise_item_revision(admin::entity_kind::page, 1);
	const auto r = db.store_working(7, admin::entity_kind::page, 1, payload("two"), base, 1);
	CHECK(r.outcome == admin::store_outcome::stored);
	CHECK(r.copy_version == 2);
	const auto copy = db.find_unsaved(7, admin::entity_kind::page, 1);
	REQUIRE(copy.has_value());
	CHECK(copy->payload.snapshot_json == "two");
	CHECK(copy->base_item_revision == 0);
	CHECK(copy->copy_version == 2);
}

TEST_CASE("store_working: the copy as stored is unchanged and keeps its version", "[draft_db][working]")
{
	auto       db   = make_db();
	const auto base = payload("live");
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("one"), base, 0).copy_version == 1);
	const auto before = db.find_unsaved(7, admin::entity_kind::page, 1)->saved_at;
	const auto r      = db.store_working(7, admin::entity_kind::page, 1, payload("one"), base, 1);
	CHECK(r.outcome == admin::store_outcome::unchanged);
	CHECK(r.copy_version == 1);
	CHECK(db.find_unsaved(7, admin::entity_kind::page, 1)->saved_at == before);
}

TEST_CASE("store_working: typing put back to the base ends the copy", "[draft_db][working]")
{
	auto       db   = make_db();
	const auto base = payload("live");
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("one"), base, 0).copy_version == 1);
	const auto r = db.store_working(7, admin::entity_kind::page, 1, payload("live"), base, 1);
	CHECK(r.outcome == admin::store_outcome::ended);
	CHECK(r.copy_version == 0);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::page, 1).has_value());
}

TEST_CASE("store_working: a tab holding an older copy version is refused and writes nothing",
          "[draft_db][working]")
{
	auto       db   = make_db();
	const auto base = payload("live");
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("tab A"), base, 0).copy_version == 1);
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("tab A again"), base, 1).copy_version == 2);

	// Tab B loaded version 1.
	auto r = db.store_working(7, admin::entity_kind::page, 1, payload("tab B"), base, 1);
	CHECK(r.outcome == admin::store_outcome::other_tab);
	CHECK(db.find_unsaved(7, admin::entity_kind::page, 1)->payload.snapshot_json == "tab A again");
	// Not even its way back to the base ends tab A's copy.
	r = db.store_working(7, admin::entity_kind::page, 1, payload("live"), base, 1);
	CHECK(r.outcome == admin::store_outcome::other_tab);
	CHECK(db.find_unsaved(7, admin::entity_kind::page, 1).has_value());
	// A tab that loaded no copy, one existing now, is another tab too.
	r = db.store_working(7, admin::entity_kind::page, 1, payload("tab C"), base, 0);
	CHECK(r.outcome == admin::store_outcome::other_tab);
	CHECK(db.find_unsaved(7, admin::entity_kind::page, 1)->payload.snapshot_json == "tab A again");
}

TEST_CASE("store_working: a store landing after the copy was ended never recreates it", "[draft_db][working]")
{
	auto       db   = make_db();
	const auto base = payload("live");
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("typed"), base, 0).copy_version == 1);
	// Submitted: the copy ends.
	REQUIRE(db.discard_unsaved(7, admin::entity_kind::page, 1));

	// The debounced store of stale typing, sent before the submit landed.
	auto r = db.store_working(7, admin::entity_kind::page, 1, payload("typed more"), base, 1);
	CHECK(r.outcome == admin::store_outcome::other_tab);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::page, 1).has_value());
	// Equal to the base, there is nothing to keep and nothing to refuse.
	r = db.store_working(7, admin::entity_kind::page, 1, payload("live"), base, 1);
	CHECK(r.outcome == admin::store_outcome::unchanged);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::page, 1).has_value());
}

TEST_CASE("store_working: two owners' copies are apart", "[draft_db][working]")
{
	auto       db   = make_db();
	const auto base = payload("live");
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("seven"), base, 0).copy_version == 1);
	const auto r = db.store_working(8, admin::entity_kind::page, 1, payload("eight"), base, 0);
	CHECK(r.outcome == admin::store_outcome::stored);
	CHECK(r.copy_version == 1);
	CHECK(db.find_unsaved(7, admin::entity_kind::page, 1)->payload.snapshot_json == "seven");
}

TEST_CASE("store_working answers failed, writes nothing and never throws when the write is refused",
          "[draft_db][working]")
{
	const auto       path = test_support::unique_temp_path("draft-db-store-held").string() + ".sqlite3";
	admin::draft_db  db{path};
	Wt::Dbo::Session other;
	other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
	{
		Wt::Dbo::Transaction t{other};
		other.execute("create trigger refuse_copy_insert before insert on unsaved_copy "
		              "begin select raise(abort, 'refused'); end");
		t.commit();
	}
	admin::store_result r{};
	CHECK_NOTHROW(r = db.store_working(7, admin::entity_kind::page, 1, payload("typed"), payload("live"), 0));
	CHECK(r.outcome == admin::store_outcome::failed);
	CHECK(r.copy_version == 0);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::page, 1).has_value());
	{
		Wt::Dbo::Transaction t{other};
		other.execute("drop trigger refuse_copy_insert");
		t.commit();
	}
	CHECK(db.store_working(7, admin::entity_kind::page, 1, payload("typed"), payload("live"), 0).outcome ==
	      admin::store_outcome::stored);
}

TEST_CASE("a fresh draft domain has item_revision and the working copy's columns", "[draft_db][working]")
{
	const auto       path = test_support::unique_temp_path("draft-db-fresh5").string() + ".sqlite3";
	admin::draft_db  db{path};
	Wt::Dbo::Session check;
	check.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
	CHECK(db::migrator::current_version(check, "draft") == admin::draft_schema_version);
	Wt::Dbo::Transaction t{check};
	CHECK(check
	        .query<int>("select count(*) from pragma_table_info('unsaved_copy') where name in "
	                    "('copy_version', 'base_item_revision', 'raw_fields_json')")
	        .resultValue() == 3);
	CHECK(check
	        .query<int>("select count(*) from pragma_table_info('item_revision') where name in "
	                    "('entity_kind', 'entity_id', 'revision')")
	        .resultValue() == 3);
}

TEST_CASE("store_working: a copy ended and begun again never takes a version a tab already holds",
          "[draft_db][working]")
{
	auto       db   = make_db();
	const auto base = payload("live");
	// Tab A stores, and holds version 1.
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("tab A"), base, 0).copy_version == 1);
	// Tab B, which loaded that copy, types it back to the base: the copy ends.
	REQUIRE(db.store_working(7, admin::entity_kind::page, 1, payload("live"), base, 1).outcome ==
	        admin::store_outcome::ended);
	// B types again: a new copy, at a version no tab has held.
	const auto fresh = db.store_working(7, admin::entity_kind::page, 1, payload("tab B"), base, 0);
	REQUIRE(fresh.outcome == admin::store_outcome::stored);
	CHECK(fresh.copy_version > 1);

	// A's store, still holding version 1, is another tab's.
	const auto stale = db.store_working(7, admin::entity_kind::page, 1, payload("tab A stale"), base, 1);
	CHECK(stale.outcome == admin::store_outcome::other_tab);
	CHECK(stale.copy_version == fresh.copy_version);
	CHECK(db.find_unsaved(7, admin::entity_kind::page, 1)->payload.snapshot_json == "tab B");

	// The same after a discard (Submit, Publish, Discard my changes).
	REQUIRE(db.discard_unsaved(7, admin::entity_kind::page, 1));
	const auto again = db.store_working(7, admin::entity_kind::page, 1, payload("tab B again"), base, 0);
	REQUIRE(again.outcome == admin::store_outcome::stored);
	CHECK(again.copy_version > fresh.copy_version);
	CHECK(db.store_working(7, admin::entity_kind::page, 1, payload("stale"), base, fresh.copy_version).outcome ==
	      admin::store_outcome::other_tab);
}

TEST_CASE("store_working: after a takedown, the tab's next store is told and never puts the key back",
          "[draft_db][working]")
{
	auto        db = make_db();
	robot_entry robot;
	robot.name           = "Tim";
	robot.hero_asset_key = "coach.photo";
	const auto typed =
	  payload(admin::to_json(robot), {{.where = "robot-hero", .key = "coach.photo", .alt_text = "Coach Rivera"}});
	const auto base  = payload("live");
	const auto first = db.store_working(7, admin::entity_kind::robot, 1, typed, base, 0);
	REQUIRE(first.outcome == admin::store_outcome::stored);

	REQUIRE(db.strip_key_from_unsaved("coach.photo"));
	const auto stripped = db.find_unsaved(7, admin::entity_kind::robot, 1);
	REQUIRE(stripped.has_value());
	CHECK(stripped->copy_version > first.copy_version);

	// The open tab still holds the key and the old version.
	auto more            = typed;
	robot.name           = "Tim the Second";
	robot.hero_asset_key = "coach.photo";
	more.snapshot_json   = admin::to_json(robot);
	const auto r         = db.store_working(7, admin::entity_kind::robot, 1, more, base, first.copy_version);
	CHECK(r.outcome == admin::store_outcome::photo_removed);
	CHECK(r.copy_version == stripped->copy_version);
	const auto kept = db.find_unsaved(7, admin::entity_kind::robot, 1);
	REQUIRE(kept.has_value());
	CHECK(kept->photo_removed);
	CHECK(kept->payload.placements.empty());
	CHECK(admin::robot_from_json(kept->payload.snapshot_json)->hero_asset_key.empty());
	CHECK(admin::robot_from_json(kept->payload.snapshot_json)->name == "Tim");

	// Another tab after the strip's version has been stored since is only another tab.
	auto without          = more;
	robot.hero_asset_key  = "";
	without.snapshot_json = admin::to_json(robot);
	without.placements.clear();
	const auto adopted = db.store_working(7, admin::entity_kind::robot, 1, without, base, r.copy_version);
	REQUIRE(adopted.outcome == admin::store_outcome::stored);
	CHECK_FALSE(db.find_unsaved(7, admin::entity_kind::robot, 1)->photo_removed);
	CHECK(db.store_working(7, admin::entity_kind::robot, 1, more, base, first.copy_version).outcome ==
	      admin::store_outcome::other_tab);
}

// ── Album states, and the old album_changes array ───────────────────────────

namespace
{
	admin::album_photo photo(std::string key, std::string caption = {}, std::string alt = {})
	{
		return admin::album_photo{.key     = std::move(key),
		                          .caption = std::move(caption),
		                          .words   = media::place_words{.alt_text = std::move(alt)}};
	}

	// The live album 2014 = [x, y], written straight into the same file's
	// media_item table, as media_db's mapping makes it.
	void put_live_album(const std::string& path)
	{
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		other.execute("create table media_item (id integer primary key autoincrement, version integer not null, year "
		              "integer not null, album text not null, caption text not null, asset_key text not null, ordinal "
		              "integer not null, alt_text text not null, credit text not null, decorative boolean not null)");
		other.execute("insert into media_item (version, year, album, caption, asset_key, ordinal, alt_text, credit, "
		              "decorative) values (0, 2014, '2014', 'Second', 'y', 2, 'Y alt', '', 0)");
		other.execute("insert into media_item (version, year, album, caption, asset_key, ordinal, alt_text, credit, "
		              "decorative) values (0, 2014, '2014', '', 'x', 1, 'X alt', '', 0)");
		t.commit();
	}

	// Overwrites every draft's and copy's album and placement columns with
	// the old form, as a draft saved before album states holds them.
	void put_old_form(const std::string& path)
	{
		const std::string changes =
		  R"([{"album":"2014","key":"y","add":false,"caption":""},{"album":"2014","key":"z","add":true,"caption":"Zed"}])";
		const std::string placements =
		  R"([{"where":"album:2014","key":"z","alt_text":"Zed","credit":"","caption":"","from_tray":true,"decorative":false}])";
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		for(const char* table: {"content_draft", "unsaved_copy"})
		{
			other.execute(std::string{"update "} + table + " set album_changes_json = ?, placements_json = ?")
			  .bind(changes)
			  .bind(placements);
		}
		t.commit();
	}
} // namespace

TEST_CASE("an old album_changes array reads as a state over the live album", "[draft_db][album]")
{
	const auto      path = test_support::unique_temp_path("draft-db-old-album").string() + ".sqlite3";
	admin::draft_db db{path};
	put_live_album(path);
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("page"), std::nullopt, 7, 0) == admin::draft_save::saved);
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::page, 3, payload("copy")));
	put_old_form(path);

	const auto expected = std::vector<admin::album_state>{
	  admin::album_state{.album  = "2014",
	                     .base   = {photo("x", "", "X alt"), photo("y", "Second", "Y alt")},
	                     .photos = {photo("x", "", "X alt"), photo("z", "Zed", "Zed")}}};
	const auto draft = db.find(admin::entity_kind::page, 3);
	REQUIRE(draft.has_value());
	CHECK(draft->payload.album_states == expected);
	CHECK(draft->payload.placements.empty());
	const auto copy = db.find_unsaved(7, admin::entity_kind::page, 3);
	REQUIRE(copy.has_value());
	CHECK(copy->payload.album_states == expected);
	CHECK(copy->payload.placements.empty());

	// What it adds is a use of its key, and what it removes is not.
	CHECK(admin::image_keys_of(*draft).contains("z"));
	CHECK_FALSE(admin::image_keys_of(*draft).contains("y"));
}

TEST_CASE("an old album_changes array with no media_item table reads over an empty album", "[draft_db][album]")
{
	const auto      path = test_support::unique_temp_path("draft-db-old-album-no-table").string() + ".sqlite3";
	admin::draft_db db{path};
	REQUIRE(db.save(admin::entity_kind::page, 3, payload("page"), std::nullopt, 7, 0) == admin::draft_save::saved);
	put_old_form(path);
	std::optional<admin::draft_entry> draft;
	REQUIRE_NOTHROW(draft = db.find(admin::entity_kind::page, 3));
	REQUIRE(draft.has_value());
	CHECK(draft->payload.album_states == std::vector<admin::album_state>{admin::album_state{
	                                       .album = "2014", .base = {}, .photos = {photo("z", "Zed", "Zed")}}});
}

TEST_CASE("album states: keys in use, tray keys and a stripped key", "[draft_db][album]")
{
	const auto           path = test_support::unique_temp_path("draft-db-album-keys").string() + ".sqlite3";
	admin::draft_db      db{path};
	admin::draft_payload p = payload("robot");
	p.album_states         = {admin::album_state{
	          .album = "tim", .base = {photo("only.base"), photo("both")}, .photos = {photo("both"), photo("photo.9")}}};
	admin::draft_entry draft;
	draft.kind    = admin::entity_kind::robot;
	draft.payload = p;
	CHECK(admin::image_keys_of(draft) == std::set<std::string>{"both", "photo.9"});

	REQUIRE(db.save(admin::entity_kind::robot, 1, p, std::nullopt, 7, 0) == admin::draft_save::saved);
	// An album photo is a tray key only while the tray holds it.
	CHECK_FALSE(db.tray_keys_in_use().contains("photo.9"));
	{
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		other.execute("create table photo_tray (id integer primary key, photo_key text not null)");
		other.execute("insert into photo_tray (photo_key) values ('photo.9')");
		t.commit();
	}
	const auto tray_keys = db.tray_keys_in_use();
	CHECK(tray_keys.contains("photo.9"));
	CHECK_FALSE(tray_keys.contains("both"));
	CHECK(db.find(admin::entity_kind::robot, 1)->payload.album_states == p.album_states);

	const auto stripped = admin::strip_key_from_payload(admin::entity_kind::robot, p, "both");
	REQUIRE(stripped.album_states.size() == 1);
	CHECK(stripped.album_states.front().photos == std::vector{photo("photo.9")});
	CHECK(stripped.album_states.front().base == std::vector{photo("only.base")});
	// A key only a base holds (a photo the draft removed) is named, so a
	// new tray photo is never given it while its words wait there.
	CHECK(db.keys_in_use().contains("only.base"));
	CHECK(admin::keys_named_by(draft) == std::set<std::string>{"both", "only.base", "photo.9"});
}

TEST_CASE("a key only a base holds leaves every copy and draft", "[draft_db][album]")
{
	auto                 db = make_db();
	admin::draft_payload p  = payload("robot");
	p.album_states          = {admin::album_state{
	           .album = "tim", .base = {photo("gone", "", "Names a student"), photo("kept")}, .photos = {photo("kept")}}};
	REQUIRE(db.save(admin::entity_kind::robot, 1, p, std::nullopt, 7, 0) == admin::draft_save::saved);
	REQUIRE(test_support::put_copy(db, 7, admin::entity_kind::robot, 1, p));
	admin::draft_payload other = payload("other robot");
	other.album_states         = {admin::album_state{.album = "x", .base = {photo("x1")}, .photos = {}}};
	REQUIRE(db.save(admin::entity_kind::robot, 2, other, std::nullopt, 7, 0) == admin::draft_save::saved);
	const auto version = db.find(admin::entity_kind::robot, 1)->version;

	REQUIRE(db.strip_key_from_unsaved("gone"));
	REQUIRE(db.strip_key_from_drafts("gone"));

	const auto copy = db.find_unsaved(7, admin::entity_kind::robot, 1);
	REQUIRE(copy.has_value());
	CHECK(copy->photo_removed);
	CHECK(copy->payload.album_states.front().base == std::vector{photo("kept")});
	const auto draft = db.find(admin::entity_kind::robot, 1);
	REQUIRE(draft.has_value());
	CHECK(draft->payload.album_states.front().base == std::vector{photo("kept")});
	CHECK(draft->version == version);
	CHECK(db.find(admin::entity_kind::robot, 2)->payload == other);
	CHECK_FALSE(db.keys_in_use().contains("gone"));
}

// ── Submissions and the sent-back state ─────────────────────────────────────

namespace
{
	admin::submission_record record_of(const std::string& live, long long submitter)
	{
		return admin::submission_record{.live = payload(live), .submitter = submitter};
	}
} // namespace

TEST_CASE("draft_db: a save with a record keeps submission 1, the next 2, each as saved", "[draft_db][submission]")
{
	auto db = make_db();
	CHECK(db.submissions(admin::entity_kind::robot, 4).empty());

	REQUIRE(db.save(admin::entity_kind::robot, 4, payload("first", {{"robot-hero", "photo.1", "a", "", "", true}}),
	                std::nullopt, 7, 0, {}, record_of("live one", 7)) == admin::draft_save::saved);
	REQUIRE(db.save(admin::entity_kind::robot, 4, payload("second"), 1, 9, 0, {}, record_of("live two", 9)) ==
	        admin::draft_save::saved);

	const auto all = db.submissions(admin::entity_kind::robot, 4);
	REQUIRE(all.size() == 2);
	CHECK(all[0].number == 1);
	CHECK(all[1].number == 2);
	CHECK(all[0].id != all[1].id);

	const auto first = db.find_submission(admin::entity_kind::robot, 4, 1);
	REQUIRE(first.has_value());
	CHECK(first->kind == admin::entity_kind::robot);
	CHECK(first->entity_id == 4);
	CHECK(first->submitted == payload("first", {{"robot-hero", "photo.1", "a", "", "", true}}));
	CHECK(first->live == payload("live one"));
	CHECK(first->submitted_by == 7);
	CHECK(first->submitted_at.isValid());

	const auto second = db.find_submission(admin::entity_kind::robot, 4, 2);
	REQUIRE(second.has_value());
	CHECK(second->submitted == payload("second"));
	CHECK(second->live == payload("live two"));
	CHECK(second->submitted_by == 9);

	CHECK_FALSE(db.find_submission(admin::entity_kind::robot, 4, 3).has_value());
	// Numbered per item.
	CHECK_FALSE(db.find_submission(admin::entity_kind::sponsor, 4, 1).has_value());
	REQUIRE(db.save(admin::entity_kind::sponsor, 4, payload("s"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);
	CHECK(db.find_submission(admin::entity_kind::sponsor, 4, 1).has_value());
}

TEST_CASE("draft_db: the latest submission, and its number and submitter alone, read only the item's last",
          "[draft_db][submission]")
{
	auto db = make_db();
	CHECK_FALSE(db.latest_submission(admin::entity_kind::robot, 4).has_value());
	CHECK_FALSE(db.latest_submission_info(admin::entity_kind::robot, 4).has_value());

	REQUIRE(db.save(admin::entity_kind::robot, 4, payload("first"), std::nullopt, 7, 0, {}, record_of("l1", 7)) ==
	        admin::draft_save::saved);
	REQUIRE(db.save(admin::entity_kind::robot, 4, payload("second"), 1, 9, 0, {}, record_of("l2", 9)) ==
	        admin::draft_save::saved);
	REQUIRE(db.save(admin::entity_kind::robot, 4, payload("third"), 2, 11, 0, {}, record_of("l3", 11)) ==
	        admin::draft_save::saved);
	// Another item's submissions are not this one's.
	REQUIRE(db.save(admin::entity_kind::robot, 5, payload("other"), std::nullopt, 7, 0, {}, record_of("o", 7)) ==
	        admin::draft_save::saved);
	REQUIRE(db.save(admin::entity_kind::sponsor, 4, payload("s"), std::nullopt, 7, 0, {}, record_of("s", 7)) ==
	        admin::draft_save::saved);

	const auto latest = db.latest_submission(admin::entity_kind::robot, 4);
	REQUIRE(latest.has_value());
	CHECK(latest->number == 3);
	CHECK(latest->submitted == payload("third"));
	CHECK(latest->live == payload("l3"));
	CHECK(latest->submitted_by == 11);
	CHECK(latest->kind == admin::entity_kind::robot);
	CHECK(latest->entity_id == 4);

	const auto info = db.latest_submission_info(admin::entity_kind::robot, 4);
	REQUIRE(info.has_value());
	CHECK(info->number == 3);
	CHECK(info->submitted_by == 11);
	CHECK(info->submitted_at == latest->submitted_at);

	CHECK(db.latest_submission_info(admin::entity_kind::robot, 5)->number == 1);
	CHECK(db.latest_submission_info(admin::entity_kind::sponsor, 4)->submitted_by == 7);
	CHECK_FALSE(db.latest_submission_info(admin::entity_kind::event, 4).has_value());
}

TEST_CASE("draft_db: a refused save, and a save without a record, keep no submission", "[draft_db][submission]")
{
	auto db = make_db();
	REQUIRE(db.save(admin::entity_kind::page, 1, payload("plain"), std::nullopt, 7, 0) == admin::draft_save::saved);
	CHECK(db.submissions(admin::entity_kind::page, 1).empty());
	// Stale: nothing written, no submission.
	CHECK(db.save(admin::entity_kind::page, 1, payload("late"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
	      admin::draft_save::stale);
	CHECK(db.save(admin::entity_kind::page, 1, payload("late"), 5, 7, 0, {}, record_of("l", 7)) ==
	      admin::draft_save::stale);
	CHECK(db.submissions(admin::entity_kind::page, 1).empty());
}

TEST_CASE("draft_db: sent back is set on a draft, kept by a plain save, cleared by a submission",
          "[draft_db][submission]")
{
	auto db = make_db();
	CHECK(db.set_sent_back(admin::entity_kind::event, 2, 5, 1) == admin::sent_back_write::no_draft);
	CHECK_FALSE(db.sent_back_of(admin::entity_kind::event, 2).has_value());

	REQUIRE(db.save(admin::entity_kind::event, 2, payload("e"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);
	REQUIRE(db.set_sent_back(admin::entity_kind::event, 2, 5, 1) == admin::sent_back_write::marked);
	const auto back = db.sent_back_of(admin::entity_kind::event, 2);
	REQUIRE(back.has_value());
	CHECK(back->by == 5);
	CHECK(back->at.isValid());
	// Sending back again moves it to the newer sender.
	REQUIRE(db.set_sent_back(admin::entity_kind::event, 2, 6, 1) == admin::sent_back_write::marked);
	CHECK(db.sent_back_of(admin::entity_kind::event, 2)->by == 6);
	CHECK_FALSE(db.sent_back_of(admin::entity_kind::event, 3).has_value());

	// A save that is not a Submit (no record) keeps it.
	REQUIRE(db.save(admin::entity_kind::event, 2, payload("e2"), 1, 7, 0) == admin::draft_save::saved);
	CHECK(db.sent_back_of(admin::entity_kind::event, 2).has_value());
	// A refused Submit keeps it.
	CHECK(db.save(admin::entity_kind::event, 2, payload("e3"), 1, 7, 0, {}, record_of("l", 7)) ==
	      admin::draft_save::stale);
	CHECK(db.sent_back_of(admin::entity_kind::event, 2).has_value());
	// The next Submit clears it.
	REQUIRE(db.save(admin::entity_kind::event, 2, payload("e3"), 2, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);
	CHECK_FALSE(db.sent_back_of(admin::entity_kind::event, 2).has_value());
}

TEST_CASE("draft_db: a discard clears sent back and keeps the submissions", "[draft_db][submission]")
{
	auto db = make_db();
	REQUIRE(db.save(admin::entity_kind::page, 8, payload("p"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);
	REQUIRE(db.set_sent_back(admin::entity_kind::page, 8, 5, 1) == admin::sent_back_write::marked);
	// A discard of another version deletes nothing and keeps it.
	CHECK_FALSE(db.discard(admin::entity_kind::page, 8, 9));
	CHECK(db.sent_back_of(admin::entity_kind::page, 8).has_value());

	REQUIRE(db.discard(admin::entity_kind::page, 8));
	CHECK_FALSE(db.sent_back_of(admin::entity_kind::page, 8).has_value());
	REQUIRE(db.submissions(admin::entity_kind::page, 8).size() == 1);
	CHECK(db.find_submission(admin::entity_kind::page, 8, 1)->submitted == payload("p"));
	// A new draft's first Submit numbers on.
	REQUIRE(db.save(admin::entity_kind::page, 8, payload("again"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);
	CHECK(db.find_submission(admin::entity_kind::page, 8, 2)->submitted == payload("again"));
}

TEST_CASE("draft_db: a deleted image's key leaves both payloads of every submission", "[draft_db][submission]")
{
	auto                 db        = make_db();
	admin::draft_payload submitted = payload("robot", {{"robot-hero", "photo.x", "Names a student", "", "", false},
	                                                   {"robot-hero", "kept", "", "", "", true}});
	submitted.album_states         = {
    admin::album_state{.album = "tim", .base = {photo("photo.x")}, .photos = {photo("photo.x"), photo("kept")}}};
	admin::draft_payload live = payload("live robot", {{"robot-hero", "photo.x", "Names a student", "", "", false}});
	live.album_states         = {
    admin::album_state{.album = "tim", .base = {photo("photo.x")}, .photos = {photo("photo.x")}}};
	REQUIRE(db.save(admin::entity_kind::robot, 1, submitted, std::nullopt, 7, 0, {},
	                admin::submission_record{.live = live, .submitter = 7}) == admin::draft_save::saved);
	// The draft moves on, so only the submission still names it.
	REQUIRE(db.save(admin::entity_kind::robot, 1, payload("robot"), 1, 7, 0) == admin::draft_save::saved);

	REQUIRE(db.strip_key_from_drafts("photo.x"));

	const auto kept = db.find_submission(admin::entity_kind::robot, 1, 1);
	REQUIRE(kept.has_value());
	CHECK(kept->submitted == admin::strip_key_from_payload(admin::entity_kind::robot, submitted, "photo.x"));
	CHECK(kept->live == admin::strip_key_from_payload(admin::entity_kind::robot, live, "photo.x"));
	REQUIRE(kept->submitted.placements.size() == 1);
	CHECK(kept->submitted.placements.front().key == "kept");
	CHECK(kept->live.placements.empty());
	CHECK(kept->submitted.album_states.front().photos == std::vector{photo("kept")});
	CHECK(kept->live.album_states.front().base.empty());
}

TEST_CASE("draft_db: a key only a submission names is not in use", "[draft_db][submission]")
{
	auto db = make_db();
	REQUIRE(
	  db.save(admin::entity_kind::robot, 1, payload("robot", {{"robot-hero", "photo.old", "a", "", "", true}}),
	          std::nullopt, 7, 0, {},
	          admin::submission_record{.live = payload("live", {{"robot-hero", "photo.live", "a", "", "", true}}),
	                                   .submitter = 7}) == admin::draft_save::saved);
	REQUIRE(db.save(admin::entity_kind::robot, 1, payload("robot"), 1, 7, 0) == admin::draft_save::saved);
	REQUIRE(db.find_submission(admin::entity_kind::robot, 1, 1).has_value());

	CHECK(db.keys_in_use().empty());
	CHECK(db.tray_keys_in_use().empty());
	for(const auto& draft: db.all())
	{
		CHECK(admin::image_keys_of(draft).empty());
		CHECK(admin::keys_named_by(draft).empty());
	}
}

TEST_CASE("draft_db: forget_item takes an item's submissions and sent-back row, no other's",
          "[draft_db][submission]")
{
	auto db = make_db();
	for(const long long id: {1LL, 2LL})
	{
		REQUIRE(db.save(admin::entity_kind::sponsor, id, payload("s"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
		        admin::draft_save::saved);
		REQUIRE(db.set_sent_back(admin::entity_kind::sponsor, id, 5, 1) == admin::sent_back_write::marked);
	}
	REQUIRE(db.save(admin::entity_kind::page, 1, payload("p"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);

	CHECK(db.forget_item(admin::entity_kind::sponsor, 1));

	CHECK(db.submissions(admin::entity_kind::sponsor, 1).empty());
	CHECK_FALSE(db.sent_back_of(admin::entity_kind::sponsor, 1).has_value());
	CHECK(db.submissions(admin::entity_kind::sponsor, 2).size() == 1);
	CHECK(db.sent_back_of(admin::entity_kind::sponsor, 2).has_value());
	CHECK(db.submissions(admin::entity_kind::page, 1).size() == 1);
	// Nothing to forget is not a failure.
	CHECK(db.forget_item(admin::entity_kind::event, 99));
}

TEST_CASE("draft_db: two Submits of one draft at the same version: one saved, one refused, one submission added",
          "[draft_db][submission]")
{
	const auto      path = test_support::unique_temp_path("draft-db-double-submit").string() + ".sqlite3";
	admin::draft_db db{path};
	REQUIRE(db.save(admin::entity_kind::robot, 4, payload("first"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);

	// Two sessions, each on its own thread and connection, press Submit over
	// version 1 at once. The threads only record; Catch2 asserts after.
	std::array<admin::draft_save, 2> results{admin::draft_save::failed, admin::draft_save::failed};
	std::latch                       ready{2};
	const auto                       submit = [&](int i) {
    ready.arrive_and_wait();
    results[static_cast<std::size_t>(i)] =
      db.save(admin::entity_kind::robot, 4, payload("mine " + std::to_string(i)), 1, 8 + i, 0, {},
		                                record_of("l" + std::to_string(i), 8 + i));
	};
	std::thread a{submit, 0};
	std::thread b{submit, 1};
	a.join();
	b.join();

	CHECK(std::ranges::count(results, admin::draft_save::saved) == 1);
	CHECK(std::ranges::count(results, admin::draft_save::stale) == 1);
	const auto subs = db.submissions(admin::entity_kind::robot, 4);
	REQUIRE(subs.size() == 2);
	CHECK(subs[1].number == 2);
	const auto draft = db.find(admin::entity_kind::robot, 4);
	REQUIRE(draft.has_value());
	CHECK(draft->version == 2);
	// The submission kept is the winner's.
	CHECK(subs[1].submitted == draft->payload);
	CHECK(subs[1].submitted_by == draft->saved_by);
}

TEST_CASE("draft_db: a takedown whose write rolls back leaves every submission as it was",
          "[draft_db][submission]")
{
	const auto      path = test_support::unique_temp_path("draft-db-strip-rollback").string() + ".sqlite3";
	admin::draft_db db{path};
	const auto      naming = payload("robot", {{"robot-hero", "photo.x", "Names a student", "", "", false}});
	for(const long long id: {1LL, 2LL})
	{
		REQUIRE(db.save(admin::entity_kind::robot, id, naming, std::nullopt, 7, 0, {},
		                admin::submission_record{.live = naming, .submitter = 7}) == admin::draft_save::saved);
		REQUIRE(db.save(admin::entity_kind::robot, id, payload("robot"), 1, 7, 0) == admin::draft_save::saved);
	}
	{
		// The second item's update is refused by the database, after the
		// first item's has been written.
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		other.execute("create trigger refuse_second before update on draft_submission when old.entity_id = 2 "
		              "begin select raise(abort, 'refused'); end");
		t.commit();
	}

	CHECK_FALSE(db.strip_key_from_drafts("photo.x"));

	for(const long long id: {1LL, 2LL})
	{
		const auto kept = db.find_submission(admin::entity_kind::robot, id, 1);
		REQUIRE(kept.has_value());
		CHECK(kept->submitted == naming);
		CHECK(kept->live == naming);
	}
}

TEST_CASE("draft_db: a takedown finds a key with characters JSON may escape", "[draft_db][submission]")
{
	auto       db     = make_db();
	const auto naming = payload("robot", {{"robot-hero", "odd/key\"x", "a", "", "", false}});
	REQUIRE(db.save(admin::entity_kind::robot, 1, naming, std::nullopt, 7, 0, {},
	                admin::submission_record{.live = payload("live"), .submitter = 7}) == admin::draft_save::saved);
	REQUIRE(db.save(admin::entity_kind::robot, 1, payload("robot"), 1, 7, 0) == admin::draft_save::saved);

	REQUIRE(db.strip_key_from_drafts("odd/key\"x"));

	const auto kept = db.find_submission(admin::entity_kind::robot, 1, 1);
	REQUIRE(kept.has_value());
	CHECK(kept->submitted.placements.empty());
	CHECK(kept->live == payload("live"));
}

TEST_CASE("draft_db: sent back is written only over the draft version the coach read, at the time given",
          "[draft_db][submission]")
{
	auto db = make_db();
	CHECK(db.set_sent_back(admin::entity_kind::page, 2, 5, 1) == admin::sent_back_write::no_draft);
	REQUIRE(db.save(admin::entity_kind::page, 2, payload("p"), std::nullopt, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);
	REQUIRE(db.save(admin::entity_kind::page, 2, payload("p2"), 1, 7, 0, {}, record_of("l", 7)) ==
	        admin::draft_save::saved);

	// The coach read version 1; the draft is at 2 now.
	CHECK(db.set_sent_back(admin::entity_kind::page, 2, 5, 1) == admin::sent_back_write::changed);
	CHECK_FALSE(db.sent_back_of(admin::entity_kind::page, 2).has_value());

	REQUIRE(db.set_sent_back(admin::entity_kind::page, 2, 5, 2) == admin::sent_back_write::marked);
	const auto first = db.sent_back_of(admin::entity_kind::page, 2);
	REQUIRE(first.has_value());

	// Put back as it was: the original sender and time.
	const auto then = Wt::WDateTime::currentDateTime().addDays(-3);
	REQUIRE(db.set_sent_back(admin::entity_kind::page, 2, 9, 2, then) == admin::sent_back_write::marked);
	const auto back = db.sent_back_of(admin::entity_kind::page, 2);
	REQUIRE(back.has_value());
	CHECK(back->by == 9);
	CHECK(back->at.toTime_t() == then.toTime_t());
}
