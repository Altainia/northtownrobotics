#include <catch2/catch_test_macros.hpp>

#include <chrono>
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

	// Notifications are a page of their own, /notifications, not a tasks
	// screen: the old address is the app's redirect, never a screen.
	CHECK(tasks::find_screen("/tasks/notifications") == nullptr);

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
	  {{tasks::board_filter::all, std::nullopt, "wheels"}, "/tasks/find/wheels"},
	  {{tasks::board_filter::mine, 3, "zip ties"}, "/tasks/mine/type/3/find/zip ties"},
	  {{tasks::board_filter::unassigned, std::nullopt, "a/b"}, "/tasks/unassigned/find/a/b"},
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
	for(const std::string_view path: {"/tasks/",
	                                  "/tasks/all",
	                                  "/tasks/mine/",
	                                  "/tasks/type",
	                                  "/tasks/type/",
	                                  "/tasks/type/0",
	                                  "/tasks/type/-1",
	                                  "/tasks/type/3x",
	                                  "/tasks/type/3/mine",
	                                  "/tasks/mine/mine",
	                                  "/tasks/mine/unassigned",
	                                  "/tasks/Mine",
	                                  "/tasks/42",
	                                  "/tasks/new",
	                                  "/tasks/timeline",
	                                  "/tasks/type/99999999999999999999",
	                                  "/tasksmine",
	                                  "/members",
	                                  "/tasks/find",
	                                  "/tasks/find/",
	                                  "/tasks/find/ x",
	                                  "/tasks/find/x ",
	                                  "/tasks/find/a  b",
	                                  "/tasks/type/3/find/",
	                                  "/tasks/mine/find",
	                                  "/tasks/find/a\tb",
	                                  "/tasks/archive/find/x"})
	{
		CAPTURE(path);
		CHECK_FALSE(tasks::board_filter_from(path).has_value());
	}
	// The query is the rest of the path, so a type after it is part of it.
	const auto rest = tasks::board_filter_from("/tasks/find/x/type/3");
	REQUIRE(rest.has_value());
	CHECK(rest->query == "x/type/3");
	CHECK_FALSE(rest->type_id.has_value());
	CHECK(tasks::task_id_from_path("/tasks/find/12") == 0);
}

TEST_CASE("a search query round-trips through the board and archive paths")
{
	for(const std::string q: {"O?Brien", "#12", "back\\slash", "“quoted”", "Ünion", "a/b/c", "100%"})
	{
		CAPTURE(q);
		const auto parsed = tasks::board_filter_from(tasks::board_path({tasks::board_filter::all, std::nullopt, q}));
		REQUIRE(parsed.has_value());
		CHECK(parsed->query == q);
		CHECK(tasks::archive_query_from(tasks::archive_path(q)) == q);
	}
}

TEST_CASE("a query holding a dot segment is not an address: a browser would strip it")
{
	for(const std::string q: {".", "..", "a/.", "a/..", "./a", "../a", "a/./b", "a/../b"})
	{
		CAPTURE(q);
		CHECK_FALSE(tasks::query_is_addressable(q));
		CHECK_FALSE(tasks::board_filter_from("/tasks/find/" + q).has_value());
		CHECK_FALSE(tasks::board_filter_from("/tasks/mine/type/3/find/" + q).has_value());
		CHECK_FALSE(tasks::archive_query_from("/tasks/archive/find/" + q).has_value());
	}
	// Dots that are not a whole segment are words like any other.
	for(const std::string q: {"...", ".a", "a.", "a/.b", "a./b", "v1.2", "a/.../b", "x/"})
	{
		CAPTURE(q);
		CHECK(tasks::query_is_addressable(q));
		CHECK(tasks::board_filter_from("/tasks/find/" + q).has_value());
		CHECK(tasks::archive_query_from("/tasks/archive/find/" + q).has_value());
	}
}

TEST_CASE("a query ending in a slash is the query with its slash")
{
	// Deliberate: the query is the rest of the path, and "x/" is how it was
	// typed (search_query_text trims whitespace, not slashes).
	const auto parsed = tasks::board_filter_from("/tasks/find/x/");
	REQUIRE(parsed.has_value());
	CHECK(parsed->query == "x/");
	CHECK(tasks::board_path(*parsed) == "/tasks/find/x/");
	CHECK(tasks::archive_query_from("/tasks/archive/find/x/") == std::optional<std::string>{"x/"});
}

TEST_CASE("the archive's search has one spelling")
{
	CHECK(tasks::archive_path("") == "/tasks/archive");
	CHECK(tasks::archive_path("wheels") == "/tasks/archive/find/wheels");
	CHECK(tasks::archive_query_from("/tasks/archive") == std::optional<std::string>{""});
	CHECK(tasks::archive_query_from("/tasks/archive/find/zip ties") == std::optional<std::string>{"zip ties"});
	for(const std::string_view path: {"/tasks/archive/", "/tasks/archive/find", "/tasks/archive/find/",
	                                  "/tasks/archive/find/ x", "/tasks/archive/find/x ", "/tasks/archive/find/a  b",
	                                  "/tasks/archive/x", "/tasks/archivefind/x", "/tasks/find/x"})
	{
		CAPTURE(path);
		CHECK_FALSE(tasks::archive_query_from(path).has_value());
	}
	CHECK(tasks::find_screen("/tasks/archive/find/x") == nullptr);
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

	for(const std::string_view path:
	    {"/tasks/new/", "/tasks/new/blocked", "/tasks/new/done/x", "/tasks/newer", "/tasks/new/Done"})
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
	CHECK(tasks::notifications_root == "/notifications");
	CHECK(tasks::notifications_before_path(42) == "/notifications/before/42");
	CHECK(tasks::notifications_before_from("/notifications/before/42") == std::optional<long long>{42});
	CHECK(tasks::notifications_before_from(tasks::notifications_before_path(7)) == std::optional<long long>{7});

	for(const std::string path:
	    {"/notifications/before/0", "/notifications/before/-1", "/notifications/before/x",
	     "/notifications/before/42/", "/notifications/before/", "/notifications/before", "/notifications",
	     "/notifications/before/42x", "/notifications/before//42", "/tasks/notifications/before/42"})
	{
		INFO(path);
		CHECK_FALSE(tasks::notifications_before_from(path).has_value());
	}
}

TEST_CASE("timeline paths round-trip")
{
	using namespace std::chrono;
	using F                                       = tasks::timeline_filter;
	const F                             filters[] = {{F::all, 0}, {F::mine, 0}, {F::unassigned, 0}, {F::person, 12}};
	const std::optional<year_month_day> froms[]   = {std::nullopt, year_month_day{2026y / 11 / 23d},
	                                                 year_month_day{2027y / 1 / 19d}};
	for(const auto& f: filters)
	{
		for(const auto& from: froms)
		{
			for(const int days: {7, 14, 30})
			{
				const tasks::timeline_spec s{f, from, days};
				const auto                 path = tasks::timeline_path(s);
				INFO(path);
				const auto parsed = tasks::timeline_spec_from(path);
				REQUIRE(parsed.has_value());
				CHECK(*parsed == s);
			}
		}
	}
	CHECK(tasks::timeline_path({}) == "/tasks/timeline");
	CHECK(tasks::timeline_path({{tasks::timeline_filter::person, 12}, 2026y / 11 / 23d, 30}) ==
	      "/tasks/timeline/person/12/from/2026-11-23/days/30");
}

TEST_CASE("timeline paths outside the one spelling are refused")
{
	for(const std::string_view tail:
	    {"/", "/days/14", "/days/10", "/days/30/days/7", "/days/7/mine", "/person/0", "/person/x", "/person/",
	     "/from/2026-02-30", "/from/2026-2-3", "/from/20261123", "/mine/mine", "/everyone", "/type/3"})
	{
		const auto path = std::string{"/tasks/timeline"} + std::string{tail};
		INFO(path);
		CHECK_FALSE(tasks::timeline_spec_from(path).has_value());
	}
	CHECK_FALSE(tasks::timeline_spec_from("/tasks/timelinex").has_value());
}

TEST_CASE("the timeline is still a named screen")
{
	REQUIRE(tasks::find_screen("/tasks/timeline") != nullptr);
	CHECK(tasks::find_screen("/tasks/timeline")->id == tasks::screen::timeline);
}

TEST_CASE("a task's copy page has one spelling")
{
	CHECK(tasks::copy_task_path(12) == "/tasks/12/copy");
	CHECK(tasks::copy_task_id_from_path("/tasks/12/copy") == 12);
	for(const auto* path:
	    {"/tasks/12/copy/", "/tasks/12/copy/x", "/tasks/0/copy", "/tasks/x/copy", "/tasks/12/copyx", "/tasks/copy"})
	{
		INFO(path);
		CHECK(tasks::copy_task_id_from_path(path) == 0);
	}
	// Never the task page, nor a board filter.
	CHECK(tasks::task_id_from_path("/tasks/12/copy") == 0);
	CHECK_FALSE(tasks::board_filter_from("/tasks/12/copy").has_value());
}
