#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "auth/user_db.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"

namespace tasks
{
	// The archive screen at /tasks/archive: every archived task, ordered as
	// the board orders its cards, each one an anchor to its own editor.
	//
	// Read-only, with no write controls of any kind. Archiving and
	// unarchiving are the editor's Archive/Unarchive button, gated on
	// archive_tasks; keeping the write in one place is what stops two
	// screens from disagreeing about what a refusal leaves behind. That is
	// also why this takes no permissions object: like timeline_view, the
	// route-level use_task_board check render_tasks_screen already applies
	// is the whole of the gating this screen needs (requires_manage is false
	// in tasks_screens — see its comment there).
	//
	// auth::user_db& is taken and stored by REFERENCE, never through
	// render_context — render_context is a stack local that dies when the
	// render returns, and capturing it into a widget member caused a
	// use-after-return Critical earlier in this project (see
	// task_editor.hpp's class comment).
	class archive_view: public Wt::WContainerWidget
	{
	public:
		// `check` is the sign-in re-check a press runs first, and `query` the
		// search in the address (archive_query_from; "" for none).
		archive_view(task_db& db, auth::user_db& users, ui::actor_check check, std::string query);

	private:
		task_db& m_db;
		// The long-lived object, never render_context — see above.
		auth::user_db&  m_users;
		ui::actor_check m_check;
		// search_query_text's spelling; "" for none.
		std::string m_query;

		// "a removed member" for an assignee id that no longer resolves,
		// matching notifications_view's and comment_thread's own resolve_name
		// and the tasks module's convention generally.
		std::string resolve_name(long long user_id) const;
	};
} // namespace tasks
