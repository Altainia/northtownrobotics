#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
#include <string>
#include <string_view>

#include "admin/notice_carrier.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/attendance_frame.hpp"
#include "attendance/schedule_db.hpp"
#include "display/date_format.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/render_context.hpp"

namespace Wt
{
	class WAnchor;
}

namespace ui
{
	class modal_dialog;
}

// What every screen under /attendance/schedules shares (schedules_view.cpp
// and schedule_page.cpp): the long-lived objects a press needs, the carried
// notice a page lands with, and the base that redraws into a new container
// and runs the press's re-check.
namespace attendance
{
	inline constexpr std::string_view schedule_heading_id  = "attendance-schedule-heading";
	inline constexpr std::string_view schedules_heading_id = "attendance-schedules-heading";

	// Whether this session runs scripts now.
	bool schedules_scripted();

	// A row's header cell (th scope="row") holding a page link to `path`
	// named `label`: a schedule in the list, a student in the at-risk table.
	Wt::WAnchor* add_row_header_link(Wt::WContainerWidget* row, const std::string& path, const std::string& label);

	// What every schedules screen keeps from the render_context, which is a
	// stack local that dies when the render returns.
	struct schedules_deps
	{
		attendance_db&                             store;
		auth::user_db&                             users;
		const display::date_format&                formats;
		now_fn                                     now;
		ui::actor_check                            check;
		std::function<void(admin::carried_notice)> carry_notice;
		// render_context::navigate: go_to's navigation.
		std::function<void(const std::string&)> navigate;
		// The signed-in account, the actor Assign students reads the roster
		// as.
		long long viewer{0};
	};

	schedules_deps schedules_deps_of(const render_context& ctx, now_fn now);

	// What a page without JavaScript, or a popup that navigated, left for
	// this screen: said as a toast, and the focus put where it was carried.
	// Plain HTML has no script to move the focus, so a page load reads
	// autofocus.
	void say_schedules_carried(attendance_frame& frame, Wt::WContainerWidget& root, const render_context& ctx);

	// A schedules screen whose body is drawn again, into a new container each
	// time (a rebuild may hold buttons, which Wt draws reliably only inside a
	// container that is itself new), under the frame's status.
	class schedules_screen_base: public attendance_frame
	{
	public:
		schedules_screen_base(schedules_deps deps, const std::string& status_id);

	protected:
		virtual void draw(Wt::WContainerWidget* host) = 0;

		void rebuild();

		// The press's re-check. False when the press must stop: signed out
		// (nothing more may be touched), or refused, in which case the popup
		// (when open) is closed, the screen redrawn without its controls and
		// the summary says why.
		bool may_write(ui::modal_dialog* dialog);

		// Closes the popup (when open) toward the frame's summary, which a
		// refusal of the whole press is about to fill.
		void close_toward_summary(ui::modal_dialog* dialog);

		// Says `text` on the page at `path` (carried across the navigation,
		// since a toast raised before a path change is dropped with it) with
		// the focus on `focus_id`, closes the popup when open, and goes there
		// (without JavaScript, the post is answered with a 302 to `path`).
		void go_to(const std::string& path, const std::string& text, std::string_view focus_id,
		           ui::modal_dialog* dialog);

		schedules_deps m_deps;
		schedule_db    m_db;
		// False once a press found view_attendance or the zone gone: the
		// screen is drawn without anything that writes.
		bool                  m_controls{true};
		Wt::WContainerWidget* m_outer{nullptr};
	};
} // namespace attendance
