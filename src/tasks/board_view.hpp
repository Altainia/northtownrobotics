#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <map>
#include <string>
#include <vector>

#include "auth/capability.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "widgets/form_field.hpp"

namespace tasks
{
	class board_view: public Wt::WContainerWidget
	{
	public:
		// Four parameters, not three: write-time re-derivation of permissions
		// (perform_move, and the create-task handler) needs the capability set
		// the session held when this widget was built, not just the
		// permissions already computed from it at render time. Settings are
		// re-read fresh on every write; capabilities are not, because they
		// come from the session, not the board's own toggles.
		board_view(task_db& db, permissions viewer_permissions,
		          auth::capability_set viewer_capabilities, long long viewer_id);

		// ── Test seams ────────────────────────────────────────────────────
		// These exist because the behaviours they expose — what was announced,
		// and where focus went — have no other observable form. A rendered
		// HTML string cannot show that setFocus() was called on the right
		// widget, and that is the assertion this widget most needs.
		void        move_for_test(long long task_id, status destination);
		std::string live_message() const;
		std::string focus_target_id() const;
		std::string move_button_id_for(long long task_id) const;

	private:
		task_db&             m_db;
		permissions           m_permissions;
		auth::capability_set  m_viewer_capabilities{0};
		long long             m_viewer_id{0};

		Wt::WContainerWidget* m_columns{nullptr};
		Wt::WText*            m_live{nullptr};
		std::string           m_focus_target_id;
		// Every task as it stood at the last render, keyed by id. This is
		// what perform_move's version guard checks against — NOT a fresh
		// find_task() read taken at click time, which would always match the
		// database's current row and could never detect staleness at all.
		// The whole point of the guard is "does this match what the user was
		// looking at when they decided," and what they were looking at is
		// this render, not whatever exists in the database right now.
		std::map<long long, task_entry> m_rendered;
		// Task id -> the DOM id of its Move button, rebuilt on every render so
		// focus can be restored to the moved card in its NEW column.
		std::map<long long, std::string> m_move_button_ids;
		// Task id -> the Move button's pointer itself, rebuilt alongside the
		// id map above. Wt's find()/findById() search objectName, not id —
		// there is no API to look a widget up by its DOM id — so the pointer
		// is what perform_move() actually calls setFocus() on.
		std::map<long long, Wt::WPushButton*> m_move_buttons;

		// Refreshed once per rebuild(), never per card: live_blockers() is
		// two queries for the whole board, and asking it per card would be
		// two hundred.
		std::map<long long, std::vector<long long>> m_live_blockers;
		// Task id -> how many live dependents it holds up; same cadence.
		std::map<long long, int> m_holding_up;

		// The create-task control, gated on m_permissions.create_tasks. Built
		// once in the constructor, never rebuilt by rebuild() — only the
		// columns need to reflect the board's current state.
		form_field m_new_task_field;

		void rebuild();
		void build_column(status column, const std::vector<task_entry>& all,
		                  const std::map<long long, task_type_entry>& types);
		void build_card(Wt::WContainerWidget* list, const task_entry& task,
		                const std::map<long long, task_type_entry>& types);
		void build_new_task_control(Wt::WContainerWidget* parent);
		void perform_move(long long task_id, status destination);
		void perform_create();

		// Settings are re-read fresh; capabilities come from the session this
		// widget was built with, which northtown_app rebuilds per request. A
		// board rendered before a coach tightened the toggles must not act
		// under the old rules.
		permissions permissions_for_current() const;
	};
} // namespace tasks
