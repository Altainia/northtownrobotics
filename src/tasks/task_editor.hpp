#pragma once

#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WDate.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <optional>
#include <string>
#include <vector>

#include "auth/capability.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "widgets/form_field.hpp"

namespace tasks
{
	// The task editor at /tasks/<id>: the form, the CommonMark description
	// preview, the conflict-recovery UI, and the per-field history panel.
	//
	// Five parameters, no auth::user_db: this constructor's signature is
	// Task 8's interface contract, transcribed verbatim from the brief.
	// Without a user_db there is no way to resolve a user id to a name, so
	// this editor cannot offer an assignee PICKER — see
	// selected_assignees() in the .cpp for what that means for a save.
	// Reassignment (permissions::reassign, self_assign_*) is not wired to
	// any control here.
	class task_editor: public Wt::WContainerWidget
	{
	public:
		task_editor(task_db& db, long long task_id, permissions viewer_permissions,
		           auth::capability_set viewer_capabilities, long long viewer_id);

		// ── Test seams ────────────────────────────────────────────────────
		// Mirrors board_view's rationale: what a refused save actually did to
		// the controls has no other observable form than reading the
		// controls back, and summary_text()/save_for_test() are what let the
		// conflict tests press Save without a running event loop.
		std::string title_value() const;
		std::string description_value() const;
		void        set_title_for_test(const std::string& title);
		void        save_for_test();
		std::string summary_text() const;
		bool        has_save_control() const;
		// Whether the "What changed" conflict panel currently has anything
		// in it. Exists because a conflict panel that outlives the conflict
		// it described — left standing after a later save resolves it — has
		// no other observable form than reading the container back; it
		// renders no differently from an empty one to a screenshot.
		bool        has_conflict_detail() const;

	private:
		task_db&             m_db;
		long long             m_task_id{0};
		// The permissions this widget was BUILT with — used only to decide
		// what to render (a Save button, enabled fields). save() re-derives
		// permissions fresh from m_viewer_capabilities and the database's
		// current settings, never trusts this member at write time.
		permissions           m_permissions;
		auth::capability_set  m_viewer_capabilities{0};
		long long             m_viewer_id{0};

		// The version captured when the form was loaded (construction, or a
		// successful save) and carried across the round trip to the next
		// save. NEVER re-read from the database inside save() — a fresh
		// find_task() always agrees with the database's current row, so the
		// version could never be stale and the optimistic-concurrency
		// guarantee would be unreachable from this form. This is exactly the
		// defect Task 7's board_view::perform_move shipped and fixed
		// (see board_view.hpp's m_rendered comment); the editor has the
		// identical trap.
		int                    m_loaded_version{-1};
		// Carried forward unchanged on every save. See selected_assignees()
		// in the .cpp for why this editor has no picker to change it.
		std::vector<long long> m_loaded_assignee_ids;

		Wt::WText*             m_heading{nullptr};
		Wt::WText*             m_summary{nullptr};
		Wt::WText*             m_live{nullptr};
		// The CommonMark preview. TextFormat::XHTML, set immediately before
		// every setText() — the deliberate exception to "Plain before text":
		// its content comes from content::markdown_to_html, which is what
		// makes XHTML here safe (see markdown.cpp's CMARK_OPT_UNSAFE
		// comment and this task's regression test in test_markdown.cpp).
		Wt::WText*             m_preview{nullptr};
		Wt::WContainerWidget*  m_conflict_detail{nullptr};
		Wt::WContainerWidget*  m_history{nullptr};
		// Null when m_permissions.edit_details is false at render time —
		// that IS has_save_control()'s answer. A member who may not edit
		// details never gets a control that would refuse anyway; the read
		// only view says so instead.
		Wt::WPushButton*       m_save{nullptr};

		form_field             m_title;
		form_field             m_description_field;
		// The same control as m_description_field.control, held here too
		// because WTextArea (unlike WLineEdit) exposes its content as
		// text()/setText() rather than valueText()/setValueText(), and the
		// save path (and description_value()) read it that way.
		Wt::WTextArea*         m_description{nullptr};
		form_field             m_type;
		// Combo index -> type id, so selected_type_id() can translate a
		// choice back to the id update_task() stores. Index 0 is always
		// "No type" (id 0). A task whose current type_id was deleted after
		// it was last saved gets one extra synthetic entry appended, so
		// pressing Save without touching this field does not silently
		// change the stored type — see the constructor.
		std::vector<long long> m_type_ids;
		form_field             m_start_date;
		form_field             m_end_date;

		void save();
		void update_preview();
		void rebuild_history();
		// `now` is the row as it stands after a refused save — nullopt only
		// if the task itself is gone, which task_db never actually produces
		// today (there is no delete_task, only set_archived), but the
		// signature stays honest about what current_state() can return.
		void rebuild_conflict_detail(const std::optional<task_entry>& now);

		long long               selected_type_id() const;
		Wt::WDate                parsed_start_date() const;
		Wt::WDate                parsed_end_date() const;
		std::vector<long long>  selected_assignees() const;
	};
} // namespace tasks
