#include <catch2/catch_test_macros.hpp>

#include "auth/user_db.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("a task type round-trips and can be renamed and deleted")
{
	temp_db        file{"tasks-types"};
	tasks::task_db db{file.path()};

	const auto id = db.create_type("Mechanical", "#c8102e");
	REQUIRE(id > 0);

	auto types = db.list_types();
	REQUIRE(types.size() == 1);
	CHECK(types.front().name == "Mechanical");
	CHECK(types.front().color == "#c8102e");

	REQUIRE(db.update_type(id, "Mech", "#000080"));
	CHECK(db.list_types().front().name == "Mech");

	REQUIRE(db.delete_type(id));
	CHECK(db.list_types().empty());
}

TEST_CASE("deleting a type leaves its tasks readable, untyped")
{
	temp_db        file{"tasks-type-delete"};
	tasks::task_db db{file.path()};

	const auto type_id = db.create_type("Outreach", "#006400");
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
	users.set_assignment_purge_hook([](long long user_id, Wt::Dbo::Session& session) {
		tasks::purge_assignments_on(session, user_id);
	});

	const auto admin = users.create_user("coach", "Coach", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto student = users.create_user("student", "Student", auth::role::student, admin->user_id);
	REQUIRE(student.has_value());

	auto fields         = minimal_task("Cut the polycarb");
	fields.assignee_ids = {student->user_id};
	const auto task_id  = db.create_task(fields, admin->user_id);

	REQUIRE(users.remove_user(student->user_id, admin->user_id) == auth::admin_error::none);

	CHECK(db.find_task(task_id)->assignee_ids.empty());
}
