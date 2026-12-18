#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "attendance/attendance_frame.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/lettering.hpp"
#include "attendance/schedule_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/render_context.hpp"

namespace attendance
{
	// Every screen under /attendance/schedules (spec
	// 2026-12-17-attendance-lettering-design.md), chosen by r.schedule. For a
	// holder of view_attendance: routing (decide) has already 404'd everyone
	// else. While attendance::team_zone() is unset, every screen shows
	// add_no_zone and offers nothing that writes (schedule_db cannot check a
	// meeting against the spring-forward gap without a zone): decided here,
	// before a page is chosen, so every page inherits it.
	//
	// nullptr (the 404) without a store, for a route that is not schedules,
	// or naming a schedule, meeting or assignment that is gone.
	std::unique_ptr<Wt::WWidget> make_schedules_view(const render_context& ctx, const route& r, now_fn now = {});

	// The name-and-threshold form, in the popup or on its page: "Name"
	// (#attendance-schedule-name) and "Attendance required (% of scheduled
	// time)" (#attendance-schedule-threshold, a number field 1 to 100, read
	// by threshold_from as before). `parent` holds the form alone: it is
	// tracked as #attendance-schedule-form (ui::track_dirty), and the caller
	// adds the actions, its Save following that form (follow_schedule_form).
	// The error elements are the fields' own (<id>-error), for
	// mark_schedule_refusal.
	struct schedule_form_fields
	{
		Wt::WLineEdit* name{nullptr};
		Wt::WLineEdit* threshold{nullptr};
		Wt::WText*     name_error{nullptr};
		Wt::WText*     threshold_error{nullptr};
	};
	schedule_form_fields add_schedule_form(Wt::WContainerWidget* parent, const std::string& name, int threshold);

	inline constexpr std::string_view schedule_form_id = "attendance-schedule-form";

	// `save` (Create schedule or Save) is disabled while the form holds no
	// change, and reads `label` (ui::follow_dirty).
	void follow_schedule_form(Wt::WPushButton* save, std::string_view label);

	// Clears both fields' errors, marks the field a refusal is about (a name's
	// on Name, a threshold's on the threshold; anything else on neither) and
	// answers the sentence for the summary. The typing is never touched.
	std::string mark_schedule_refusal(const schedule_form_fields& fields, schedule_error e);

	// A press that writes, and the screen it was pressed on (constraints,
	// "Who"): view_attendance gone, or the team's zone unset since the page
	// was drawn.
	inline constexpr std::string_view schedules_refused_sentence = "You can no longer manage schedules.";
	inline constexpr std::string_view schedules_no_zone_sentence =
	  "Schedules cannot be changed until the team's time zone is set.";

	// The re-check every schedules press that writes runs first. signed_out:
	// the tab has been retired, return at once and touch nothing app-level.
	// refused: `sentence` says why, and the screen redraws without controls.
	struct press_check
	{
		enum class verdict
		{
			go,
			signed_out,
			refused,
		};
		verdict     what{verdict::go};
		std::string sentence;
	};
	press_check check_schedules_press(const ui::actor_check& check);

	// Every student assigned to `s`, with their figures and standing over
	// the meetings from their from date, `now` (unsorted; sort_worst_first
	// orders them). Reads each student's entries over the days the
	// schedule's meetings span, once.
	std::vector<risk_row> risk_rows_for(schedule_db& schedules, attendance_db& store, auth::user_db& users,
	                                    const schedule_entry& s, sys_seconds now, const time_zone* zone);
} // namespace attendance
