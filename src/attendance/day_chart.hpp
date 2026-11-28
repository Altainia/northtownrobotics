#pragma once

#include <Wt/WContainerWidget.h>

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "attendance/team_clock.hpp"
#include "display/date_format.hpp"

// The chart Team by day leads with (attendance display spec, "Team by day"):
// one bar per day with at least one student present, in date order, its
// height the number of students against an axis from 0. The model is pure
// (build_day_chart); the widget (add_day_chart) draws it as HTML elements in
// a CSS grid, built on the server, so it works without JavaScript.
//
// Nothing the chart shows is only in the chart: every bar's day and count is
// a row of the table below it.
namespace attendance
{
	struct chart_bar
	{
		year_month_day day{};
		int            students{0};
		// Saturday or Sunday: the second shade. No other meaning is encoded.
		bool weekend{false};
		// "Saturday, November 21, 2026: 10 students", in the reader's order:
		// the bar's hidden name and its tooltip.
		std::string label;
		// "day-2026-11-21": the id of the day's row in the table.
		std::string anchor;
	};

	struct day_chart
	{
		// Oldest first.
		std::vector<chart_bar> bars;
		// The top of the axis: the largest count rounded up to a multiple of
		// 3 (so the gridlines at each third are whole numbers), at least 3.
		int axis_max{3};
		// (bar index, "August"): the bar a month's name starts under.
		std::vector<std::pair<std::size_t, std::string>> month_starts;
		// "Students at each of 50 days, August 3 to November 25, 2026. Fewest
		// 4, most 11." The chart's one sentence for a screen reader; empty
		// when there are no bars.
		std::string description;
	};

	// `counts` is students per day, in any order; a day with 0 has no bar.
	day_chart build_day_chart(const std::vector<std::pair<year_month_day, int>>& counts,
	                          const display::date_format&                        formats);

	// Draws `chart` into `parent`: the axis, its gridlines, the bars as links
	// to `href_for(bar)` (each with its label as hidden name and tooltip,
	// ui::add_tooltip_link), the month names, in a box that scrolls sideways
	// on a narrow screen (the page never does), then the legend in words.
	// The scrolling box is a region named by the element whose id is
	// `labelled_by` (the chart's heading).
	void add_day_chart(Wt::WContainerWidget* parent, std::string_view labelled_by, const day_chart& chart,
	                   const std::function<std::string(const chart_bar&)>& href_for);
} // namespace attendance
