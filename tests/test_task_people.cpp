#include <catch2/catch_test_macros.hpp>

#include "auth/user_db.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>

namespace
{
	long long count_rows(const std::filesystem::path& path, const std::string& sql)
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{raw};
		return raw.query<long long>(sql).resultValue();
	}
} // namespace

TEST_CASE("a task type round-trips and can be renamed and deleted")
{
	temp_db        file{"tasks-types"};
	tasks::task_db db{file.path()};

	const auto created = db.create_type("Mechanical", "#c8102e");
	REQUIRE(created.has_value());
	const auto id = *created;
	REQUIRE(id > 0);

	auto types = db.list_types();
	REQUIRE(types.size() == 1);
	CHECK(types.front().name == "Mechanical");
	CHECK(types.front().color == "#c8102e");

	REQUIRE(db.update_type(id, "Mech", "#000080").has_value());
	CHECK(db.list_types().front().name == "Mech");

	REQUIRE(db.delete_type(id));
	CHECK(db.list_types().empty());
}

TEST_CASE("create_type refuses an invalid colour, an empty name, and a duplicate name")
{
	temp_db        file{"tasks-type-validation"};
	tasks::task_db db{file.path()};

	// Ruling 1: a colour that is not a plain hex literal is refused outright
	// -- this is the injection case. `;` would terminate the
	// --card-type-color / --bar-color custom-property declaration early and
	// let the rest of the string inject arbitrary CSS at the two render
	// sites (board_view.cpp, timeline_view.cpp).
	const auto bad_color = db.create_type("Mechanical", "red; background: url(evil)");
	REQUIRE_FALSE(bad_color.has_value());
	CHECK(bad_color.error() == tasks::task_type_error::invalid_color);

	// The refusals-only half of that assertion would also pass against an
	// implementation that rejects every colour, so a legitimate #rrggbb
	// must be accepted too.
	const auto good_color = db.create_type("Mechanical", "#c8102e");
	REQUIRE(good_color.has_value());

	// Ruling 3: empty/whitespace-only and duplicate (case-insensitive)
	// names are both refused.
	const auto blank_name = db.create_type("   ", "#000000");
	REQUIRE_FALSE(blank_name.has_value());
	CHECK(blank_name.error() == tasks::task_type_error::invalid_name);

	const auto duplicate_name = db.create_type("mechanical", "#000000");
	REQUIRE_FALSE(duplicate_name.has_value());
	CHECK(duplicate_name.error() == tasks::task_type_error::duplicate_name);

	// None of the refusals above wrote anything.
	CHECK(db.list_types().size() == 1);
}

TEST_CASE("update_type refuses the same way create_type does, and is not fooled by its own current name")
{
	temp_db        file{"tasks-type-update-validation"};
	tasks::task_db db{file.path()};

	const auto first  = db.create_type("Mechanical", "#c8102e");
	const auto second = db.create_type("Outreach", "#006400");
	REQUIRE(first.has_value());
	REQUIRE(second.has_value());

	// Renaming a type to its OWN current name must not be refused as a
	// duplicate of itself.
	REQUIRE(db.update_type(*first, "Mechanical", "#000080").has_value());

	// Renaming it to collide with the OTHER type is refused.
	const auto collision = db.update_type(*first, "Outreach", "#000080");
	REQUIRE_FALSE(collision.has_value());
	CHECK(collision.error() == tasks::task_type_error::duplicate_name);

	const auto injected = db.update_type(*first, "Mechanical", "#000;}body{display:none");
	REQUIRE_FALSE(injected.has_value());
	CHECK(injected.error() == tasks::task_type_error::invalid_color);

	// A blank or all-whitespace name, as create_type refuses it.
	for(const auto* const blank: {"", "   "})
	{
		const auto refused = db.update_type(*first, blank, "#000080");
		REQUIRE_FALSE(refused.has_value());
		CHECK(refused.error() == tasks::task_type_error::invalid_name);
	}

	// A type that is not there.
	const auto missing = db.update_type(*second + 1000, "Electrical", "#000080");
	REQUIRE_FALSE(missing.has_value());
	CHECK(missing.error() == tasks::task_type_error::not_found);

	// None of the refusals wrote anything.
	const auto types = db.list_types();
	REQUIRE(types.size() == 2);
	CHECK(types.front().name == "Mechanical");
	CHECK(types.front().color == "#000080");
}

TEST_CASE("deleting a type leaves its tasks readable, untyped")
{
	temp_db        file{"tasks-type-delete"};
	tasks::task_db db{file.path()};

	const auto created = db.create_type("Outreach", "#006400");
	REQUIRE(created.has_value());
	const auto type_id = *created;
	auto       fields  = minimal_task("Write the sponsor letter");
	fields.type_id     = type_id;
	const auto task_id = db.create_task(fields, 1);

	REQUIRE(db.delete_type(type_id));

	// The task must survive. A cascade here would delete work because someone
	// tidied a dropdown.
	const auto found = db.find_task(task_id);
	REQUIRE(found.has_value());
	CHECK(found->type_id == 0);
}

TEST_CASE("purging a user's assignments leaves the task and its history")
{
	temp_db        file{"tasks-purge"};
	tasks::task_db db{file.path()};

	auto fields         = minimal_task("Wire the elevator");
	fields.assignee_ids = {11, 22};
	const auto id       = db.create_task(fields, /*actor_id=*/11);

	CHECK(db.purge_assignments_for_user(11) == 1);

	const auto found = db.find_task(id);
	REQUIRE(found.has_value());
	CHECK(found->assignee_ids == std::vector<long long>{22});
}

TEST_CASE("removing an account purges its assignments through the hook")
{
	// ONE file for both, unlike every other case in this file: this is the
	// production topology, where every database class is handed the same
	// northtown.db path (src/main.cpp) and auth::user_db / tasks::task_db
	// are two SEPARATE connections to it. The isolation two different temp
	// files would give is exactly what production never has — remove_user
	// holds this connection's write lock (BEGIN IMMEDIATE) while the hook
	// runs, and a hook that purged through a second connection to the same
	// file would try to promote that connection's read lock to a write
	// lock while this one still held it, which SQLite refuses immediately
	// rather than waiting out: a deadlock, not a delay. This case is the
	// one place that would surface it.
	temp_db        file{"tasks-remove-shared"};
	auth::user_db  users{file.path()};
	tasks::task_db db{file.path()};

	// The hook runs tasks::purge_assignments_on() on the SESSION it is
	// handed — auth::user_db's own m_dbo, reached through remove_user —
	// not through `db` (a second connection). `db` above exists only to
	// create the task and, once removal is over, to read the result back.
	users.add_removal_hook([](long long user_id, Wt::Dbo::Session& session) {
		tasks::purge_assignments_on(session, user_id);
	});

	const auto admin = users.create_user("coach", "Coach", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());
	const auto student = users.create_user("student", "Student", auth::role::student, auth::actor::user(admin->user_id));
	REQUIRE(student.has_value());

	auto fields         = minimal_task("Cut the polycarb");
	fields.assignee_ids = {student->user_id};
	const auto task_id  = db.create_task(fields, admin->user_id);

	// Watching, and a stored preference row, as a member who used the board.
	db.set_watching(student->user_id, task_id, true);
	auto prefs            = db.prefs_for(student->user_id);
	prefs.watch_on_create = !prefs.watch_on_create;
	db.set_prefs(student->user_id, prefs);
	REQUIRE(std::ranges::contains(db.watchers_of(task_id), student->user_id));

	REQUIRE(users.remove_user(student->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);

	CHECK(db.find_task(task_id)->assignee_ids.empty());

	// Their watches and preferences go with them (review #16): a watch left
	// behind kept "a removed member" in Watchers and had every later event
	// write a notification row for an account that no longer exists.
	const auto watchers = db.watchers_of(task_id);
	CHECK_FALSE(std::ranges::contains(watchers, student->user_id));
	CHECK(count_rows(file.path(), "select count(*) from task_watch where user_id = " +
	                                std::to_string(student->user_id)) == 0);
	CHECK(count_rows(file.path(), "select count(*) from task_user_prefs where user_id = " +
	                                std::to_string(student->user_id)) == 0);
}

TEST_CASE("removing a user bumps every affected task's version", "[people][purge]")
{
	temp_db        file{"tasks-purge-version"};
	tasks::task_db db{file.path()};

	tasks::create_fields f = minimal_task("Chassis mount");
	f.assignee_ids         = {42};
	const auto id          = db.create_task(f, 7);

	const auto before = db.find_task(id);
	REQUIRE(before.has_value());
	REQUIRE(before->assignee_ids.size() == 1);

	// The hook runs on the CALLER's session, inside the caller's
	// transaction — reproduce that shape rather than calling the task_db
	// convenience method, because it is the shape production uses.
	{
		tasks::task_db::transaction_scope scope{db};
		tasks::purge_assignments_on(db.session_for_test(), 42);
		scope.commit();
	}

	const auto after = db.find_task(id);
	REQUIRE(after.has_value());

	SECTION("the assignment is gone")
	{
		CHECK(after->assignee_ids.empty());
	}

	SECTION("the version moved, so an open editor goes stale")
	{
		CHECK(after->version > before->version);

		// The actual defect, stated as behaviour: an editor loaded before
		// the removal must NOT be able to save and resurrect the assignment.
		tasks::update_fields resurrect;
		resurrect.title        = before->title;
		resurrect.description  = before->description;
		resurrect.type_id      = before->type_id;
		resurrect.start_date   = before->start_date;
		resurrect.end_date     = before->end_date;
		resurrect.assignee_ids = before->assignee_ids;   // still holds 42

		const auto refused = db.update_task(id, resurrect, before->version, 7);
		REQUIRE_FALSE(refused.has_value());
		CHECK(refused.error() == tasks::task_error::stale);
		CHECK(db.find_task(id)->assignee_ids.empty());
	}

	SECTION("the history says a removal happened")
	{
		const auto events = db.events_for(id);
		REQUIRE(events.size() == 2);
		CHECK(events.back().event_type == "assignee_purged");
		// actor_id 0 is "the system" — no person pressed this button on
		// this task; it fell out of an account removal elsewhere.
		CHECK(events.back().actor_id == 0);
		// If the raw-SQL timestamp format does not match what Dbo reads,
		// this is the assertion that catches it.
		CHECK(events.back().occurred_at.isValid());
	}
}

TEST_CASE("a task the removed user was not assigned to is untouched", "[people][purge]")
{
	// Without this, an implementation that bumps EVERY task's version
	// passes the test above for entirely the wrong reason.
	temp_db        file{"tasks-purge-scope"};
	tasks::task_db db{file.path()};

	tasks::create_fields mine = minimal_task("Assigned");
	mine.assignee_ids         = {42};
	const auto assigned_id    = db.create_task(mine, 7);
	const auto untouched_id   = db.create_task(minimal_task("Unrelated"), 7);

	const auto before = db.find_task(untouched_id);
	REQUIRE(before.has_value());

	{
		tasks::task_db::transaction_scope scope{db};
		tasks::purge_assignments_on(db.session_for_test(), 42);
		scope.commit();
	}

	CHECK(db.find_task(untouched_id)->version == before->version);
	CHECK(db.events_for(untouched_id).size() == 1);   // "created" only
	CHECK(db.find_task(assigned_id)->assignee_ids.empty());
}
