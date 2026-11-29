#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "auth/capability.hpp"
#include "tasks/task.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

namespace auth
{
	class user_db;
}

namespace Wt
{
	class WComboBox;
	class WPushButton;
} // namespace Wt


// Making a task (layout overhaul, goal 1).
//
// One body, `new_task_form`, builds both places it is used — the pattern
// src/attendance/correct_day.hpp set:
//
// - the board's "New task" popup (ui::modal_dialog, board_view.cpp), opened
//   by "+ New task" or a column's "+ Add to <column>", with JavaScript;
// - the page /tasks/new[/<column>] (new_task_page), for a browser without it.
//
// Title, Type, Column, Start, End and Assignees, then two buttons: "Create
// and open" (opens the new task, as creating always did) and "Create" (stays:
// the popup closes and the board announces "Created."; the page empties the
// form for the next one and says "Created."). Who may create is unchanged —
// permissions::create_tasks, re-derived at the press, never the render.
namespace tasks
{
	class assignee_picker;
	class task_db;

	enum class new_task_mode
	{
		popup,
		page,
	};

	struct new_task_context
	{
		task_db&             db;
		auth::user_db&       users;
		// What the form is drawn for: the session's, from when the screen
		// (or the popup) was built.
		auth::capability_set capabilities{0};
		// The sign-in re-check Create runs first; its answer, with the
		// settings re-read, is what a create is judged by
		// (ui::actor_check's call-site rule).
		ui::actor_check      check;
		long long            viewer_id{0};
	};

	class new_task_form: public Wt::WContainerWidget
	{
	public:
		// A task was created: its id, and whether it was "Create and open".
		// With no callback the form does the page's part itself: "Create and
		// open" opens the task, "Create" empties the form and announces.
		using created_fn = std::function<void(long long id, bool open)>;

		// `mode` says where the form is shown; what it does after a create
		// is decided by `on_created` (see created_fn).
		new_task_form(new_task_context ctx, std::optional<status> column, new_task_mode mode, status_region& status,
		              created_fn on_created);

		// Where focus goes when the popup opens: the title.
		Wt::WWidget* first_control() const;

		// ── Test seams: the fields as a person would fill them ───────────
		void        set_title_for_test(const std::string& title);
		void        set_type_for_test(long long type_id);
		void        set_dates_for_test(const std::string& start, const std::string& end);
		void        set_assignee_for_test(long long user_id, bool checked);
		void        create_for_test(bool open) { create(open); }
		status      column_for_test() const { return chosen_column(); }
		std::string title_for_test() const;
		std::string title_error_for_test() const;

	private:
		void   create(bool open);
		void   reset();
		status chosen_column() const;

		new_task_context m_ctx;
		status_region&   m_status;
		created_fn       m_on_created;

		form_field                                         m_title;
		form_field                                         m_type;
		form_field                                         m_column;
		form_field                                         m_start;
		form_field                                         m_end;
		// Index -> type id; index 0 is "No type" (0).
		std::vector<long long>                             m_type_ids;
		assignee_picker*                                   m_assignees{nullptr};
	};

	// /tasks/new[/<column>]: the form as a page of its own, for a browser
	// without JavaScript. A link back to the board, the status region, and
	// the form. The route (tasks_shell.cpp) refuses anyone who may not
	// create tasks with the site's 404 before this is built.
	class new_task_page: public Wt::WContainerWidget
	{
	public:
		new_task_page(new_task_context ctx, std::optional<status> column);

	private:
		status_region m_status;
	};
} // namespace tasks
