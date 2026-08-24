// test_task_watch — the three-state watch row. The middle column of the
// design: without a stored negative, an opt-out has nowhere to live and the
// next auto-watch silently re-subscribes the person who just left.
#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("an absent row is not watching, and is not an opt-out", "[watch]")
{
	temp_db        file{"tasks-watch-absent"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 7);

	const auto state = db.watch_for(99, id);
	CHECK(state.value == tasks::watch_state::kind::absent);
	CHECK_FALSE(state.watching());
}

TEST_CASE("creating a task watches it, when the preference allows", "[watch]")
{
	temp_db        file{"tasks-watch-create"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	CHECK(db.watch_for(7, id).watching());

	// Turned off, the next creation does not.
	db.set_prefs(7, tasks::user_prefs_entry{true, false});
	const auto second = db.create_task(minimal_task("Intake"), 7);
	CHECK_FALSE(db.watch_for(7, second).watching());
}

TEST_CASE("being assigned watches the task, when the preference allows", "[watch]")
{
	temp_db        file{"tasks-watch-assign"};
	tasks::task_db db{file.path()};

	tasks::create_fields f = minimal_task("Chassis mount");
	f.assignee_ids         = {42};
	const auto id          = db.create_task(f, 7);
	CHECK(db.watch_for(42, id).watching());

	db.set_prefs(55, tasks::user_prefs_entry{false, true});
	const auto loaded = db.find_task(id);
	tasks::update_fields fields;
	fields.title        = loaded->title;
	fields.description  = loaded->description;
	fields.type_id      = loaded->type_id;
	fields.assignee_ids = {42, 55};
	REQUIRE(db.update_task(id, fields, loaded->version, 7).has_value());

	CHECK_FALSE(db.watch_for(55, id).watching());
}

TEST_CASE("un-assignment does not unwatch", "[watch]")
{
	// Caring how a task lands outlives being the person doing it.
	temp_db        file{"tasks-watch-unassign"};
	tasks::task_db db{file.path()};

	tasks::create_fields f = minimal_task("Chassis mount");
	f.assignee_ids         = {42};
	const auto id          = db.create_task(f, 7);
	REQUIRE(db.watch_for(42, id).watching());

	const auto loaded = db.find_task(id);
	tasks::update_fields fields;
	fields.title        = loaded->title;
	fields.description  = loaded->description;
	fields.type_id      = loaded->type_id;
	fields.assignee_ids = {};
	REQUIRE(db.update_task(id, fields, loaded->version, 7).has_value());

	CHECK(db.watch_for(42, id).watching());
}

TEST_CASE("an explicit unwatch survives ordinary activity", "[watch]")
{
	// THE test. If unwatch merely deleted the row, re-assignment would
	// silently re-subscribe someone who deliberately opted out.
	temp_db        file{"tasks-watch-sticky"};
	tasks::task_db db{file.path()};

	tasks::create_fields f = minimal_task("Chassis mount");
	f.assignee_ids         = {42};
	const auto id          = db.create_task(f, 7);
	REQUIRE(db.watch_for(42, id).watching());

	db.set_watching(42, id, false);
	REQUIRE(db.watch_for(42, id).value == tasks::watch_state::kind::explicitly_off);

	// Re-assignment: an auto-watch trigger that must NOT overturn it.
	db.consider_auto_watch(42, id, /*on_create=*/false);
	CHECK_FALSE(db.watch_for(42, id).watching());

	// Someone else's comment: also must not.
	REQUIRE(db.post_comment(id, 9, "moving this along", {}) != 0);
	CHECK_FALSE(db.watch_for(42, id).watching());
}

TEST_CASE("re-engagement overturns an explicit unwatch", "[watch]")
{
	// The other half. A test asserting only stickiness passes against an
	// implementation where nothing can ever re-watch — which would make a
	// mention a control that silently does nothing.
	temp_db        file{"tasks-watch-reengage"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 7);

	db.set_watching(42, id, false);
	REQUIRE(db.watch_for(42, id).value == tasks::watch_state::kind::explicitly_off);

	db.engage_watch(42, id);
	CHECK(db.watch_for(42, id).watching());
}

TEST_CASE("watchers_of lists only the watching", "[watch]")
{
	temp_db        file{"tasks-watch-list"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 7);

	db.set_watching(9, id, true);
	db.set_watching(11, id, true);
	db.set_watching(13, id, false);

	auto watchers = db.watchers_of(id);
	std::sort(watchers.begin(), watchers.end());
	// 7 created it and so watches by default.
	CHECK(watchers == std::vector<long long>{7, 9, 11});
}

TEST_CASE("preferences default to on and round-trip", "[watch]")
{
	temp_db        file{"tasks-watch-prefs"};
	tasks::task_db db{file.path()};

	const auto initial = db.prefs_for(77);
	CHECK(initial.watch_on_assign);
	CHECK(initial.watch_on_create);

	db.set_prefs(77, tasks::user_prefs_entry{false, true});
	const auto after = db.prefs_for(77);
	CHECK_FALSE(after.watch_on_assign);
	CHECK(after.watch_on_create);

	// Written twice: still one row, not two.
	db.set_prefs(77, tasks::user_prefs_entry{true, false});
	CHECK(db.prefs_for(77).watch_on_assign);
	CHECK_FALSE(db.prefs_for(77).watch_on_create);
}

TEST_CASE("the composite unique indexes on task_watch, task_read_mark and task_user_prefs "
          "are real database constraints, not just set_watching_seeded/set_prefs/mark_read's "
          "own check-then-insert",
          "[watch]")
{
	// Each session owns its own connection (northtown_app holds one
	// task_db per session), so two sessions racing set_watching_seeded,
	// set_prefs or mark_read can each read "absent" and both insert --
	// unless the schema itself refuses the second row. Proven the same
	// way test_user_db.cpp's "username uniqueness is enforced at the
	// database layer" proves idx_auth_user_username: a SECOND, independent
	// Wt::Dbo::Session against the same file, bypassing task_db's own
	// application-level check entirely, so only the index stands in the
	// way of the duplicate insert.
	temp_db        file{"tasks-watch-unique-indexes"};
	long long      task_id{0};
	{
		tasks::task_db db{file.path()};
		task_id = db.create_task(minimal_task("Chassis mount"), 7);
		db.set_watching(99, task_id, true); // seeds task_watch AND task_read_mark
		db.set_prefs(99, tasks::user_prefs_entry{true, true});
	}

	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
	session.mapClass<tasks::task_watch_record>("task_watch");
	session.mapClass<tasks::task_read_mark_record>("task_read_mark");
	session.mapClass<tasks::task_user_prefs_record>("task_user_prefs");

	{
		Wt::Dbo::Transaction t{session};
		auto                 dup     = std::make_unique<tasks::task_watch_record>();
		dup->user_id                 = 99;
		dup->task_id                 = task_id;
		dup->is_watching              = false;
		session.add(std::move(dup));
		CHECK_THROWS_AS(session.flush(), Wt::Dbo::Exception);
	}

	{
		Wt::Dbo::Transaction t{session};
		auto                 dup     = std::make_unique<tasks::task_read_mark_record>();
		dup->user_id                 = 99;
		dup->task_id                 = task_id;
		session.add(std::move(dup));
		CHECK_THROWS_AS(session.flush(), Wt::Dbo::Exception);
	}

	{
		Wt::Dbo::Transaction t{session};
		auto                 dup = std::make_unique<tasks::task_user_prefs_record>();
		dup->user_id             = 99;
		session.add(std::move(dup));
		CHECK_THROWS_AS(session.flush(), Wt::Dbo::Exception);
	}
}
