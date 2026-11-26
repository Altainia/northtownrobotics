#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "attendance/attendance_frame.hpp"
#include "attendance/attendance_routes.hpp"
#include "widgets/render_context.hpp"

namespace attendance
{
	// /attendance (the coach table) and /attendance/by-day (Team by day),
	// attendance spec §5. For a coach or an admin: routing (decide) has
	// already 404'd everyone else, and these screens write nothing.
	//
	// - The coach table: everyone with entries in the range, by their current
	//   name, with total hours, days attended and days with unknown hours,
	//   sortable by each column through plain links. Each name links to that
	//   person's record, the range carried along.
	// - Team by day: a chart of how many students came each day in the range
	//   (day_chart.hpp), the same counts as a table collapsed under "Show the
	//   table (N days)" (open on the /days form a bar links to), and the
	//   average by weekday, Monday to Sunday, over the days the team met.
	//
	// The range defaults to the current season. With NORTHTOWN_TIMEZONE not
	// configured, each says so and shows nothing else.
	//
	// nullptr when the context carries no attendance store, or the route is
	// neither screen; routing turns that into the site's 404.
	std::unique_ptr<Wt::WWidget> make_attendance_view(const render_context& ctx, const route& r, now_fn now = {});
} // namespace attendance
