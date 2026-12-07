#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
#include <optional>
#include <string>

#include "auth/capability.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/external_links.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

namespace auth
{
	class user_db;
}

namespace Wt
{
	class WPushButton;
	class WTextArea;
} // namespace Wt

// Archiving a task (layout overhaul, goal 3): "Archive this task…" in the task
// page's "⋯" menu.
//
// One body, `archive_form`, builds both places it is used — the pattern
// src/attendance/correct_day.hpp set:
//
// - the task page's popup (ui::modal_dialog, task_editor), with JavaScript;
// - the page /tasks/<id>/archive (archive_task_page), for a browser without.
//
// The body says what archiving does to the task, asks for an optional reason
// (posted as a comment, in the same transaction as the archive), and offers
// "Archive task" and a way back. The host does the write: the task page holds
// the version its form was loaded at, and a refusal there shows the same
// conflict panel a refused Save does.
namespace tasks
{
	enum class archive_form_mode
	{
		popup,
		page,
	};

	// The note an archive carries: the reason, and the board's members so a
	// mention in it reaches them. task_db writes nothing for a blank reason.
	archive_note archive_note_for(auth::user_db& users, long long viewer_id, const std::string& reason);

	// The board's members as the viewer may read them (display names, no
	// usernames): what a reason's mentions resolve against, and what its field
	// suggests (mention_names_json).
	std::vector<roster_entry> board_roster(auth::user_db& users, long long viewer_id);

	class archive_form: public Wt::WContainerWidget
	{
	public:
		// `on_confirm` runs when "Archive task" is pressed. In the popup the
		// way back is Cancel (a close request, which asks before dropping a
		// typed reason); on the page it is a link back to the task.
		// `site_url` and `own` are the reason's Markdown preview's
		// (ui::md_editor): which host is ours, and whether its pages open in a
		// new tab (in a popup, they do). `mention_roster` is the reason field's
		// data-mention-roster, mention_names_json's array of the names it
		// suggests (resources/js/mention_suggest.js).
		archive_form(long long task_id, const std::string& task_title, archive_form_mode mode,
		             std::function<void()> on_confirm, std::string site_url, ui::own_links own,
		             const std::string& mention_roster);

		std::string      reason() const;
		void             set_reason(const std::string& reason);
		Wt::WWidget*     first_control() const;
		Wt::WPushButton* confirm_button() const { return m_confirm; }

	private:
		form_field       m_reason;
		Wt::WPushButton* m_confirm{nullptr};
	};

	// /tasks/<id>/archive: the body as a page of its own. The route
	// (tasks_shell.cpp) gives the site's 404 to anyone who may not archive
	// tasks, and for a task that does not exist. An already-archived task
	// says so, with the link back.
	class archive_task_page: public Wt::WContainerWidget
	{
	public:
		archive_task_page(task_db& db, auth::user_db& users, long long task_id,
		                  ui::actor_check check, long long viewer_id, std::string site_url);

		// ── Test seams ──────────────────────────────────────────────────
		void        set_reason_for_test(const std::string& reason);
		void        confirm_for_test() { confirm(); }
		std::string summary_for_test() const;

	private:
		void confirm();

		task_db&             m_db;
		auth::user_db&       m_users;
		long long            m_task_id{0};
		// The sign-in re-check Archive task runs first; its answer decides
		// archive_tasks (ui::actor_check's call-site rule).
		ui::actor_check      m_check;
		long long            m_viewer_id{0};
		// The version this page was drawn at; a refusal moves it on, so a
		// second press archives the task as it now stands.
		int                  m_version{-1};
		status_region        m_status;
		archive_form*        m_form{nullptr};
		std::string          m_site_url;
	};
} // namespace tasks
