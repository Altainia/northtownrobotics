#pragma once

#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WDate.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WSignal.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/external_links.hpp"
#include "widgets/form_field.hpp"
#include "widgets/live_screen.hpp"
#include "widgets/outside_press.hpp"
#include "widgets/status_region.hpp"

namespace ui
{
	class confirm_popup;
	class modal_dialog;
}

namespace tasks
{
	class archive_form;
	class assignee_picker;
	class copy_task_form;
	class checklist_panel;
	class comment_thread;

	// Where the editor is drawn: the task page at /tasks/<id>, or the
	// board's quick look, a popup labelled by its own <h2>.
	enum class editor_host
	{
		page,
		popup
	};

	// What a popup host is told. Either may be empty (a test, the page).
	struct popup_host
	{
		// Every successful save, with the title it saved (so the same title
		// again is normal): the popup's heading follows.
		std::function<void(const std::string&)> title_changed;
		// The task was archived from inside the popup. The host closes the
		// popup, which may destroy this editor: the editor touches nothing
		// of its own after calling it.
		std::function<void()> archived;
		// A copy was made with "Create copy" (not "and open"), its id: the
		// copy popup has closed and said so; the host shows the new task
		// (the quick look redraws the board).
		std::function<void(long long id)> copied;
	};

	// The element id of the task page's form, the one form_dirty.js tracks
	// for "Save changes" (widgets/dirty_form.hpp).
	inline constexpr std::string_view task_form_id = "task-form";

	// The task page at /tasks/<id> (layout overhaul, goal 3).
	//
	// A breadcrumb back to the board, the task's title as the page's <h1>
	// with a line under it (status, type, dates, the blocker marks), and
	// opposite them the Watch toggle and a "⋯" menu holding "Archive this
	// task…". Then two columns from 64rem up, stacked below (the side panel
	// first, collapsed under "Details" on a phone):
	//
	// - main: Title, Description (Write / Preview), and Activity
	//   (activity_host(), holding comment_thread: the task's events in words,
	//   its comments and its attachments in one list, then the comment box);
	// - side: Status (a select that moves the task at once, as the board's
	//   Move does), Type, Start and End, Assignees (assignee_picker), Blocked
	//   by, and Watchers.
	//
	// One bar at the bottom saves what update_task saves (title, description,
	// type, dates, assignees): "Unsaved changes: <fields>", "Revert changes…"
	// and "Save changes" with JavaScript, a plain "Save changes" without. A stale save
	// shows the "What changed / Theirs / Yours" panel just above the bar and
	// keeps every typed value. Status, watching, archiving and blockers each
	// write at once, on their own.
	//
	// auth::user_db& is taken and stored by REFERENCE, never through
	// render_context — render_context is a stack local that dies when the
	// render returns (its header says so), and capturing it into a widget
	// member caused a use-after-return Critical in Task 10, caught under ASAN.
	// tasks_shell.cpp passes ctx.users itself, and ctx.formats by value.
	//
	// media_dir and site_url default to empty so the many test call sites
	// that never upload or render an off-site link need no change.
	//
	// In popup mode (editor_host::popup, the board's quick look) the editor
	// draws no breadcrumb and no <h1> (the dialog's <h2> is the heading) and
	// offers "Open full page" instead; Activity and What changed are <h3>;
	// every link to the site's own pages opens in a new tab, so the board
	// and the popup stay put; every save tells hooks.title_changed, and
	// an archive closes its own popup and tells hooks.archived rather than
	// rebuilding.
	//
	// `confirm` is the screen's confirmation popup (the task page's, the
	// board's, the timeline's or the attachments page's), built with that
	// screen: an editor in the quick look is built in an Ajax update, where
	// Wt cannot create a <dialog>, so it never makes its own. "Revert
	// changes…" and a comment's Delete ask in it, over the quick look when
	// the editor is in one. Without one (a test), there is no Revert
	// changes… and a comment's Delete asks in place.
	//
	// On the task page it is the live screen (ui::live_screen; spec
	// 2026-12-15-dynamic-updates-design.md): each tick brings its checklists
	// up to date in place (checklist_panel::live_update), and nothing else of
	// the task. The quick look calls live_checklists itself.
	class task_editor: public Wt::WContainerWidget, public ui::live_screen
	{
	public:
		task_editor(task_db& db, long long task_id, permissions viewer_permissions,
		            auth::capability_set viewer_capabilities, ui::actor_check check, long long viewer_id,
		            auth::user_db& users, std::filesystem::path media_dir = {}, std::string site_url = {},
		            display::date_format formats = {}, const std::chrono::time_zone* zone = nullptr,
		            editor_host host = editor_host::page, popup_host hooks = {}, ui::confirm_popup* confirm = nullptr);

		// What a host focuses first: Title when it may be edited, else the
		// first enabled control; null when there is none.
		Wt::WFormWidget* first_control() const;

		// The task's version as this form last loaded it (construction, its
		// own writes, a stale refusal's adopt): the quick look's note compares
		// it with the row to tell another person's change from this form's.
		int loaded_version() const { return m_loaded_version; }

		// A tick (the task page's): live_checklists with the tick's facts.
		void live_update() override;
		// The checklists brought up to date in place; nothing when this
		// editor draws none (a review task, or the task gone).
		void live_checklists(const ui::live_facts& facts);

		// Puts `text` in the comment box and focuses it: the page drawn for
		// "Comment on this change" (/tasks/<id>/comment/<n>/<change>). The
		// box is data-dirty-ignore, so the text is no change to the task's
		// form; a rebuild of the thread (a post) empties it as usual.
		void prefill_comment(const std::string& text);

		// The Activity section's body, in the main column: the feed. Rebuilt
		// with the page (an archive or unarchive), and redrawn after each of
		// this page's own writes.
		Wt::WContainerWidget* activity_host() const { return m_activity_host; }

		// ── Test seams ────────────────────────────────────────────────────
		// What a refused save did to the controls has no other observable
		// form than reading them back, and these press what a person would
		// press without a running event loop.
		std::string title_value() const;
		std::string description_value() const;
		// Each of these also does what the field's own change does: the save
		// bar's list of unsaved fields follows.
		// Typed work no write has covered yet: a changed field, a checklist
		// item added and not yet saved (counted among the fields), a draft in
		// the activity feed (comment box, open edit, chosen file), or text
		// typed into a checklist (checklist_panel::has_draft). A popup hosting
		// this editor asks after each write, via settled(), whether it may mark
		// itself clean.
		bool          has_unsaved_work() const;
		Wt::Signal<>& settled() { return m_settled; }

		void add_blocker_for_test(std::size_t candidate_index);
		void remove_blocker_for_test(long long blocker_id);
		void post_comment_for_test();
		void set_comment_body_for_test(const std::string& body);
		void set_title_for_test(const std::string& title);
		// Text this build cannot parse must reach save() exactly as typed.
		void        set_start_date_for_test(const std::string& text);
		void        set_end_date_for_test(const std::string& text);
		void        save_for_test();
		std::string summary_text() const;
		bool        has_save_control() const;
		bool        has_conflict_detail() const;
		// A person's place in the assignee picker; false (and a no-op) for an
		// id the picker never offered.
		bool                   assignee_checked_for_test(long long user_id) const;
		void                   set_assignee_checked_for_test(long long user_id, bool value);
		void                   search_assignees_for_test(const std::string& text);
		std::vector<long long> assignee_matches_for_test() const;
		// Read from the database (task_db::watch_for), never the label.
		bool        watching_for_test() const;
		void        press_watch_for_test();
		std::string watch_button_text() const;
		// The "⋯" menu's archive item: "Archive this task…" (opens the popup)
		// on a live task, "Unarchive this task" (acts at once) on an archived
		// one. Absent without archive_tasks; disabled once a press found the
		// permission gone.
		bool           has_archive_control() const;
		bool           archive_enabled_for_test() const;
		std::string    archive_button_text() const;
		bool           more_menu_open_for_test() const;
		bool           more_outside_armed_for_test() const { return m_more_outside.armed(); }
		Wt::JSignal<>& more_outside_press_for_test() { return m_more_outside.pressed(); }
		void           press_more_for_test();
		void           open_archive_for_test();
		bool           archive_dialog_open_for_test() const;
		// The "⋯" menu's Copy… (or, without JavaScript, the link to
		// /tasks/<id>/copy): only for create_tasks, never on a review task.
		bool has_copy_control() const { return m_copy != nullptr; }
		// What Copy… does: the copy popup, its form refilled, the title
		// focused and selected.
		void            open_copy_for_test() { open_copy(); }
		copy_task_form* copy_form_for_test() const;
		bool            copy_dialog_open_for_test() const;
		// What the popup's "Archive task" does (or, archived, Unarchive). With
		// the popup closed, a live task is archived with no reason.
		void press_archive_for_test();
		// The popup's reason box: absent until the popup is open.
		bool        has_archive_reason_control() const;
		void        set_archive_reason_for_test(const std::string& reason);
		bool        title_enabled_for_test() const;
		std::string heading_text() const;
		std::string breadcrumb_text() const;
		std::string meta_text_for_test() const;
		// Status: a select for a viewer who may move cards, text otherwise.
		// status_text_for_test() is what either shows.
		bool        has_status_select() const;
		std::string status_text_for_test() const;
		void        set_status_for_test(status s);
		// Chooses a status without its change() firing: a no-JavaScript
		// post, where the choice arrives with the Save press.
		void choose_status_for_test(status s);
		// The save bar's sentence (empty without JavaScript).
		std::string unsaved_text_for_test() const;
		bool        server_mark_due_for_test() const { return server_mark_due(); }
		// What the question's "Revert changes" does.
		void        revert_for_test() { revert(); }
		std::string comment_body_for_test() const;
		void        toggle_details_for_test();

	private:
		task_db&  m_db;
		long long m_task_id{0};
		// The permissions this widget was BUILT with — used only to decide
		// what to render. Every write re-derives permissions fresh from what
		// m_check returns and the database's current settings.
		permissions m_permissions;
		// What the comment thread is drawn for; adopted from m_check at
		// every press, so a rebuild after one draws for the account as it
		// now stands.
		auth::capability_set m_viewer_capabilities{0};
		// The sign-in re-check every press that writes runs first
		// (ui::actor_check's call-site rule). Handed to the comment thread.
		ui::actor_check       m_check;
		long long             m_viewer_id{0};
		auth::user_db&        m_users;
		std::filesystem::path m_media_dir;
		std::string           m_site_url; // for ui::render_markdown: which host is "ours"
		display::date_format  m_formats;
		// The team's zone, for the feed's times (UTC when null).
		const std::chrono::time_zone* m_zone{nullptr};
		editor_host                   m_host{editor_host::page};
		popup_host                    m_hooks;
		// The screen's confirmation popup, never this editor's; may be null.
		ui::confirm_popup* m_confirm{nullptr};

		// The row as this form last loaded it: construction, a successful
		// write, or a stale refusal (adopt_current_state). NEVER re-read from
		// the database inside save() — a fresh read always agrees with the
		// current row, so the version could never be stale and the
		// optimistic-concurrency guarantee would be unreachable from this
		// form (board_view.hpp's m_rendered records the same trap). The
		// fields move with the version so save()'s permission diff asks
		// about what a save would overwrite NOW (task-8b fix round 1).
		int                    m_loaded_version{-1};
		std::string            m_loaded_title;
		std::string            m_loaded_description;
		long long              m_loaded_type_id{0};
		Wt::WDate              m_loaded_start_date;
		Wt::WDate              m_loaded_end_date;
		std::vector<long long> m_loaded_assignee_ids;
		status                 m_loaded_status{status::todo};
		bool                   m_loaded_archived{false};
		// A review task (task_entry::review): its status, fields, assignees
		// and archiving move only with its draft, so the page offers none of
		// them and says so beside Status. Comments and watching stay.
		bool m_review_locked{false};

		status_region m_status;

		// Everything rebuild() draws lives in m_body, replaced whole each
		// time; the archive popup is outside it, built once with the page,
		// because a <dialog> is not a tag Wt can create in an Ajax update
		// (DomElement.C; see widgets/disclosure.hpp).
		Wt::WContainerWidget* m_body{nullptr};
		ui::modal_dialog*     m_dialog{nullptr};
		status_region         m_dialog_status;
		archive_form*         m_archive_form{nullptr};

		// ── The header (task_header.cpp) ──────────────────────────────────
		Wt::WText*            m_crumb_title{nullptr};
		Wt::WText*            m_heading{nullptr};
		Wt::WContainerWidget* m_meta{nullptr};
		// "N blockers", "Holding up N tasks": refreshed with the blocker list.
		Wt::WContainerWidget* m_block_marks{nullptr};
		// The Watch toggle: label and aria-pressed follow watch_for(), read
		// fresh each time — a watch this page did not flip (a comment's own
		// re-engagement) must not be contradicted by a stale label.
		Wt::WPushButton*      m_watch{nullptr};
		Wt::WPushButton*      m_more{nullptr};
		Wt::WContainerWidget* m_more_menu{nullptr};
		// The "⋯" and its menu: a press inside is not "outside".
		Wt::WContainerWidget* m_more_wrap{nullptr};
		// Closes the menu on a press anywhere else; armed only while it is
		// open, disarmed on every other close route.
		ui::outside_press m_more_outside{this, "moreOutside", "ntTaskMoreOutside"};
		// The menu's archive item: a button (or, without JavaScript, a link
		// to /tasks/<id>/archive). Null without archive_tasks.
		Wt::WWidget* m_archive{nullptr};
		std::string  m_archive_text;
		// The menu's Copy… (a button, or without JavaScript a link to
		// /tasks/<id>/copy). Null without create_tasks or on a review task.
		Wt::WWidget* m_copy{nullptr};
		// The copy popup, built once with the page as the archive popup is
		// (never in rebuild()), and refilled per open through a fresh div.
		ui::modal_dialog* m_copy_dialog{nullptr};
		status_region     m_copy_status;
		copy_task_form*   m_copy_form{nullptr};

		void build_header(Wt::WContainerWidget* parent);
		void build_more_menu(Wt::WContainerWidget* parent);
		// Without JavaScript, the menu's items in its place: Copy… a link to
		// /tasks/<id>/copy, then Archive (a link) or Unarchive (a button).
		void build_more_plain(Wt::WContainerWidget* slot);
		void refresh_meta();
		void refresh_block_marks();
		void toggle_watch();
		void update_watch_button();
		void toggle_more();
		void close_more(bool refocus);
		void open_archive();
		void open_copy();
		// A copy was made from the popup: "and open" goes to it; otherwise
		// the popup closes, says so, and tells the host (popup_host::copied).
		void copied(long long id, bool open, const std::string& title);
		// The popup's "Archive task" (archive true), or the menu's "Unarchive
		// this task" (false). Re-derives permissions, writes through the
		// version-checked archive_task / unarchive_task carrying
		// m_loaded_version, and on a stale refusal shows the SAME conflict
		// surface save() does. Asking for the state the task is already in
		// (archived by someone else since) is refused in words, never turned
		// into the opposite act.
		void toggle_archive(bool archive);

		// ── The side panel (task_details_panel.cpp) ───────────────────────
		Wt::WPushButton*      m_details_toggle{nullptr};
		Wt::WContainerWidget* m_details_body{nullptr};
		Wt::WComboBox*        m_status_select{nullptr};
		Wt::WText*            m_status_text{nullptr};
		form_field            m_type;
		// Combo index -> type id. Index 0 is "No type" (0); a type deleted
		// since the last save keeps a synthetic entry so an untouched Save
		// does not change it.
		std::vector<long long> m_type_ids;
		form_field             m_start_date;
		form_field             m_end_date;
		assignee_picker*       m_assignees{nullptr};
		Wt::WContainerWidget*  m_watchers{nullptr};
		// The Blocked-by fieldset, rebuilt in place after every add and
		// remove — those write at once, so the list follows them.
		Wt::WContainerWidget*  m_blockers_section{nullptr};
		form_field             m_blocker_field;
		Wt::WComboBox*         m_blocker_picker{nullptr};
		std::vector<long long> m_blocker_candidates;

		void build_details(Wt::WContainerWidget* parent, const task_entry& loaded, bool editable);
		void build_status(Wt::WContainerWidget* parent);
		void build_assignees(Wt::WContainerWidget* parent, const task_entry& loaded);
		void build_blockers(Wt::WContainerWidget* parent);
		void rebuild_blockers();
		void rebuild_watchers();
		void perform_add_blocker();
		void perform_remove_blocker(long long blocker_id);
		void change_status();
		void reset_status_select();
		// What the Status select shows, or nullopt when there is none.
		std::optional<status> chosen_status() const;
		void                  toggle_details();

		// ── The main column and the save bar (task_editor.cpp) ────────────
		form_field     m_title;
		form_field     m_description_field;
		Wt::WTextArea* m_description{nullptr};
		// The description as it reads, for someone who cannot edit it (an
		// editor's preview is ui::md_editor's). TextFormat::XHTML, set
		// immediately before every setText() — the deliberate exception to
		// "Plain before text": its content comes from content::markdown_to_html.
		Wt::WText* m_preview{nullptr};
		// The checklists, under the description (checklist_panel.hpp).
		checklist_panel*      m_checklists{nullptr};
		Wt::WContainerWidget* m_activity_host{nullptr};
		comment_thread*       m_feed{nullptr};
		Wt::Signal<>          m_settled;
		Wt::WContainerWidget* m_conflict_detail{nullptr};
		// Null when there is nothing a Save could do: neither edit_details
		// nor any assignment toggle, or the task is archived. That IS
		// has_save_control()'s answer.
		Wt::WContainerWidget* m_save_bar{nullptr};
		Wt::WPushButton*      m_save{nullptr};
		// With JavaScript only: the sentence and "Revert changes…" (only with
		// a confirmation popup to ask in).
		Wt::WText*       m_unsaved{nullptr};
		Wt::WPushButton* m_revert{nullptr};
		// The form holds a server mark for something the browser cannot compare
		// (a stale save's adopted row): kept when the pending checklist items'
		// mark is withdrawn. Cleared by every clean.
		bool m_marked_for_fields{false};

		// Tears down m_body and builds the page again from the task as it
		// stands NOW. Called by the constructor and after a successful
		// archive or unarchive, because the freeze decides far more than a
		// label — the notice, the disabled fields, whether a save bar exists,
		// and the comment thread's own forms. Never called where it could
		// discard typed text a person still wants.
		void rebuild();
		// "h2" on the page, "h3" in the popup (under the dialog's <h2>).
		const char* section_heading_tag() const { return m_host == editor_host::popup ? "h3" : "h2"; }
		// How links to the site's own pages open: in a new tab in the popup.
		ui::own_links own_link_mode() const
		{
			return m_host == editor_host::popup ? ui::own_links::new_tab : ui::own_links::same_tab;
		}
		void build_main(Wt::WContainerWidget* parent, const task_entry& loaded, bool editable);
		void build_description(Wt::WContainerWidget* parent, const task_entry& loaded, bool editable);
		void build_save_bar(Wt::WContainerWidget* parent);
		void save();
		void save_checked(auth::capability_set held_caps);
		void change_status_checked(status destination, auth::capability_set held_caps);
		void perform_add_blocker_checked(auth::capability_set held_caps);
		void perform_remove_blocker_checked(long long blocker_id, auth::capability_set held_caps);
		void toggle_watch_checked(auth::capability_set held_caps);
		// True when it handed the task to the popup host (hooks.archived):
		// this editor may already be gone, so the caller returns at once.
		[[nodiscard]] bool toggle_archive_checked(bool archive, auth::capability_set held_caps);
		void               update_preview();
		// Redraws the feed after a write this page made (a move, a save, a
		// stale refusal's adopt, a blocker), so its item shows at once.
		void refresh_activity();
		// The fields update_task would change, in words, in the order the
		// page shows them, then the checklist items Save would add ("2
		// checklist items"); empty when nothing differs from the loaded row
		// and nothing is pending.
		std::vector<std::string> unsaved_fields() const;
		// The checklist panel's pending items (0 without a panel).
		std::size_t pending_items() const;
		// The panel's pending items changed: the save bar's words follow, then
		// the server's mark (sync_server_mark).
		void checklist_pending_changed();
		// The assignees chosen differ from those loaded.
		bool assignees_changed() const;
		// Whether the form needs the server's mark: something unsaved the
		// browser cannot compare (pending checklist items, a chip added or
		// removed, a stale save's adopted row).
		bool server_mark_due() const;
		// The form's server mark (form_dirty.js) and, in the quick look, its
		// popup's (ui::mark_popup_work) set to server_mark_due(): the one
		// owner of both, so the items' mark and the chips' never withdraw
		// each other's.
		void sync_server_mark();
		// A save's end once the task's fields are written (or, with only
		// pending items, not touched): the pending items are written, then
		// the form is cleaned, or kept dirty for any the store refused, whose
		// sentences go in the summary.
		void finish_save(bool fields_saved, std::optional<status> moved_to, const std::string& status_note);
		void refresh_unsaved();
		// "Revert your changes to <fields>?" in m_confirm; its "Revert
		// changes" is revert(), which puts back what was last loaded or saved.
		void ask_revert();
		void revert();
		// Moves the whole m_loaded_* snapshot onto `now`: after a successful
		// write and after a stale refusal alike, because both mean "what
		// this form holds is no longer what it must diff against".
		void adopt_current_state(const task_entry& now);
		// `now` nullopt only if the task itself is gone, which task_db never
		// produces today (there is no delete_task).
		void rebuild_conflict_detail(const std::optional<task_entry>& now);

		long long              selected_type_id() const;
		Wt::WDate              parsed_start_date() const;
		Wt::WDate              parsed_end_date() const;
		std::vector<long long> selected_assignees() const;
		// Diffs `next` against m_loaded_assignee_ids, every added or removed
		// id checked against `fresh` (re-derived at WRITE time):
		// self_assign_unassigned / self_assign_assigned / abandon cover only
		// the viewer's own id; reassign covers everyone else's.
		bool assignee_change_permitted(const permissions& fresh, const std::vector<long long>& next) const;
	};
} // namespace tasks
