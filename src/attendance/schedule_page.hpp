#pragma once

#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <chrono>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "attendance/schedules_screen.hpp"
#include "attendance/schedules_view.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/form_field.hpp"
#include "widgets/render_context.hpp"
#include "widgets/status_region.hpp"

namespace ui
{
	class modal_dialog;
} // namespace ui

namespace attendance
{
	// A schedule's page, /attendance/schedules/<id> (spec
	// 2026-12-17-attendance-lettering-design.md, "The screens"): its name,
	// threshold and span, "Edit name and threshold…", "Delete schedule…", then
	// two tabs (spec 2026-12-18-schedule-tabs-design.md, goal 3): Students,
	// the default, holds the At risk table and the Students (each with their
	// from date, Change… and Remove; "Assign students…"); Dates,
	// /attendance/schedules/<id>/dates, holds the Meetings (by month, with
	// Edit and Remove; "Add meetings from a pattern…", two steps: Next shows
	// the count, Add adds; "Add one meeting…"). A meeting's press returns to
	// Dates, a student's to Students. The Dates tab also lists the extra-
	// credit windows (spec 2026-12-18-extra-credit-design.md) among the
	// meetings, each tagged "Extra credit" with Edit and Remove ("Add extra
	// credit…"); a window's press returns to Dates too. /attendance/
	// schedules/<id>/edit, .../meetings/pattern, .../meetings/new,
	// .../meetings/<mid>, .../extra/new, .../extra/<eid>, .../students/assign
	// and .../students/<uid> are the same screen in another mode: that form
	// as a page, for a browser without JavaScript.
	//
	// Its one popup (#attendance-schedule-dialog) and its one question
	// (#attendance-schedule-confirm) are built in the constructor and
	// refilled per use. Every press re-checks first (may_write); a schedule
	// another tab deleted is said ("That schedule no longer exists.") and the
	// page redrawn without anything that writes.
	class schedule_page: public schedules_screen_base
	{
	public:
		// page: the schedule's Students tab; dates: its Dates tab; edit: its
		// name and threshold; pattern, meeting_new and meeting: the pattern,
		// Add one meeting and a meeting's Edit as pages; extra_new and extra:
		// Add extra credit and a window's Edit as pages; assign and student:
		// Assign students and a student's Change… as pages (`item` names the
		// meeting, the window or the student).
		enum class mode
		{
			page,
			dates,
			edit,
			pattern,
			meeting_new,
			meeting,
			extra_new,
			extra,
			assign,
			student,
		};

		schedule_page(schedules_deps deps, const render_context& ctx, long long id, mode m, long long item = 0);

		// Draws the body again, into a new container.
		void reload() { rebuild(); }

		// Test seams: press "Edit name and threshold…", press "Delete
		// schedule…", answer its question with Delete schedule; and the
		// screen's summary as it reads now.
		void        open_edit_for_test() { open_edit(); }
		void        delete_for_test();
		void        confirm_for_test();
		std::string summary_text() const;

		// The meetings' seams: open "Add meetings from a pattern…", fill its
		// fields, press Next and "Add N meetings"; open "Add one meeting…" or
		// a meeting's Edit, fill its fields, press Add meeting or Save; press
		// a meeting's Remove (which asks).
		void open_pattern_for_test() { open_pattern(); }
		void fill_pattern_for_test(weekday_set days, std::string start, std::string end, std::string first,
		                           std::string last);
		void pattern_next_for_test() { pattern_next(); }
		void pattern_add_for_test() { pattern_add(); }
		void open_meeting_new_for_test() { open_meeting(0); }
		void open_meeting_edit_for_test(long long mid) { open_meeting(mid); }
		void fill_meeting_for_test(std::string date, std::string start, std::string end);
		void save_meeting_for_test() { save_meeting(); }
		void remove_meeting_for_test(long long mid) { remove_pressed(mid); }

		// The extra-credit windows' seams: open "Add extra credit…" or a
		// window's Edit, fill its fields, press Save; press a window's Remove
		// (which asks).
		void open_extra_new_for_test() { open_extra(0); }
		void open_extra_edit_for_test(long long eid) { open_extra(eid); }
		void fill_extra_for_test(std::string date, std::string start, std::string end);
		void save_extra_for_test() { save_extra(); }
		void remove_extra_for_test(long long eid) { remove_extra_pressed(eid); }

		// The students' seams: open "Assign students…", tick a student, set
		// its from date, press Assign; open a student's Change…, press its
		// Save; press a student's Remove (which asks).
		void open_assign_for_test() { open_assign(); }
		void tick_student_for_test(long long uid, bool on);
		void set_from_for_test(const std::string& iso);
		void assign_for_test() { assign_pressed(); }
		void open_change_for_test(long long uid) { open_change(uid); }
		void save_change_for_test() { save_change(); }
		void remove_student_for_test(long long uid) { unassign_pressed(uid); }

		// What window.ntrScheduleFoldToggle reports: a fold's wrapper id and
		// 1 when it opened, 0 when it closed.
		void fold_toggled_for_test(const std::string& fold_id, int open) { fold_toggled(fold_id, open); }

	private:
		void draw(Wt::WContainerWidget* host) override;
		// Kept for the screen's life when `fold_id` is a fold the last draw
		// drew (At risk's or a month's), so the next redraw draws it as the
		// person left it; any other id, forged or stale, is ignored.
		void fold_toggled(const std::string& fold_id, int open);
		// How a fold is drawn: as the person last left it, else `by_default`.
		bool fold_open(const std::string& fold_id, bool by_default) const;
		void draw_actions(Wt::WContainerWidget* host, const schedule_entry& s);
		void draw_edit_form(Wt::WContainerWidget* host, const schedule_entry& s);
		// The Students tab (At risk, then the Students) and the Dates tab
		// (the Meetings), each drawn whole by its own method.
		void        draw_students_tab(Wt::WContainerWidget* host, const schedule_entry& s);
		void        draw_dates_tab(Wt::WContainerWidget* host);
		void        draw_at_risk(Wt::WContainerWidget* host, const schedule_entry& s);
		std::string facts_text(const schedule_entry& s);

		void draw_meetings(Wt::WContainerWidget* host);
		// A month's fold: drawn open by month_drawn_open unless the person
		// left it otherwise, its meetings and windows by day and time,
		// today's tinted and tagged, or a row in today's place when it has no
		// meeting.
		void draw_month(Wt::WContainerWidget* section, const std::vector<meeting>& month,
		                const std::vector<extra_credit>& windows, const time_zone* zone, year_month_day today);
		// A window's row in its month's table: the date and times, the tag,
		// "Inside a meeting: adds nothing" when the month's meetings cover
		// it, its length, Edit and Remove.
		void draw_extra_row(Wt::WContainerWidget* rows, const extra_credit& w, const std::vector<meeting>& month,
		                    const time_zone* zone, year_month_day today);

		// The pattern's form and the one meeting's form, into `holder`: the
		// popup's fresh div, or the page.
		void draw_pattern_form(Wt::WContainerWidget* holder);
		void draw_meeting_form(Wt::WContainerWidget* holder);
		void draw_extra_form(Wt::WContainerWidget* holder);
		// Draws the open form again with `draw_form`: the popup refilled, or
		// the page rebuilt.
		void redraw_form(void (schedule_page::*draw_form)(Wt::WContainerWidget*));
		// A refusal of the open form's press: its summary, in the popup or on
		// the page.
		void report_form(const std::string& sentence);
		// Copies what is typed into the drafts the forms are drawn from.
		void capture_pattern();
		void capture_meeting();
		void capture_extra();

		void             open_pattern();
		void             pattern_next();
		void             pattern_back();
		void             pattern_add();
		void             open_meeting(long long mid);
		void             save_meeting();
		void             remove_pressed(long long mid);
		void             remove_confirmed(long long mid);
		ui::confirmation remove_question(const meeting& m);
		// After a question's action: the focus on `id`, else `fallback`;
		// the summary when a refusal shows; autofocus without JavaScript.
		void focus_after_question(const std::string& id, std::string_view fallback);
		// The meeting being edited was removed elsewhere.
		void meeting_gone(ui::modal_dialog* dialog);

		void             open_extra(long long eid);
		void             save_extra();
		void             remove_extra_pressed(long long eid);
		void             remove_extra_confirmed(long long eid);
		ui::confirmation remove_extra_question(long long eid);
		// The window being edited or removed was removed elsewhere.
		void extra_gone(ui::modal_dialog* dialog);
		// The schedule's own page, on either tab: its forms are popups.
		bool in_popup() const { return m_mode == mode::page || m_mode == mode::dates; }
		// The popup's body emptied and a fresh holder in it, with the popup's
		// summary.
		Wt::WContainerWidget* refill_popup();
		// The current year and today in the team's zone, as `now` reads.
		std::chrono::year this_year() const;
		year_month_day    today() const;

		void             draw_students(Wt::WContainerWidget* host, const schedule_entry& s);
		void             draw_assign_form(Wt::WContainerWidget* holder);
		void             draw_change_form(Wt::WContainerWidget* holder);
		void             open_assign();
		void             assign_pressed();
		void             open_change(long long uid);
		void             save_change();
		void             unassign_pressed(long long uid);
		void             unassign_confirmed(long long uid);
		ui::confirmation unassign_question(long long uid, const std::string& name, const std::string& schedule);
		// The student being changed is no longer assigned (removed elsewhere).
		void assignment_gone(ui::modal_dialog* dialog);

		void open_edit();
		void save_pressed();
		void delete_pressed();
		void delete_confirmed();
		// Delete schedule's question, the same words and ids in the popup
		// and in place; on_confirm set, on_cancel the caller's.
		ui::confirmation delete_question(const std::string& name);
		// The schedule was deleted elsewhere: closes the popup toward the
		// summary, redraws without controls and says so.
		void schedule_gone(ui::modal_dialog* dialog);

		long long   m_id;
		mode        m_mode;
		std::string m_name; // as last drawn, for the heading once it is gone

		// By fold id (attendance-at-risk-fold, attendance-meetings-<yyyy>-<mm>-
		// fold), open or closed as the browser last reported; never stored.
		std::map<std::string, bool> m_folds;
		// The fold ids the last draw drew: the only ones a report may name.
		std::set<std::string> m_drawn_folds;

		ui::modal_dialog*    m_dialog{nullptr};
		ui::confirm_popup*   m_confirm{nullptr};
		status_region        m_dialog_status;
		schedule_form_fields m_fields;

		Wt::WWidget*     m_edit_open{nullptr};
		Wt::WPushButton* m_delete_open{nullptr};
		Wt::WWidget*     m_pattern_open{nullptr};
		Wt::WWidget*     m_meeting_new_open{nullptr};
		Wt::WWidget*     m_extra_new_open{nullptr};
		// Without JavaScript: the delete question is drawn in place.
		bool m_asking_delete{false};
		// Without JavaScript: the meeting whose Remove question is drawn in
		// place, or 0.
		long long m_asking_remove{0};
		// Without JavaScript: the window whose Remove question is drawn in
		// place, or 0.
		long long m_asking_extra_remove{0};

		// What the pattern's form is drawn from, kept across its two steps.
		struct pattern_draft
		{
			weekday_set days;
			std::string start, end, first, last;
		};
		struct pattern_fields
		{
			std::vector<std::pair<std::chrono::weekday, Wt::WCheckBox*>> days;
			Wt::WText*                                                   days_error{nullptr};
			form_field                                                   start, end, first, last;
		};
		pattern_draft  m_pattern;
		pattern_fields m_pattern_fields;
		// Step 2 (the count shown) holds the pattern Next read and its plan.
		std::optional<pattern> m_pending;
		pattern_plan           m_plan;

		// What the one meeting's form is drawn from; meeting_id 0 adds.
		struct meeting_draft
		{
			long long   meeting_id{0};
			std::string date, start, end;
		};
		struct meeting_fields
		{
			form_field date, start, end;
		};
		meeting_draft  m_meeting;
		meeting_fields m_meeting_fields;

		// What a window's form is drawn from (extra_id 0 adds), in fields
		// shaped as the meeting form's.
		struct extra_draft
		{
			long long   extra_id{0};
			std::string date, start, end;
		};
		extra_draft    m_extra;
		meeting_fields m_extra_fields;

		Wt::WWidget* m_assign_open{nullptr};
		// Without JavaScript: the student whose Remove question is drawn in
		// place, or 0.
		long long m_asking_unassign{0};

		// What Assign students is drawn from: the ticks and the from date
		// as typed (kept when a refusal redraws the list).
		struct assign_draft
		{
			std::vector<long long> ticked;
			std::string            from;
		};
		struct assign_fields
		{
			std::vector<std::pair<long long, Wt::WCheckBox*>> students;
			Wt::WContainerWidget*                             list{nullptr}; // the fieldset
			Wt::WText*                                        list_error{nullptr};
			form_field                                        from;
		};
		assign_draft  m_assign;
		assign_fields m_assign_fields;

		// What a student's Change… is drawn from.
		struct change_draft
		{
			long long   user_id{0};
			std::string name, from;
		};
		change_draft m_change;
		form_field   m_change_from;
	};
} // namespace attendance
