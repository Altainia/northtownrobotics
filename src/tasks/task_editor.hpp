#pragma once

#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WDate.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

namespace tasks
{
	// The task editor at /tasks/<id>: the form, the CommonMark description
	// preview, the assignee picker, the conflict-recovery UI, and the
	// per-field history panel.
	//
	// Six parameters now, not Task 8's original five: auth::user_db& is what
	// lets this editor resolve a user id to a name for the assignee picker
	// and its history. It is taken and stored by REFERENCE, never through
	// render_context — render_context is a stack local that dies when the
	// render returns (its own header comment says so), and capturing it into
	// a widget member caused a use-after-return Critical in Task 10, caught
	// under ASAN. tasks_shell.cpp passes ctx.users itself, the long-lived
	// object render_context only refers to, exactly as history_view.cpp's
	// history_screen holds its own auth::user_db& member.
	//
	// Task 9 mounts comment_thread as this widget's own last child, built
	// from exactly the six members already held here — task_db&,
	// permissions, capabilities, viewer id, and auth::user_db& all pass
	// straight through, so tasks_shell.cpp does not need its own second
	// mount call or its own second dangling-reference hazard to get right.
	//
	// media_dir is Task 15's own addition, passed through to comment_thread's
	// constructor and now ALSO held as a member — rebuild() remounts that
	// widget, so the constructor's own body is no longer the only place it is
	// needed. Defaulted to
	// an empty path so the eighteen call sites in test_task_editor.cpp —
	// none of which exercise comment_thread's attachment upload — need no
	// change; tasks_shell.cpp, the one production call site, passes
	// ctx.media_dir explicitly.
	class task_editor: public Wt::WContainerWidget
	{
	public:
		task_editor(task_db& db, long long task_id, permissions viewer_permissions,
		           auth::capability_set viewer_capabilities, long long viewer_id, auth::user_db& users,
		           std::filesystem::path media_dir = {}, std::string site_url = {});

		// ── Test seams ────────────────────────────────────────────────────
		// Mirrors board_view's rationale: what a refused save actually did to
		// the controls has no other observable form than reading the
		// controls back, and summary_text()/save_for_test() are what let the
		// conflict tests press Save without a running event loop.
		std::string title_value() const;
		std::string description_value() const;
		void        set_title_for_test(const std::string& title);
		// For the date-validation tests: text this build cannot parse must
		// reach save() exactly as a person would type it, not go through
		// parsed_start_date()/parsed_end_date() first — that would test the
		// parser, not the field error save() raises when it fails.
		void        set_start_date_for_test(const std::string& text);
		void        set_end_date_for_test(const std::string& text);
		void        save_for_test();
		std::string summary_text() const;
		bool        has_save_control() const;
		// Whether the "What changed" conflict panel currently has anything
		// in it. Exists because a conflict panel that outlives the conflict
		// it described — left standing after a later save resolves it — has
		// no other observable form than reading the container back; it
		// renders no differently from an empty one to a screenshot.
		bool        has_conflict_detail() const;
		// Mirrors settings_view's toggle_checked()/set_toggle_for_test():
		// what a refused assignment change actually did to a specific
		// person's checkbox has no other observable form than reading it
		// back, and a test drives it directly rather than through a
		// WCheckBox's real DOM id. False (both as a read and, harmlessly, as
		// a write) for a user_id with no row at all — an id that was never
		// offered a control cannot be checked or unchecked.
		bool        assignee_checked_for_test(long long user_id) const;
		void        set_assignee_checked_for_test(long long user_id, bool value);
		// The Watch toggle's current state, read from the database directly
		// (task_db::watch_for), never from the button's own label — the
		// label is a rendering of that state, not a second source of truth.
		bool        watching_for_test() const;
		// Presses the Watch/Unwatch button exactly as toggle_watch() itself
		// does, for a test with no running event loop to click through.
		void        press_watch_for_test();
		// The Archive/Unarchive control: whether it was built at all, what
		// it currently says, and pressing it. Same rationale as the Watch
		// seams above — a control that is absent, and a label that follows
		// the stored state, have no other observable form without a running
		// event loop.
		bool        has_archive_control() const;
		// Whether that control can still be pressed. Distinct from
		// has_archive_control(): a refused archive DISABLES the button rather
		// than removing it, so "present" and "usable" stop being the same
		// question the moment a write-time permission check has refused one.
		bool        archive_enabled_for_test() const;
		std::string archive_button_text() const;
		void        press_archive_for_test();
		// The optional archiving reason: whether the field was built (it is
		// not, on an already-archived task) and what it holds. Same
		// rationale as the seams above.
		bool        has_archive_reason_control() const;
		void        set_archive_reason_for_test(const std::string& reason);
		// Whether the title field accepts input — the observable half of
		// "an archived task is read-only" that a rendered HTML dump does not
		// reliably show.
		bool        title_enabled_for_test() const;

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
		// The long-lived object, never render_context — see the class
		// comment above.
		auth::user_db&        m_users;
		// Held now, unlike Task 15's original design, because rebuild()
		// remounts comment_thread and needs it every time — not only once
		// from the constructor's own body. A plain value, copied, exactly as
		// comment_thread holds its own.
		std::filesystem::path m_media_dir;
		std::string           m_site_url; // for ui::render_markdown: which host is "ours"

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
		// The rest of the row as loaded, captured alongside the version for
		// exactly the same reason: save() needs to know whether a person
		// actually TYPED a details change (title/description/type/dates) so
		// it can refuse only real changes made without edit_details, rather
		// than refuse a save that only touches assignees — a permission
		// this form's other three toggles govern independently of
		// edit_details. Reassigned from a successful save's own result,
		// mirroring m_loaded_version — AND from the stale branch's `now`,
		// unlike m_loaded_version before this fix: a deliberate overwrite
		// replaces whatever is in the database right now, so the permission
		// diff these feed must move with the version, not lag behind it.
		// Leaving these behind while only the version advanced let a save
		// that matched the ORIGINAL load sail through edit_details/reassign
		// entirely, even though it was about to overwrite a DIFFERENTLY
		// changed current row — see save()'s stale branch.
		std::string            m_loaded_title;
		std::string            m_loaded_description;
		long long              m_loaded_type_id{0};
		Wt::WDate              m_loaded_start_date;
		Wt::WDate              m_loaded_end_date;
		// The assignee set as loaded. save() diffs the picker's CURRENT
		// selection against this to decide which of self_assign_unassigned/
		// self_assign_assigned/abandon/reassign the change actually needs —
		// see assignee_change_permitted() in the .cpp for the table this
		// implements.
		std::vector<long long> m_loaded_assignee_ids;

		Wt::WText*             m_heading{nullptr};
		// The Watch/Unwatch toggle. Its label and aria-pressed follow
		// task_db::watch_for(m_viewer_id, m_task_id) — read fresh from the
		// database every time update_watch_button() runs (construction, and
		// after a press), never cached: a watch this editor itself did not
		// flip (post_comment's own re-engagement, on the comment_thread
		// mounted alongside it) must not be contradicted by a stale label.
		Wt::WPushButton*       m_watch{nullptr};
		// The Archive/Unarchive toggle. Null unless the permissions this
		// widget was BUILT with carried archive_tasks — but its handler
		// re-derives permissions at write time anyway, exactly as save()
		// does: a rendered control is not a held permission.
		Wt::WPushButton*       m_archive{nullptr};
		// The optional reason, read when Archive is pressed and posted as an
		// ordinary comment BEFORE the flag flips — the order is forced, not
		// chosen: an archived task refuses comments, so a reason written
		// afterwards could not be stored at all. Null on an already-archived
		// task, where the button says Unarchive and there is nothing to
		// explain.
		Wt::WTextArea*         m_archive_reason{nullptr};
		// Whether the row was archived as this form last loaded it. Moves
		// with m_loaded_version — a successful archive advances both, and so
		// does the stale branch's `now`, for the reason the m_loaded_* block
		// below spells out.
		bool                   m_loaded_archived{false};
		status_region          m_status;
		// The CommonMark preview. TextFormat::XHTML, set immediately before
		// every setText() — the deliberate exception to "Plain before text":
		// its content comes from content::markdown_to_html, which is what
		// makes XHTML here safe (see markdown.cpp's CMARK_OPT_UNSAFE
		// comment and this task's regression test in test_markdown.cpp).
		Wt::WText*             m_preview{nullptr};
		Wt::WContainerWidget*  m_conflict_detail{nullptr};
		Wt::WContainerWidget*  m_history{nullptr};
		// Null when NEITHER edit_details nor any of the four assignment
		// toggles is true at render time — that IS has_save_control()'s
		// answer. A member who may act on nothing here never gets a control
		// that write-time re-derivation would only refuse; the read only
		// view says so instead. A member who holds only, say,
		// self_assign_unassigned still gets a Save button, even though every
		// other field is disabled — see the constructor.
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

		// One checkbox per offered person: every account
		// auth::capability::use_task_board grants, plus one synthetic entry
		// per id in m_loaded_assignee_ids that is no longer among them (a
		// removed account, or one whose role no longer carries the
		// capability) — the same "keep the id visible so Save cannot
		// silently drop it" reasoning the constructor already uses for a
		// deleted task type. checked() is read directly off these in
		// selected_assignees(); there is no separate "chosen" list to fall
		// out of sync with what is on screen.
		std::vector<std::pair<long long, Wt::WCheckBox*>> m_assignee_boxes;

		// The Blocked-by fieldset. Rebuilt in place after every add and
		// remove — those write immediately rather than waiting for Save, so
		// the list on screen must follow them, not the loaded snapshot.
		void build_blockers(Wt::WContainerWidget* parent, const task_entry& loaded);
		void rebuild_blockers();
		void perform_add_blocker();
		void perform_remove_blocker(long long blocker_id);

		Wt::WContainerWidget* m_blockers_section{nullptr};
		// Header marks ("N blockers", "Holding up N tasks"), refreshed with the list.
		Wt::WContainerWidget* m_block_marks{nullptr};
		void                  refresh_block_marks();
		// add_form_field's return: control is the same WComboBox
		// m_blocker_picker points at, error is the picker's field-error
		// element -- the one add_blocker/remove_blocker refusals now land
		// in, alongside m_summary, instead of the bare WComboBox this
		// bypassed add_form_field entirely before this fix. Reset to {} at
		// the top of every rebuild_blockers(), same as m_blocker_picker,
		// since the row it names is torn down there too.
		form_field             m_blocker_field;
		Wt::WComboBox*        m_blocker_picker{nullptr};
		// Parallel to the picker's rows: a combo box carries indices, and the
		// id has to come from somewhere. Cleared and refilled with it.
		std::vector<long long> m_blocker_candidates;

		// Tears down every child and builds the whole form again from the
		// task as it stands NOW. The constructor is this plus the member
		// initialisers; toggle_archive calls it after a successful archive
		// or unarchive, because the freeze decides far more than the
		// button's label — the notice, the disabled fields, whether a Save
		// button exists at all, and the comment thread's own forms are all
		// settled at build time. Relabelling alone left the rest of the form
		// describing the task's PREVIOUS state until a reload, which is the
		// defect the e2e unarchive test caught.
		//
		// Deliberately not called from anywhere that could discard typed
		// text a person still wants: the only caller is a successful archive
		// toggle, after which the fields it clears are either read-only or
		// freshly writable, and in neither case did the person type
		// something this throws away.
		void rebuild();
		void save();
		void update_preview();
		void rebuild_history();
		// Presses the toggle: reads the CURRENT watch_for() state fresh (not
		// any state cached from construction), writes the opposite through
		// set_watching — the explicit path, which stores a `false` rather
		// than deleting the row, so an opt-out survives the next auto-watch
		// trigger — then refreshes the button's own label.
		void toggle_watch();
		void update_watch_button();
		// Presses Archive/Unarchive: re-derives permissions from the
		// capability set (never m_permissions), writes through the
		// version-checked set_archived carrying m_loaded_version, and on a
		// refusal shows the SAME conflict surface save() does rather than a
		// second one that could drift from it.
		void toggle_archive();
		void update_archive_button();
		// Moves the whole m_loaded_* snapshot — version, fields, assignees
		// and the archived flag — onto the row as it stands now. Called from
		// a successful write and from a stale refusal alike, because both
		// mean "what this form is holding is no longer what it must diff
		// against". Shared by save() and toggle_archive() so the two can
		// never disagree about what a refusal leaves behind.
		void adopt_current_state(const task_entry& now);
		void build_assignees(Wt::WContainerWidget* parent, const task_entry& loaded);
		// `now` is the row as it stands after a refused save — nullopt only
		// if the task itself is gone, which task_db never actually produces
		// today (there is no delete_task, only set_archived), but the
		// signature stays honest about what current_state() can return.
		void rebuild_conflict_detail(const std::optional<task_entry>& now);

		long long               selected_type_id() const;
		Wt::WDate                parsed_start_date() const;
		Wt::WDate                parsed_end_date() const;
		std::vector<long long>  selected_assignees() const;
		// Diffs `next` against m_loaded_assignee_ids and checks every added
		// or removed id against `fresh` — the permission set re-derived at
		// WRITE time, never m_permissions. See the .cpp for the table this
		// implements: self_assign_unassigned/self_assign_assigned/abandon
		// cover only the viewer's own id; reassign covers everyone else's.
		bool                     assignee_change_permitted(const permissions&             fresh,
		                                                   const std::vector<long long>& next) const;
	};
} // namespace tasks
