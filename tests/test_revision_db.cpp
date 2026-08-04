#include <catch2/catch_test_macros.hpp>

#include <string>

#include "admin/revision_db.hpp"

TEST_CASE("revision numbers increase per entity, independently")
{
	admin::revision_db db{":memory:"};

	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Edited FRC");
	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Edited FRC again");
	db.record(admin::entity_kind::page, 2, R"({"page":{}})", 10, "Edited Media");

	const auto page_one = db.history_for(admin::entity_kind::page, 1);
	REQUIRE(page_one.size() == 2);
	// Newest first: the history screen's first row is the current state, and
	// a coach scanning for "what did I just break" reads downward.
	CHECK(page_one[0].revision_no == 2);
	CHECK(page_one[1].revision_no == 1);

	const auto page_two = db.history_for(admin::entity_kind::page, 2);
	REQUIRE(page_two.size() == 1);
	// Per-entity, not global: a page edited once is at revision 1 however
	// busy the rest of the site has been.
	CHECK(page_two[0].revision_no == 1);
}

TEST_CASE("the same entity id in two kinds keeps separate histories")
{
	admin::revision_db db{":memory:"};

	// Ids are per-table, so page 1 and robot 1 both exist and are unrelated.
	// A history keyed on the id alone would interleave them and offer a
	// revert that restored a robot's JSON into a page.
	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Page edit");
	db.record(admin::entity_kind::robot, 1, R"({"robot":{}})", 10, "Robot edit");

	CHECK(db.history_for(admin::entity_kind::page, 1).size() == 1);
	CHECK(db.history_for(admin::entity_kind::robot, 1).size() == 1);
	CHECK(db.history_for(admin::entity_kind::page, 1)[0].summary == "Page edit");
}

TEST_CASE("a revision retains its snapshot, actor and summary verbatim")
{
	admin::revision_db db{":memory:"};

	const std::string snapshot = R"({"page":{"slug":"frc","title":"FRC"},"sections":[]})";
	const auto        id       = db.record(admin::entity_kind::page, 4, snapshot, 42, "Changed the title");

	const auto found = db.find_revision(id);
	REQUIRE(found.has_value());
	CHECK(found->kind == admin::entity_kind::page);
	CHECK(found->entity_id == 4);
	CHECK(found->snapshot_json == snapshot);
	// Actors are ids, never names, matching auth_event: a removed account
	// leaves revisions that say what happened without saying who it was.
	CHECK(found->actor_id == 42);
	CHECK(found->summary == "Changed the title");
	CHECK(found->created_at.isValid());
}

TEST_CASE("recent spans every kind, newest first")
{
	admin::revision_db db{":memory:"};

	db.record(admin::entity_kind::page, 1, "{}", 1, "One");
	db.record(admin::entity_kind::robot, 1, "{}", 1, "Two");
	db.record(admin::entity_kind::sponsor, 1, "{}", 1, "Three");
	db.record(admin::entity_kind::event, 1, "{}", 1, "Four");

	const auto recent = db.recent(3);
	REQUIRE(recent.size() == 3);
	CHECK(recent[0].summary == "Four");
	CHECK(recent[1].summary == "Three");
	CHECK(recent[2].summary == "Two");
}

TEST_CASE("history for an entity with no revisions is empty, not an error")
{
	admin::revision_db db{":memory:"};
	CHECK(db.history_for(admin::entity_kind::page, 999).empty());
	CHECK_FALSE(db.find_revision(999).has_value());
}

TEST_CASE("the revision domain is stamped at the migrator baseline")
{
	admin::revision_db db{":memory:"};
	// Same contract as every other domain: createTables() on a fresh
	// database, then the baseline stamp, so a later migration has somewhere
	// to start from. A domain left at 0 silently re-runs migration 1.
	CHECK(db.schema_version() == db::migrator::baseline_version);
}
