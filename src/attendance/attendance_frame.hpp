#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "attendance/attendance_routes.hpp"
#include "attendance/team_clock.hpp"
#include "auth/user_db.hpp"
#include "widgets/status_region.hpp"

// What the attendance screens share (attendance spec §5): the frame with the
// page's one <h1>, the tabs between the coach table, Team by day and
// Schedules, the date-range form, the sentence shown while the team's time
// zone is not configured, and how hours, times and names are written.
namespace attendance
{
	// "Now", injectable so a test can stand at a fixed instant. Empty is the
	// system clock.
	using now_fn = std::function<sys_seconds()>;
	sys_seconds now_from(const now_fn& now);

	// "3 h 25 min", "2 h", "30 min", "0 min": hours and minutes, the seconds
	// dropped. Never used for a day whose length is unknown — those say
	// "unknown hours" instead.
	std::string format_hours(std::chrono::seconds length);

	// A total of hours, as a table or a record's totals show it: "None
	// known" when nothing was counted and some days' hours are unknown —
	// never "0 min", which reads as a measured nothing.
	std::string total_hours_text(std::chrono::seconds hours, int unknown_days);

	// "3:02 pm" or "15:02" (the reader's clock), in the team's zone.
	std::string clock_time(sys_seconds at, const time_zone* zone, const display::date_format& formats);

	// "November 16, 2026, 9:00 pm": a date and its time, in the team's zone.
	std::string date_and_time(sys_seconds at, const time_zone* zone, const display::date_format& formats);

	// The name a screen shows for an account: the display name, the
	// username when that is blank, and auth::removed_member_name for an
	// account that no longer exists.
	std::string person_name(auth::user_db& users, long long user_id);

	// A row's header cell (th scope="row") holding a page link to `path`
	// named `label`: a student in the coach table, a schedule in the list, a
	// student in the at-risk table.
	Wt::WAnchor* add_row_header_link(Wt::WContainerWidget* row, const std::string& path, const std::string& label);

	// One tab of a row of view tabs: its id, words, path, and whether it is
	// the page showing.
	struct view_tab
	{
		std::string id, label, path;
		bool        current{false};
	};

	// A row of view tabs (a <nav> named `aria_label`, drawn as the admin
	// bar's tabs): each a page link a plain click follows in place, the
	// current one aria-current="page". The frame's Students, Team by day and
	// Schedules, and a schedule's Students and Dates. Returns the current
	// tab's link, or nullptr when none is current.
	Wt::WAnchor* add_view_tabs(Wt::WContainerWidget* parent, std::string_view aria_label,
	                           const std::vector<view_tab>& tabs);

	// The frame every attendance screen is drawn in: "Attendance" as the
	// page's <h1>, optionally the three tabs, then a status region and a body.
	class attendance_frame: public Wt::WContainerWidget
	{
	public:
		enum class tab
		{
			none,
			students,
			by_day,
			schedules,
		};

		// `range` is what the tabs carry forward. `status_id` names the
		// summary ("<status_id>-summary"... see attach) and live region.
		attendance_frame(tab current, const std::optional<range_text>& range, const std::string& status_id);

		Wt::WContainerWidget* body() { return m_body; }
		status_region&        status() { return m_status; }
		const status_region&  status() const { return m_status; }

		// Whether the screen draws tabs of its own under the frame's (a
		// schedule's Students and Dates). Then the frame's current tab is
		// the current section, aria-current="true", and the screen's own
		// tab is the page, as the admin bar's Content tab and its sub-tabs
		// are; otherwise the frame's tab is the page.
		void set_sub_tabs_drawn(bool drawn);

		void report(const std::string& message) { m_status.report(message); }
		void announce(const std::string& message) { m_status.announce(message); }

	private:
		Wt::WContainerWidget* m_body{nullptr};
		Wt::WAnchor*          m_current_tab{nullptr};
		status_region         m_status;
	};

	// The sentence each screen shows instead of its content while
	// NORTHTOWN_TIMEZONE is unset or unknown (spec §3: never UTC).
	void add_no_zone(Wt::WContainerWidget* parent);

	// The range form: From and To (date pickers), Show, and "Show this
	// school year" when another range is showing. Show moves to `path_for(range)`;
	// a date that is not one, or a range that ends before it starts, is
	// reported on `status` and nothing moves. `problem`, when the path's own
	// range was refused, is said first. Returns the "Show this school year"
	// link, or nullptr when the school year is what is showing, so a screen
	// that changes its own path in place can keep the link current.
	Wt::WAnchor* add_range_form(Wt::WContainerWidget* parent, const resolved_range& range, status_region& status,
	                            std::function<std::string(const std::optional<range_text>&)> path_for);
} // namespace attendance
