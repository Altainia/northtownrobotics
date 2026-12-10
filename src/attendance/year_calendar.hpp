#pragma once

#include <Wt/WContainerWidget.h>

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "attendance/team_clock.hpp"
#include "attendance/visits.hpp"
#include "display/date_format.hpp"

// The calendar a student's record leads with (attendance display spec, "The
// student record"): one square per day of the range, in columns of weeks
// with Monday at the top, shaded by the hours the day counted. The model is
// pure (build_calendar); the widget (add_calendar) draws it as HTML elements
// in a CSS grid, built on the server, so it works without JavaScript.
//
// Nothing the calendar shows is only in the calendar: every day it links to
// is in the record's day list below it, with the same hours in words.
namespace attendance
{
	// What one square shows.
	enum class square
	{
		// Not in the range (the blank days that pad its first and last weeks).
		outside,
		// No visit: no entries, or only set-aside ones.
		none,
		// A counted visit, by the day's counted hours: under 1 h (a counted
		// day of 0 min included), 1–2 h, 2–3 h, 3 h or more.
		under_1h,
		h1_2,
		h2_3,
		h3_plus,
		// A forgotten sign-out: hours unknown.
		forgot,
		// Today, with a visit still open: in the building now.
		here_now,
		// A day after today.
		future,
	};

	struct calendar_day
	{
		year_month_day day{};
		square         state{square::outside};
		// "Thursday, November 19, 2026: 2 h 2 min", in the reader's order:
		// the square's hidden name and its tooltip. Empty when outside.
		std::string label;
		// Whether the day is in the record's day list (it has entries, set
		// aside or not), and so whether its square is a link to it.
		bool link{false};
	};

	// One school year's calendar: the part of the range inside it.
	struct calendar_year
	{
		// "2026–27".
		std::string name;
		// Monday to Sunday, oldest week first.
		std::vector<std::array<calendar_day, 7>> weeks;
		// (week index, "Aug"): the column a month's name sits above.
		std::vector<std::pair<std::size_t, std::string>> month_starts;
		// The part of the range this calendar covers, inclusive.
		year_month_day first{};
		year_month_day last{};
		// Days in it with a visit that counts (a forgotten sign-out
		// included), and those whose hours are unknown: what sum() says
		// for the same days.
		int days_attended{0};
		int unknown_days{0};
	};

	// One calendar per school year the range [first, last] touches, oldest
	// first. `days` is the record's derive_days(), in any order; days outside
	// the range are ignored. `today` is the team's local day.
	std::vector<calendar_year> build_calendar(year_month_day first, year_month_day last,
	                                          const std::vector<day_record>& days, year_month_day today,
	                                          const display::date_format& formats);

	// "Calendar of the 2026–27 school year, August 1, 2026 to July 31, 2027:
	// 51 days attended, 4 with unknown hours." The calendar's one-sentence
	// description for a screen reader; `range` is what it covers, as the
	// range sentence names it.
	std::string calendar_description(const std::string& range, int days_attended, int unknown_days);

	// Draws `years` into `parent`: each a labelled group of squares in a box
	// that scrolls sideways on a narrow screen (the page never does), then
	// the legend, in words. A linked square is an <a> to `href_for(day)`,
	// with its label as hidden name and tooltip (ui::add_tooltip_link);
	// every other square is decoration, hidden and not focusable.
	// `range_for(year)` names what each calendar covers, for its description.
	// Each year's scrolling box is a region named by the element whose id is
	// `labelled_by` (the section's heading), and by the year's own heading
	// when there are several.
	void add_calendar(Wt::WContainerWidget* parent, std::string_view labelled_by,
	                  const std::vector<calendar_year>&                       years,
	                  const std::function<std::string(const calendar_year&)>& range_for,
	                  const std::function<std::string(year_month_day)>&       href_for);
} // namespace attendance
