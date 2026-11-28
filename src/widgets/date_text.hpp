#pragma once

// A stored UTC Wt::WDateTime as the reader reads it: display:: text in the
// reader's order and clock, in `zone` (UTC when null). The one adapter from
// Wt's type to the pure formatter in src/display/, so no screen converts a
// WDateTime by hand.

#include <Wt/WDate.h>
#include <Wt/WDateTime.h>

#include <chrono>
#include <string>

#include "display/date_format.hpp"

namespace ui
{
	// A Wt::WDate as the chrono day display:: takes. Inline, so a screen
	// that needs only this links nothing new.
	inline std::chrono::year_month_day calendar_day(const Wt::WDate& d)
	{
		return std::chrono::year{d.year()} / std::chrono::month{static_cast<unsigned>(d.month())} /
		       std::chrono::day{static_cast<unsigned>(d.day())};
	}

	// "Nov 19, 7:30 pm" / "19 Nov, 19:30", with the year when it is not this
	// year in `zone` (display::short_date_time). Empty for an invalid time.
	std::string short_when(const Wt::WDateTime& at_utc, const display::date_format& f,
	                       const std::chrono::time_zone* zone);

	// "November 19, 2026, 7:30 pm" (display::date_time). Empty for an invalid
	// time.
	std::string full_when(const Wt::WDateTime& at_utc, const display::date_format& f,
	                      const std::chrono::time_zone* zone);
}
