#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <string>

#include "attendance/schedules_screen.hpp"
#include "attendance/schedules_view.hpp"
#include "widgets/confirm_popup.hpp"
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
	// threshold and span, "Edit name and threshold…", "Delete schedule…" and
	// the At risk table. /attendance/schedules/<id>/edit is the same screen
	// in its edit mode: the name-and-threshold form as a page, for a browser
	// without JavaScript.
	//
	// Its one popup (#attendance-schedule-dialog) and its one question
	// (#attendance-schedule-confirm) are built in the constructor and
	// refilled per use. Every press re-checks first (may_write); a schedule
	// another tab deleted is said ("That schedule no longer exists.") and the
	// page redrawn without anything that writes.
	class schedule_page: public schedules_screen_base
	{
	public:
		enum class mode
		{
			page,
			edit,
		};

		schedule_page(schedules_deps deps, const render_context& ctx, long long id, mode m);

		// Draws the body again, into a new container.
		void reload() { rebuild(); }

		// Test seams: press "Edit name and threshold…", press "Delete
		// schedule…", answer its question with Delete schedule; and the
		// screen's summary as it reads now.
		void        open_edit_for_test() { open_edit(); }
		void        delete_for_test();
		void        confirm_for_test();
		std::string summary_text() const;

	private:
		void        draw(Wt::WContainerWidget* host) override;
		void        draw_actions(Wt::WContainerWidget* host, const schedule_entry& s);
		void        draw_edit_form(Wt::WContainerWidget* host, const schedule_entry& s);
		void        draw_at_risk(Wt::WContainerWidget* host, const schedule_entry& s);
		std::string facts_text(const schedule_entry& s);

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
		// Without JavaScript: the delete question is drawn in place.
		bool m_asking_delete{false};
	};
} // namespace attendance
