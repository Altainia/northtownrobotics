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
	// a range (the current season by default), newest day first.
	//
	// - Each day: its visits (arrival to departure, and the length), a
	//   forgotten sign-out with "unknown hours" (never a guessed length), and
	//   every entry, a set-aside one struck through with its reason.
	// - Totals for the range.
	// - For a holder of edit_attendance, and only for them: "Add an entry" on
	//   each day and on another day, "Set aside" on each entry, and the
	//   correction log. Each press re-reads the actor (admin::refresh_actor),
	//   and attendance_db re-checks the grant inside the write, so a coach
	//   whose grant went while the page was open — or who never had it and
	//   built the request by hand — is refused and nothing is written
	//   (Review Focus 4).
	//
	// Routing (decide) has already 404'd anyone who may not see the record.
	// nullptr when the context carries no attendance store, the route is not
	// a record, or the account does not exist or is neither a student nor a
	// former student with entries — which routing turns into the site's 404.
	std::unique_ptr<Wt::WWidget> make_student_record_view(const render_context& ctx, const route& r, now_fn now = {});

	// One person's days from `first` to `last` (inclusive, local days in
	// `zone`), each derived as the record shows it, oldest first. A day whose
	// forgot_sign_out is true still has a forgotten sign-out NOW: a
	// correction that supplied the departure, or set the arrival aside, has
	// already been taken into account. The bell's Attendance notice asks this.
	std::vector<day_record> record_days(attendance_db& store, long long user_id, year_month_day first,
	                                    year_month_day last, sys_seconds now, const time_zone* zone);

	// The id of a day's section on the record, "day-YYYY-MM-DD": what a link
	// to one day of the record anchors to.
	std::string day_anchor(year_month_day day);

	// The bell's Attendance group (spec §6): one notice per forgotten
	// sign-out day this season that is still unresolved and not yet seen,
	// newest first (attendance_db::unseen_forgotten_days). Empty — never a
	// throw — unless the session is signed in as `owner_id`, the bell's
	// owner, in the student role: a coach's, an admin's or a mentor's bell
	// has no Attendance group, and nor does anyone's while NORTHTOWN_TIMEZONE
	// is unset. Asked on every page, so it is the cheap check first.
	//
	// Each links to the student's own record, anchored to that day. The
	// record's own path, not /attendance/me: that redirects, and the
	// redirect would drop the anchor.
	std::vector<attendance_notice> bell_notices(attendance_db& store, const auth::session_data& session,
	                                            long long owner_id, sys_seconds now);

	// "You didn't sign out on Wednesday 25 November. Ask a coach to add your
	// departure time."
	std::string forgotten_sign_out_sentence(year_month_day day);

	// A local time typed as "HH:MM" (or "HH:MM:SS", as some browsers send
	// it), from midnight. nullopt for anything else, 24:00 included.
	std::optional<std::chrono::seconds> parse_clock(std::string_view text);

	// A local date and time in `zone`, as an instant: nullopt for a time the
	// clocks skipped (spring forward); the earlier of the two for one they
	// passed twice (fall back).
	std::optional<sys_seconds> resolve_local(year_month_day day, std::chrono::seconds time, const time_zone* zone);
} // namespace attendance
