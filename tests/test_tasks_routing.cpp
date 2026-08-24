#include <catch2/catch_test_macros.hpp>

#include <string>

#include "paths.hpp"
#include "tasks/tasks_routes.hpp"

TEST_CASE("named screens resolve exactly")
{
	REQUIRE(tasks::find_screen("/tasks") != nullptr);
	CHECK(tasks::find_screen("/tasks")->id == tasks::screen::board);

	REQUIRE(tasks::find_screen("/tasks/timeline") != nullptr);
	CHECK(tasks::find_screen("/tasks/timeline")->id == tasks::screen::timeline);

	REQUIRE(tasks::find_screen("/tasks/notifications") != nullptr);
	CHECK(tasks::find_screen("/tasks/notifications")->id == tasks::screen::notifications);

	REQUIRE(tasks::find_screen("/tasks/archive") != nullptr);
	CHECK(tasks::find_screen("/tasks/archive")->id == tasks::screen::archive);

	REQUIRE(tasks::find_screen("/tasks/settings") != nullptr);
	CHECK(tasks::find_screen("/tasks/settings")->id == tasks::screen::settings);
}

TEST_CASE("the archive is reachable by every board user, unlike settings")
{
	// requires_manage is what the shell filters its sub-nav on, and what
	// render_tasks_screen gates the route on. A member who watched a task
	// vanish from the board needs somewhere to find it; only Settings stays
	// coach-only.
	REQUIRE(tasks::find_screen("/tasks/archive") != nullptr);
	CHECK_FALSE(tasks::find_screen("/tasks/archive")->requires_manage);
	REQUIRE(tasks::find_screen("/tasks/settings") != nullptr);
	CHECK(tasks::find_screen("/tasks/settings")->requires_manage);
}

TEST_CASE("a task id is not a named screen")
{
	CHECK(tasks::find_screen("/tasks/42") == nullptr);
	CHECK(tasks::find_screen("/tasks/timeline/extra") == nullptr);
	CHECK(tasks::find_screen("/tasks/") == nullptr);
}

TEST_CASE("a numeric trailing segment parses as a task id")
{
	CHECK(tasks::task_id_from_path("/tasks/42") == 42);
	CHECK(tasks::task_id_from_path("/tasks/1") == 1);
}

TEST_CASE("a non-numeric or malformed segment is not a task id")
{
	// Each of these must be rejected, not coerced. Coercion would route
	// /tasks/settings-oops to task 0 and render an editor for nothing.
	CHECK(tasks::task_id_from_path("/tasks/settings") == 0);
	// A named screen resolves before the numeric id; the non-numeric
	// segment must still be rejected, not coerced.
	CHECK(tasks::task_id_from_path("/tasks/notifications") == 0);
	CHECK(tasks::task_id_from_path("/tasks/archive") == 0);
	CHECK(tasks::task_id_from_path("/tasks/42x") == 0);
	CHECK(tasks::task_id_from_path("/tasks/-1") == 0);
	CHECK(tasks::task_id_from_path("/tasks/0") == 0);
	CHECK(tasks::task_id_from_path("/tasks/") == 0);
	CHECK(tasks::task_id_from_path("/tasks") == 0);
	CHECK(tasks::task_id_from_path("/tasks/1/2") == 0);
	CHECK(tasks::task_id_from_path("/tasks/ 1") == 0);
	CHECK(tasks::task_id_from_path("/tasks/99999999999999999999") == 0);
}

TEST_CASE("the settings screen is the only one gated on managing")
{
	for(const auto& info: tasks::tasks_screens)
	{
		const bool expected = info.id == tasks::screen::settings;
		CHECK(info.requires_manage == expected);
	}
}
