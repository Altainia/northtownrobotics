#pragma once

#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WDate.h>

#include "display/date_format.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"

namespace tasks
{
	// The build-season timeline: a real <table>, never an SVG.
	//
	// altinf draws an SVG with no role, no <title> and no <desc>, plus an
	// accessible HTML agenda list it renders only on mobile — two
	// representations of one dataset, one of them inaccessible and one of
	// them usually hidden. A table gives a screen-reader user real row and
	// column semantics (<caption>, th scope="row" per task, th scope="col"
	// per day) and a sighted user the same bars, from one markup tree, so
	// axe-core passes with zero exclusions and no special pleading.
	//
	// Read-only: no writes, no version or transaction concerns. Unlike
	// board_view and task_editor it takes no permissions or capabilities —
	// render_tasks_screen only reaches this after the route-level
	// use_task_board check, and there is nothing here a viewer could do that
	// needs gating further than that.
	class timeline_view: public Wt::WContainerWidget
	{
	public:
		// `formats` is the reader's Dates and times (render_context::formats),
		// kept by value: the view lives on one page, and a change of setting
		// is made on another.
		// `check` is the sign-in re-check every window change runs first:
		// each one reads the tasks again (ui::actor_check's call-site rule).
		timeline_view(task_db& db, Wt::WDate window_start, int window_days, display::date_format formats,
		              ui::actor_check check);

	private:
		task_db&       m_db;
		Wt::WDate      m_window_start;
		int            m_window_days;
		display::date_format m_formats;
		ui::actor_check      m_check;
		Wt::WComboBox* m_window_size{nullptr};

		// Everything below the range controls: rebuilt wholesale on every
		// Previous/Today/Next/Apply, exactly as board_view rebuilds its
		// columns and leaves its own create-task control untouched.
		Wt::WContainerWidget* m_region{nullptr};

		void rebuild();
		void go_previous();
		void go_next();
		void go_today();
		void apply_window_size();
	};

	// Monday of the week containing `today`, in this codebase's ISO
	// convention (WDate::dayOfWeek() is 1=Monday..7=Sunday). Shared between
	// tasks_shell's default window and this view's own Today button so the
	// two can never quietly disagree about what "the current week" means.
	Wt::WDate week_start(const Wt::WDate& today);
} // namespace tasks
