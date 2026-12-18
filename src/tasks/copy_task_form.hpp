#pragma once

#include <Wt/WContainerWidget.h>

#include <array>
#include <functional>
#include <string>

#include "tasks/new_task_form.hpp"
#include "tasks/task.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

namespace Wt
{
	class WComboBox;
	class WLineEdit;
} // namespace Wt

namespace ui
{
	class form_switch;
}

// Copying a task (spec 2026-12-17-checklists-copy-search-design.md, Part 2).
//
// One body, `copy_task_form`, asks the question in both places, as
// new_task_form does: the task page's and the quick look's popup (the editor's
// own `task-copy-dialog`, Task 3), and the page /tasks/<id>/copy
// (copy_task_page) for a browser without JavaScript.
//
// Title ("Copy of <title>"), Column (the board's first by default, never the
// source's), then a switch per part the source has when the form is drawn —
// Type, Description, Checklists (every box unticked), Assignees, Blocked by —
// each label naming what comes with it, then Cancel, "Create copy and open"
// and "Create copy". What a copy holds is task_db::copy_task's, read at the
// write: a part changed or gone since the form was drawn is copied as it is
// then. create_tasks is re-derived at the press, never the render, and a form
// that made a copy ignores every later press (a double click, a no-JavaScript
// double submit), so one form makes at most one task.
namespace tasks
{
	enum class copy_form_mode
	{
		popup,
		page,
	};

	enum class copy_part
	{
		type,
		description,
		checklists,
		assignees,
		blockers,
	};

	class copy_task_form: public Wt::WContainerWidget
	{
	public:
		// A copy was made: its id, whether it was "Create copy and open", and
		// the title the copy was given. With no callback the form opens the
		// copy for "and open" and announces otherwise.
		using created_fn = std::function<void(long long id, bool open, const std::string& title)>;

		copy_task_form(new_task_context ctx, long long source_id, copy_form_mode mode, status_region& status,
		               created_fn on_created);

		// The title field: where the popup puts the focus (and selects it),
		// and what the page autofocuses.
		Wt::WLineEdit* title_control() const;
		// A copy was made by this form; every press is ignored since.
		bool spent() const { return m_spent; }

		// ── Test seams: the fields as a person would fill them ───────────
		void        set_title_for_test(const std::string& title);
		void        set_column_for_test(status s);
		void        set_part_for_test(copy_part part, bool on);
		bool        part_shown_for_test(copy_part part) const;
		std::string part_label_for_test(copy_part part) const;
		void        create_for_test(bool open) { create(open); }
		std::string title_error_for_test() const;

	private:
		void create(bool open);

		new_task_context m_ctx;
		long long        m_source{0};
		status_region&   m_status;
		created_fn       m_on_created;
		bool             m_spent{false};

		form_field                      m_title;
		form_field                      m_column;
		std::array<ui::form_switch*, 5> m_parts{};
		std::array<std::string, 5>      m_labels{};
	};

	// /tasks/<id>/copy: the form as a page of its own, for a browser without
	// JavaScript. "Back to <title>", the status region, and the form; after a
	// copy that does not open, the toast and a fresh form for another. The
	// route (tasks_shell.cpp) answers the 404 for anyone without
	// create_tasks, a missing task or a review task before this is built.
	class copy_task_page: public Wt::WContainerWidget
	{
	public:
		copy_task_page(new_task_context ctx, long long source_id);

	private:
		void add_form();

		new_task_context      m_ctx;
		long long             m_source{0};
		status_region         m_status;
		Wt::WContainerWidget* m_holder{nullptr};
	};
} // namespace tasks
