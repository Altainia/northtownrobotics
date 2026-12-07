#pragma once

// display::event_when for an event as stored: the adapter from an
// event_entry (Wt types, its flags) to the pure formatter in
// date_format.hpp, so date_format.cpp stays without Wt. Header-only.

#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <chrono>
#include <optional>
#include <string>

#include "content/event.hpp"
#include "display/date_format.hpp"

namespace display
{
	inline event_span span_of(const event_entry& e)
	{
		const auto day = [](const Wt::WDate& d) {
			return std::chrono::year{d.year()} / std::chrono::month{static_cast<unsigned>(d.month())} /
			       std::chrono::day{static_cast<unsigned>(d.day())};
		};
		const auto time = [](const Wt::WTime& t) {
			return std::chrono::seconds{t.hour() * 3600 + t.minute() * 60};
		};

		event_span span{.start_day = day(e.starts_at.date()), .start_time = {}, .end_time = {}, .end_day = {}};
		if(e.all_day)
		{
			// All day has no times, whatever else is stored.
			if(e.has_end_date && e.ends_at.isValid())
			{
				span.end_day = day(e.ends_at.date());
			}
			return span;
		}
		span.start_time = time(e.starts_at.time());
		if(e.ends_at.isValid())
		{
			if(e.has_end_date && e.ends_at.date() != e.starts_at.date())
			{
				span.end_day = day(e.ends_at.date());
			}
			if(e.has_end_time)
			{
				span.end_time = time(e.ends_at.time());
			}
		}
		return span;
	}

	// The event's line on the public schedule (date_format.hpp's event_when),
	// as its editor typed it: its own date and times, never moved by a zone,
	// with the year on a day outside `this_year`. The event must have a valid
	// start.
	inline std::string event_when(const event_entry& e, const date_format& f, std::chrono::year this_year)
	{
		return event_when(span_of(e), f, this_year);
	}
} // namespace display
