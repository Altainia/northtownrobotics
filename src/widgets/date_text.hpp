#pragma once

// A stored UTC Wt::WDateTime as the reader reads it: display:: text in the
// reader's order and clock, in `zone` (UTC when null). The one adapter from
// Wt's type to the pure formatter in src/display/, so no screen converts a
// WDateTime by hand.

#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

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

	// `now` as the wall time in `zone` (UTC's when null), in the zoneless form
	// an event's starts_at is stored in (the time its editor typed): what the
	// team's clock on the wall says. The schedule's "upcoming" compares with
	// it, and a new event starts at it.
	inline Wt::WDateTime wall_clock(std::chrono::sys_seconds now, const std::chrono::time_zone* zone)
	{
		using namespace std::chrono;
		const auto local = zone != nullptr ? zone->to_local(now) : local_seconds{now.time_since_epoch()};
		const auto day   = floor<days>(local);
		const year_month_day date{day};
		const hh_mm_ss       time{local - day};
		return Wt::WDateTime{Wt::WDate{static_cast<int>(date.year()), static_cast<int>(static_cast<unsigned>(date.month())),
		                               static_cast<int>(static_cast<unsigned>(date.day()))},
		                     Wt::WTime{static_cast<int>(time.hours().count()), static_cast<int>(time.minutes().count()),
		                               static_cast<int>(time.seconds().count())}};
	}

	// "Nov 19, 7:30 pm" / "19 Nov, 19:30", with the year when it is not this
	// year in `zone` (display::short_date_time). Empty for an invalid time.
	std::string short_when(const Wt::WDateTime& at_utc, const display::date_format& f,
	                       const std::chrono::time_zone* zone);

	// "November 19, 2026, 7:30 pm" (display::date_time). Empty for an invalid
	// time.
	std::string full_when(const Wt::WDateTime& at_utc, const display::date_format& f,
	                      const std::chrono::time_zone* zone);

	// "Thursday, November 19, 2026" (display::long_date): the day `at_utc`
	// falls on in `zone` (UTC's when null), with no time. Empty for an
	// invalid time.
	std::string long_day(const Wt::WDateTime& at_utc, const display::date_format& f,
	                     const std::chrono::time_zone* zone);
}
