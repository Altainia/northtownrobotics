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

TEST_CASE("schedule rules: a date whose start the spring change skips is counted apart", "[schedule_rules]")
{
	const auto* const chicago = locate_zone("America/Chicago");
	// 2027-03-14 in Chicago: 2:00 to 3:00 does not happen. Sundays 2:10–2:40.
	const pattern sundays{{Sunday}, 2h + 10min, 2h + 40min, 2027y / March / 7, 2027y / March / 21};
	const auto    plan = attendance::plan_pattern(sundays, {}, chicago);
	REQUIRE(plan.has_value());
	CHECK(plan->to_add.size() == 2);
	CHECK(plan->skipped == 0);
	CHECK(plan->no_time == 1);
	for(const auto& m: plan->to_add)
	{
		CHECK(m.day != 2027y / March / 14);
	}
	// Across the gap the date is a real (shorter) meeting, and is added.
	const pattern across{{Sunday}, 1h + 30min, 3h + 30min, 2027y / March / 14, 2027y / March / 14};
	const auto    kept = attendance::plan_pattern(across, {}, chicago);
	REQUIRE(kept.has_value());
	CHECK(kept->to_add.size() == 1);
	CHECK(kept->no_time == 0);
	// A gap date that would also overlap is counted once, as having no time.
	const auto both =
	  attendance::plan_pattern(sundays, {meeting_on(2027y / March / 14, 2h, 2h + 30min, 1)}, chicago);
	REQUIRE(both.has_value());
	CHECK(both->skipped == 0);
	CHECK(both->no_time == 1);
	// Every date empty: nothing to add.
	const pattern lone{{Sunday}, 2h + 10min, 2h + 40min, 2027y / March / 14, 2027y / March / 14};
	CHECK(attendance::plan_pattern(lone, {}, chicago) == std::unexpected(schedule_error::nothing_to_add));
	// Without a zone nothing can be checked.
	const auto unzoned = attendance::plan_pattern(sundays, {});
	REQUIRE(unzoned.has_value());
	CHECK(unzoned->to_add.size() == 3);
	CHECK(unzoned->no_time == 0);
}

TEST_CASE("schedule rules: a name that draws nothing is blank", "[schedule_rules]")
{
	CHECK(attendance::schedule_name_from("\u200B") == std::unexpected(schedule_error::blank_name));
	CHECK(attendance::schedule_name_from(" \u200B\u200D ") == std::unexpected(schedule_error::blank_name));
	CHECK(attendance::schedule_name_from("\u202E\u2066") == std::unexpected(schedule_error::blank_name));
	CHECK(attendance::schedule_name_from("\u00A0\u3000") == std::unexpected(schedule_error::blank_name));
	CHECK(attendance::schedule_name_from("\x01\x7F") == std::unexpected(schedule_error::blank_name));
	CHECK(attendance::schedule_name_from("\xEF\xBB\xBF") == std::unexpected(schedule_error::blank_name));
	// Something drawn beside them is a name.
	CHECK(attendance::schedule_name_from("Camp\u200B").has_value());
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

TEST_CASE("schedule rules: the clock-gap sentence and the overlap sentence", "[schedule_rules]")
{
	using attendance::nothing_to_add_sentence;
	CHECK(nothing_to_add_sentence(0, 0) == attendance::schedule_refusal(schedule_error::nothing_to_add));
	CHECK(nothing_to_add_sentence(3, 0) == attendance::schedule_refusal(schedule_error::nothing_to_add));
	CHECK(nothing_to_add_sentence(0, 3) == "No meetings to add: every date falls in the hour the clocks skip.");
	CHECK(nothing_to_add_sentence(0, 1) == "No meetings to add: every date falls in the hour the clocks skip.");
	CHECK(nothing_to_add_sentence(2, 1) ==
	      "No meetings to add: 2 dates overlap a meeting already in the schedule and 1 falls in the hour the clocks "
	      "skip.");
	CHECK(nothing_to_add_sentence(1, 2) ==
	      "No meetings to add: 1 date overlaps a meeting already in the schedule and 2 fall in the hour the clocks "
	      "skip.");
}

TEST_CASE("schedule rules: tally_pattern counts what plan_pattern skips, even when nothing is left",
          "[schedule_rules]")
{
	const auto* const chicago = std::chrono::locate_zone("America/Chicago");
	// Sundays 02:00 to 02:30 from Mar 14 to Mar 20, 2027: the one Sunday is
	// the spring change.
	const pattern p{.days  = {std::chrono::Sunday},
	                .start = 2h,
	                .end   = 2h + 30min,
	                .first = 2027y / March / 14,
	                .last  = 2027y / March / 20};
	const auto    planned = attendance::plan_pattern(p, {}, chicago);
	REQUIRE_FALSE(planned.has_value());
	CHECK(planned.error() == schedule_error::nothing_to_add);
	const auto tally = attendance::tally_pattern(p, {}, chicago);
	CHECK(tally.to_add.empty());
	CHECK(tally.skipped == 0);
	CHECK(tally.no_time == 1);
}

TEST_CASE("schedule rules: which months are drawn open", "[schedule_rules]")
{
	using attendance::month_drawn_open;
	CHECK(month_drawn_open(2026y / December, 2026y / December / 18));
	CHECK_FALSE(month_drawn_open(2027y / January, 2026y / December / 18));
	CHECK_FALSE(month_drawn_open(2026y / November, 2026y / December / 18));
	CHECK_FALSE(month_drawn_open(2027y / January, 2026y / December / 25));
	CHECK(month_drawn_open(2027y / January, 2026y / December / 26));
	CHECK_FALSE(month_drawn_open(2027y / February, 2026y / December / 26));
	// Not a leap year: Feb 23 + 6 days is Mar 1.
	CHECK(month_drawn_open(2027y / March, 2027y / February / 23));
	CHECK_FALSE(month_drawn_open(2027y / March, 2027y / February / 22));
}

TEST_CASE("schedule rules: a window ends after it starts, on the same day", "[schedule_rules]")
{
	using attendance::extra_credit;
	using attendance::window_refusal;
	constexpr year_month_day day = 2027y / January / 4;
	CHECK(window_refusal(extra_credit{.day = day, .start = 18h, .end = 15h}) == schedule_error::window_bad_times);
	CHECK(window_refusal(extra_credit{.day = day, .start = 15h, .end = 15h}) == schedule_error::window_bad_times);
	CHECK(window_refusal(extra_credit{.day = day, .start = -1min, .end = 15h}) == schedule_error::window_bad_times);
	CHECK(window_refusal(extra_credit{.day = day, .start = 15h, .end = 1440min}) ==
	      schedule_error::window_bad_times);
	CHECK(window_refusal(extra_credit{.day = 2027y / February / 30, .start = 15h, .end = 18h}) ==
	      schedule_error::bad_date);
	CHECK_FALSE(window_refusal(extra_credit{.day = day, .start = 0min, .end = 1439min}).has_value());
	// Made zero seconds long by the spring change, only with a zone to see it.
	const auto*        chicago = std::chrono::locate_zone("America/Chicago");
	const extra_credit gap{.day = 2027y / March / 14, .start = 2h + 10min, .end = 2h + 40min};
	CHECK(window_refusal(gap, chicago) == schedule_error::window_bad_times);
	CHECK_FALSE(window_refusal(gap).has_value());
	CHECK_FALSE(
	  window_refusal(extra_credit{.day = 2027y / March / 14, .start = 1h + 30min, .end = 3h + 30min}, chicago)
	    .has_value());
}

TEST_CASE("schedule rules: a window all inside meetings", "[schedule_rules]")
{
	constexpr year_month_day       day = 2027y / January / 5;
	const attendance::extra_credit w{.id = 1, .day = day, .start = 16h, .end = 18h};
	CHECK(attendance::all_inside_meetings(w, {meeting_on(day, 15h, 17h, 1), meeting_on(day, 17h, 19h, 2)}));
	CHECK_FALSE(attendance::all_inside_meetings(w, {meeting_on(day, 15h, 17h, 1)}));
	const year_month_day other{sys_days{day} + days{1}};
	CHECK_FALSE(attendance::all_inside_meetings(w, {meeting_on(other, 15h, 19h, 1)}));
	CHECK(attendance::all_inside_meetings(w, {meeting_on(day, 16h, 18h, 1)}));
	CHECK_FALSE(attendance::all_inside_meetings(w, {}));
}

TEST_CASE("schedule rules: the extra-credit refusals have their sentences", "[schedule_rules]")
{
	using attendance::schedule_refusal;
	CHECK(schedule_refusal(schedule_error::window_bad_times) ==
	      "An extra-credit window must end after it starts, on the same day.");
	CHECK(schedule_refusal(schedule_error::all_in_meetings) ==
	      "This time is all inside meetings, so it adds no extra credit.");
	CHECK(schedule_refusal(schedule_error::too_many_windows) ==
	      "A schedule can have at most 1,000 extra-credit windows.");
	CHECK(schedule_refusal(schedule_error::window_gone) == "That extra-credit window no longer exists.");
	CHECK(attendance::extra_credit_max == 1000);
}

TEST_CASE("schedule rules: the Dates tab's order of meetings and windows", "[schedule_rules]")
{
	using attendance::dates_row;
	using attendance::extra_credit;
	// Each list out of order; a meeting and two windows start at the same
	// minute on 4 January.
	const std::vector<meeting>      meetings{meeting_on(2027y / January / 20, 15h, 18h, 2),
                                      meeting_on(2027y / January / 4, 15h, 18h, 1)};
	const std::vector<extra_credit> windows{
	  extra_credit{.id = 9, .day = 2027y / January / 4, .start = 15h, .end = 16h},
	  extra_credit{.id = 7, .day = 2027y / January / 4, .start = 15h, .end = 17h},
	  extra_credit{.id = 5, .day = 2027y / January / 4, .start = 9h, .end = 10h},
	  extra_credit{.id = 3, .day = 2027y / January / 21, .start = 9h, .end = 10h}};
	// By day, then start; at one minute the meeting first, then the windows
	// by id.
	const std::vector<dates_row> expected{{.window = true, .index = 2},  {.window = false, .index = 1},
	                                      {.window = true, .index = 1},  {.window = true, .index = 0},
	                                      {.window = false, .index = 0}, {.window = true, .index = 3}};
	CHECK(attendance::dates_order(meetings, windows) == expected);
	CHECK(attendance::dates_order({}, {}).empty());
}
