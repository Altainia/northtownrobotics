#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "attendance/team_clock.hpp"
#include "auth/session_data.hpp"
#include "display/date_format.hpp"

// Which attendance screen a path names, who may see it, and the date range it
// shows (attendance spec §5). No Wt: the rules here are what a test pins
// without an application, and what northtown_app dispatches on.
//
// The range and the sort order are path segments, not query parameters, so
// every link and every form works the same with JavaScript off: Wt keeps one
// session across internal-path changes, and the query string of a later
// request in that session is not visible to it.
//
//   /attendance/[range/<from>/<to>][/sort/<column>]   the coach table
//   /attendance/by-day[/range/<from>/<to>][/days]     Team by day
//   /attendance/student/<id>[/range/<from>/<to>][/days] one student's record
//   /attendance/me[/days]                             the viewer's own record
//   /attendance/student/<id>/day[/<YYYY-MM-DD>]       correcting one day of a
//                                                     record, as a page of its
//                                                     own (correct_day.hpp)
//
// "/days" opens the record's day list ("Show each day"), and Team by day's
// table ("Show the table").
//   /attendance/terminals                             (admin/terminals_view)
//
// Schedules and lettering (spec 2026-12-17-attendance-lettering-design.md),
// view_attendance alone, anything else under them the 404:
//   /attendance/schedules[/]                          the list
//   /attendance/schedules/new                         New schedule (no JS)
//   /attendance/schedules/<id>[/edit]                 a schedule (Students), its form
//   /attendance/schedules/<id>/dates                  a schedule's Dates tab
//   /attendance/schedules/<id>/meetings/new           Add meeting (no JS)
//   /attendance/schedules/<id>/meetings/pattern       Add meetings by pattern
//   /attendance/schedules/<id>/meetings/<mid>         one meeting (no JS)
//   /attendance/schedules/<id>/extra/new              Add extra credit (no JS)
//   /attendance/schedules/<id>/extra/<eid>            one extra-credit window (no JS)
//   /attendance/schedules/<id>/students/assign        Assign students (no JS)
//   /attendance/schedules/<id>/students/<uid>         one assignment (no JS)
// Nothing is mounted under /attendance/schedules/, so the bare
// /attendance/schedules reaches the application (unlike /attendance: see
// table_root), and nothing may be.
//
// <from> and <to> are YYYY-MM-DD, both inclusive. Anything else under
// /attendance is the site's ordinary 404.
namespace attendance
{
	enum class sort_column
	{
		name,
		hours,
		days,
		unknown_days,
	};

	struct sort_order
	{
		sort_column column{sort_column::name};
		bool        descending{false};

		bool operator==(const sort_order&) const = default;
	};

	// "name", "hours-desc", ...: the path segment for an order, and back.
	std::string               sort_slug(sort_order order);
	std::optional<sort_order> sort_named(std::string_view slug);

	// A range as the path spells it, unchecked: resolve_range says whether it
	// is a real one.
	struct range_text
	{
		std::string from;
		std::string to;

		bool operator==(const range_text&) const = default;
	};

	enum class screen_kind
	{
		not_found,
		table,
		by_day,
		record,
		own_record,
		terminals,
		// /attendance/student/<id>/day[/<date>]: the page a holder of
		// edit_attendance corrects one day on without JavaScript (with it,
		// the record's popup does the same). Without a date, it asks for
		// one first ("Add a missing day").
		correct_day,
		// Anything under /attendance/schedules: which one is route::schedule.
		schedules,
	};

	// Which schedules screen a /attendance/schedules path names. Ids are
	// positive, digits only, with no leading zero.
	struct schedule_route
	{
		enum class page
		{
			list,
			new_schedule,
			schedule,
			dates,
			edit,
			meeting_new,
			pattern,
			meeting,
			extra_new,
			extra,
			assign,
			student,
		};
		page      what{page::list};
		long long schedule_id{0}, meeting_id{0}, user_id{0}, extra_id{0};

		bool operator==(const schedule_route&) const = default;
	};

	struct route
	{
		screen_kind               kind{screen_kind::not_found};
		long long                 student_id{0};
		std::optional<range_text> range;
		sort_order                sort;
		// A record (or /attendance/me) with its day list open, or Team by
		// day with its table open: the "/days" form, which is what a link to
		// one day of either uses.
		bool days_open{false};
		// correct_day only: the day, or nullopt for the form that asks for
		// one.
		std::optional<year_month_day> day;
		// schedules only.
		std::optional<schedule_route> schedule;
	};

	// What `path` names, by its shape alone. Who may see it is decide()'s.
	route parse_route(std::string_view path);

	// The coach table's own link, WITH its trailing slash. Wt's httpd never
	// hands a bare "/attendance" to the application: the terminal resource
	// mounted at /attendance/terminal gives that segment a node of its own in
	// Wt's routing tree, with no entry point on it, and the application's
	// entry point (on "/") is only found from it for a path that continues
	// past it. "/attendance/" does, and so does every deeper path. The
	// Caddyfile redirects the bare form for anyone who types it.
	inline constexpr std::string_view table_root = "/attendance/";

	std::string table_path(const std::optional<range_text>& range, sort_order sort = {});
	// The coach table's own id, and so the fragment its sort links carry
	// (table_path(range, sort) + "#" + table_id): without JavaScript a sort
	// is a page load, and the fragment lands the reader on the table rather
	// than the top of the page. Never part of an internal path.
	inline constexpr std::string_view table_id = "students-table";
	std::string                       by_day_path(const std::optional<range_text>& range);
	// Team by day with its table open,
	// "/attendance/by-day[/range/<from>/<to>]/days": what a bar of its chart
	// links to, plus "#" + the bar's anchor.
	std::string by_day_days_path(const std::optional<range_text>& range);
	std::string record_path(long long student_id, const std::optional<range_text>& range = std::nullopt);
	// The record with its "Show each day" list open,
	// "/attendance/student/<id>[/range/<from>/<to>]/days". A link to one day
	// is this plus "#" + day_anchor(day): the server never sees a fragment,
	// so the path is what opens the list the day is in.
	std::string record_days_path(long long student_id, const std::optional<range_text>& range = std::nullopt);
	inline constexpr std::string_view own_record_path = "/attendance/me";
	// The page for correcting one day of a record without JavaScript,
	// "/attendance/student/<id>/day/<YYYY-MM-DD>", or with no day
	// "/attendance/student/<id>/day", which asks for the date first. No
	// range: the page is one day, and its link back opens the record's
	// school year at that day.
	std::string day_page_path(long long student_id, std::optional<year_month_day> day);

	// The schedules list's own link. Bare, unlike table_root: nothing is
	// mounted beneath it, so Wt's httpd hands it to the application.
	inline constexpr std::string_view schedules_root    = "/attendance/schedules";
	inline constexpr std::string_view new_schedule_path = "/attendance/schedules/new";
	std::string                       schedule_path(long long id);                      // .../<id>
	std::string                       schedule_edit_path(long long id);                 // .../<id>/edit
	std::string                       schedule_dates_path(long long id);                // .../<id>/dates
	std::string                       meeting_new_path(long long id);                   // .../<id>/meetings/new
	std::string                       pattern_path(long long id);                       // .../<id>/meetings/pattern
	std::string                       meeting_path(long long id, long long meeting_id); // .../<id>/meetings/<mid>
	std::string                       extra_new_path(long long id);                     // .../<id>/extra/new
	std::string                       extra_path(long long id, long long extra_id);     // .../<id>/extra/<eid>
	std::string                       assign_path(long long id);                        // .../<id>/students/assign
	std::string                       assigned_path(long long id, long long user_id);   // .../<id>/students/<uid>

	// The coach table, Team by day and every schedules screen:
	// view_attendance (coach, admin).
	bool may_view_team(const auth::session_data& session);
	// One record: view_attendance, or the student whose record it is. A
	// mentor or parent sees none, their own id included (spec §1).
	bool may_view_record(const auth::session_data& session, long long student_id);
	// Correcting a record: edit_attendance, on someone else's. What decides
	// whether the correction controls are drawn and whether the day page
	// answers; attendance_db asks again inside every write.
	bool may_correct_record(const auth::session_data& session, long long student_id);

	struct decision
	{
		enum class kind
		{
			// The site's ordinary 404: never a sign-in prompt or a 403.
			not_found,
			render,
			redirect,
		};
		kind        what{kind::not_found};
		std::string redirect_to;
	};

	// Whether the session may see `r`, and for /attendance/me where it goes:
	// a student to their own record, a holder of view_attendance to the
	// coach table (they have no record of their own), anyone else nowhere.
	// The terminals screen is decided by its own rule (the admin ROLE) in
	// northtown_app, and reads not_found here.
	decision decide(const route& r, const auth::session_data& session);

	// The path the member area's links are marked against. A student's
	// Attendance link targets own_record_path, which redirects to their
	// record, so the page they are actually on is record_path(their id):
	// read as own_record_path (and a ranged view of it as under it), so the
	// link says aria-current there. Every other path, and every other
	// viewer, is unchanged.
	std::string member_link_path(const std::string& path, const auth::session_data& session);

	// A range resolved against the calendar. With no range, or one that is
	// not two real dates in order, it is the current school year (the
	// season_range of team_clock), and `problem` says why when the path asked
	// for something else. `label` is in the reader's date order:
	// "the 2026–27 school year, August 1, 2026 to July 31, 2027".
	struct resolved_range
	{
		year_month_day first{};
		year_month_day last{}; // inclusive
		// The path's own range, or nullopt for the season: what every link
		// on the screen carries forward.
		std::optional<range_text>  carried;
		bool                       season{true};
		std::string                label;
		std::optional<std::string> problem;
	};
	// The longest range a screen shows, counting both ends: four whole school
	// years (one of them with a February 29), a whole high-school career. A
	// range builds a calendar square or a chart bar per day, so without a cap
	// one address — /attendance/me/range/0001-01-01/9999-12-31, open to any
	// student — built millions of widgets in one request and could take the
	// server down. resolve_range, usable_range and the range form all ask
	// range_too_long, so the three cannot disagree.
	inline constexpr int max_range_days = 4 * 365 + 1;
	bool                 range_too_long(year_month_day first, year_month_day last);

	// The path's range when it is two real dates in order, no longer than
	// max_range_days, else nullopt (the season): what a link drawn before the
	// range is resolved may carry.
	std::optional<range_text> usable_range(const std::optional<range_text>& range);

	resolved_range resolve_range(const std::optional<range_text>& range, sys_seconds now, const time_zone* zone,
	                             const display::date_format& formats);

	// [start, end) of the range as instants: local midnight to the local
	// midnight after its last day.
	std::pair<sys_seconds, sys_seconds> range_bounds(const resolved_range& range, const time_zone* zone);

	// "Friday, November 20, 2026", in the reader's order (display::long_date).
	std::string long_day(year_month_day day, const display::date_format& formats);
	// "November 20, 2026", in the reader's order (display::plain_date).
	std::string short_day(year_month_day day, const display::date_format& formats);
} // namespace attendance
