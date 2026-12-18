#pragma once

#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <functional>
#include <string>
#include <vector>

#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/attendance_notice.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/status_region.hpp"

namespace tasks
{
	// The rows loaded for one task, as the notifications screen lists them.
	struct notification_group
	{
		long long                       task_id{0};
		std::string                     task_title;
		std::vector<notification_entry> entries; // newest first
	};

	// A newest-first list of rows, one group per task: the groups in the
	// order of each task's newest row, each group's rows still newest first.
	// Grouping is only for reading (a task's title once, its rows under it);
	// each row is still marked on its own. It is within the rows given, so a
	// task may head a group on more than one page.
	std::vector<notification_group> group_by_task(const std::vector<notification_entry>& newest_first);

	// entry.kind as a verb phrase about "this task" ("edited this task"),
	// never the raw stored token. Every kind task_db writes has its own; anything else
	// is "updated this task". Public so a test can hold it to that.
	std::string verb_phrase(const std::string& kind);

	// The notifications page at /notifications (and, without JavaScript, its
	// older pages at /notifications/before/<id>): the
	// viewer's stored notifications, newest first, grouped under their task
	// (group_by_task). Each row has its own Mark read, or Mark unread on a
	// read one; read rows are listed only when the member's "Show read
	// notifications" (task_user_prefs, saved here) is on. Mark all as read
	// is offered whenever anything is unread. 50 rows, then "Show older
	// notifications".
	//
	// Writes only the viewer's own rows and that one preference. Like
	// timeline_view, this takes no permissions object:
	// render_notifications_screen only reaches this after the route-level
	// use_task_board check — there is nothing here a
	// viewer could do that needs gating beyond "this is your own list,"
	// which viewer_id itself scopes (task_db refuses another member's row).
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
		// `on_read` runs after any mark, so the bell's count and list follow
		// (render_context::refresh_notifications); empty is a no-op.
		// `formats` is the reader's Dates and times (render_context::formats,
		// northtown_app's live value). `check` is the sign-in re-check every
		// press runs first (ui::actor_check's call-site rule). `before_id`,
		// when not 0, starts the list below that row id: the no-JavaScript
		// older page. `attendance` and `unseen_documents` are the bell's own
		// sources (render_context::attendance_notices / unseen_documents),
		// read at every rebuild and drawn as the "Attendance" and "Documents"
		// groups at the top of the first page: notices, not rows, so no mark
		// touches them, and they go as they do from the bell. Empty is none.
		notifications_view(task_db& db, long long viewer_id, auth::user_db& users, const display::date_format& formats,
		                   ui::actor_check check, std::function<void()> on_read = {}, long long before_id = 0,
		                   std::function<std::vector<attendance_notice>()> attendance       = {},
		                   std::function<std::size_t()>                    unseen_documents = {});

		// The element the last press sent focus to (by ui::focus_in_place),
		// for tests: a row's mark button, or the heading.
		const std::string& focus_target_id() const { return m_focus_target_id; }

	private:
		task_db&  m_db;
		long long m_viewer_id{0};
		// The long-lived object, never render_context — see the class
		// comment above.
		auth::user_db&                                  m_users;
		const display::date_format&                     m_formats;
		ui::actor_check                                 m_check;
		std::function<void()>                           m_on_read;
		std::function<std::vector<attendance_notice>()> m_attendance;
		std::function<std::size_t()>                    m_unseen_documents;
		// Where the page starts (0, the newest), and the oldest row id loaded
		// (0 before the first load): a rebuild loads every row in between,
		// so a mark never drops the list back to its first 50.
		long long m_before_id{0};
		long long m_floor{0};
		bool      m_show_read{false};

		// Built once (see the constructor): the heading, which takes focus
		// when nothing is left to mark; the toggle; the status region a
		// press announces through; and the body rebuild() replaces.
		Wt::WText*            m_heading{nullptr};
		ui::form_switch*      m_show_read_box{nullptr};
		status_region         m_status;
		Wt::WContainerWidget* m_body{nullptr};
		// The rows as rendered, top to bottom: where focus goes after a mark.
		std::vector<long long> m_row_ids;
		std::string            m_focus_target_id;

		// The rows from m_before_id down to m_floor (the first page when
		// nothing is loaded yet, or when everything loaded has gone).
		std::vector<notification_entry> load_rows();
		// Tears down the body and repopulates it from load_rows(), and puts
		// the toggle back to what is saved (m_show_read): the list
		// or an empty-state sentence, Mark all as read when anything is
		// unread, and Show older when there is more below.
		void rebuild();
		// The Attendance and Documents groups, each only when it has a row,
		// at the top of the body; nothing on an older page, which would
		// repeat them. Answers whether it drew any.
		bool add_notices();
		void mark_all_read();
		// Marks one row read or unread, rebuilds, and moves focus to that
		// row's new button if it is still shown, else the next row's, else
		// the previous one's, else the heading.
		void mark(long long id, bool read);
		// say_saved: the no-JavaScript Save says "Saved."; a change as it
		// happens says nothing.
		void save_show_read(bool say_saved);
		void show_older();
		void focus(std::string id);

		// "a removed member" for an actor id that no longer resolves
		// (auth::display_name_for), the tasks module's convention.
		std::string resolve_name(long long actor_id) const;
	};
} // namespace tasks
