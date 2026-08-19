#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WTextArea.h>

#include <optional>
#include <string>
#include <vector>

#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "widgets/form_field.hpp"

namespace tasks
{
	// The comment thread mounted below task_editor at /tasks/<id>: every
	// comment on this task, oldest first, its "Mentioned:" line, Edit/Delete
	// for the author or a manage_tasks holder, and the form that posts a
	// new one.
	//
	// Six parameters, matching task_editor's own constructor exactly:
	// auth::user_db& is what lets this widget resolve an author id or a
	// mentioned id to a display name, and the roster a posted comment's own
	// @mentions resolve against. It is taken and stored by REFERENCE, never
	// through render_context — render_context is a stack local that dies
	// when the render returns, and capturing it into a widget member caused
	// a use-after-return Critical earlier in this project (see
	// task_editor.hpp's class comment and tasks_shell.cpp, which both record
	// the incident). tasks_shell.cpp passes ctx.users itself here, exactly
	// as it does for task_editor.
	class comment_thread: public Wt::WContainerWidget
	{
	public:
		comment_thread(task_db& db, long long task_id, const permissions& viewer_permissions,
		              auth::capability_set viewer_capabilities, long long viewer_id,
		              auth::user_db& users);

		// ── Test seams ────────────────────────────────────────────────────
		// perform_edit/perform_delete are only ever reachable through a
		// button this widget itself decided to render — which means an
		// unauthorised actor's refusal has no button to drive with
		// clicked().emit(), the technique build_post_form's own control
		// uses. These call the identical private path directly, exactly as
		// task_editor::save_for_test() calls save() regardless of whether
		// m_save exists, so the write-time may_moderate() recheck can be
		// exercised (and mutation-checked) even when the render-time gate
		// already refused the same actor a control to click.
		void perform_edit_for_test(long long comment_id, const std::string& body);
		void perform_delete_for_test(long long comment_id);

	private:
		task_db&             m_db;
		long long             m_task_id{0};
		// Stored for parity with task_editor's constructor and in case a
		// later round gates the post form on it; nothing here branches on
		// it today — commenting has no toggle of its own in `permissions`,
		// only the author/manage_tasks split the class comment above
		// describes.
		permissions           m_permissions;
		auth::capability_set  m_viewer_capabilities{0};
		long long             m_viewer_id{0};
		// The long-lived object, never render_context — see the class
		// comment above.
		auth::user_db&        m_users;

		// Set while a comment's inline edit form is open; cleared by Save,
		// Cancel, or a rebuild that no longer finds the comment editable
		// (deleted out from under it, or the actor's authority already
		// re-derived away).
		std::optional<long long> m_editing_id;

		Wt::WContainerWidget* m_list{nullptr};
		// The post form's own field, kept whole (not just its control) so a
		// blank submission has somewhere to put an error: post() checks
		// post_comment's return and calls set_field_error(m_body_field, …)
		// rather than silently rebuilding into a blank form with no
		// explanation, matching task_editor::save()'s own set_field_error
		// calls for the identical failure shape.
		form_field      m_body_field;
		Wt::WTextArea*  m_body_input{nullptr};

		// Tears down every child and repopulates: the heading, the comment
		// list, and the post form, all together — so the widget renders
		// identically on a fresh request and after any action, exactly as
		// task_editor.cpp's rebuild_history() does for its own container.
		void rebuild();

		void build_comment_row(Wt::WContainerWidget* item, const comment_entry& c);
		void build_edit_form(Wt::WContainerWidget* item, const comment_entry& c);
		void build_post_form();

		void post();
		// Re-fetches the comment fresh from the database and re-derives
		// authority from m_viewer_capabilities/m_viewer_id at the moment of
		// the click — never from whatever decided to show the button at
		// render time. Mirrors task_editor::save()'s "fresh" permissions
		// re-derivation.
		void perform_edit(long long comment_id, const std::string& body);
		void perform_delete(long long comment_id);

		std::optional<comment_entry> find_comment(long long comment_id);
		bool                          may_moderate(long long author_id) const;
		// "a removed member" for an id that no longer resolves, matching
		// history_view's own fallback and task_editor's assignee_list_text.
		std::string                   resolve_name(long long user_id) const;
		std::string                   mentioned_names(const std::vector<long long>& ids) const;
		std::string                   byline_text(const comment_entry& c) const;
	};
} // namespace tasks
