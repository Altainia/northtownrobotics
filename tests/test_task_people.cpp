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
	temp_db        auth_file{"tasks-remove-auth"};
	temp_db        task_file{"tasks-remove-tasks"};
	auth::user_db  users{auth_file.path()};
	tasks::task_db db{task_file.path()};

	users.set_assignment_purge_hook([&db](long long user_id) {
		db.purge_assignments_for_user(user_id);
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
