#pragma once

#include <Wt/WContainerWidget.h>

#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/status_region.hpp"

namespace tasks
{
	// One task's unread items, as the notifications screen lists them.
	struct notification_group
	{
		long long                       task_id{0};
		std::string                     task_title;
		std::vector<notification_entry> entries; // newest first
	};

	// unread_for's newest-first list, one group per task: the groups in the
	// order of each task's newest item, each group's items still newest
	// first. Grouped because read state is per task (task_db::mark_read keeps
	// one read time per task), so the only "mark read" that can exist is a
	// task's — one button per row cleared every row of that task at once.
	std::vector<notification_group> group_by_task(const std::vector<notification_entry>& newest_first);

	// The notifications screen at /tasks/notifications: every unread thing on
	// a task the viewer watches, grouped by task (group_by_task), newest
	// first — task_db::unread_for's own contract — with a Mark read beside
	// each group and a Mark-all-read button that clears the whole list.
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
		// `on_read` runs after either mark, so the bell's count and list
		// follow (render_context::refresh_notifications); empty is a no-op.
		// `formats` is the reader's Dates and times (render_context::formats,
		// northtown_app's live value). `check` is the sign-in re-check both
		// marks run first (ui::actor_check's call-site rule).
		notifications_view(task_db& db, long long viewer_id, auth::user_db& users,
		                   const display::date_format& formats, ui::actor_check check,
		                   std::function<void()> on_read = {});

	private:
		task_db&       m_db;
		long long      m_viewer_id{0};
		// The long-lived object, never render_context — see the class
		// comment above.
		auth::user_db& m_users;
		const display::date_format& m_formats;
		ui::actor_check       m_check;
		std::function<void()> m_on_read;

		// Built once (see the constructor): the heading, which takes focus
		// when nothing is left to mark; the status region a mark announces
		// through; and the body rebuild() replaces.
		Wt::WText*            m_heading{nullptr};
		status_region         m_status;
		Wt::WContainerWidget* m_body{nullptr};
		// The groups as rendered, top to bottom, and each one's Mark read:
		// where focus goes after a mark.
		std::vector<long long>                m_group_ids;
		std::map<long long, Wt::WPushButton*> m_mark_buttons;

		// Tears down the body and repopulates it: either the list or the
		// empty-state sentence, and (only when there is
		// something to clear) the Mark-all-read button — so the widget
		// renders identically on a fresh request and after that button is
		// pressed, exactly as comment_thread.cpp's rebuild() does.
		void rebuild();
		void mark_all_read();
		// Marks one task's unread items read (mark_read's watermark is per
		// task), rebuilds, moves focus to the next group's Mark read (the
		// previous one's when it was last, else the heading), announces it
		// and refreshes the bell. One group, one call.
		// By value: the pressed button, and the closure that owns its title,
		// are destroyed by rebuild() while this runs.
		void mark_task_read(long long task_id, std::string title);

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
