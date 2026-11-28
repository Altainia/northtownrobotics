#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <vector>

#include "admin_test_fixture.hpp"
#include "attendance/visits.hpp"
#include "attendance/year_calendar.hpp"
#include "display/date_format.hpp"

// The calendar a student's record leads with (attendance/year_calendar.cpp):
// which state each square is in, its label, and one calendar per school year.
namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;
	using attendance::calendar_day;
	using attendance::calendar_year;
	using attendance::day_record;
	using attendance::square;

	constexpr year_month_day today = 2026y / November / 26;

	// A day with one visit of `length` (counted), or with no counted visit.
	day_record counted(year_month_day day, seconds length)
	{
		const auto start = sys_days{day} + 18h;
		return day_record{.day     = day,
		                  .visits  = {attendance::visit{.arrived = start, .left = start + length}},
		                  .counted = length};
	}

	day_record forgotten(year_month_day day)
	{
		return day_record{.day = day, .visits = {attendance::visit{.arrived = sys_days{day} + 18h}}, .forgot_sign_out = true};
	}

	day_record open_now(year_month_day day)
	{
		return day_record{.day = day, .visits = {attendance::visit{.arrived = sys_days{day} + 9h}}, .open = true};
	}

	// Every entry was set aside: derive_days keeps the day, with no visits.
	day_record set_aside_only(year_month_day day) { return day_record{.day = day}; }

	const calendar_day& find(const std::vector<calendar_year>& years, year_month_day day)
	{
		for(const auto& year: years)
		{
			for(const auto& week: year.weeks)
			{
				for(const auto& d: week)
				{
					if(d.day == day && d.state != square::outside)
					{
						return d;
					}
				}
			}
		}
		FAIL("no square for " << attendance::iso_day(day));
		throw;
	}

	std::vector<calendar_year> november(const std::vector<day_record>& days)
	{
		return attendance::build_calendar(2026y / November / 1, 2026y / November / 30, days, today, {});
	}
} // namespace

TEST_CASE("weeks run Monday to Sunday, and days outside the range are outside", "[year_calendar]")
{
	const auto years = november({});
	REQUIRE(years.size() == 1);
	const auto& weeks = years[0].weeks;
	// 1 November 2026 is a Sunday: its week starts Monday 26 October.
	REQUIRE_FALSE(weeks.empty());
	CHECK(weeks.front()[0].day == 2026y / October / 26);
	CHECK(weekday{sys_days{weeks.front()[0].day}} == Monday);
	CHECK(weeks.front()[6].day == 2026y / November / 1);
	for(std::size_t i = 0; i < 6; ++i)
	{
		CHECK(weeks.front()[i].state == square::outside);
		CHECK(weeks.front()[i].label.empty());
		CHECK_FALSE(weeks.front()[i].link);
	}
	CHECK(weeks.front()[6].state == square::none);
	// 30 November is a Monday: the last week is all outside after it.
	CHECK(weeks.back()[0].day == 2026y / November / 30);
	CHECK(weeks.back()[0].state == square::future);
	CHECK(weeks.back()[6].state == square::outside);
	CHECK(weeks.size() == 6);
	for(const auto& week: weeks)
	{
		for(std::size_t i = 0; i < 7; ++i)
		{
			CHECK(weekday{sys_days{week[i].day}}.iso_encoding() == i + 1);
		}
	}
	CHECK(years[0].first == 2026y / November / 1);
	CHECK(years[0].last == 2026y / November / 30);
}

TEST_CASE("each square's state follows the day's hours, a forgotten sign-out, an open visit, and today",
          "[year_calendar]")
{
	const auto years = november({
	  counted(2026y / November / 2, 0s),
	  counted(2026y / November / 3, 59min),
	  counted(2026y / November / 4, 1h + 59min),
	  counted(2026y / November / 5, 2h),
	  counted(2026y / November / 6, 3h),
	  forgotten(2026y / November / 9),
	  set_aside_only(2026y / November / 10),
	  open_now(today),
	});

	CHECK(find(years, 2026y / November / 2).state == square::under_1h);
	CHECK(find(years, 2026y / November / 3).state == square::under_1h);
	CHECK(find(years, 2026y / November / 4).state == square::h1_2);
	CHECK(find(years, 2026y / November / 5).state == square::h2_3);
	CHECK(find(years, 2026y / November / 6).state == square::h3_plus);
	CHECK(find(years, 2026y / November / 9).state == square::forgot);
	CHECK(find(years, today).state == square::here_now);

	// Only set-aside entries reads as no visit, but it is in the day list.
	const auto& aside = find(years, 2026y / November / 10);
	CHECK(aside.state == square::none);
	CHECK(aside.link);

	// No entries: no visit, and nothing to link to.
	const auto& empty = find(years, 2026y / November / 11);
	CHECK(empty.state == square::none);
	CHECK_FALSE(empty.link);

	// After today: not yet.
	const auto& tomorrow = find(years, 2026y / November / 27);
	CHECK(tomorrow.state == square::future);
	CHECK_FALSE(tomorrow.link);

	for(const auto day: {2026y / November / 2, 2026y / November / 6, 2026y / November / 9, today})
	{
		CHECK(find(years, day).link);
	}

	// What sum() would say of the same days.
	CHECK(years[0].days_attended == 7);
	CHECK(years[0].unknown_days == 1);
}

TEST_CASE("each square's label is the long date in the reader's order and what the day was", "[year_calendar]")
{
	const std::vector<day_record> days{
	  counted(2026y / November / 19, 2h + 2min),
	  forgotten(2026y / November / 25),
	  set_aside_only(2026y / November / 24),
	  open_now(today),
	};
	const auto years = november(days);
	CHECK(find(years, 2026y / November / 19).label == "Thursday, November 19, 2026: 2 h 2 min");
	CHECK(find(years, 2026y / November / 25).label == "Wednesday, November 25, 2026: forgot to sign out, hours unknown");
	CHECK(find(years, 2026y / November / 24).label ==
	      "Tuesday, November 24, 2026: no visit, every sign-in and sign-out set aside");
	CHECK(find(years, today).label == "Thursday, November 26, 2026: here now");
	CHECK(find(years, 2026y / November / 23).label == "Monday, November 23, 2026: no visit");
	CHECK(find(years, 2026y / November / 27).label == "Friday, November 27, 2026: not yet");

	const auto day_first = attendance::build_calendar(2026y / November / 1, 2026y / November / 30, days, today,
	                                                  display::date_format{.order = display::date_order::day_first});
	CHECK(find(day_first, 2026y / November / 19).label == "Thursday 19 November 2026: 2 h 2 min");
}

TEST_CASE("a range across two school years gives one calendar for each, named for it", "[year_calendar]")
{
	const std::vector<day_record> days{counted(2027y / July / 30, 1h), counted(2027y / August / 2, 2h)};
	const auto years = attendance::build_calendar(2026y / August / 1, 2027y / August / 31, days, 2027y / September / 1, {});
	REQUIRE(years.size() == 2);
	CHECK(years[0].name == "2026–27");
	CHECK(years[1].name == "2027–28");
	CHECK(years[0].first == 2026y / August / 1);
	CHECK(years[0].last == 2027y / July / 31);
	CHECK(years[1].first == 2027y / August / 1);
	CHECK(years[1].last == 2027y / August / 31);
	CHECK(years[0].days_attended == 1);
	CHECK(years[1].days_attended == 1);

	// 31 July 2027 is a Saturday: in the first calendar it is the last day,
	// and the Sunday after it is outside; the second starts with that week
	// too, its Monday to Saturday outside.
	CHECK(years[0].weeks.back()[5].day == 2027y / July / 31);
	CHECK(years[0].weeks.back()[5].state == square::none);
	CHECK(years[0].weeks.back()[6].state == square::outside);
	CHECK(years[1].weeks.front()[5].state == square::outside);
	CHECK(years[1].weeks.front()[6].day == 2027y / August / 1);
	CHECK(years[1].weeks.front()[6].state == square::none);
	CHECK(find(years, 2027y / July / 30).state == square::h1_2);
	CHECK(find(years, 2027y / August / 2).state == square::h2_3);
}

TEST_CASE("month names sit above the first week of each month", "[year_calendar]")
{
	const auto years = attendance::build_calendar(2026y / August / 1, 2026y / October / 31, {}, today, {});
	REQUIRE(years.size() == 1);
	// Week 0 holds 1 August (a Saturday); September's first Monday is the
	// 7th, in week 6; October's is the 5th, in week 10.
	using start = std::pair<std::size_t, std::string>;
	CHECK(years[0].month_starts == std::vector<start>{{0, "Aug"}, {6, "Sep"}, {10, "Oct"}});
}

TEST_CASE("the calendar's description names the range and its counts", "[year_calendar]")
{
	CHECK(attendance::calendar_description("the 2026–27 school year, August 1, 2026 to July 31, 2027", 51, 4) ==
	      "Calendar of the 2026–27 school year, August 1, 2026 to July 31, 2027: 51 days attended, 4 with unknown "
	      "hours.");
	CHECK(attendance::calendar_description("November 19, 2026", 1, 0) ==
	      "Calendar of November 19, 2026: 1 day attended, 0 with unknown hours.");
}

TEST_CASE("the calendar draws a link for each day in the list, and hides every other square", "[year_calendar]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	const auto years = november({counted(2026y / November / 19, 2h + 2min), set_aside_only(2026y / November / 24)});
	attendance::add_calendar(
	  &root, "record-calendar-heading", years, [](const calendar_year&) { return std::string{"November 2026"}; },
	  [](year_month_day day) { return "/attendance/student/7/days#day-" + attendance::iso_day(day); });
	const auto html = render(root);

	// It scrolls sideways in a region of its own, which a keyboard reaches
	// before the squares and which is named by the section's heading.
	{
		const auto scroll = html.find(R"(class="scroll-region cal-scroll")");
		REQUIRE(scroll != std::string::npos);
		const auto tag = html.substr(html.rfind('<', scroll), html.find('>', scroll) - html.rfind('<', scroll));
		CHECK(tag.find(R"(role="region")") != std::string::npos);
		CHECK(tag.find(R"(tabindex="0")") != std::string::npos);
		// The heading and the calendar's own sentence: the section the
		// heading names is a region of that name already (axe:
		// landmark-unique).
		CHECK(tag.find(R"(aria-labelledby="record-calendar-heading record-calendar-heading-cal-0")") !=
		      std::string::npos);
		CHECK(html.find(R"(id="record-calendar-heading-cal-0")") != std::string::npos);
	}

	// One group, described in one sentence, instead of 35 unnamed squares.
	CHECK(html.find(R"(role="group")") != std::string::npos);
	CHECK(html.find("Calendar of November 2026: 1 day attended, 0 with unknown hours.") != std::string::npos);
	// The two linked days, each named and tooltipped in words, never by title.
	CHECK(html.find(R"(href="/attendance/student/7/days#day-2026-11-19")") != std::string::npos);
	CHECK(html.find(R"(href="/attendance/student/7/days#day-2026-11-24")") != std::string::npos);
	CHECK(html.find("Thursday, November 19, 2026: 2 h 2 min") != std::string::npos);
	CHECK(html.find("icon-tooltip") != std::string::npos);
	CHECK(html.find("title=") == std::string::npos);
	std::size_t links = 0;
	for(auto at = html.find("<a "); at != std::string::npos; at = html.find("<a ", at + 1))
	{
		++links;
	}
	CHECK(links == 2);
	// A day not in the list still names its date to a pointer hovering it,
	// as decoration: no link, no tab stop, and the tooltip aria-hidden.
	const auto monday = html.find("Monday, November 23, 2026: no visit");
	REQUIRE(monday != std::string::npos);
	const auto opened = html.rfind('<', html.rfind('<', monday) - 1);
	CHECK(html.compare(opened, 6, "<span ") == 0);
	CHECK(html.find("hover-tooltip", opened) < monday);
	CHECK(html.find("tabindex", opened) > monday);
	// The legend says every state in words.
	for(const char* words: {"No visit", "Under 1 hour", "1 to 2 hours", "2 to 3 hours", "3 hours or more",
	                        "Forgot to sign out", "Here now", "Not yet"})
	{
		CHECK(html.find(words) != std::string::npos);
	}
}
