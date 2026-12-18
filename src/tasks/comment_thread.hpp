#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFileUpload.h>
#include <Wt/WTextArea.h>

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/attachment_guard.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/external_links.hpp"
#include "widgets/form_field.hpp"

namespace ui
{
	class confirm_popup;
}

namespace tasks
{
	// The task page's Activity (task_editor's activity_host()): one list, in
	// time order, of what happened to the task (its events, in words, with
	// people's names), every comment with its "Mentioned:" line and, for the
	// author or a manage_tasks holder, Edit and Delete (Delete asks first: in
	// the screen's confirmation popup, `confirm`, with JavaScript; in place
	// without it, or with no popup, with the same ids), and every attachment
	// as its own item at its upload time. activity_feed.hpp does the merge
	// and the wording. Below the list, the comment box, with "Attach a file"
	// inside it. An attachment is the task's, never tied to a comment.
	//
	// Five parameters, matching task_editor's own constructor almost
	// exactly (task_editor also takes a `permissions`; this widget does
	// not — commenting has no toggle of its own in that struct, and
	// nothing here ever branched on it, so it was dropped along with the
	// member that stored it and never read it):
	// auth::user_db& is what lets this widget resolve an author id or a
	// mentioned id to a display name, and the roster a posted comment's own
	// @mentions resolve against. It is taken and stored by REFERENCE, never
	// through render_context — render_context is a stack local that dies
	// when the render returns, and capturing it into a widget member caused
	// a use-after-return Critical earlier in this project (see
	// task_editor.hpp's class comment and tasks_shell.cpp, which both record
	// the incident). tasks_shell.cpp passes ctx.users itself here, exactly
	// as it does for task_editor.
	//
	// The sixth parameter, media_dir, is Task 15's own addition: an
	// accepted attachment's bytes are written to <media_dir>/tasks/, and
	// task_db holds no media_dir of its own (see task_db.hpp's comment on
	// add_attachment for why that write is this widget's job, not the
	// database's). Stored by VALUE, never by reference — media_dir is a
	// plain std::filesystem::path, not a long-lived object this widget could
	// safely hold a reference to the way it holds auth::user_db&, and
	// render_context's own comment on why it is never captured applies here
	// too: this widget outlives the render that constructs it.
	class comment_thread: public Wt::WContainerWidget
	{
	public:
		comment_thread(task_db& db, long long task_id, auth::capability_set viewer_capabilities, ui::actor_check check,
		               long long viewer_id, auth::user_db& users, std::filesystem::path media_dir,
		               std::string site_url = {}, display::date_format formats = {},
		               const std::chrono::time_zone* zone = nullptr, ui::own_links own = ui::own_links::same_tab,
		               ui::confirm_popup* confirm = nullptr);

		// Redraws the list from the database, leaving the comment box and an
		// open comment edit as they are typed: task_editor calls this after a
		// write of its own (a status move, a save, a blocker), so the item it
		// recorded appears without a reload.
		void refresh();

		// Typed work that a save elsewhere would not cover: the new-comment box
		// is not blank, an open edit differs from the stored body, or a file
		// has been chosen and not yet attached. The popup that hosts the task
		// page asks after each write so it can mark itself clean.
		bool has_draft() const;

		// Emitted at the end of every write this thread attempts (post, edit,
		// cancelled edit, delete, attachment), refused or not; never after a
		// sign-out.
		Wt::Signal<>& settled() { return m_settled; }

		// The comment box holding `text`, focused: the task page drawn for
		// "Comment on this change". Nothing without a comment box (an
		// archived task).
		void        prefill(const std::string& text);
		std::string body_for_test() const;

		void set_body_for_test(const std::string& body);
		void post_for_test() { post(); }
		void open_edit_for_test(long long comment_id);
		void cancel_edit_for_test(long long comment_id);
		void set_edit_body_for_test(const std::string& body);

		// ── Test seams ────────────────────────────────────────────────────
		// perform_edit/perform_delete are only ever reachable through a
		// button this widget itself decided to render — which means an
		// unauthorised actor's refusal has no button to drive with
		// clicked().emit(), the technique build_post_form's own control
		// uses. These call the identical private path directly, exactly as
		// task_editor::save_for_test() calls save() regardless of whether
		// m_save exists, so the write-time may_moderate() recheck can be
		// exercised (and mutation-checked) even when the render-time gate
		// already refused the same actor a control to click.
		//
		// expected_version defaults to "whatever the comment's version is
		// right now" (matching every caller before the stale-write recovery
		// existed): passing an explicit, older value is how a test drives
		// the stale path without needing a second, concurrent comment_thread
		// to produce a real race.
		void perform_edit_for_test(long long comment_id, const std::string& body,
		                           std::optional<int> expected_version = std::nullopt);
		void perform_delete_for_test(long long comment_id);

		// WFileUpload spools to a real temp file under a live Wt session,
		// which Wt::Test::WTestEnvironment has no way to drive end to end —
		// admin::accept_upload (media_editor.hpp) is a free function for
		// the identical reason. This calls the EXACT SAME storage path
		// handle_attachment_uploaded() calls, with bytes supplied directly
		// instead of read from a spool file: accept, then (on success)
		// write, then add_attachment. Returns "" on success, or the same
		// rule-naming refusal message the real form would show.
		std::string upload_attachment_for_test(const std::string& client_filename, const std::string& bytes,
		                                       const std::string& alt_text);

	private:
		task_db&  m_db;
		long long m_task_id{0};
		// What the thread is drawn for, adopted from m_check at every press
		// that writes, so the redraw after it (and may_moderate) answers for
		// the account as it now stands.
		auth::capability_set m_viewer_capabilities{0};
		// The sign-in re-check: first in post, perform_edit, perform_delete
		// and the attachment upload (ui::actor_check's call-site rule).
		ui::actor_check m_check;
		long long       m_viewer_id{0};
		// The long-lived object, never render_context — see the class
		// comment above.
		auth::user_db& m_users;
		// A plain value, copied at construction — see the class comment.
		std::filesystem::path m_media_dir;
		std::string           m_site_url; // for ui::render_markdown: which host is "ours"
		// new_tab inside the board's quick look: a comment's link to one of
		// this site's own pages must not navigate away from the popup.
		ui::own_links m_own_links{ui::own_links::same_tab};
		// The reader's date order and clock, and the team's zone (UTC when
		// null), for every time the list shows.
		display::date_format          m_formats;
		const std::chrono::time_zone* m_zone{nullptr};

		// Whether the task this thread hangs off is archived, and so frozen.
		// Re-read from the database on every rebuild(), never cached from
		// construction — see rebuild(). Gates rendering only; every write
		// this widget performs is refused at the data layer regardless
		// (task_error::archived), which is what makes this a convenience
		// rather than the guard.
		bool m_archived{false};
		// A review task (task_entry::review): its comment box says the board
		// is team-wide. Read with m_archived, fresh on every rebuild.
		bool m_review{false};
		// The box was filled by prefill(): once that comment is posted, the
		// address becomes the task's own, so a reload does not quote again.
		bool m_prefilled{false};

		Wt::Signal<> m_settled;
		bool         m_file_chosen{false};
		std::string  m_edit_stored_body; // the open edit's comment as stored when its form was built

		// Set while a comment's inline edit form is open; cleared by a
		// successful Save, by Cancel, or by a rebuild that no longer finds
		// the comment editable (deleted out from under it, or the actor's
		// authority already re-derived away). Deliberately NOT cleared by a
		// stale or blank-body refusal -- see m_pending_edit_body below.
		std::optional<long long> m_editing_id;
		// The body the member had actually typed when Save was refused as
		// stale or blank, carried across the rebuild() that follows so the
		// reopened edit form shows what they wrote rather than reverting to
		// the comment's last-saved body or a blank field -- the same "keep
		// what they typed" recovery task_editor::save() gives a stale task
		// edit, applied here per the spec's Part B amendment. Consumed (and
		// reset) the moment build_edit_form uses it, so it never lingers
		// past the one rebuild it was meant for.
		std::optional<std::string> m_pending_edit_body;
		// The message to show in that reopened form's own field error,
		// paired with m_pending_edit_body above and consumed the same way.
		std::optional<std::string> m_pending_edit_error;

		// The screen's confirmation popup (task_editor's), or null.
		ui::confirm_popup* m_confirm{nullptr};
		// The comment whose Delete was pressed and is asking, in place, to be
		// confirmed (no JavaScript, or no popup). Cleared by either answer and
		// by any other action on the list.
		std::optional<long long> m_confirming_delete_id;
		// The open edit form's field, so refresh() can carry what is typed in
		// it across a redraw.
		Wt::WTextArea* m_edit_input{nullptr};

		// The list (or "No activity yet."), replaced whole on every redraw.
		Wt::WContainerWidget* m_feed{nullptr};
		// The post form's own field, kept whole (not just its control) so a
		// blank submission has somewhere to put an error: post() checks
		// post_comment's return and calls set_field_error(m_body_field, …)
		// rather than silently rebuilding into a blank form with no
		// explanation, matching task_editor::save()'s own set_field_error
		// calls for the identical failure shape.
		form_field     m_body_field;
		Wt::WTextArea* m_body_input{nullptr};

		// The attachment form, inside the comment box. task_attachment_record
		// carries a task_id, never a comment_id, so an attachment belongs to
		// the task as a whole, and is its own item in the list.
		// The refusal message, naming which rule the upload broke — never
		// silent, matching m_body_field's own error discipline for a blank
		// comment.
		Wt::WText* m_attachment_error{nullptr};
		// The thread's own refusal, for a press with no field to speak
		// through (a Delete): after the feed and before the post form,
		// hidden until used.
		Wt::WText* m_summary{nullptr};
		// NOT required — see attachment_entry::alt_text's comment in
		// task.hpp for the rule this field exists to honour.
		form_field       m_attachment_alt_field;
		Wt::WFileUpload* m_attachment_upload{nullptr};

		// Tears down every child and repopulates: the list and the comment
		// box together, so the widget renders identically on a fresh request
		// and after a post or an upload (which must clear what was typed).
		void rebuild();
		// The list alone, as a new container: an action on one comment (Edit,
		// Cancel, Save, Delete and its confirmation) never discards a comment
		// half-typed in the box below.
		void rebuild_feed();
		// rebuild(), then focus the widget with this id. Every rebuild
		// destroys whatever control had focus, and with nothing focused
		// afterward the browser falls back to <body>: a keyboard or
		// screen-reader user is thrown to the top of the page. So every
		// action that rebuilds names where focus goes next. A target that
		// is not a form control (a comment's <li>) is made focusable by
		// script only (tabindex -1), never added to the Tab order. A target
		// the rebuild did not produce (the comment vanished meanwhile)
		// falls back to the list itself, never to nothing. `whole` false
		// redraws the list only (rebuild_feed).
		// Returns what it focused, or null.
		Wt::WWidget* rebuild_focusing(const std::string& widget_id, bool whole = true);
		// Delete's question: in m_confirm with JavaScript, else in place.
		void ask_delete(long long comment_id, const Wt::WWidget& opener);

		// "<who> <what> · <when>", the line every item starts with. With
		// `linked_task`, `what` is followed by a link to that task, "#12"
		// (a copy's "copied this from #12"), in a new tab in the popup.
		void build_byline(Wt::WContainerWidget* item, long long actor_id, const std::string& what,
		                  const Wt::WDateTime& at, long long linked_task = 0);
		void build_event_row(Wt::WContainerWidget* item, const task_event_entry& e,
		                     const std::map<long long, std::string>& type_names);
		void build_comment_row(Wt::WContainerWidget* item, const comment_entry& c);
		void build_delete_confirm(Wt::WContainerWidget* item, const comment_entry& c);
		void build_edit_form(Wt::WContainerWidget* item, const comment_entry& c);
		// The comment box: the comment field, "Attach a file", Post comment.
		void build_post_form();

		void build_attachment_row(Wt::WContainerWidget* item, const attachment_entry& a);
		void build_attachment_form(Wt::WContainerWidget* parent);
		// Fires when WFileUpload finishes spooling the file, exactly as
		// media_editor_screen::handle_uploaded documents for its own
		// identical signal. Reads the spooled bytes and the alt text field,
		// then defers to store_attachment() below — the one path this and
		// upload_attachment_for_test both call.
		void handle_attachment_uploaded();
		// Everything after the file's bytes are in hand: store, report, rebuild, settle.
		// Returns the refusal, empty on success.
		std::string finish_attachment(const std::string& client_filename, const std::string& bytes,
		                              const std::string& alt_text);
		void        cancel_edit(long long comment_id);
		// Runs attachment_guard::accept_attachment, and on success writes
		// the stripped/validated bytes to <m_media_dir>/tasks/<id>.<kind>
		// and records the row via m_db.add_attachment. Returns "" on
		// success, or a message naming the rule a refusal broke. A DB row
		// that was added but whose file could not be written is rolled back
		// via delete_attachment, rather than left pointing at nothing.
		std::string store_attachment(const std::string& client_filename, const std::string& bytes,
		                             const std::string& alt_text);
		// The id of the row the last successful store_attachment() added, so
		// the rebuild after an upload can move focus to it. 0 before any.
		long long m_stored_attachment_id{0};
		// media::notes_sentence of the last successful store, for that row
		// alone ("" when the cleaner removed nothing a person would see).
		std::string m_attachment_notice;

		void post();
		// Re-fetches the comment fresh from the database and re-derives
		// authority from m_check's answer and m_viewer_id at the moment of
		// the click — never from whatever decided to show the button at
		// render time. Mirrors task_editor::save()'s "fresh" permissions
		// re-derivation. expected_version is the OPPOSITE: it is NOT
		// re-derived here, but threaded straight through to
		// task_db::edit_comment exactly as build_edit_form's Save button
		// captured it, matching task_editor's own m_loaded_version. On a
		// stale or blank refusal, keeps m_editing_id set and stashes body
		// into m_pending_edit_body/m_pending_edit_error so the next
		// rebuild's edit form reopens showing what was typed and why it
		// was refused, rather than discarding it silently.
		void perform_edit(long long comment_id, const std::string& body, int expected_version);

		// Returns what it focused afterwards (the comment's item), or null
		// (after a sign-out, nothing).
		Wt::WWidget* perform_delete(long long comment_id);
		// After m_check: whether the account may still use the board. A
		// member made a parent in another tab keeps a live sign-in, so the
		// re-check alone would let them write (every other board write
		// asks permissions_for, whose view_board is this).
		bool may_use_board() const;

		std::optional<comment_entry> find_comment(long long comment_id);
		bool                         may_moderate(long long author_id) const;
		// "a removed member" for an id that no longer resolves, matching
		// history_view's own fallback and task_editor's assignee_list_text.
		std::string resolve_name(long long user_id) const;
		std::string mentioned_names(const std::vector<long long>& ids) const;
		std::string time_text(const Wt::WDateTime& at) const;
	};
} // namespace tasks
