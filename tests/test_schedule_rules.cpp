#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "attendance/lettering.hpp"
#include "attendance/schedule_rules.hpp"

namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;
	using attendance::meeting;
	using attendance::pattern;
	using attendance::schedule_error;

	meeting meeting_on(year_month_day day, minutes start, minutes end, long long id = 0)
	{
		return meeting{id, day, start, end};
	}

	// How many dates from `first` to `last` (inclusive) fall on `days`.
	int count_days(year_month_day first, year_month_day last, const attendance::weekday_set& on)
	{
		int n = 0;
		for(auto d = sys_days{first}; d <= sys_days{last}; d += days{1})
		{
			if(on.contains(weekday{d}))
			{
				++n;
			}
		}
		return n;
	}
} // namespace

TEST_CASE("schedule rules: names", "[schedule_rules]")
{
	CHECK(attendance::schedule_name_from("  Build \t season ") == "Build season");
	CHECK(attendance::schedule_name_from("Build\r\nseason") == "Build season");
	CHECK(attendance::schedule_name_from("") == std::unexpected(schedule_error::blank_name));
	CHECK(attendance::schedule_name_from(" \t\n ") == std::unexpected(schedule_error::blank_name));

	std::string accented;
	for(int i = 0; i < 80; ++i)
	{
		accented += "\xC3\xA9"; // é
	}
	CHECK(attendance::schedule_name_from(accented) == accented);
	CHECK(attendance::schedule_name_from(std::string(80, 'a')) == std::string(80, 'a'));
	CHECK(attendance::schedule_name_from(std::string(81, 'a')) == std::unexpected(schedule_error::name_too_long));

	CHECK(attendance::name_key("Build SEASON") == "build season");
}

TEST_CASE("schedule rules: threshold", "[schedule_rules]")
{
	CHECK(attendance::threshold_from("80") == 80);
	CHECK(attendance::threshold_from(" 80 ") == 80);
	CHECK(attendance::threshold_from("80%") == 80);
	CHECK(attendance::threshold_from("100") == 100);
	CHECK(attendance::threshold_from("1") == 1);
	for(const auto* bad: {"0", "101", "8.5", "", "eighty", "%", "-5", "99999999999999999999"})
	{
		INFO(bad);
		CHECK(attendance::threshold_from(bad) == std::unexpected(schedule_error::bad_threshold));
	}
}

TEST_CASE("schedule rules: meetings may touch but not overlap", "[schedule_rules]")
{
	const auto day = 2027y / January / 4;
	const auto m   = meeting_on(day, 15h, 18h, 7);
	CHECK_FALSE(attendance::overlaps(m, meeting_on(day, 18h, 20h)));
	CHECK_FALSE(attendance::overlaps(meeting_on(day, 18h, 20h), m));
	CHECK(attendance::overlaps(m, meeting_on(day, 17h + 59min, 19h)));
	CHECK(attendance::overlaps(meeting_on(day, 17h + 59min, 19h), m));
	CHECK_FALSE(attendance::overlaps(m, meeting_on(2027y / January / 5, 15h, 18h)));

	CHECK_FALSE(attendance::first_overlap(m, {m}, m.id).has_value());
	const auto other = meeting_on(day, 16h, 17h, 9);
	CHECK(attendance::first_overlap(m, {meeting_on(day, 18h, 19h, 8), other}, m.id) == other);
	CHECK(attendance::first_overlap(meeting_on(day, 15h, 16h), {m}) == m);
}

TEST_CASE("schedule rules: a meeting ends after it starts", "[schedule_rules]")
{
	const auto day = 2027y / January / 4;
	CHECK(attendance::meeting_refusal(meeting_on(day, 18h, 15h)) == schedule_error::bad_times);
	CHECK(attendance::meeting_refusal(meeting_on(day, 15h, 15h)) == schedule_error::bad_times);
	CHECK(attendance::meeting_refusal(meeting_on(day, -1min, 15h)) == schedule_error::bad_times);
	CHECK(attendance::meeting_refusal(meeting_on(day, 15h, 1440min)) == schedule_error::bad_times);
	CHECK_FALSE(attendance::meeting_refusal(meeting_on(day, 0min, 1439min)).has_value());
	CHECK_FALSE(attendance::meeting_refusal(meeting_on(day, 15h, 18h)).has_value());
}

TEST_CASE("schedule rules: the spec's pattern", "[schedule_rules]")
{
	const attendance::weekday_set mon_wed_sat{Monday, Wednesday, Saturday};
	const pattern                 build{mon_wed_sat, 15h, 18h, 2027y / January / 4, 2027y / April / 20};
	const auto                    expected = count_days(build.first, build.last, mon_wed_sat);
	REQUIRE(expected == 46);

	const auto plan = attendance::plan_pattern(build, {});
	REQUIRE(plan.has_value());
	REQUIRE(static_cast<int>(plan->to_add.size()) == expected);
	CHECK(plan->skipped == 0);
	CHECK(plan->to_add.front().day == 2027y / January / 4);
	CHECK(plan->to_add.back().day == 2027y / April / 19);
	CHECK(weekday{sys_days{plan->to_add.back().day}} == Monday);
	for(const auto& m: plan->to_add)
	{
		CHECK(m.start == 15h);
		CHECK(m.end == 18h);
		CHECK(mon_wed_sat.contains(weekday{sys_days{m.day}}));
	}

	const pattern tuesdays{{Tuesday}, 18h, 20h, 2027y / May / 4, 2027y / December / 14};
	const auto    second = attendance::plan_pattern(tuesdays, plan->to_add);
	REQUIRE(second.has_value());
	CHECK(second->to_add.size() == 33);
	CHECK(second->skipped == 0);
}

TEST_CASE("schedule rules: a pattern skips what overlaps and counts it", "[schedule_rules]")
{
	const pattern build{{Monday, Wednesday, Saturday}, 15h, 18h, 2027y / January / 4, 2027y / April / 20};
	const auto    plan = attendance::plan_pattern(build, {meeting_on(2027y / January / 6, 16h, 17h, 1)});
	REQUIRE(plan.has_value());
	CHECK(plan->skipped == 1);
	CHECK(plan->to_add.size() == 45);
	for(const auto& m: plan->to_add)
	{
		CHECK(m.day != 2027y / January / 6);
	}
}

TEST_CASE("schedule rules: pattern refusals", "[schedule_rules]")
{
	const auto first = 2027y / January / 1;
	CHECK(attendance::plan_pattern(pattern{{}, 15h, 18h, first, 2027y / January / 31}, {}) ==
	      std::unexpected(schedule_error::no_days));
	CHECK(attendance::plan_pattern(pattern{{Monday}, 18h, 15h, first, 2027y / January / 31}, {}) ==
	      std::unexpected(schedule_error::bad_times));
	CHECK(attendance::plan_pattern(pattern{{Monday}, 15h, 18h, first, 2026y / December / 31}, {}) ==
	      std::unexpected(schedule_error::dates_reversed));
	CHECK(attendance::plan_pattern(pattern{{Monday}, 15h, 18h, first, 2028y / January / 2}, {}) ==
	      std::unexpected(schedule_error::pattern_too_long));
	CHECK(attendance::plan_pattern(pattern{{Monday}, 15h, 18h, first, 2028y / January / 1}, {}).has_value());
	CHECK(attendance::plan_pattern(pattern{{Sunday}, 15h, 18h, 2027y / January / 4, 2027y / January / 9}, {}) ==
	      std::unexpected(schedule_error::nothing_to_add));

	// Every date overlaps a meeting already there: nothing to add either.
	CHECK(attendance::plan_pattern(pattern{{Monday}, 15h, 18h, 2027y / January / 4, 2027y / January / 4},
	                               {meeting_on(2027y / January / 4, 17h, 19h, 1)}) ==
	      std::unexpected(schedule_error::nothing_to_add));

	std::vector<meeting> existing;
	auto                 day = sys_days{2020y / January / 1};
	for(int i = 0; i < 990; ++i, day += days{1})
	{
		existing.push_back(meeting_on(year_month_day{day}, 15h, 18h, i + 1));
	}
	const attendance::weekday_set every{Sunday, Monday, Tuesday, Wednesday, Thursday, Friday, Saturday};
	const pattern                 eleven{every, 15h, 18h, 2027y / January / 4, 2027y / January / 14};
	CHECK(attendance::plan_pattern(eleven, existing) == std::unexpected(schedule_error::too_many_meetings));
	const pattern ten{every, 15h, 18h, 2027y / January / 4, 2027y / January / 13};
	CHECK(attendance::plan_pattern(ten, existing).has_value());
}

TEST_CASE("schedule rules: every refusal has its sentence", "[schedule_rules]")
{
	using attendance::schedule_refusal;
	CHECK(schedule_refusal(schedule_error::not_found) == "That schedule no longer exists.");
	CHECK(schedule_refusal(schedule_error::blank_name) == "Enter a name for the schedule.");
	CHECK(schedule_refusal(schedule_error::name_too_long) == "A schedule's name can be at most 80 characters.");
	CHECK(schedule_refusal(schedule_error::name_taken) == "Another schedule already has that name.");
	CHECK(schedule_refusal(schedule_error::bad_threshold) == "Enter a whole percentage from 1 to 100.");
	CHECK(schedule_refusal(schedule_error::bad_times) == "A meeting must end after it starts, on the same day.");
	CHECK(schedule_refusal(schedule_error::bad_date) == "Enter a date.");
	CHECK(schedule_refusal(schedule_error::overlaps) == "This meeting overlaps another meeting on the same day.");
	CHECK(schedule_refusal(schedule_error::meeting_gone) == "That meeting is no longer in the schedule.");
	CHECK(schedule_refusal(schedule_error::too_many_meetings) == "A schedule can have at most 1,000 meetings.");
	CHECK(schedule_refusal(schedule_error::no_days) == "Choose at least one day of the week.");
	CHECK(schedule_refusal(schedule_error::dates_reversed) == "The last date must be on or after the first.");
	CHECK(schedule_refusal(schedule_error::pattern_too_long) ==
	      "Choose a first and last date within a year of each other.");
	CHECK(schedule_refusal(schedule_error::nothing_to_add) ==
	      "There is no meeting to add: no date in that range is on the days chosen, or each one overlaps a meeting "
	      "already in the schedule.");
	CHECK(schedule_refusal(schedule_error::not_a_student) == "Only students can be assigned.");
	CHECK(schedule_refusal(schedule_error::not_assigned) == "That student is no longer assigned to this schedule.");
	CHECK(schedule_refusal(schedule_error::failed) == "The schedule could not be saved. Try again in a moment.");
}
