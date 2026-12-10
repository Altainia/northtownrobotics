#pragma once

#include <Wt/WWidget.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "attendance/attendance_frame.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/visits.hpp"
#include "auth/session_data.hpp"
#include "widgets/attendance_notice.hpp"
#include "widgets/render_context.hpp"

namespace attendance
{
	class attendance_db;

	// /attendance/student/<id> (attendance spec §5): one person's record for
	// a range (the current school year by default).
	//
	// - The range's totals as three figures, then a calendar of the range
	//   (year_calendar.hpp), each square for a listed day a link into the
	//   day list below it.
	// - "Show each day (N)", a <details> closed unless the route is the
	//   /days form (route::days_open) or a correction was just made. Each
	//   day, newest first: its visits on one line ("5:57 pm to 7:59 pm",
	//   "Signed in 6:18 pm, never signed out"), its hours (a warning-coloured
	//   "Unknown" for a forgotten sign-out, never a guessed length), and
	//   every entry ("Sign-ins and sign-outs", each saying which it is), a
	//   set-aside one struck through with its reason.
	// - For a holder of edit_attendance, and only for them: "Correct this
	//   day" on each day and "Add a missing day" below the list, which open
	//   one popup (correct_day.hpp) — or, without JavaScript, are links to
	//   the day page — and the correction log, collapsed as "Corrections to
	//   this record (N)". Every save re-reads the actor (admin::refresh_actor),
	//   and attendance_db re-checks the grant inside the write, so a coach
	//   whose grant went while the page was open — or who never had it and
	//   built the request by hand — is refused and nothing is written
	//   (Review Focus 4). A save redraws the day, the totals and the
	//   calendar, closes the popup and returns focus to that day's button.
	//
	// Routing (decide) has already 404'd anyone who may not see the record.
	// nullptr when the context carries no attendance store, the route is not
	// a record, or the account does not exist or is neither a student nor a
	// former student with entries — which routing turns into the site's 404.
	std::unique_ptr<Wt::WWidget> make_student_record_view(const render_context& ctx, const route& r,
	                                                      now_fn now = {});

	// The id of a day's section on the record, "day-YYYY-MM-DD": what a link
	// to one day of the record anchors to.
	std::string day_anchor(year_month_day day);

	// The bell's Attendance group (spec §6): one notice per forgotten
	// sign-out day this school year that is still unresolved and not yet seen,
	// newest first (attendance_db::unseen_forgotten_days). Empty — never a
	// throw — unless the session is signed in as `owner_id`, the bell's
	// owner, in the student role: a coach's, an admin's or a mentor's bell
	// has no Attendance group, and nor does anyone's while NORTHTOWN_TIMEZONE
	// is unset. Asked on every page, so it is the cheap check first.
	//
	// Each links to the student's own record with its day list open
	// (record_days_path), anchored to that day. The record's own path, not
	// /attendance/me/days: that redirects, and the redirect would drop the
	// anchor.
	//
	// The sentence names the day in the reader's order (`formats`, the
	// session's): the bell is asked again after a Dates and times save.
	std::vector<attendance_notice> bell_notices(attendance_db& store, const auth::session_data& session,
	                                            long long owner_id, sys_seconds now,
	                                            const display::date_format& formats);

	// "You didn't sign out on Wednesday, November 25. Ask a coach to add your
	// departure time." (display::bell_date: no year, in the reader's order).
	std::string forgotten_sign_out_sentence(year_month_day day, const display::date_format& formats);

	// A local time typed as "HH:MM" (or "HH:MM:SS", as some browsers send
	// it), from midnight. nullopt for anything else, 24:00 included.
	std::optional<std::chrono::seconds> parse_clock(std::string_view text);

	// A local date and time in `zone`, as an instant: nullopt for a time the
	// clocks skipped (spring forward); the earlier of the two for one they
	// passed twice (fall back).
	std::optional<sys_seconds> resolve_local(year_month_day day, std::chrono::seconds time, const time_zone* zone);
} // namespace attendance
