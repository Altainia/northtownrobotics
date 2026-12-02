#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>

#include "widgets/date_text.hpp"

namespace
{
	// 01:30 UTC on the 20th is 7:30 pm on the 19th in Chicago (CST, UTC-6).
	const Wt::WDateTime evening_utc{Wt::WDate{2026, 11, 20}, Wt::WTime{1, 30}};

	const std::chrono::time_zone* chicago()
	{
		return std::chrono::locate_zone("America/Chicago");
	}

	bool has(const std::string& text, const std::string& part)
	{
		return text.find(part) != std::string::npos;
	}
} // namespace

TEST_CASE("short_when converts to the zone")
{
	const auto text = ui::short_when(evening_utc, display::date_format{}, chicago());
	CHECK(has(text, "Nov 19"));
	CHECK(has(text, "7:30 pm"));
}

TEST_CASE("short_when day first, 24 hour")
{
	const auto text =
	  ui::short_when(evening_utc, display::date_format{display::date_order::day_first, true}, chicago());
	CHECK(has(text, "19 Nov"));
	CHECK(has(text, "19:30"));
}

TEST_CASE("short_when with no zone is UTC")
{
	const auto text = ui::short_when(evening_utc, display::date_format{}, nullptr);
	CHECK(has(text, "Nov 20"));
	CHECK(has(text, "1:30 am"));
}

TEST_CASE("an invalid time is empty")
{
	CHECK(ui::short_when(Wt::WDateTime{}, display::date_format{}, chicago()).empty());
	CHECK(ui::full_when(Wt::WDateTime{}, display::date_format{}, chicago()).empty());
}

TEST_CASE("full_when names the whole date")
{
	CHECK(ui::full_when(evening_utc, display::date_format{}, chicago()) == "November 19, 2026, 7:30 pm");
	CHECK(ui::full_when(evening_utc, display::date_format{display::date_order::day_first, true}, chicago()) ==
	      "19 November 2026, 19:30");
}

TEST_CASE("long_day is the day in the zone, with no time")
{
	// 01:30 UTC on the 20th is still the 19th in Chicago.
	CHECK(ui::long_day(evening_utc, display::date_format{}, chicago()) == "Thursday, November 19, 2026");
	CHECK(ui::long_day(evening_utc, display::date_format{display::date_order::day_first, true}, chicago()) ==
	      "Thursday 19 November 2026");
	CHECK(ui::long_day(evening_utc, display::date_format{}, nullptr) == "Friday, November 20, 2026");
	CHECK(ui::long_day(Wt::WDateTime{}, display::date_format{}, chicago()).empty());
}

TEST_CASE("calendar_day is the same date as a chrono day")
{
	CHECK(ui::calendar_day(Wt::WDate{2026, 11, 30}) == std::chrono::year{2026} / 11 / 30);
	CHECK(ui::calendar_day(Wt::WDate{2027, 1, 1}) == std::chrono::year{2027} / 1 / 1);
}

TEST_CASE("wall_clock is the team's wall time, never UTC's")
{
	// A new event was seeded from UTC: at 19:30 on New Year's Eve in Chicago
	// it started on January 1 and in next year's season (review #40).
	using namespace std::chrono;
	const auto* const chicago = locate_zone("America/Chicago");
	const sys_seconds new_years_eve_evening{sys_days{2027y / January / 1} + 1h + 30min};

	const auto wall = ui::wall_clock(new_years_eve_evening, chicago);
	CHECK(wall.date() == Wt::WDate{2026, 12, 31});
	CHECK(wall.time() == Wt::WTime{19, 30});

	const auto utc = ui::wall_clock(new_years_eve_evening, nullptr);
	CHECK(utc.date() == Wt::WDate{2027, 1, 1});
	CHECK(utc.time() == Wt::WTime{1, 30});
}
