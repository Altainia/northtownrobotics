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

TEST_CASE("a member with no preferences row has no digest", "[watch]")
{
	// The default every existing account lands on after the migration.
	temp_db        file{"tasks-watch-prefs-digest-default"};
	tasks::task_db db{file.path()};

	CHECK(db.prefs_for(77).digest_at_minutes == -1);
}

TEST_CASE("a digest time round-trips", "[watch]")
{
	temp_db        file{"tasks-watch-prefs-digest-roundtrip"};
	tasks::task_db db{file.path()};

	tasks::user_prefs_entry next;
	next.digest_at_minutes = 8 * 60;
	db.set_prefs(77, next);
	CHECK(db.prefs_for(77).digest_at_minutes == 480);
}

TEST_CASE("a digest time off the quarter hour is forced onto it", "[watch]")
{
	// 7:03 would never fire: the tick lands on :00/:15/:30/:45 and is_due
	// compares against an exact instant.
	temp_db        file{"tasks-watch-prefs-digest-round"};
	tasks::task_db db{file.path()};

	tasks::user_prefs_entry next;
	next.digest_at_minutes = 7 * 60 + 3;
	db.set_prefs(77, next);
	CHECK(db.prefs_for(77).digest_at_minutes == 7 * 60);
}

TEST_CASE("an out-of-range digest time is clamped, not stored", "[watch]")
{
	temp_db        file{"tasks-watch-prefs-digest-clamp"};
	tasks::task_db db{file.path()};

	tasks::user_prefs_entry next;
	next.digest_at_minutes = 99999;
	db.set_prefs(77, next);
	CHECK(db.prefs_for(77).digest_at_minutes == 1425);
}

TEST_CASE("a negative digest time that is not the sentinel is still off, not midnight",
          "[watch]")
{
	// std::clamp's lower bound of 0 would otherwise turn any negative
	// value other than the exact -1 sentinel into 0 -- midnight -- which
	// silently turns the digest ON for a member who never opted in. Most
	// members here are minors; the failure direction matters more than the
	// exact number. -5 is arbitrary; the point is "not -1, but negative"
	// must still mean off.
	temp_db        file{"tasks-watch-prefs-digest-negative"};
	tasks::task_db db{file.path()};

	tasks::user_prefs_entry next;
	next.digest_at_minutes = -5;
	db.set_prefs(77, next);
	CHECK(db.prefs_for(77).digest_at_minutes == -1);
}

TEST_CASE("the sentinel itself still round-trips as off", "[watch]")
{
	temp_db        file{"tasks-watch-prefs-digest-sentinel"};
	tasks::task_db db{file.path()};

	tasks::user_prefs_entry next;
	next.digest_at_minutes = -1;
	db.set_prefs(77, next);
	CHECK(db.prefs_for(77).digest_at_minutes == -1);
}

TEST_CASE("setting a digest time leaves the watch preferences alone", "[watch]")
{
	// set_prefs writes the whole row, so a panel that saves one field must
	// not silently reset the other two.
	temp_db        file{"tasks-watch-prefs-digest-preserve"};
	tasks::task_db db{file.path()};

	tasks::user_prefs_entry first;
	first.watch_on_assign = false;
	first.watch_on_create = false;
	db.set_prefs(77, first);

	auto next = db.prefs_for(77);
	next.digest_at_minutes = 18 * 60;
	db.set_prefs(77, next);

	const auto after = db.prefs_for(77);
	CHECK(after.digest_at_minutes == 1080);
	CHECK_FALSE(after.watch_on_assign);
	CHECK_FALSE(after.watch_on_create);
}

TEST_CASE("the composite unique indexes on task_watch, task_user_prefs and task_notification "
          "are real database constraints, not just set_watching/set_prefs's check-then-insert "
          "or notify_locked's insert-or-ignore",
          "[watch]")
{
	// Each session owns its own connection (northtown_app holds one
	// task_db per session), so two sessions racing set_watching or
	// set_prefs can each read "absent" and both insert --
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
		db.set_watching(99, task_id, true);
		db.set_prefs(99, tasks::user_prefs_entry{true, true});
		REQUIRE(db.post_comment(task_id, 7, "one", {}) != 0); // 99's commented row
	}

	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
	session.mapClass<tasks::task_watch_record>("task_watch");
	session.mapClass<tasks::task_notification_record>("task_notification");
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
		// The same source and kind for the same member a second time:
		// idx_task_notification_source.
		Wt::Dbo::Transaction t{session};
		const auto comment_id =
		  session.query<long long>("select comment_id from task_notification where user_id = 99")
		    .resultValue();
		auto dup        = std::make_unique<tasks::task_notification_record>();
		dup->user_id    = 99;
		dup->task_id    = task_id;
		dup->actor_id   = 7;
		dup->kind       = "commented";
		dup->comment_id = comment_id;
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
