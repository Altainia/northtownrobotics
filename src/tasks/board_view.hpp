#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/capability.hpp"
#include "display/date_format.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/outside_press.hpp"
#include "widgets/status_region.hpp"

namespace auth
{
	class user_db;
}

namespace ui
{
	class modal_dialog;
}

namespace tasks
{
	class new_task_form;

	// ── What a card says besides its title (pure; no Wt widgets) ─────────

	struct task_card_meta
	{
		// "Due Dec 4"; "Overdue · Nov 23" when the end date is past and the
		// task is not done; "Finished Nov 18" in Done, from its last move
		// into Done. Empty when there is nothing to say.
		std::string              due;
		bool                     overdue{false};
		// Up to three people's initials (ui::initials_of), in assignment order;
		// empty for a name with no letter, drawn as the person icon; a removed
		// account shows none. `more` is how many further people there are.
		std::vector<std::string> initials;
		int                      more{0};
		// The words the initials stand for, which is what a screen reader
		// gets: "Assigned to Ava Quill and Dev Pell". Empty for nobody.
		std::string              assigned_to;
	};

	// `assignee_names` is each assignee's display name in stored order,
	// nullopt for one that no longer resolves. `finished` is the local day of
	// the task's last move into Done, if any. The year is named only when it
	// is not `today`'s.
	task_card_meta card_meta_for(const task_entry& task, std::chrono::year_month_day today,
	                             std::optional<std::chrono::year_month_day> finished,
	                             const std::vector<std::optional<std::string>>& assignee_names,
	                             const display::date_format& formats);

	// How the board is shown; every member has a default.
	struct board_options
	{
		board_filter                 filter{};
		display::date_format         formats{};
		// The team's zone, for which day "today" and a finish time fall on;
		// nullptr reads both in UTC.
		const std::chrono::time_zone* zone{nullptr};
		// A test's "today"; unset, it is today in `zone`.
		std::optional<std::chrono::year_month_day> today;
		// Where "+ New task" goes: the shell's heading row, opposite the
		// heading. Unset, the board puts it at its own top.
		Wt::WContainerWidget*        header_actions{nullptr};
	};

	class board_view: public Wt::WContainerWidget
	{
	public:
		// Write-time re-derivation of permissions (perform_move, and the
		// new-task form) needs the capability set the session held when this
		// widget was built, not just the permissions computed from it at
		// render time. Settings are re-read fresh on every write;
		// capabilities are not, because they come from the session, not the
		// board's own toggles.
		board_view(task_db& db, auth::user_db& users, permissions viewer_permissions,
		           auth::capability_set viewer_capabilities, long long viewer_id, board_options options = {});

		// ── Test seams ────────────────────────────────────────────────────
		// These exist because the behaviours they expose — what was announced,
		// and where focus went — have no other observable form. A rendered
		// HTML string cannot show that setFocus() was called on the right
		// widget, and that is the assertion this widget most needs.
		void           move_for_test(long long task_id, status destination);
		std::string    live_message() const;
		std::string    focus_target_id() const;
		std::string    move_button_id_for(long long task_id) const;
		// As pressing "+ New task" (nullopt) or a column's "+ Add".
		void           open_new_task_for_test(std::optional<status> column) { open_new_task(column); }
		bool           dialog_open_for_test() const;
		// The "⋯" menu: whether it is open, and the press outside it that
		// the browser would report (a test stands in for the browser).
		bool           move_menu_open_for_test(long long task_id) const;
		Wt::JSignal<>& move_outside_press_for_test() { return m_move_outside.pressed(); }
		bool           move_outside_armed_for_test() const { return m_move_outside.armed(); }
		new_task_form* new_task_form_for_test() const { return m_form; }

	private:
		task_db&             m_db;
		auth::user_db&       m_users;
		permissions          m_permissions;
		auth::capability_set m_viewer_capabilities{0};
		long long            m_viewer_id{0};
		board_options        m_options;

		// The board's announcements: a move, a refusal, a create.
		status_region         m_status;
		Wt::WContainerWidget* m_no_match{nullptr};
		Wt::WContainerWidget* m_columns{nullptr};
		std::string           m_focus_target_id;
		// Every task as it stood at the last render, keyed by id. This is
		// what perform_move's version guard checks against — NOT a fresh
		// find_task() read taken at click time, which would always match the
		// database's current row and could never detect staleness at all.
		std::map<long long, task_entry> m_rendered;
		// Task id -> the DOM id of its Move button, rebuilt on every render so
		// focus can be restored to the moved card in its NEW column.
		std::map<long long, std::string> m_move_button_ids;
		// Task id -> the Move button's pointer itself, rebuilt alongside the
		// id map above. Wt's find()/findById() search objectName, not id —
		// there is no API to look a widget up by its DOM id — so the pointer
		// is what perform_move() actually calls setFocus() on.
		std::map<long long, Wt::WPushButton*> m_move_buttons;
		// Task id -> its "⋯" slot (the button and the menu, what a press
		// must land outside of) and the menu, rebuilt alongside the maps
		// above; and the one menu that is open, if any.
		struct move_menu
		{
			Wt::WContainerWidget* slot{nullptr};
			Wt::WContainerWidget* menu{nullptr};
		};
		std::map<long long, move_menu> m_move_menus;
		std::optional<long long>       m_open_move;
		// One listener for the whole board: only one menu is open at a time.
		ui::outside_press m_move_outside{this, "moveOutside", "ntMoveOutside"};
		void open_move_menu(long long task_id);
		void close_move_menu(bool focus_button);

		// Refreshed once per rebuild(), never per card: each is one or two
		// queries for the whole board, and asking per card would be hundreds.
		std::map<long long, std::vector<long long>> m_live_blockers;
		std::map<long long, int>                    m_holding_up;
		std::map<long long, Wt::WDateTime>          m_finished;
		// Display names by user id, nullopt for a removed account; filled as
		// cards ask, cleared per rebuild.
		std::map<long long, std::optional<std::string>> m_names;

		// The "New task" popup, built once on the full render and never again
		// (a <dialog> cannot be created in an Ajax update). Only its content
		// is refilled, per open. Null for a viewer who may not create tasks.
		ui::modal_dialog* m_dialog{nullptr};
		status_region     m_dialog_status;
		new_task_form*    m_form{nullptr};
		// What opened the popup, so focus can go back to it — or to its
		// replacement, when it was a column's "+ Add" that rebuild() redrew.
		std::optional<status>                 m_opened_from;
		Wt::WWidget*                          m_new_task_button{nullptr};
		std::map<status, Wt::WPushButton*>    m_add_buttons;

		std::chrono::year_month_day today() const;
		std::optional<std::chrono::year_month_day> local_day(const Wt::WDateTime& at) const;
		const std::optional<std::string>& name_of(long long user_id);
		bool matches(const task_entry& task) const;

		void build_create_control(Wt::WContainerWidget* parent);
		void build_filters();
		void rebuild();
		void build_column(status column, const std::vector<task_entry>& shown,
		                  const std::map<long long, task_type_entry>& types);
		void build_add_control(Wt::WContainerWidget* section, status column);
		void build_card(Wt::WContainerWidget* list, const task_entry& task,
		                const std::map<long long, task_type_entry>& types);
		void open_new_task(std::optional<status> column);
		void created(long long id, bool open);
		void perform_move(long long task_id, status destination);
		// The card's "⋯" and its menu, for a scripted visitor only (built
		// through ui::scripted_slot by build_card).
		void build_move_menu(Wt::WContainerWidget* slot, Wt::WContainerWidget* item, long long task_id,
		                     const std::string& task_title, status task_status);

		// Settings are re-read fresh; capabilities come from the session this
		// widget was built with, which northtown_app rebuilds per request. A
		// board rendered before a coach tightened the toggles must not act
		// under the old rules.
		permissions permissions_for_current() const;
	};
} // namespace tasks
