#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>

#include "content/event.hpp"
#include "display/date_format.hpp"
#include "display/event_when.hpp"

using namespace std::chrono_literals;

namespace
{
	const auto day = std::chrono::year{2026} / 11 / 19;
}

TEST_CASE("long_date follows the order")
{
	CHECK(display::long_date(day, {display::date_order::month_first}) == "Thursday, November 19, 2026");
	CHECK(display::long_date(day, {display::date_order::day_first}) == "Thursday 19 November 2026");
	CHECK(display::long_date(day, {display::date_order::year_first}) == "Thursday, 2026 November 19");
}

TEST_CASE("plain_date has no weekday")
{
	CHECK(display::plain_date(day, {display::date_order::month_first}) == "November 19, 2026");
	CHECK(display::plain_date(day, {display::date_order::day_first}) == "19 November 2026");
	CHECK(display::plain_date(day, {display::date_order::year_first}) == "2026 November 19");
	CHECK(display::plain_date(std::chrono::year{2026} / 8 / 1, {display::date_order::day_first}) == "1 August 2026");
}

TEST_CASE("bell_date has no year")
{
	const auto d = std::chrono::year{2026} / 11 / 25;
	CHECK(display::bell_date(d, {display::date_order::month_first}) == "Wednesday, November 25");
	CHECK(display::bell_date(d, {display::date_order::day_first}) == "Wednesday 25 November");
	CHECK(display::bell_date(d, {display::date_order::year_first}) == "Wednesday, November 25");
}

TEST_CASE("clock")
{
	CHECK(display::clock(17h + 57min, {}) == "5:57 pm");
	CHECK(display::clock(17h + 57min, {.clock_24h = true}) == "17:57");
	CHECK(display::clock(0s, {}) == "12:00 am");
	CHECK(display::clock(12h, {}) == "12:00 pm");
	CHECK(display::clock(9h + 5min, {.clock_24h = true}) == "09:05");
	CHECK(display::clock(0s, {.clock_24h = true}) == "00:00");
	CHECK(display::clock(13h, {}) == "1:00 pm");
}

TEST_CASE("date_time")
{
	CHECK(display::date_time(std::chrono::year{2026} / 11 / 16, 21h, {}) == "November 16, 2026, 9:00 pm");
	CHECK(display::date_time(std::chrono::year{2026} / 11 / 16, 21h, {display::date_order::day_first, true}) ==
	      "16 November 2026, 21:00");
}

TEST_CASE("date_order_for table")
{
	using display::date_order;
	for(const char* tag: {"en-US", "en", "en-PH", "en-AS", "en-GU", "en-MP", "en-PR", "en-UM", "en-VI", "es-US"})
		CHECK(display::date_order_for(tag) == date_order::month_first);
	for(const char* tag: {"zh", "ja", "ko", "hu", "lt", "mn", "sv", "en-CA", "fr-CA", "eu", "fa", "zh-TW", "ja-JP"})
		CHECK(display::date_order_for(tag) == date_order::year_first);
	for(const char* tag: {"en-GB", "fr", "de", "es", "es-MX", "en-AU", "fr-FR", "pt-BR"})
		CHECK(display::date_order_for(tag) == date_order::day_first);
}

TEST_CASE("date_order_for header parsing")
{
	using display::date_order;
	CHECK(display::date_order_for("en-US,en;q=0.9") == date_order::month_first);
	CHECK(display::date_order_for("EN-gb") == date_order::day_first);
	CHECK(display::date_order_for("ja") == date_order::year_first);
	CHECK(display::date_order_for("") == date_order::month_first);
	CHECK(display::date_order_for("*") == date_order::day_first);
	CHECK(display::date_order_for(";;garbage") == date_order::day_first);
	CHECK(display::date_order_for("fr;q=0.8, en-US") == date_order::day_first);
	CHECK(display::date_order_for("  en-US ; q=0.5") == date_order::month_first);
	CHECK(display::date_order_for("fr-CA,fr;q=0.9") == date_order::year_first);
}

TEST_CASE("resolve and slugs")
{
	using display::date_order;
	using display::order_setting;
	CHECK(display::resolve(order_setting::day_first, false, "en-US").order == date_order::day_first);
	CHECK(display::resolve(order_setting::month_first, false, "en-GB").order == date_order::month_first);
	CHECK(display::resolve(order_setting::year_first, false, "").order == date_order::year_first);
	CHECK(display::resolve(order_setting::browser, true, "en-GB").order == date_order::day_first);
	CHECK(display::resolve(order_setting::browser, true, "en-GB").clock_24h);
	CHECK_FALSE(display::resolve(order_setting::browser, false, "en-GB").clock_24h);

	CHECK(display::order_setting_from("nonsense") == order_setting::browser);
	CHECK(display::order_setting_from("") == order_setting::browser);
	for(auto s:
	    {order_setting::browser, order_setting::month_first, order_setting::day_first, order_setting::year_first})
		CHECK(display::order_setting_from(display::to_slug(s)) == s);
	CHECK(display::to_slug(order_setting::browser) == "browser");
	CHECK(display::to_slug(order_setting::month_first) == "month");
	CHECK(display::to_slug(order_setting::day_first) == "day");
	CHECK(display::to_slug(order_setting::year_first) == "year");
}

TEST_CASE("weekday_name names a weekday in English, whatever the order")
{
	CHECK(display::weekday_name(std::chrono::Monday) == "Monday");
	CHECK(display::weekday_name(std::chrono::Sunday) == "Sunday");
}

TEST_CASE("month_name and short_month_name name a month in English, whatever the order")
{
	CHECK(display::month_name(std::chrono::January) == "January");
	CHECK(display::month_name(std::chrono::November) == "November");
	CHECK(display::short_month_name(std::chrono::January) == "Jan");
	CHECK(display::short_month_name(std::chrono::September) == "Sep");
	CHECK(display::short_month_name(std::chrono::December) == "Dec");
}

TEST_CASE("date_range says the year once when both days share it")
{
	const auto first = std::chrono::year{2026} / 8 / 3;
	const auto last  = std::chrono::year{2026} / 11 / 25;
	CHECK(display::date_range(first, last, {display::date_order::month_first}) == "August 3 to November 25, 2026");
	CHECK(display::date_range(first, last, {display::date_order::day_first}) == "3 August to 25 November 2026");
	CHECK(display::date_range(first, last, {display::date_order::year_first}) == "2026 August 3 to November 25");

	// Two years: each day in full.
	const auto next = std::chrono::year{2027} / 1 / 5;
	CHECK(display::date_range(last, next, {display::date_order::month_first}) ==
	      "November 25, 2026 to January 5, 2027");
	CHECK(display::date_range(last, next, {display::date_order::day_first}) == "25 November 2026 to 5 January 2027");

	// One day.
	CHECK(display::date_range(last, last, {display::date_order::month_first}) == "November 25, 2026");
}

TEST_CASE("short_date is the abbreviated month and the day, the year only when asked")
{
	const auto dec4 = std::chrono::year{2026} / 12 / 4;
	CHECK(display::short_date(dec4, {display::date_order::month_first}, false) == "Dec 4");
	CHECK(display::short_date(dec4, {display::date_order::day_first}, false) == "4 Dec");
	CHECK(display::short_date(dec4, {display::date_order::year_first}, false) == "Dec 4");
	CHECK(display::short_date(dec4, {display::date_order::month_first}, true) == "Dec 4, 2026");
	CHECK(display::short_date(dec4, {display::date_order::day_first}, true) == "4 Dec 2026");
	CHECK(display::short_date(dec4, {display::date_order::year_first}, true) == "2026 Dec 4");
}

TEST_CASE("short_date_time: a short date and the clock, the year only when it is another one")
{
	using namespace std::chrono;
	const auto at = sys_days{2026y / November / 19} + 18h + 20min;
	CHECK(display::short_date_time(at, {}, nullptr, 2026y) == "Nov 19, 6:20 pm");
	CHECK(display::short_date_time(at, {.order = display::date_order::day_first, .clock_24h = true}, nullptr,
	                               2026y) == "19 Nov, 18:20");
	CHECK(display::short_date_time(at, {}, nullptr, 2027y) == "Nov 19, 2026, 6:20 pm");
	// In the zone given: 18:20 UTC is 12:20 in Chicago.
	CHECK(display::short_date_time(at, {}, locate_zone("America/Chicago"), 2026y) == "Nov 19, 12:20 pm");
	// The day itself moves with the zone: 03:00 UTC is the evening before.
	CHECK(display::short_date_time(sys_days{2026y / November / 20} + 3h, {}, locate_zone("America/Chicago"),
	                               2026y) == "Nov 19, 9:00 pm");
	CHECK(display::current_year(nullptr) == year_month_day{floor<days>(system_clock::now())}.year());
}

TEST_CASE("short_weekday_name is three letters")
{
	CHECK(display::short_weekday_name(std::chrono::Monday) == "Mon");
	CHECK(display::short_weekday_name(std::chrono::Sunday) == "Sun");
}

TEST_CASE("date_time of an instant converts to the zone")
{
	// 01:30 UTC on the 20th is 7:30 pm on the 19th in Chicago.
	const auto at = std::chrono::sys_days{std::chrono::year{2026} / 11 / 20} + 1h + 30min;
	CHECK(display::date_time(at, {}, std::chrono::locate_zone("America/Chicago")) == "November 19, 2026, 7:30 pm");
	CHECK(display::date_time(at, {display::date_order::day_first, true}, nullptr) == "20 November 2026, 01:30");
}

namespace
{
	// An event as the editor stores it (content/event.hpp): the date, the
	// start time unless all day, and whichever end parts are ticked.
	event_entry event_at(Wt::WDate date, std::optional<Wt::WTime> start, std::optional<Wt::WTime> end_time = {},
	                     std::optional<Wt::WDate> end_date = {})
	{
		event_entry e;
		e.title        = "Event";
		e.all_day      = !start.has_value();
		e.starts_at    = Wt::WDateTime{date, start.value_or(Wt::WTime{0, 0})};
		e.has_end_time = end_time.has_value();
		e.has_end_date = end_date.has_value();
		if(e.has_end_time || e.has_end_date)
		{
			e.ends_at = Wt::WDateTime{end_date.value_or(date), end_time.value_or(Wt::WTime{0, 0})};
		}
		return e;
	}

	const display::date_format month_12{display::date_order::month_first, false};
	const display::date_format day_24{display::date_order::day_first, true};
	const display::date_format year_12{display::date_order::year_first, false};
	// The year the reader is in, for the cases where every date is in it.
	constexpr std::chrono::year this_year{2026};
} // namespace

TEST_CASE("event_when: a start and an end time on one day")
{
	const auto e = event_at({2026, 3, 14}, Wt::WTime{9, 0}, Wt::WTime{15, 0});
	CHECK(display::event_when(e, month_12, this_year) == "Sat, Mar 14 · 9:00 am – 3:00 pm");
	CHECK(display::event_when(e, day_24, this_year) == "Sat 14 Mar · 09:00 – 15:00");
	CHECK(display::event_when(e, year_12, this_year) == "Sat, Mar 14 · 9:00 am – 3:00 pm");
}

TEST_CASE("event_when: the date order and the clock are separate choices")
{
	// Day first with a 12-hour clock, and month first with a 24-hour one:
	// neither choice may follow the other.
	const display::date_format day_12{display::date_order::day_first, false};
	const display::date_format month_24{display::date_order::month_first, true};
	const auto                 e = event_at({2026, 3, 14}, Wt::WTime{9, 0}, Wt::WTime{15, 0});
	CHECK(display::event_when(e, day_12, this_year) == "Sat 14 Mar · 9:00 am – 3:00 pm");
	CHECK(display::event_when(e, month_24, this_year) == "Sat, Mar 14 · 09:00 – 15:00");

	const auto two_days = event_at({2026, 4, 3}, Wt::WTime{16, 0}, Wt::WTime{14, 0}, Wt::WDate{2026, 4, 5});
	CHECK(display::event_when(two_days, day_12, this_year) == "Fri 3 Apr, 4:00 pm – Sun 5 Apr, 2:00 pm");
}

TEST_CASE("event_when: a start time and no end")
{
	const auto e = event_at({2026, 3, 14}, Wt::WTime{18, 0});
	CHECK(display::event_when(e, month_12, this_year) == "Sat, Mar 14 · from 6:00 pm");
	CHECK(display::event_when(e, day_24, this_year) == "Sat 14 Mar · from 18:00");
}

TEST_CASE("event_when: all day, one day")
{
	const auto e = event_at({2026, 3, 14}, std::nullopt);
	CHECK(display::event_when(e, month_12, this_year) == "Sat, Mar 14");
	CHECK(display::event_when(e, day_24, this_year) == "Sat 14 Mar");
}

TEST_CASE("event_when: all day, several days")
{
	const auto e = event_at({2026, 4, 3}, std::nullopt, std::nullopt, Wt::WDate{2026, 4, 5});
	CHECK(display::event_when(e, month_12, this_year) == "Fri, Apr 3 – Sun, Apr 5");
	CHECK(display::event_when(e, day_24, this_year) == "Fri 3 Apr – Sun 5 Apr");
}

TEST_CASE("event_when: times on two different days")
{
	const auto e = event_at({2026, 4, 3}, Wt::WTime{16, 0}, Wt::WTime{14, 0}, Wt::WDate{2026, 4, 5});
	CHECK(display::event_when(e, month_12, this_year) == "Fri, Apr 3, 4:00 pm – Sun, Apr 5, 2:00 pm");
	CHECK(display::event_when(e, day_24, this_year) == "Fri 3 Apr, 16:00 – Sun 5 Apr, 14:00");
}

TEST_CASE("event_when: a start time and a later end day with no end time")
{
	const auto e = event_at({2026, 4, 3}, Wt::WTime{16, 0}, std::nullopt, Wt::WDate{2026, 4, 5});
	CHECK(display::event_when(e, month_12, this_year) == "Fri, Apr 3, 4:00 pm – Sun, Apr 5");
}

TEST_CASE("event_when: a day outside this year carries its year")
{
	const auto e = event_at({2027, 1, 9}, Wt::WTime{9, 0}, Wt::WTime{15, 0});
	CHECK(display::event_when(e, month_12, this_year) == "Sat, Jan 9, 2027 · 9:00 am – 3:00 pm");
	CHECK(display::event_when(e, day_24, this_year) == "Sat 9 Jan 2027 · 09:00 – 15:00");
	CHECK(display::event_when(e, month_12, std::chrono::year{2027}) == "Sat, Jan 9 · 9:00 am – 3:00 pm");

	const auto last_year = event_at({2025, 3, 14}, std::nullopt);
	CHECK(display::event_when(last_year, month_12, this_year) == "Fri, Mar 14, 2025");
}

TEST_CASE("event_when: December into January gives the year to the day outside this year")
{
	const auto e = event_at({2026, 12, 31}, std::nullopt, std::nullopt, Wt::WDate{2027, 1, 2});
	// Read in December 2026: the end is next year.
	CHECK(display::event_when(e, month_12, std::chrono::year{2026}) == "Thu, Dec 31 – Sat, Jan 2, 2027");
	CHECK(display::event_when(e, day_24, std::chrono::year{2026}) == "Thu 31 Dec – Sat 2 Jan 2027");
	// Read in January 2027: the start is last year.
	CHECK(display::event_when(e, month_12, std::chrono::year{2027}) == "Thu, Dec 31, 2026 – Sat, Jan 2");

	const auto timed = event_at({2026, 12, 31}, Wt::WTime{20, 0}, Wt::WTime{1, 0}, Wt::WDate{2027, 1, 1});
	CHECK(display::event_when(timed, month_12, std::chrono::year{2026}) ==
	      "Thu, Dec 31, 8:00 pm – Fri, Jan 1, 2027, 1:00 am");
}
