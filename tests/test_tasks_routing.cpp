#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

// ── Board filters (layout overhaul, goal 1) ─────────────────────────────────
//
// The filters are path segments, so a filtered board is a URL a person can
// bookmark, share, or open without JavaScript. The order is fixed — who, then
// type — so each filter has exactly one spelling.

TEST_CASE("every filter combination round-trips through its path")
{
	const std::vector<std::pair<tasks::board_filter, std::string>> cases{
	  {{tasks::board_filter::all, std::nullopt}, "/tasks"},
	  {{tasks::board_filter::mine, std::nullopt}, "/tasks/mine"},
	  {{tasks::board_filter::unassigned, std::nullopt}, "/tasks/unassigned"},
	  {{tasks::board_filter::all, 3}, "/tasks/type/3"},
	  {{tasks::board_filter::mine, 3}, "/tasks/mine/type/3"},
	  {{tasks::board_filter::unassigned, 12}, "/tasks/unassigned/type/12"},
	};
	for(const auto& [filter, path]: cases)
	{
		CAPTURE(path);
		CHECK(tasks::board_path(filter) == path);
		const auto parsed = tasks::board_filter_from(path);
		REQUIRE(parsed.has_value());
		CHECK(*parsed == filter);
	}
}

TEST_CASE("a path that is not exactly a filter is not a board")
{
	for(const std::string_view path: {"/tasks/", "/tasks/all", "/tasks/mine/", "/tasks/type", "/tasks/type/",
	                                  "/tasks/type/0", "/tasks/type/-1", "/tasks/type/3x", "/tasks/type/3/mine",
	                                  "/tasks/mine/mine", "/tasks/mine/unassigned", "/tasks/Mine", "/tasks/42",
	                                  "/tasks/new", "/tasks/timeline", "/tasks/type/99999999999999999999",
	                                  "/tasksmine", "/members"})
	{
		CAPTURE(path);
		CHECK_FALSE(tasks::board_filter_from(path).has_value());
	}
}

TEST_CASE("/tasks/new names the column a new task starts in")
{
	CHECK(tasks::new_task_path(std::nullopt) == "/tasks/new");
	CHECK(tasks::new_task_path(tasks::status::in_progress) == "/tasks/new/in_progress");

	const auto plain = tasks::new_task_route_from("/tasks/new");
	REQUIRE(plain.has_value());
	CHECK_FALSE(plain->column.has_value());

	for(const auto s: tasks::all_statuses)
	{
		const auto parsed = tasks::new_task_route_from(tasks::new_task_path(s));
		REQUIRE(parsed.has_value());
		CHECK(parsed->column == s);
	}

	for(const std::string_view path: {"/tasks/new/", "/tasks/new/blocked", "/tasks/new/done/x", "/tasks/newer",
	                                  "/tasks/new/Done"})
	{
		CAPTURE(path);
		CHECK_FALSE(tasks::new_task_route_from(path).has_value());
	}
}

TEST_CASE("a task type's no-JavaScript pages: new, edit and delete, and nothing else")
{
	CHECK(tasks::new_type_path() == "/tasks/settings/types/new");
	CHECK(tasks::edit_type_path(7) == "/tasks/settings/types/7");
	CHECK(tasks::delete_type_path(7) == "/tasks/settings/types/7/delete");

	const auto add = tasks::type_route_from(tasks::new_type_path());
	REQUIRE(add.has_value());
	CHECK(add->action == tasks::type_route::add);

	const auto edit = tasks::type_route_from(tasks::edit_type_path(12));
	REQUIRE(edit.has_value());
	CHECK(edit->action == tasks::type_route::edit);
	CHECK(edit->id == 12);

	const auto remove = tasks::type_route_from(tasks::delete_type_path(12));
	REQUIRE(remove.has_value());
	CHECK(remove->action == tasks::type_route::remove);
	CHECK(remove->id == 12);

	for(const std::string_view path:
	    {"/tasks/settings", "/tasks/settings/types", "/tasks/settings/types/", "/tasks/settings/types/0",
	     "/tasks/settings/types/12x", "/tasks/settings/types/new/delete", "/tasks/settings/types/12/delete/",
	     "/tasks/settings/types/12/edit", "/tasks/settings/types/-3", "/tasks/settings/types//delete"})
	{
		CAPTURE(path);
		CHECK_FALSE(tasks::type_route_from(path).has_value());
	}
	// None of them is mistaken for a task or a board filter.
	CHECK(tasks::task_id_from_path("/tasks/settings/types/12") == 0);
	CHECK_FALSE(tasks::board_filter_from("/tasks/settings/types/new").has_value());
}

TEST_CASE("the notifications list's older pages have one spelling")
{
	CHECK(tasks::notifications_before_path(42) == "/tasks/notifications/before/42");
	CHECK(tasks::notifications_before_from("/tasks/notifications/before/42") == std::optional<long long>{42});
	CHECK(tasks::notifications_before_from(tasks::notifications_before_path(7)) == std::optional<long long>{7});

	for(const std::string path: {"/tasks/notifications/before/0", "/tasks/notifications/before/-1",
	                             "/tasks/notifications/before/x", "/tasks/notifications/before/42/",
	                             "/tasks/notifications/before/", "/tasks/notifications/before",
	                             "/tasks/notifications", "/tasks/notifications/before/42x",
	                             "/tasks/notifications/before//42"})
	{
		INFO(path);
		CHECK_FALSE(tasks::notifications_before_from(path).has_value());
	}
	// Never mistaken for a task id or a named screen.
	CHECK(tasks::task_id_from_path("/tasks/notifications/before/42") == 0);
	CHECK(tasks::find_screen("/tasks/notifications/before/42") == nullptr);
}
