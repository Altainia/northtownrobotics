#pragma once

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "attachment_guard.hpp"
#include "db/immediate_sqlite3.hpp"
#include "db/migrator.hpp"
#include "db/shared_connection.hpp"
#include "db/immediate_transaction.hpp"
#include "board_revision.hpp"
#include "checklist_rules.hpp"
#include "mentions.hpp"
#include "task.hpp"

namespace tasks
{
	// Why a write failed. `stale` is the whole point of this sub-project's
	// concurrency position: it means someone else wrote first, and the caller
	// must show that rather than overwrite it.
	enum class task_error
	{
		none,
		not_found,
		stale,
		// The caller already holds a transaction on this session, so
		// BEGIN IMMEDIATE cannot be requested and the read-compare-write
		// would run unprotected. Call these at the top level.
		nested_transaction,
		invalid_status,
		// The task is archived, and an archived task is frozen: its fields,
		// its comments and its attachments all stop changing. Only
		// set_archived itself (so Unarchive is reachable at all) and the
		// user-removal purge (current state must not name someone who is
		// gone) are exempt. See docs/known-issues.md.
		archived,
		// edit_comment's own: a whitespace-only body. Distinct from
		// not_found so a caller can tell "you blanked it" (show the typed
		// text back with an error) from "it's gone" (close the form) --
		// the two used to share not_found, which made that distinction
		// impossible to make.
		blank_body,
		// A task named as its own blocker. Caught before the cycle walk,
		// which would find it too — a separate value because "this task
		// blocks itself" and "these two block each other" are different
		// mistakes and deserve different words on screen.
		blocker_self,
		// This exact link already exists. The application-level half of
		// idx_task_blocker_pair, which is what makes it true under two
		// sessions racing.
		blocker_exists,
		// Adding the link would make a task reachable from itself. The walk
		// follows every link, satisfied ones included: a Done blocker still
		// closes the loop the moment somebody reopens it.
		blocker_cycle,
		// The proposed BLOCKER is already Done or archived, so the link would
		// be satisfied the moment it was written -- no badge, no event, no
		// notification, nothing on screen until somebody reopened it. The
		// editor's picker does not offer one; this is the backstop for the
		// race where a blocker finishes between the form rendering and the
		// click. Distinct from `archived`, which is the BLOCKED task's own
		// freeze.
		blocker_satisfied,
		// The task reviews a draft (task_entry::review), and moves only with
		// it: update_task, move_task, archive_task and unarchive_task refuse
		// it, writing nothing. Checked under each write's own lock.
		review_locked,
		// The database refused the write (logged): everything it queued is
		// rolled back and forgotten by the session, so no later transaction
		// writes it. The review writes' own (submit_review, send_back_review,
		// close_review).
		failed,
	};

	// The tasks domain's newest schema version: 2 added task_review and
	// task_review_settings, 3 added task_checklist and task_checklist_item
	// (task_migrations()).
	inline constexpr int tasks_schema_version = 3;
	// The tasks domain's migrations, each guarded for a database that already
	// has what it adds.
	std::vector<db::migrator::migration> task_migrations();

	// The outcome of a refused write: what the row looks like NOW, so the
	// caller can show the truth instead of a bare failure.
	struct write_conflict
	{
		task_entry current;
	};

	// Why create_type/update_type refused. is_valid_type_color's comment
	// (task.hpp) explains invalid_color; invalid_name and duplicate_name are
	// Ruling 3's: an empty or whitespace-only name, or one that matches
	// another type's name case-insensitively, would make the editor's type
	// combo box unusable -- two entries both reading "Mechanical" with no
	// way to tell them apart.
	enum class task_type_error
	{
		none,
		invalid_color,
		invalid_name,
		duplicate_name,
		not_found,
	};

	// A reason to record alongside an archive, written as an ordinary
	// comment by the archiver in the SAME transaction as the archive itself —
	// so a refused archive leaves no explanation standing for something that
	// never happened.
	//
	// body and roster travel together, never as two loose parameters:
	// post_comment's own header says why a roster must not be separable from
	// the body it resolves against. A blank body writes nothing and is not an
	// error; the archive still proceeds.
	//
	// At namespace scope, like update_fields and create_fields: it is a
	// parameter bundle, not part of task_db's internal vocabulary.
	struct archive_note
	{
		std::string               body;
		std::vector<roster_entry> roster;
	};

	// The only class that touches the tasks tables.
	// The bell's tick fingerprint of a member's unread rows (task_db::
	// unread_summary): how many, the newest id and the ids' sum, so a row
	// read while another arrives, or an older one marked unread again,
	// moves it although the count stays.
	struct unread_summary
	{
		std::size_t count{0};
		long long   newest_id{0};
		long long   id_sum{0};

		friend bool operator==(const unread_summary&, const unread_summary&) = default;
	};

	// One box's change in a batch of ticks (task_db::apply_ticks): the state
	// the person left it in.
	struct tick_change
	{
		long long item_id{0};
		bool      ticked{false};
	};

	// What apply_ticks did: changes applied (an item already in the asked
	// state counts as applied, with no write), and changes whose item is no
	// longer in the checklist.
	struct tick_batch
	{
		int applied{0};
		int gone{0};
	};

	class task_db
	{
	public:
		explicit task_db(const std::string& db_path);

		// ── Reads ─────────────────────────────────────────────────────────
		// tasks::board_revision_now() (board_revision.hpp).
		std::int64_t              board_revision() const { return board_revision_now(); }
		std::optional<task_entry> find_task(long long id);
		std::vector<task_entry>   list_tasks(bool include_archived);
		// The archived rows and only those, ordered exactly as list_tasks
		// orders the board. A dedicated query rather than filtering
		// list_tasks(true): the archive screen shows a handful of rows and
		// has no reason to pull the whole board through to discard most of
		// it.
		std::vector<task_entry>       list_archived_tasks();
		std::vector<task_type_entry>  list_types();
		std::vector<task_event_entry> events_for(long long task_id); // oldest first

		// Every link on one task, oldest first, satisfied ones included.
		// The editor's list; NOT what the board asks.
		std::vector<blocker_entry> blockers_of(long long task_id);

		// Board-wide: for each task that is blocked RIGHT NOW, the ids of the
		// blockers standing in its way. A task with no live blocker has no
		// key at all, so `count()` is the blocked test and `.at().size()` is
		// the badge's number.
		//
		// Two queries and an in-memory pass rather than a join: the board is
		// fifty people and hundreds of tasks, and a loop that can be checked by reading matters more here
		// than a query plan. board_view calls this once per rebuild, so the
		// alternative it replaces is one query per card.
		std::map<long long, std::vector<long long>> live_blockers();

		// The same rule inverted: for each task currently standing in
		// something's way, how many dependents it holds up. A link counts
		// while its blocker is not satisfied (not Done, not archived) and
		// its dependent is not archived. A task holding nothing up has no key.
		std::map<long long, int> holding_up();
		// Task id -> when it last moved INTO Done, from its event history:
		// the "Finished <date>" on a Done card. One query for the whole
		// board. A task never moved there (created in Done, or never
		// finished) has no entry, and its card says nothing rather than
		// guess; a task moved out of Done and back keeps the later time.
		std::map<long long, Wt::WDateTime> finished_at();
		// Task id -> when it was last archived: the occurred_at of its latest
		// "archived" event, one query (as finished_at). The Archive's search
		// sorts by it. A task never archived has no entry; one archived,
		// unarchived and archived again keeps the later time.
		std::map<long long, Wt::WDateTime> archived_at();

		// The single settings row's current values — the all-permissive
		// defaults if the row does not exist yet. Deliberately never writes:
		// see update_settings() for why a find-or-create belongs only there.
		settings_entry settings();

		struct settings_event_entry
		{
			long long     actor_id{0};
			std::string   field_name;
			std::string   old_value;
			std::string   new_value;
			Wt::WDateTime occurred_at;
		};
		std::vector<settings_event_entry> settings_events(); // oldest first

		// ── Writes ────────────────────────────────────────────────────────
		long long create_task(const create_fields& fields, long long actor_id);

		// A new task made from `request.source_id` in one write: the title and
		// column given, and the parts asked for as the source holds them now
		// (copy_request). Its checklists come unticked; a blocker only while
		// it is unfinished (each with its "blocker_added" event, and no
		// "blocked"); then a "copied" event whose change
		// {"copied_from", "", "<source id>"} names the source, which tells
		// nobody. The source is not written: not its rows, not its version.
		// Copied assignees are told "assigned" as create_task's are; the
		// creator and each copied assignee are considered for a watch after
		// the commit. An archived source copies; the copy is never archived.
		//
		// Refuses: not_found (no source), review_locked (the source reviews a
		// draft), nested_transaction, failed (the database refused; logged,
		// everything rolled back). Answers the new task's id.
		std::expected<long long, task_error> copy_task(const copy_request& request, long long actor_id);

		// Version-checked like update_task and move_task below, and for the
		// same reason: archiving is a write that acts on what the caller was
		// looking at, and a board rendered before someone else archived (or
		// edited) the row must not act under the old truth. Both return the
		// row as it stands after the write, which is what the caller carries
		// forward as its next expected_version.
		//
		// TWO functions rather than one taking a bool, so that "unarchive
		// with a note" cannot be written down: unarchive_task has no note
		// parameter to misuse. A note on unarchiving would have to be posted
		// AFTER the flag flips (an archived task refuses comments), which is
		// the opposite order and a different feature — so rather than
		// document that as a trap, the signature removes it.
		std::expected<task_entry, task_error> archive_task(long long id, int expected_version, long long actor_id,
		                                                   const std::optional<archive_note>& note = std::nullopt);

		std::expected<task_entry, task_error> unarchive_task(long long id, int expected_version, long long actor_id);

		// Link `blocker_id` in front of `blocked_id`. Writes a
		// "blocker_added" event on the BLOCKED task, plus a "blocked" event
		// if this is what tipped it from unblocked to blocked.
		//
		// Refuses: not_found (either task), archived (the blocked task is
		// frozen), blocker_self, blocker_exists, blocker_satisfied (the
		// blocker is already Done or archived), blocker_cycle.
		//
		// Immediate, not part of the editor's version-checked Save: a graph
		// does not fit in update_fields, and the conflict UI would have to
		// learn to merge one. The attachment precedent, from
		// comment_thread.cpp.
		std::expected<void, task_error> add_blocker(long long blocked_id, long long blocker_id, long long actor_id);

		// Unlink. Writes "blocker_removed", plus "unblocked" if that was the
		// last live blocker.
		//
		// Refuses only not_found and archived, and archived only for the
		// BLOCKED task: removing a link whose blocker has since been
		// archived or finished is ordinary tidying of a live task, and
		// forbidding it would strand the link forever.
		std::expected<void, task_error> remove_blocker(long long blocked_id, long long blocker_id, long long actor_id);

		// Rejects an empty/whitespace-only or duplicate (case-insensitive)
		// name, and a colour that is not is_valid_type_color() — see
		// task_type_error and task.hpp's comment on is_valid_type_color for
		// why. Both read and then write, so both take the write lock first
		// (check_then_write): not for the duplicate-name check, whose worst
		// race is a cosmetic duplicate, but because a deferred read cannot be
		// promoted to the write while another session writes, and SQLite's
		// immediate SQLITE_BUSY ended the session.
		std::expected<long long, task_type_error> create_type(const std::string& name, const std::string& color);
		std::expected<void, task_type_error>      update_type(long long id, const std::string& name,
		                                                      const std::string& color);
		// Tasks carrying the type are set back to type_id 0, never deleted.
		// A cascade here would delete work because someone tidied a dropdown.
		// Read-then-write, so — like update_task() and move_task() — it takes
		// BEGIN IMMEDIATE before its read and refuses (returns false) if the
		// caller already holds a transaction, rather than run that guard
		// unprotected: a task could otherwise be given this type between the
		// read and the commit and be left pointing at the row this call is
		// about to remove.
		bool delete_type(long long id);

		// Applies every field in `next` to the single settings row, creating
		// it first if absent, and appends one settings_event row per field
		// that actually changed. Returns how many changed.
		//
		// Unlike settings() above, this DOES find-or-create — it must, to
		// have a row to compare against and write to — so it takes
		// BEGIN IMMEDIATE before its read for the same reason delete_type()
		// does: two callers racing to materialise the row for the first time
		// under a plain deferred transaction could each see no row and each
		// insert one, leaving two "the single settings row" rows behind.
		//
		// std::expected, not a bare std::size_t: the old signature returned
		// 0 for BOTH "nothing changed" and "refused, a transaction was
		// already open," and the settings screen is the first caller that
		// must tell those apart — a coach pressing Save needs to hear "there
		// was nothing to save" and "your change was not saved" as two
		// different sentences, not one. Matches update_task/move_task's
		// established convention. Only nested_transaction is ever the error
		// here; the enum is task_error's because that is the vocabulary
		// every other guarded write in this class already uses.
		//
		// `seen`, when given, is what the caller's screen showed: only the
		// fields where `requested` differs from it are applied, and every
		// other field keeps the row's CURRENT value, decided inside this
		// write's own lock. Without it a screen drawn before another
		// manager's save posted that save's fields back at their old values
		// and silently reverted them, logged as this actor's change.
		std::expected<std::size_t, task_error> update_settings(
		  const settings_entry& requested, long long actor_id,
		  const std::optional<settings_entry>& seen = std::nullopt);

		// Every assignment row for this user, deleted through THIS task_db's
		// own connection and transaction. For a direct caller that already
		// holds a task_db and has no other transaction to coordinate with.
		//
		// This is NOT what auth::user_db's removal hook calls. That hook
		// fires from inside remove_user's own transaction, on auth::user_db's
		// OWN connection, which already holds that connection's write lock
		// (BEGIN IMMEDIATE) on the one database file every class in this
		// application shares in production (see src/main.cpp). If the hook
		// opened a task_db here instead — a SECOND connection to that same
		// file — this function's read would succeed (a SHARED lock coexists
		// with the other connection's RESERVED one), but the write below
		// would need to promote that SHARED lock to RESERVED while the first
		// connection still holds it. SQLite refuses that promotion
		// immediately rather than waiting out the busy timeout, because it
		// is a guaranteed deadlock, not a delay: the removal call would throw
		// instead of returning admin_error, and the whole removal would roll
		// back. See the free function purge_assignments_on() below, which is
		// what the hook actually calls: it runs the same delete on the
		// session the caller already holds the lock on, so there is only
		// ever one connection involved.
		std::size_t purge_assignments_for_user(long long user_id);

		// Both writes are conditional on `expected_version` — the version the
		// caller was looking at when they decided. If the row has moved on,
		// nothing is written and task_error::stale comes back; the caller
		// shows the truth (via current_state) rather than overwriting it.
		//
		// Both take BEGIN IMMEDIATE before their read, so read-compare-write
		// is atomic. Both refuse with nested_transaction if the caller
		// already holds one: acting anyway would run the guard unprotected.
		std::expected<task_entry, task_error> update_task(long long id, const update_fields& fields,
		                                                  int expected_version, long long actor_id);

		// target_index is the position within the destination column, 0-based
		// and clamped. The column is renumbered inside this transaction.
		std::expected<task_entry, task_error> move_task(long long id, status new_status, int target_index,
		                                                int expected_version, long long actor_id);

		// The row as it stands now — what a refused caller shows instead of
		// their stale copy. Delegates to find_task(), which opens an ordinary
		// DEFERRED transaction — so calling this after a guarded write clobbers
		// last_transaction_was_immediate() for anyone still meaning to inspect
		// that write's own transaction. Read it before calling current_state().
		std::optional<task_entry> current_state(long long id) { return find_task(id); }

		// ── Review tasks: one per draft, locked to it ────────────────────
		//
		// A review task is an ordinary task row with a task_review row naming
		// the draft (review_link.hpp). These three writes are the only paths
		// that change its status, title, description, assignees or archive
		// flag; each runs under BEGIN IMMEDIATE (nested_transaction when the
		// caller holds one) and writes the same task_event rows, field changes
		// and notifications the ordinary edit, move and archive write, through
		// the same locked bodies. Comments, watching and attachments are as on
		// any task.

		// The "Site review" type's id: the one task_review_settings names,
		// made (and stored) when there is none or the type it names was
		// deleted. Never found by name: a coach may rename it, and a type a
		// coach made called "Site review" is not it. nullopt when the caller
		// already holds a transaction (the write lock cannot be taken first).
		std::optional<long long> review_type_id();

		// The live (unarchived) review task for this draft, if any.
		std::optional<task_entry> review_task_for(const review_of& review);

		// With no live review task: creates one (the title and description,
		// in Review, of the review type, unassigned, created by `actor`, each
		// of `watchers` watching it). With one: retitles it (an edit, as
		// update_task records one) and moves it to Review when it is not
		// there. Nothing differing writes nothing.
		std::expected<task_entry, task_error> submit_review(const review_of& review, const std::string& title,
		                                                    const std::string& description, long long actor,
		                                                    const std::vector<long long>& watchers);

		// In progress, assigned to `author` alone (who is told "assigned you
		// to this task" as by any assignment). not_found with no live task.
		// `still_current`, when given, is asked under this write's lock,
		// before anything is written: false (the draft was submitted again or
		// discarded since the coach's Send back read it) writes nothing and
		// answers stale. A draft save on another connection cannot commit
		// while the lock is held, so what it reads stays true until this
		// write commits.
		std::expected<task_entry, task_error> send_back_review(const review_of& review, long long author,
		                                                       long long                    actor,
		                                                       const std::function<bool()>& still_current = {});

		// Done, then archived with `reason` ("Published", "Draft discarded",
		// "Deleted") as its note. not_found with no live task; the next
		// submit_review makes a new one.
		std::expected<task_entry, task_error> close_review(const review_of& review, const std::string& reason,
		                                                   long long actor);

		// ── Part B: comments (task_db_collab.cpp) ─────────────────────────
		//
		// NONE of these touch task_record, and none bumps the task's
		// version. A comment is a separate concurrency axis: if conversation
		// dirtied the task row, every comment would invalidate every open
		// editor and refuse the next save as stale over work nobody touched.
		// Comment EDITS are version-checked against the comment's own
		// version instead, with the same refusal and the same "keep what
		// they typed" recovery the task editor uses.

		// 0 if the task does not exist, or the body is empty/whitespace.
		// `roster` resolves @mentions in `body` — a roster-less overload
		// would let a caller silently post a comment whose mentions never
		// resolve, so there isn't one; pass {} where mentions do not apply.
		long long post_comment(long long task_id, long long author_id, const std::string& body,
		                       const std::vector<roster_entry>& roster);

		// Oldest first. Soft-deleted comments are INCLUDED, with an empty
		// body and is_deleted set — the thread still has to render the gap
		// coherently, and a caller that wants them gone can filter.
		std::vector<comment_entry> comments_for(long long task_id);

		// Every user_id resolved from this comment's @mentions, in the order
		// they were stored (id order). Empty if the comment mentioned nobody
		// or every @name in it failed to resolve.
		std::vector<long long> mentioned_in(long long comment_id);

		// Version-checked, BEGIN IMMEDIATE, refuses inside another
		// transaction — exactly as update_task does, for the same reasons.
		std::expected<comment_entry, task_error> edit_comment(long long comment_id, const std::string& body,
		                                                      int expected_version, long long actor_id,
		                                                      const std::vector<roster_entry>& roster);

		// Soft: clears the body and sets is_deleted. The row stays so a
		// thread referring to it still reads coherently and the audit is not
		// a record of something that no longer exists. Returns false if the
		// comment is absent or already deleted. The author of someone else's
		// deleted comment gets "comment_deleted" in the same transaction
		// (never the comment's text), while they are on `roster`, the caller's
		// fresh use_task_board roster.
		bool delete_comment(long long comment_id, long long actor_id, const std::vector<roster_entry>& roster);

		struct comment_event_entry
		{
			long long     actor_id{0};
			std::string   event_type; // "posted" | "edited" | "deleted"
			std::string   old_body;
			std::string   new_body;
			Wt::WDateTime occurred_at;
		};
		std::vector<comment_event_entry> comment_events(long long comment_id); // oldest first

		// ── Part B: attachments (task_db_collab.cpp) ───────────────────────
		//
		// Bytes are never stored here. `accepted` (attachment_guard's own
		// output type) carries the already-guarded bytes; the CALLER writes
		// them to <media-dir>/tasks/<id>.<kind> using the row id THIS
		// returns, exactly as attachment_resource::stored_name_for names
		// them -- this class holds no media_dir (task_db::
		// purge_assignments_for_user's header comment records the same
		// one-connection reasoning that keeps every other write in this
		// class on dbo() alone). What IS stored is the row: task_id,
		// uploader_id, the derived stored_name, display_name (shown as
		// text only, never trusted as a path), byte_size, kind, and
		// alt_text -- which MAY be empty. That last point is deliberate and
		// different from the media manifest's own startup gate: see
		// task_attachment_record's comment in task.hpp for why a task
		// attachment, unlike a manifest image, does not require one.
		//
		// 0 if the task does not exist, matching post_comment's own
		// convention for the identical case.
		long long add_attachment(long long task_id, long long uploader_id, const accepted_attachment& accepted,
		                         const std::string& alt_text);

		// Oldest first, matching comments_for. Every attachment on the
		// task -- there is no soft delete for these the way there is for
		// comments (see delete_attachment below).
		std::vector<attachment_entry> attachments_for(long long task_id);

		// Deletes the row AND unlinks <media_dir>/tasks/<stored_name>. This
		// class holds no media_dir as a MEMBER -- add_attachment still
		// takes no media_dir, and no other method needs one, so nothing
		// changes about the "this class never owns where bytes live"
		// principle purge_assignments_for_user's header comment and
		// add_attachment's own both describe -- but a per-call media_dir is
		// exactly enough for THIS method to finish what it starts, rather
		// than leaving that to every caller to remember. Every rollback
		// path in comment_thread.cpp's store_attachment used to remove the
		// file itself, by hand, before calling this; one of its two
		// branches did not (the row was rolled back but nothing had been
		// written yet there, so nothing leaked THERE specifically) -- but
		// trusting each caller, including a future takedown UI, to
		// duplicate that unlink correctly is the wrong invariant to build
		// on. media_dir may be empty (used by tests that only care about
		// the row); the unlink is best-effort and a MISSING file is not an
		// error this method reports -- deleting a row whose file already
		// vanished by some other means must still succeed.
		//
		// `actor_id` is accepted for parity with delete_comment's own
		// signature and for whatever future audit trail attachments gain --
		// there is no task_attachment_event_record today (task.hpp has none
		// declared), so nothing here records who deleted what. Matches
		// delete_comment's own established shape exactly: authorisation is
		// the CALLER's job (comment_thread::may_moderate, re-derived at
		// write time), never checked inside this class. Returns false if no
		// row with this id exists -- the row's absence, not the file's,
		// since the row is this method's real subject and a caller cannot
		// otherwise tell "already gone" from "never existed."
		bool delete_attachment(long long id, long long actor_id, const std::filesystem::path& media_dir);

		// The deliberate takedown, and a DIFFERENT entry point from
		// delete_attachment above rather than a replacement for it.
		// delete_attachment stays exactly what it is: the mid-upload
		// rollback comment_thread.cpp calls twice, on a task that cannot be
		// archived yet, with no actor decision to make and nothing worth
		// recording. This one is the coach's act, and it differs in four
		// ways.
		//
		// It RECORDS. The row is gone afterwards and there is no soft
		// delete for attachments the way there is for comments, so the
		// task's timeline is the only surviving record that the file ever
		// existed: an "attachment_removed" event carrying the display_name
		// in a field-change row, and the `reason` alongside it when one is
		// given. A BLANK reason -- empty, or whitespace only -- writes NO
		// reason row, on the same is_blank test the comment bodies use: an
		// empty one would read as "removed for no stated reason," which is
		// a different claim from saying nothing. This is the method's own
		// contract rather than the caller's job, since this is what decides
		// whether the row exists at all. Both are written inside the same
		// transaction as the row removal, so the removal and the record of
		// it are one fact.
		//
		// It can reach an ARCHIVED task, but only when told to.
		// `allow_archived` defaults to nothing -- every caller names it at
		// the call site. False refuses an archived task's attachment,
		// exactly as delete_attachment does and for the same reason (an
		// archived task is frozen). True is the takedown screen's
		// deliberate exception: a takedown request does not care that a
		// task was archived, and archived tasks are where the oldest
		// photographs live. The exception is named per call rather than
		// built into the method so that no caller gets it by accident.
		//
		// It names an ACTOR that is actually used -- delete_attachment's
		// own actor_id goes nowhere.
		//
		// Authorisation is still the CALLER's job, re-derived at write time
		// (permissions::take_down_attachments), never checked in here: this
		// class knows nothing of auth::capability, and making it the first
		// place that did would break the separation the whole module is
		// built on.
		//
		// It REPORTS A FAILED UNLINK, and this is the fourth difference --
		// the one that makes the return type a struct rather than a bool.
		// delete_attachment's best-effort unlink is right for what it is:
		// there, the row is the subject and the file is tidying. Here the
		// FILE is the subject. attachment_resource::handleRequest resolves
		// <media_dir>/tasks/<id>.<kind> straight off disk and never looks at
		// the task_attachment row, so deleting the row does not stop the
		// bytes being served -- only the unlink does. A takedown that
		// reported success while leaving the file served would be a lie
		// about the one thing a takedown is for, and it would be
		// unrecoverable through the UI: the row /admin/media/tasks lists the
		// file BY is the row that just went, so nothing can find it again.
		//
		// So: <media_dir>/tasks/<stored_name> is unlinked after the commit,
		// still with the error_code overload rather than the throwing one,
		// and a MISSING file is still not an error (an already-gone file is
		// the outcome a takedown wanted). Any OTHER failure -- a uid
		// mismatch on a bind mount, a read-only mount, EBUSY -- comes back
		// in takedown_result::file_remains, with the path and the system's
		// message, for the caller to put in front of an operator. The row
		// removal is NOT rolled back: the transaction is already committed,
		// and the timeline entry recording the takedown is the one thing
		// that must survive either way.
		//
		// takedown_result::row_removed is false if no row with this id
		// exists, or if the task is archived and `allow_archived` is false;
		// in both cases nothing is written, nothing is unlinked, and
		// file_remains is false.
		takedown_result remove_attachment(long long id, long long actor_id, const std::string& reason,
		                                  bool allow_archived, const std::filesystem::path& media_dir);

		// Every attachment on the board, NEWEST first -- the opposite of
		// attachments_for's oldest-first, which matches a thread's reading
		// order. A review screen wants the most recent uploads at the top.
		//
		// Includes attachments on ARCHIVED tasks, deliberately: archived
		// tasks are where old photographs accumulate, and a takedown
		// request reaches for exactly those. task_archived says which, so
		// the screen can mark them without a second query.
		std::vector<attachment_review_entry> all_attachments();

		// ── Part B: watching and preferences (task_db_collab.cpp) ─────────
		//
		// is_watching on task_watch is a STORED BOOLEAN, not row presence —
		// see task_watch_record's comment in task.hpp for why. The table
		// below is the whole design; every function here turns on it.
		//
		//   Row              | Meaning             | consider_auto_watch  | engage_watch
		//   absent           | never engaged       | creates (if allowed) | creates
		//   present, true    | watching            | no-op                | no-op
		//   present, false   | explicitly unwatched| no-op (survives)     | flips to true

		// absent if no row exists for this (user, task) pair.
		watch_state watch_for(long long user_id, long long task_id);

		// An EXPLICIT act — a member pressing "unwatch" or "watch" in the
		// UI. `false` stores the negative rather than deleting the row,
		// which is what makes an opt-out survive the next auto-watch
		// trigger.
		void set_watching(long long user_id, long long task_id, bool watching);

		// Re-engagement: the member's own comment, or being mentioned. Both
		// are deliberate, so both overturn a stored false — unlike
		// consider_auto_watch, which never does. A watch only decides who
		// gets the NEXT notification; nothing is seeded, and nothing already
		// delivered changes.
		void engage_watch(long long user_id, long long task_id);

		// Ordinary activity (task creation, being assigned). Respects BOTH
		// the member's preference and a stored false; never overturns an
		// explicit opt-out.
		void consider_auto_watch(long long user_id, long long task_id, bool on_create);

		// Every user_id currently watching this task (is_watching true).
		std::vector<long long> watchers_of(long long task_id);

		// Never writes — the all-permissive defaults stand in for a missing
		// row, exactly as settings() does for task_settings.
		user_prefs_entry prefs_for(long long user_id);

		// Materialises the row on first write.
		void set_prefs(long long user_id, const user_prefs_entry& next);

		// The three fields My account's task card owns, in one transaction,
		// leaving show_read_notifications as stored (set_prefs would write
		// a copy read earlier, reverting a toggle made in between). The
		// digest time is normalised as set_prefs does.
		void set_digest_prefs(long long user_id, bool watch_on_assign, bool watch_on_create, int digest_at_minutes);

		// The notification list's "Show read notifications" alone, leaving
		// every other preference as stored (set_prefs writes the whole row,
		// and the list has none of the others on screen). Materialises the
		// row with the defaults on first write.
		void set_show_read_notifications(long long user_id, bool show);

		// ── Part B: notifications (task_db_collab.cpp) ─────────────────────
		//
		// One task_notification row per recipient per thing that happened
		// (task_notification_record), each with its own read state. Every
		// list below is newest first BY ROW ID — a true "which came first"
		// across events and comments alike — with the task's title joined
		// in. A row whose task is gone is skipped; an archived task's rows
		// are listed (an "archived" notice is about one).

		// This member's unread rows. limit == 0 means no limit. The bell's
		// count and its preview both come from ONE call of this.
		std::vector<notification_entry> unread_for(long long user_id, std::size_t limit);

		// count(*) over the very `where` clause unread_for uses (one
		// function writes it), so a badge total and a list never disagree
		// about what is unread.
		std::size_t unread_count(long long user_id);

		// One aggregate over the same `where` clause, no rows loaded: what a
		// tick compares with what the bell last drew.
		tasks::unread_summary unread_summary(long long user_id);

		// The list's page: `limit` rows (0 = all), unread only unless
		// `include_read`, older than `before_id` when it is not 0.
		std::vector<notification_entry> notifications_for(long long user_id, bool include_read, long long before_id,
		                                                  std::size_t limit);

		// One row, and only the caller's: false when no row has that id AND
		// belongs to this member (a forged id for someone else's row is
		// "not found"). True when the row is theirs, whether or not it
		// changed.
		bool mark_notification_read(long long user_id, long long notification_id);
		bool mark_notification_unread(long long user_id, long long notification_id);

		// Every unread row of this member's on this task: viewing a task
		// reads its notifications, a row marked unread by hand included.
		// Returns how many rows changed.
		std::size_t mark_task_viewed(long long user_id, long long task_id);

		// Every unread row of this member's.
		void mark_all_read(long long user_id);

		// Members who have chosen a digest time. See digest_candidate's
		// comment (task.hpp) for why this does not filter by unread state
		// or by verified address.
		std::vector<digest_candidate> digest_candidates();

		// ---- Checklists (task_db_checklists.cpp) ----
		//
		// Each read is its own transaction, checklists and items ordered by
		// sort_order, then id.

		// The task's checklists, each with its items; empty for a task with
		// none (or no such task).
		std::vector<checklist_entry> checklists_for(long long task_id);

		// Task id to ticked / all items over every checklist it has: only
		// tasks with at least one item, archived tasks left out. One query.
		std::map<long long, checklist_total> checklist_totals();

		// For every task, archived included, its checklist names and item
		// texts, one per line, in drawing order; a task with no checklist is
		// absent. What search reads.
		std::map<long long, std::string> checklist_text();

		// The writes, one row (or one checklist's rows) each, never the
		// task's version. Each runs under BEGIN IMMEDIATE (nested_transaction
		// inside a caller's transaction) and reads the task first: no row is
		// not_found, an archived task archived, a review task review_locked.
		// A checklist or item that vanished (or, for an item, whose checklist
		// is gone) is stale. A database fault is logged, rolled back and
		// answered failed. Every write that changed a row raises the board
		// revision after its commit; one that changed nothing does not.

		// A new checklist, last, its name through checklist_name_from;
		// too_many_checklists at checklists_per_task_max. Records
		// "checklist_added" ({"checklist", "", name}), which notifies nobody.
		// Answers the new id.
		std::expected<long long, checklist_error> add_checklist(long long task_id, const std::string& name,
		                                                        long long actor_id);
		// stale when the stored name is not `drawn_name`; the same name, once
		// through checklist_name_from, writes nothing and succeeds. Records
		// "checklist_renamed" ({"checklist", old, new}).
		std::expected<void, checklist_error> rename_checklist(long long checklist_id, const std::string& drawn_name,
		                                                      const std::string& name, long long actor_id);
		// The checklist and its items in one transaction. stale when its name
		// is not `drawn_name` or it no longer holds `drawn_items` items (what
		// the question asked about). Records "checklist_deleted"
		// ({"checklist", name, ""}, {"items", count, ""}). Answers how many
		// items went.
		std::expected<int, checklist_error> delete_checklist(long long checklist_id, const std::string& drawn_name,
		                                                     std::size_t drawn_items, long long actor_id);
		// To `index` among the task's checklists as `drawn` (list_order::
		// place_in_list: stale when the neighbours drawn either side are gone
		// or swapped); rewrites only the sort_orders that change. No event.
		std::expected<void, checklist_error> move_checklist(long long checklist_id, std::size_t index,
		                                                    const std::vector<long long>& drawn);

		// Appends `lines` in order, each through checklist_item_from first (the
		// first refusal answers and nothing is written; none at all is
		// blank_item); too_many_items when the checklist would pass
		// items_per_checklist_max. Answers the new ids, in order.
		std::expected<std::vector<long long>, checklist_error> add_items(long long                       checklist_id,
		                                                                 const std::vector<std::string>& lines);
		// stale when the stored text is not `drawn_text`. The tick is kept.
		std::expected<void, checklist_error> edit_item(long long item_id, const std::string& drawn_text,
		                                               const std::string& text);
		std::expected<void, checklist_error> delete_item(long long item_id, const std::string& drawn_text);
		// Within its own checklist, as move_checklist.
		std::expected<void, checklist_error> move_item(long long item_id, std::size_t index,
		                                               const std::vector<long long>& drawn);
		// Ticking records who (actor_id) and when; unticking clears both
		// (checked_by 0, checked_at NULL). Already so: success, no write.
		std::expected<void, checklist_error> set_ticked(long long item_id, bool ticked, long long actor_id);
		// Each change as set_ticked would make it, in one transaction; a change
		// whose item is no longer in this checklist is counted gone and the
		// rest applied.
		std::expected<tick_batch, checklist_error> apply_ticks(long long                       checklist_id,
		                                                       const std::vector<tick_change>& changes,
		                                                       long long                       actor_id);
		// Unticks every item ticked now, ticks made since the press included.
		// Answers how many.
		std::expected<int, checklist_error> uncheck_all(long long checklist_id);

		// Every checklist of the source onto the target, after any it has,
		// in order, every item unticked; too_many_checklists, writing
		// nothing, when the two together would pass checklists_per_task_max.
		// not_found for either task missing;
		// archived and review_locked for the TARGET only (an archived source
		// is copyable). No event; the source is untouched.
		std::expected<void, checklist_error> copy_checklists(long long source_task_id, long long target_task_id);

		int schema_version();

		// Transaction-mode inspection, for tests: whether a transaction opened
		// IMMEDIATE is invisible from every return value, and that difference
		// is the entire correctness argument for the version guard.
		bool in_transaction() const;
		bool last_transaction_was_immediate() const;

		// How many OUTERMOST transactions this task_db's connection has
		// opened, ever. Monotonic; a test takes the delta across the one
		// call it is interrogating. For asserting that a method which must
		// write several rows as ONE fact really opens one transaction and
		// not two -- see remove_attachment, where the second transaction
		// would be a window in which a student's photograph is already gone
		// and the record of why it went has not been written. Nested
		// Wt::Dbo transactions never reach the connection, so this cannot
		// be inflated by them; db/immediate_sqlite3.hpp has the detail.
		long long transactions_opened() const;

		// Opens a transaction on this task_db's own session. For a caller
		// that must compose several task_db calls atomically — and for the
		// tests that verify update_task and move_task refuse when one is
		// already open. Mirrors auth::user_db::transaction_scope; see its
		// comment for the full reasoning, repeated here only in brief:
		//
		//  1. Destroying a scope WITHOUT calling commit() rolls back —
		//     deliberately the inverse of Wt::Dbo::Transaction, whose
		//     destructor commits unless an exception is in flight.
		//  2. The transaction is DEFERRED, so update_task() and move_task()
		//     refuse with task_error::nested_transaction inside one. It
		//     composes calls atomically; it does not confer the guarded
		//     functions' own write-lock-first ordering.
		//  3. Scopes do NOT nest: the constructor throws std::logic_error if
		//     a transaction is already open on this connection.
		class transaction_scope
		{
		public:
			// Throws std::logic_error if db.in_transaction() is already true.
			explicit transaction_scope(task_db& db);
			~transaction_scope();
			transaction_scope(const transaction_scope&)            = delete;
			transaction_scope& operator=(const transaction_scope&) = delete;

			void commit();

		private:
			// Runs before m_transaction exists, so the nesting refusal can
			// throw without a half-built Wt::Dbo::Transaction destructing on
			// the way out and tearing down the caller's transaction.
			static std::unique_ptr<Wt::Dbo::Transaction> open_on(task_db& db);

			std::unique_ptr<Wt::Dbo::Transaction> m_transaction;
		};

		// The session this task_db owns. For tests that must reproduce the
		// removal hook's shape — the hook is handed auth::user_db's session,
		// and the whole correctness argument is that the purge runs on the
		// caller's connection rather than opening a second one. Nothing in
		// src/ calls this.
		Wt::Dbo::Session& session_for_test() { return dbo(); }

	private:
		// This thread's connection for the tasks domain, shared with every other
		// task_db on the same file (db/shared_connection.hpp); this object opens
		// nothing of its own. Guarded writes ask it for BEGIN IMMEDIATE
		// (db::read_then_write) before their transaction opens.
		db::shared_domain m_shared;

		Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }
		db::immediate_sqlite3& conn() const { return m_shared.conn(); }

		// Assumes the caller holds a transaction.
		task_entry entry_from_locked(const Wt::Dbo::ptr<task_record>& row);
		// The same with the review link taken from `links` (list_tasks reads
		// them all once) rather than looked up.
		task_entry entry_from_locked(const Wt::Dbo::ptr<task_record>&      row,
		                             const std::map<long long, review_of>& links);
		// Writes the event and, in the same transaction, one notification of
		// kind `event_type` for every watcher except the actor and anyone in
		// `not_notified` (update_task's assigned and removed people, who get
		// their own kind instead). Returns the event's id.
		long long record_event_locked(long long task_id, long long actor_id, const std::string& event_type,
		                              const std::vector<long long>& not_notified = {});

		// One unread task_notification row per recipient, skipping actor_id.
		// Insert-or-ignore against idx_task_notification_source, so a
		// retried write never doubles a row.
		// Exactly one of event_id / comment_id is non-zero. `at` is the
		// source's own time. Assumes the caller holds the transaction of the
		// activity it describes.
		void notify_locked(long long task_id, long long actor_id, const std::string& kind, long long event_id,
		                   long long comment_id, const Wt::WDateTime& at, const std::vector<long long>& recipients);

		// Every user_id with is_watching = true on this task. watchers_of
		// without its own transaction.
		std::vector<long long> watchers_locked(long long task_id);

		// Assumes the caller holds a transaction.
		long long record_comment_event_locked(long long comment_id, long long actor_id, const std::string& event_type,
		                                      const std::string& old_body, const std::string& new_body);
		comment_entry comment_from_locked(const Wt::Dbo::ptr<task_comment_record>& row);
		// Whether the named task is archived — and so frozen. For the write
		// paths that reach a task only through a row that references it (a
		// comment, an attachment) and therefore have no task_record in hand
		// to read is_archived off directly. Like every other "_locked"
		// helper here, it assumes the caller already holds the transaction.
		// A task_id naming no row answers false: the caller's own not_found
		// branch is what handles that, and answering true would turn a
		// missing task into a frozen one.
		bool task_is_archived_locked(long long task_id);

		// Whether this task has at least one link whose blocker is neither
		// Done nor archived. The derived predicate, at the point every write
		// path samples it. Assumes the caller holds a transaction.
		bool is_blocked_locked(long long task_id);

		// The tasks THIS one blocks — the exact set whose blocked-ness a
		// write to `blocker_id` can change, and so the only rows the
		// transition helper ever has to re-examine. Assumes the caller holds
		// a transaction.
		std::vector<long long> dependents_of_locked(long long blocker_id);

		// Whether `from` already blocks `to`, directly or through any chain.
		// Iterative rather than recursive, and with a visited set, so a
		// database that somehow already holds a cycle cannot hang the site
		// while this is checking whether to allow another one.
		//
		// Follows EVERY link, satisfied ones included: a Done blocker is
		// still an edge, and reopening it is a supported move here.
		bool blocks_transitively_locked(long long from, long long to);

		// is_blocked_locked for each id, as it stands right now. The
		// "before" half of every transition. Assumes a transaction.
		std::map<long long, bool> sample_blocked_locked(const std::vector<long long>& ids);

		// The heart of the feature, and the ONLY place blocked/unblocked
		// events are written. Recomputes is_blocked_locked for each id and
		// writes an event for every one whose answer changed from `before`.
		//
		// Archived tasks are skipped: they are frozen, and a notification
		// about work nobody can act on is noise.
		//
		// `subject_title` is the task named in the event's field change —
		// the blocker that caused the flip. Assumes a transaction, and must
		// be called INSIDE the caller's own, so the notification shares the
		// write's fate: an exception rolls both back, a commit writes both.
		void record_blocking_transitions_locked(const std::vector<long long>&    affected,
		                                        const std::map<long long, bool>& before, long long actor_id,
		                                        const std::string& subject_title);

		// What archive_task and unarchive_task both are. Private because the
		// bool it takes is exactly the thing the public pair exists to stop
		// a caller getting wrong — see their comment.
		std::expected<task_entry, task_error> set_archived_flag(long long id, bool archived, int expected_version,
		                                                        long long                          actor_id,
		                                                        const std::optional<archive_note>& note);

		// What post_comment_locked's caller needs once the transaction has
		// committed. `id` is 0 when nothing was written (a blank body, a
		// task that does not exist, or an archived one) — the same three
		// refusals post_comment itself reports as 0.
		struct posted_comment
		{
			long long              id{0};
			std::vector<long long> mentioned;
			Wt::WDateTime          created_at;
		};

		// The whole of posting a comment EXCEPT the watch engagement, which
		// opens its own transactions and so must happen after the caller
		// commits. Assumes the caller already holds the transaction, like
		// every other "_locked" helper here.
		//
		// Exists so that set_archived can write an archiving note and the
		// archive itself as ONE atomic fact. Before this, the editor posted
		// the comment and archived in two separate calls, and a refusal on
		// the second left the first standing.
		posted_comment post_comment_locked(long long task_id, long long author_id, const std::string& body,
		                                   const std::vector<roster_entry>& roster);

		// The post-commit half: the author's own re-engagement, and every
		// mentioned member's. Call after committing the transaction that
		// post_comment_locked wrote into.
		void engage_watches_for_comment(long long task_id, long long author_id, const posted_comment& posted);
		// A review write's watch work after its commit (consider_auto_watch,
		// engage_watches_for_comment), and copy_task's: a failure is logged
		// and its queued changes forgotten, and the committed write still
		// answers success.
		void after_review_commit(std::string_view what, const std::function<void()>& work) noexcept;
		void forget_queued() noexcept;

		// Renumbers `column` to 0,1,2,... in its current order, having first
		// placed `moved_id` at `target_index`. Assumes a transaction.
		void renumber_column_locked(status column, long long moved_id, int target_index);

		// The bodies of update_task, move_task and set_archived_flag after
		// their checks, shared with the review writes so a review task's
		// history and notifications are the board's own. Each assumes the
		// write lock is held and the row checked. apply_update_locked answers
		// the members it newly assigned (for the auto-watch after the commit),
		// or nullopt when nothing differed and nothing was written;
		// apply_archive_locked answers the note it posted.
		// create_task's body before its commit and auto-watch: the row, its
		// assignees, the "created" event and the assignees' "assigned".
		long long create_task_locked(const create_fields& fields, long long actor_id);
		// copy_checklists' body: the caller holds the transaction and has
		// checked both tasks. Writes no event. The caller also checks that the
		// target stays within the 20-checklist limit (checklists_per_task_max)
		// before calling, and calls raise_board_revision() after its own
		// commit (the card's count changed).
		void copy_checklists_locked(long long source_task_id, long long target_task_id);
		// A checklist write's refusal for the task it reaches: not_found,
		// archived or review_locked; nullopt when it may be written. Assumes
		// a transaction.
		std::optional<checklist_error> checklist_task_refusal_locked(long long task_id);
		// The body of every checklist write, under BEGIN IMMEDIATE: `body`
		// answers its result and sets `wrote` when it changed a row. A refusal
		// rolls back; a Wt::Dbo::Exception is logged as `what`, rolled back
		// and answered failed; a commit that wrote raises the board revision.
		template<class T>
		std::expected<T, checklist_error> checklist_write(
		  std::string_view what, const std::function<std::expected<T, checklist_error>(bool& wrote)>& body);
		// `card_changed`, when given, is set to whether the edit changed
		// anything a board card draws (the title, type, end date or people).
		std::optional<std::vector<long long>> apply_update_locked(Wt::Dbo::ptr<task_record>& row,
		                                                          const update_fields& fields, long long actor_id,
		                                                          bool* card_changed = nullptr);
		void           apply_move_locked(Wt::Dbo::ptr<task_record>& row, status new_status, int target_index,
		                                 long long actor_id);
		posted_comment apply_archive_locked(Wt::Dbo::ptr<task_record>& row, bool archived, long long actor_id,
		                                    const std::optional<archive_note>& note);

		// The draft a task reviews, if it is a review task. Assumes a
		// transaction.
		std::optional<review_of> review_of_locked(long long task_id);
		// Every review link, by task id: list_tasks' one read for the board.
		std::map<long long, review_of> review_links_locked();
		// The live review task's row for a draft, or null.
		Wt::Dbo::ptr<task_record> live_review_row_locked(const review_of& review);
		// review_type_id's body. Assumes the write lock.
		long long review_type_locked();
		// A live review task's type: `current` while that type exists, else
		// the review type (made again when deleted). Assumes the write lock.
		long long review_type_for_locked(long long current);

		// Appends a field_change row per differing field. Assumes a transaction.
		void record_changes_locked(long long event_id, const std::vector<field_change_entry>& changes);

		// The rows unread_for, unread_count and notifications_for read: one
		// `where` clause, written once, so the three cannot drift apart.
		// Assumes the caller holds a transaction.
		std::vector<notification_entry> notifications_locked(long long user_id, bool include_read, long long before_id,
		                                                     std::size_t limit);
		std::size_t                     notification_count_locked(long long user_id, bool include_read);

		// Sets or clears read_at on one of this member's rows; see
		// mark_notification_read.
		bool set_notification_read(long long user_id, long long notification_id, bool read);

		// The transaction of every write here that reads first and has no
		// refusal of its own for an open transaction: a watch, a mark,
		// preferences, a comment, an attachment, a type, a purge.
		// db::read_then_write (immediate_transaction.hpp) has the why: a
		// deferred read could not be promoted to the write while another
		// session wrote, and the SQLITE_BUSY that followed ended the session
		// ("Create and open" once came back to a fresh board that way). It
		// waits up to db::busy_timeout_ms (5 s) for the lock, then throws.
		using check_then_write = db::read_then_write;
	};

	// Deletes every task_assignee row for this user, as raw SQL against
	// `session` directly — NOT through a task_db of its own. It takes a
	// session, not a task_db, because the caller (currently only
	// auth::user_db::remove_user, via the hook installed through
	// add_removal_hook) already holds that session's connection's
	// write lock, taken before this runs. A second connection to the same
	// database file could not acquire that lock without deadlocking — see
	// task_db::purge_assignments_for_user's comment for the full mechanism.
	// Running the delete on the session that already holds the lock keeps
	// this to one connection and one transaction, so either the account and
	// its assignments both go, or neither does.
	//
	// It also bumps task.version for every affected task and appends one
	// task_event of type "assignee_purged" (actor_id 0, "the system"), with
	// an assignee_purged notification for each of that task's remaining
	// watchers, in the same transaction; and it deletes the departed
	// member's own task_notification rows. Without the bump, an editor
	// opened before the removal still holds a matching version, passes the
	// version check on its next save, and re-inserts the orphaned
	// task_assignee row for an account that no longer exists.
	void purge_assignments_on(Wt::Dbo::Session& session, long long user_id);
} // namespace tasks
