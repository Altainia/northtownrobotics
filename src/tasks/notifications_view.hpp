#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "auth/user_db.hpp"
#include "tasks/task_db.hpp"

namespace tasks
{
	// The notifications screen at /tasks/notifications: every unread thing on
	// a task the viewer watches, newest first — task_db::unread_for's own
	// contract — with a Mark-all-read button that clears the whole list.
	//
	// Read-only apart from that one write. Like timeline_view, this takes no
	// permissions object: render_tasks_screen only reaches this after the
	// route-level use_task_board check, and requires_manage is false in
	// tasks_screens (every board user has notifications) — there is nothing
	// here a viewer could do that needs gating beyond "this is your own
	// list," which the viewer_id parameter itself already scopes.
	//
	// auth::user_db& is taken and stored by REFERENCE, never through
	// render_context — render_context is a stack local that dies when the
	// render returns, and capturing it into a widget member caused a
	// use-after-return Critical earlier in this project (see
	// task_editor.hpp's class comment). tasks_shell.cpp passes ctx.users
	// itself, exactly as it does for task_editor and comment_thread.
	class notifications_view: public Wt::WContainerWidget
	{
	public:
		notifications_view(task_db& db, long long viewer_id, auth::user_db& users);

	private:
		task_db&       m_db;
		long long      m_viewer_id{0};
		// The long-lived object, never render_context — see the class
		// comment above.
		auth::user_db& m_users;

		// Tears down every child and repopulates: the heading, either the
		// list or the empty-state sentence, and (only when there is
		// something to clear) the Mark-all-read button — so the widget
		// renders identically on a fresh request and after that button is
		// pressed, exactly as comment_thread.cpp's rebuild() does.
		void rebuild();
		void mark_all_read();
		// The spec's Surfaces section asks for "the full list, per-task
		// mark-read and mark-all-as-read" — task_db::mark_read is the data
		// half of that, already built and tested, but nothing called it
		// except mark_all_read's own loop. Marks every unread entry for
		// ONE task read (mark_read's watermark is per-task, not per
		// notification-instance, so a task with several unread rows loses
		// all of them together — the same thing "Mark all as read" does
		// for every watched task at once) and rebuilds.
		void mark_task_read(long long task_id);

		// "a removed member" for an actor id that no longer resolves,
		// matching comment_thread's own resolve_name and the tasks module's
		// convention generally — NOT admin/history_view.cpp's fallback,
		// which uses different wording for the same case.
		std::string resolve_name(long long actor_id) const;
		// entry.kind rendered as a full sentence, never the raw stored
		// token — task_db_collab.cpp's comment on notification_entry lists
		// the fixed set this must cover.
		std::string sentence_for(const notification_entry& entry) const;
	};
} // namespace tasks
