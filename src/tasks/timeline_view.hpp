#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WDate.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/quick_look.hpp"
#include "tasks/task_db.hpp"
#include "tasks/tasks_routes.hpp"
#include "tasks/timeline_layout.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/status_region.hpp"

namespace ui
{
	class confirm_popup;
	class modal_dialog;
}

namespace tasks
{
	class task_editor;

	// How the timeline is shown: every member has a default.
	struct timeline_options
	{
		// The view, as its path spells it (timeline_spec_from).
		timeline_spec                 spec{};
		display::date_format          formats{};
		// The team's zone, for which day is today and the default window's
		// Monday; nullptr reads both in UTC.
		const std::chrono::time_zone* zone{nullptr};
		// A test's today; unset, today_in(zone).
		std::optional<Wt::WDate>      today;
		// For the quick look's task editor, as the task page passes them.
		std::filesystem::path         media_dir;
		std::string                   site_url;
		// Run each time the quick look opens on a task, after it has marked
		// the viewer's notifications on it read (quick_look_deps::on_viewed).
		std::function<void()>         on_viewed;
	};

	// The build-season timeline: a real <table>, never an SVG.
	//
	// A table gives a screen-reader user real row and column semantics
	// (<caption>, th scope="row" per task, th scope="col" per day, a
	// th scope="rowgroup" per type) and a sighted user the same bars, from one
	// markup tree. Every element also carries its role explicitly, because
	// the narrow layout changes their display and a browser then drops the
	// implicit ones.
	//
	// The view is its path: the window, its length and whose tasks are all in
	// options.spec, and every control that changes them is a link
	// (ui::page_link + ui::in_session). The only presses handled here are the
	// person select's Show and a task name's plain click, which opens the
	// quick look over the timeline.
	class timeline_view: public Wt::WContainerWidget
	{
	public:
		// `check` is the sign-in re-check every press runs first
		// (ui::actor_check's call-site rule). `users` is kept by reference:
		// the long-lived store, never a render_context.
		timeline_view(task_db& db, auth::user_db& users, ui::actor_check check, long long viewer_id,
		              timeline_options options);
		~timeline_view() override;

		// ── Test seams ────────────────────────────────────────────────────
		// As a plain click on a task's name.
		void               open_quick_look_for_test(long long task_id);
		// The open quick look's editor; null when none is showing.
		task_editor*       quick_look_for_test() const;
		// As the browser's close (Escape, Close, an outside click).
		void               close_dialog_for_test();
		// The DOM id the last close sent focus to.
		const std::string& focus_returned_to_for_test() const;

	private:
		task_db&         m_db;
		auth::user_db&   m_users;
		ui::actor_check  m_check;
		long long        m_viewer_id{0};
		timeline_options m_options;
		Wt::WDate        m_today;
		// The window's first day: spec.from, or this week's Monday.
		Wt::WDate        m_from;
		// The caption's ", <name>'s tasks" for a person view.
		std::string      m_person_name;

		status_region         m_status;
		Wt::WAnchor*          m_today_link{nullptr};
		// Everything below the controls: the table and the undated note,
		// rebuilt inside a fresh container on every redraw.
		Wt::WContainerWidget* m_region{nullptr};
		// The rows last drawn: each task's name link, and its title (for a
		// task deleted outright while its quick look was being opened).
		std::map<long long, Wt::WAnchor*> m_name_links;
		std::map<long long, std::string>  m_titles;

		ui::modal_dialog*           m_dialog{nullptr};
		// The quick look's confirmation popup (quick_look_deps::confirm).
		ui::confirm_popup* m_confirm{nullptr};
		std::unique_ptr<quick_look> m_quick_look;

		void build_controls(const std::vector<auth::capability_holder>& board_users);
		void show_person(long long person_id);
		void redraw();
	};
} // namespace tasks
