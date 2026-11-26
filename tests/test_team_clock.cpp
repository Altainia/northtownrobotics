#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>

#include "attendance/team_clock.hpp"

namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;

	const time_zone* chicago()
	{
		return locate_zone("America/Chicago");
	}

	sys_seconds utc(year_month_day day, hours h, minutes m = 0min)
	{
		return sys_days{day} + h + m;
	}

	// set_team_zone_name is process-wide; put it back after each case.
	struct restore_zone
	{
		~restore_zone()
		{
			attendance::set_team_zone_name("");
		}
	};
} // namespace

TEST_CASE("team_zone: unset gives nullopt, an unknown name gives nullopt, America/Chicago gives a zone")
{
	restore_zone restore;

	attendance::set_team_zone_name("");
	CHECK_FALSE(attendance::team_zone().has_value());

	attendance::set_team_zone_name("Not/AZone");
	CHECK_FALSE(attendance::team_zone().has_value());

	attendance::set_team_zone_name("America/Chicago");
	const auto zone = attendance::team_zone();
	REQUIRE(zone.has_value());
	CHECK((*zone)->name() == "America/Chicago");

	// No silent fallback: a blank-ish name is unset, not UTC.
	attendance::set_team_zone_name("   ");
	CHECK_FALSE(attendance::team_zone().has_value());
}

TEST_CASE("local_day is the calendar date in the team's zone, not UTC's")
{
	// 7 p.m. in Chicago on 25 November is 01:00 UTC on the 26th.
	CHECK(attendance::local_day(utc(2026y / November / 26, 1h), chicago()) == 2026y / November / 25);
	CHECK(attendance::local_day(utc(2026y / November / 26, 6h), chicago()) == 2026y / November / 26);
	CHECK(attendance::local_day(utc(2026y / November / 26, 5h, 59min), chicago()) == 2026y / November / 25);
}

TEST_CASE("day_bounds is local midnight to local midnight")
{
	const auto [start, end] = attendance::day_bounds(2026y / November / 25, chicago());
	// CST is UTC-6.
	CHECK(start == utc(2026y / November / 25, 6h));
	CHECK(end == utc(2026y / November / 26, 6h));
}

TEST_CASE("a day across the spring-forward DST change in America/Chicago is 23 hours, and the fall-back day 25")
{
	// 2026-03-08: 02:00 CST jumps to 03:00 CDT.
	const auto [start, end] = attendance::day_bounds(2026y / March / 8, chicago());
	CHECK(start == utc(2026y / March / 8, 6h)); // midnight CST
	CHECK(end == utc(2026y / March / 9, 5h));   // midnight CDT
	CHECK(end - start == 23h);

	// 2026-11-01: 02:00 CDT falls back to 01:00 CST.
	const auto [fall_start, fall_end] = attendance::day_bounds(2026y / November / 1, chicago());
	CHECK(fall_end - fall_start == 25h);

	// The instant just before the day ends is still that day; the end is
	// the next one.
	CHECK(attendance::local_day(end - 1s, chicago()) == 2026y / March / 8);
	CHECK(attendance::local_day(end, chicago()) == 2026y / March / 9);
}

TEST_CASE("current_season: 1 August to 31 July, named like 2026–27")
{
	const auto season = attendance::current_season(utc(2026y / November / 25, 18h), chicago());
	CHECK(season.first == 2026y / August / 1);
	CHECK(season.last == 2027y / July / 31);
	CHECK(season.name == "2026–27");

	// 31 July is the last day of the season before.
	const auto before = attendance::current_season(utc(2026y / July / 31, 18h), chicago());
	CHECK(before.first == 2025y / August / 1);
	CHECK(before.last == 2026y / July / 31);
	CHECK(before.name == "2025–26");

	// By the local day: 03:00 UTC on 1 August is still 31 July in Chicago.
	CHECK(attendance::current_season(utc(2026y / August / 1, 3h), chicago()).name == "2025–26");
	CHECK(attendance::current_season(utc(2026y / August / 1, 6h), chicago()).name == "2026–27");

	// The turn of the century keeps two digits.
	CHECK(attendance::current_season(utc(2099y / September / 1, 18h), chicago()).name == "2099–00");
}

TEST_CASE("iso_day and parse_iso_day: YYYY-MM-DD both ways, strictly")
{
	using namespace std::chrono;
	CHECK(attendance::iso_day(2026y / November / 5) == "2026-11-05");
	CHECK(attendance::parse_iso_day("2026-11-05") == std::optional{2026y / November / 5});
	CHECK(attendance::parse_iso_day("2028-02-29").has_value());
	CHECK_FALSE(attendance::parse_iso_day("2026-02-29").has_value());
	CHECK_FALSE(attendance::parse_iso_day("2026-13-01").has_value());
	CHECK_FALSE(attendance::parse_iso_day("2026-1-05").has_value());
	CHECK_FALSE(attendance::parse_iso_day("2026-11-05x").has_value());
	CHECK_FALSE(attendance::parse_iso_day("+026-11-05").has_value());
	CHECK_FALSE(attendance::parse_iso_day("-026-11-05").has_value());
	CHECK_FALSE(attendance::parse_iso_day("2026/11/05").has_value());
	CHECK_FALSE(attendance::parse_iso_day("").has_value());
}
