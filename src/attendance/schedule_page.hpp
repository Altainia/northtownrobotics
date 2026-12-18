#pragma once

#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <chrono>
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
	// threshold and span, "Edit name and threshold…", "Delete schedule…", the
	// At risk table and the Meetings (by month, with Edit and Remove; "Add
	// meetings from a pattern…", two steps: Next shows the count, Add adds;
	// "Add one meeting…"). /attendance/schedules/<id>/edit, .../meetings/
	// pattern, .../meetings/new and .../meetings/<mid> are the same screen in
	// another mode: that form as a page, for a browser without JavaScript.
	//
	// Its one popup (#attendance-schedule-dialog) and its one question
	// (#attendance-schedule-confirm) are built in the constructor and
	// refilled per use. Every press re-checks first (may_write); a schedule
	// another tab deleted is said ("That schedule no longer exists.") and the
	// page redrawn without anything that writes.
	class schedule_page: public schedules_screen_base
	{
	public:
		// page: the schedule; edit: its name and threshold; pattern,
		// meeting_new and meeting: the pattern, Add one meeting and a
		// meeting's Edit as pages (meeting_id names the meeting).
		enum class mode
		{
			page,
			edit,
			pattern,
			meeting_new,
			meeting,
		};

		schedule_page(schedules_deps deps, const render_context& ctx, long long id, mode m, long long meeting_id = 0);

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

	private:
		void        draw(Wt::WContainerWidget* host) override;
		void        draw_actions(Wt::WContainerWidget* host, const schedule_entry& s);
		void        draw_edit_form(Wt::WContainerWidget* host, const schedule_entry& s);
		void        draw_at_risk(Wt::WContainerWidget* host, const schedule_entry& s);
		std::string facts_text(const schedule_entry& s);

		void draw_meetings(Wt::WContainerWidget* host);
		void draw_month(Wt::WContainerWidget* section, const std::vector<meeting>& month, const time_zone* zone,
		                std::chrono::year this_year);

		// The pattern's form and the one meeting's form, into `holder`: the
		// popup's fresh div, or the page.
		void draw_pattern_form(Wt::WContainerWidget* holder);
		void draw_meeting_form(Wt::WContainerWidget* holder);
		// Draws the open form again: the popup refilled, or the page rebuilt.
		void redraw_form();
		// A refusal of the open form's press: its summary, in the popup or on
		// the page.
		void report_form(const std::string& sentence);
		// Copies what is typed into the drafts the forms are drawn from.
		void capture_pattern();
		void capture_meeting();

		void             open_pattern();
		void             pattern_next();
		void             pattern_back();
		void             pattern_add();
		void             open_meeting(long long mid);
		void             save_meeting();
		void             remove_pressed(long long mid);
		void             remove_confirmed(long long mid);
		ui::confirmation remove_question(const meeting& m);
		// The meeting being edited was removed elsewhere.
		void meeting_gone(ui::modal_dialog* dialog);
		bool in_popup() const { return m_mode == mode::page; }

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

		ui::modal_dialog*    m_dialog{nullptr};
		ui::confirm_popup*   m_confirm{nullptr};
		status_region        m_dialog_status;
		schedule_form_fields m_fields;

		Wt::WWidget*     m_edit_open{nullptr};
		Wt::WPushButton* m_delete_open{nullptr};
		Wt::WWidget*     m_pattern_open{nullptr};
		Wt::WWidget*     m_meeting_new_open{nullptr};
		// Without JavaScript: the delete question is drawn in place.
		bool m_asking_delete{false};
		// Without JavaScript: the meeting whose Remove question is drawn in
		// place, or 0.
		long long m_asking_remove{0};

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
	};
} // namespace attendance
