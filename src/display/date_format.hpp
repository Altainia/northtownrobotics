#pragma once

// One formatter for every date and time a person reads, in the order they
// expect. Pure: no Wt, no database.

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace display
{
	enum class date_order
	{
		month_first,
		day_first,
		year_first
	};
	enum class order_setting
	{
		browser,
		month_first,
		day_first,
		year_first
	};

	// "browser" | "month" | "day" | "year"
	std::string_view to_slug(order_setting s);
	// Unknown text reads as browser.
	order_setting order_setting_from(std::string_view slug);

	// The order the first language of an Accept-Language header expects. An
	// empty header is month first (the team is in the United States); a header
	// that is present but not recognised is day first.
	date_order date_order_for(std::string_view accept_language);

	struct date_format
	{
		date_order order{date_order::month_first};
		bool       clock_24h{false};
	};

	date_format resolve(order_setting setting, bool clock_24h, std::string_view accept_language);

	// "Monday": a weekday on its own (a table of weekdays), in English.
	std::string weekday_name(std::chrono::weekday day);
	// "Mon": a weekday in a narrow column (the timeline's day headers).
	std::string short_weekday_name(std::chrono::weekday day);
	// "November" / "Nov": a month on its own (a chart's or calendar's month
	// labels), in English. No order to it, so no format.
	std::string month_name(std::chrono::month m);
	std::string short_month_name(std::chrono::month m);

	// Thursday, November 19, 2026 / Thursday 19 November 2026 / Thursday, 2026 November 19
	std::string long_date(std::chrono::year_month_day day, const date_format& f);
	// November 19, 2026 / 19 November 2026 / 2026 November 19
	std::string plain_date(std::chrono::year_month_day day, const date_format& f);
	// Two days, the year said once when they share it: August 3 to November
	// 25, 2026 / 3 August to 25 November 2026 / 2026 August 3 to November 25.
	// Different years name both in full; one day is plain_date.
	std::string date_range(std::chrono::year_month_day first, std::chrono::year_month_day last,
	                       const date_format& f);
	// Wednesday, November 25 / Wednesday 25 November (year first reads as month first)
	std::string bell_date(std::chrono::year_month_day day, const date_format& f);
	// Dec 4 / 4 Dec (year first reads as month first), and with_year:
	// Dec 4, 2026 / 4 Dec 2026 / 2026 Dec 4. A card's due date.
	std::string short_date(std::chrono::year_month_day day, const date_format& f, bool with_year);
	// 5:57 pm / 17:57
	std::string clock(std::chrono::seconds since_midnight, const date_format& f);
	// November 16, 2026, 9:00 pm
	std::string date_time(std::chrono::year_month_day day, std::chrono::seconds since_midnight,
	                      const date_format& f);
	// The same, for an instant shown in `zone` (UTC when null).
	std::string date_time(std::chrono::sys_seconds at, const date_format& f, const std::chrono::time_zone* zone);

	// An instant as a short date and the clock, in `zone` (UTC when null):
	// "Nov 19, 12:20 pm" / "19 Nov, 12:20", with the year when it is not
	// `this_year` ("Nov 19, 2025, 12:20 pm"). The task page's activity, the
	// board settings' change log and the admin overview's Recent changes.
	std::string short_date_time(std::chrono::sys_seconds at, const date_format& f,
	                            const std::chrono::time_zone* zone, std::chrono::year this_year);

	// The year it is now in `zone` (UTC when null): short_date_time's
	// this_year.
	std::chrono::year current_year(const std::chrono::time_zone* zone);

	// When an event is, as its editor typed it (wall times, no zone): its
	// day, its start time unless it is all day, and whichever end parts it
	// has. event_when.hpp builds one from an event_entry.
	struct event_span
	{
		std::chrono::year_month_day         start_day;
		std::optional<std::chrono::seconds> start_time;
		std::optional<std::chrono::seconds> end_time;
		// A later day than start_day, or nothing.
		std::optional<std::chrono::year_month_day> end_day;
	};

	// The public schedule's line for an event. A day outside `this_year`
	// (current_year in the team's zone) carries its year, as short_date_time
	// does: a December reader's January event is "Sat, Jan 9, 2027".
	//   Sat, Mar 14 · 9:00 am – 3:00 pm          an end time on the day
	//   Sat, Mar 14 · from 6:00 pm               no end
	//   Sat, Mar 14                              all day
	//   Fri, Apr 3 – Sun, Apr 5                  all day, several days
	//   Fri, Apr 3, 4:00 pm – Sun, Apr 5, 2:00 pm
	// Day first: "Sat 14 Mar" ("Sat 9 Jan 2027"); year first reads as month
	// first, and puts a year in front of the month, as short_date does.
	std::string event_when(const event_span& span, const date_format& f, std::chrono::year this_year);
}
