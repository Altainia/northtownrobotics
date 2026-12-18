#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "attendance/attendance_frame.hpp"
#include "attendance/attendance_routes.hpp"
#include "widgets/render_context.hpp"

namespace attendance
{
	// Every screen under /attendance/schedules (spec
	// 2026-12-17-attendance-lettering-design.md), chosen by r.schedule. For a
	// holder of view_attendance: routing (decide) has already 404'd everyone
	// else. While attendance::team_zone() is unset, every screen shows
	// add_no_zone and offers nothing that writes (schedule_db cannot check a
	// meeting against the spring-forward gap without a zone).
	//
	// nullptr when the route names no screen this build draws, or no
	// schedule, meeting or assignment it names exists; routing turns that
	// into the site's 404.
	std::unique_ptr<Wt::WWidget> make_schedules_view(const render_context& ctx, const route& r, now_fn now = {});
} // namespace attendance
