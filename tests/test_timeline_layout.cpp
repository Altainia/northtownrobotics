#include <catch2/catch_test_macros.hpp>

#include <chrono>

#include "tasks/timeline_layout.hpp"

using namespace tasks;

namespace
{
	Wt::WDate d(int y, unsigned m, unsigned day)
	{
		return Wt::WDate{y, m, day};
	}

	task_entry task(long long id, std::string title, long long type, Wt::WDate s, Wt::WDate e,
	                std::vector<long long> who = {})
	{
		task_entry t;
		t.id           = id;
		t.title        = std::move(title);
		t.type_id      = type;
		t.start_date   = s;
		t.end_date     = e;
		t.assignee_ids = std::move(who);
		return t;
	}

	const std::vector<task_type_entry> types{{1, "Mechanical", "#112233"},
	                                         {2, "Outreach", "#445566"},
	                                         {3, "Programming", "#778899"}};
	const Wt::WDate                    ws = d(2026, 1, 5);
	const timeline_filter              everyone{};

	std::vector<std::string> names(const timeline_layout& l)
	{
		std::vector<std::string> out;
		for(const auto& g: l.groups)
			out.push_back(g.name);
		return out;
	}
} // namespace

TEST_CASE("groups follow the types' order with No type last", "[timeline_layout]")
{
	const std::vector<task_entry> tasks{
	  task(1, "a", 3, d(2026, 1, 5), d(2026, 1, 6)), task(2, "b", 0, d(2026, 1, 5), d(2026, 1, 6)),
	  task(3, "c", 1, d(2026, 1, 5), d(2026, 1, 6)), task(4, "d", 2, d(2026, 1, 5), d(2026, 1, 6))};
	const auto l = layout_timeline(tasks, types, ws, 7, everyone, 5, ws);
	CHECK(names(l) == std::vector<std::string>{"Mechanical", "Outreach", "Programming", "No type"});
	CHECK(!l.groups.back().type_id.has_value());
}

TEST_CASE("a type with nothing in the window is omitted", "[timeline_layout]")
{
	const std::vector<task_entry> tasks{task(1, "a", 1, d(2026, 1, 5), d(2026, 1, 6)),
	                                    task(2, "b", 2, d(2026, 3, 5), d(2026, 3, 6))};
	CHECK(names(layout_timeline(tasks, types, ws, 7, everyone, 5, ws)) == std::vector<std::string>{"Mechanical"});
}

TEST_CASE("a deleted type's tasks are under No type, and a bad color falls back", "[timeline_layout]")
{
	const std::vector<task_type_entry> bad{{1, "Mechanical", "red;x:y"}};
	const std::vector<task_entry>      tasks{task(1, "a", 99, d(2026, 1, 5), d(2026, 1, 6)),
                                      task(2, "b", 1, d(2026, 1, 5), d(2026, 1, 6))};
	const auto                         l = layout_timeline(tasks, bad, ws, 7, everyone, 5, ws);
	REQUIRE(l.groups.size() == 2);
	CHECK(l.groups[0].color == default_bar_color);
	CHECK(l.groups[1].name == "No type");
	CHECK(l.groups[1].rows.at(0).task_id == 1);
}

TEST_CASE("rows within a group are by start date", "[timeline_layout]")
{
	const std::vector<task_entry> tasks{
	  task(1, "c", 1, d(2026, 1, 8), d(2026, 1, 9)), task(2, "b", 1, d(2026, 1, 5), d(2026, 1, 9)),
	  task(3, "a", 1, d(2026, 1, 6), d(2026, 1, 7)), task(4, "a2", 1, d(2026, 1, 5), d(2026, 1, 5))};
	const auto l = layout_timeline(tasks, types, ws, 7, everyone, 5, ws);
	REQUIRE(l.groups.size() == 1);
	std::vector<long long> ids;
	for(const auto& r: l.groups[0].rows)
		ids.push_back(r.task_id);
	CHECK(ids == std::vector<long long>{4, 2, 3, 1}); // 01-05 "a2" < "b", then 01-06, 01-08
}

TEST_CASE("a bar inside the window", "[timeline_layout]")
{
	const std::vector<task_entry> tasks{task(1, "a", 1, d(2026, 1, 6), d(2026, 1, 8))};
	const auto                    r = layout_timeline(tasks, types, ws, 7, everyone, 5, ws).groups.at(0).rows.at(0);
	CHECK(r.start == 1);
	CHECK(r.span == 3);
	CHECK_FALSE(r.clipped_start);
	CHECK_FALSE(r.clipped_end);
}

TEST_CASE("a task stored with its end before its start is drawn between the two", "[timeline_layout]")
{
	// The forms refuse one now, but one saved before that still exists:
	// its span was negative, and so was the row's colspan (review #19).
	const std::vector<task_entry> tasks{task(1, "a", 1, d(2026, 1, 8), d(2026, 1, 6))};
	const auto                    r = layout_timeline(tasks, types, ws, 7, everyone, 5, ws).groups.at(0).rows.at(0);
	CHECK(r.start == 1);
	CHECK(r.span == 3);
	CHECK(r.real_start == d(2026, 1, 6));
	CHECK(r.real_end == d(2026, 1, 8));
}

TEST_CASE("a bar across the whole window", "[timeline_layout]")
{
	const std::vector<task_entry> tasks{task(1, "a", 1, d(2025, 12, 30), d(2026, 1, 20))};
	const auto                    r = layout_timeline(tasks, types, ws, 7, everyone, 5, ws).groups.at(0).rows.at(0);
	CHECK(r.start == 0);
	CHECK(r.span == 7);
	CHECK(r.clipped_start);
	CHECK(r.clipped_end);
	CHECK(r.real_start == d(2025, 12, 30));
	CHECK(r.real_end == d(2026, 1, 20));
}

TEST_CASE("a task outside the window is no row; a half-dated one is undated", "[timeline_layout]")
{
	task_entry                    half = task(2, "h", 1, d(2026, 1, 5), Wt::WDate{});
	const std::vector<task_entry> tasks{task(1, "a", 1, d(2026, 2, 1), d(2026, 2, 2)), half,
	                                    task(3, "z", 1, d(2025, 12, 1), d(2026, 1, 4))};
	const auto                    l = layout_timeline(tasks, types, ws, 7, everyone, 5, ws);
	CHECK(l.groups.empty());
	CHECK(l.undated == 1);
}

TEST_CASE("the filter decides rows and the undated count", "[timeline_layout]")
{
	const Wt::WDate               none;
	const std::vector<task_entry> tasks{task(1, "mine", 1, d(2026, 1, 5), d(2026, 1, 6), {5}),
	                                    task(2, "his", 1, d(2026, 1, 5), d(2026, 1, 6), {7}),
	                                    task(3, "nobody", 1, d(2026, 1, 5), d(2026, 1, 6)),
	                                    task(4, "u-mine", 1, none, none, {5}),
	                                    task(5, "u-nobody", 1, none, none),
	                                    task(6, "u-nobody2", 1, none, none),
	                                    task(7, "u-his", 1, none, none, {7})};
	const auto                    ids = [&](timeline_filter f) {
    const auto             l = layout_timeline(tasks, types, ws, 7, f, 5, ws);
    std::vector<long long> out;
    for(const auto& g: l.groups)
      for(const auto& r: g.rows)
        out.push_back(r.task_id);
    return std::pair{out, l.undated};
	};
	CHECK(ids({timeline_filter::all, 0}) == std::pair{std::vector<long long>{2, 1, 3}, std::size_t{4}});
	CHECK(ids({timeline_filter::mine, 0}) == std::pair{std::vector<long long>{1}, std::size_t{1}});
	CHECK(ids({timeline_filter::unassigned, 0}) == std::pair{std::vector<long long>{3}, std::size_t{2}});
	CHECK(ids({timeline_filter::person, 7}) == std::pair{std::vector<long long>{2}, std::size_t{1}});
}

TEST_CASE("today's column", "[timeline_layout]")
{
	CHECK(layout_timeline({}, types, ws, 7, everyone, 5, d(2026, 1, 8)).today_column == 3);
	CHECK(layout_timeline({}, types, ws, 7, everyone, 5, d(2026, 1, 20)).today_column == std::nullopt);
}

TEST_CASE("today in the team's zone", "[timeline_layout]")
{
	using namespace std::chrono;
	const sys_seconds now = sys_days{year{2026} / November / 29} + hours{23} + minutes{30};
	CHECK(today_in(locate_zone("Pacific/Kiritimati"), now) == d(2026, 11, 30));
	CHECK(today_in(nullptr, now) == d(2026, 11, 29));
	CHECK(today_in(locate_zone("America/Los_Angeles"), now) == d(2026, 11, 29));
}
