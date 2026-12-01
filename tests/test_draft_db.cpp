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
