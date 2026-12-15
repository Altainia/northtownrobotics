#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/draft_payload.hpp"
#include "admin/entity_snapshot.hpp"
#include "db/immediate_sqlite3.hpp"
#include "db/shared_connection.hpp"
#include "db/migrator.hpp"

namespace admin
{
	struct draft_entry
	{
		long long     id{0};
		entity_kind   kind{entity_kind::page};
		long long     entity_id{0};
		draft_payload payload;
		// The revision that was newest when the draft was started or last
		// rebased; publish compares it against the live newest.
		long long     based_on_revision{0};
		long long     created_by{0};
		Wt::WDateTime created_at;
		long long     saved_by{0};
		Wt::WDateTime saved_at;
		int           version{0};
	};

	enum class draft_save
	{
		saved,
		stale,
		failed,
		// A tray photo the save was told to re-check (tray_keys) has left
		// the tray: nothing written.
		photo_gone
	};

	struct draft_record
	{
		std::string   entity_kind_name;
		long long     entity_id{0};
		std::string   snapshot_json;
		std::string   placements_json;
		std::string   album_changes_json;
		long long     based_on_revision{0};
		long long     created_by{0};
		Wt::WDateTime created_at;
		long long     saved_by{0};
		Wt::WDateTime saved_at;
		int           version{1};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, entity_kind_name, "entity_kind");
			Wt::Dbo::field(a, entity_id, "entity_id");
			Wt::Dbo::field(a, snapshot_json, "snapshot_json");
			Wt::Dbo::field(a, placements_json, "placements_json");
			Wt::Dbo::field(a, album_changes_json, "album_changes_json");
			Wt::Dbo::field(a, based_on_revision, "based_on_revision");
			Wt::Dbo::field(a, created_by, "created_by");
			Wt::Dbo::field(a, created_at, "created_at");
			Wt::Dbo::field(a, saved_by, "saved_by");
			Wt::Dbo::field(a, saved_at, "saved_at");
			// Not "version": Wt::Dbo adds its own optimistic-locking column of that name.
			Wt::Dbo::field(a, version, "draft_version");
		}
	};

	// A person's working copy of an item (working-copy spec): what their
	// editor holds, stored as they go (store_working), kept for its owner
	// alone so they can preview it, leave and come back. One per (owner,
	// kind, item); the table is still unsaved_copy. Not a draft: never in
	// History, --export-content, the drafts list, or anyone else's screen.
	// It ends on its owner's Submit for review, Publish or "Discard my
	// changes", when it is typed back to its base, or when the item or the
	// owner's account is deleted.
	struct unsaved_copy
	{
		long long     owner{0};
		entity_kind   kind{entity_kind::page};
		long long     entity_id{0};
		draft_payload payload;
		Wt::WDateTime saved_at;
		// A person-photo takedown took a photo out of it since it was stored
		// (strip_key_from_unsaved): the editor's note says so. The next store
		// (store_working) clears it.
		bool photo_removed{false};
		// The working copy (working-copy spec): raised by every store that
		// writes, so a tab holding an older one is another tab (or a store
		// landing after the copy ended) and is refused. 0 for a copy no
		// working-copy store has written yet.
		int copy_version{0};
		// The item's revision (draft_db::item_revision) when the copy was
		// first stored: Submit and Publish refuse it once the item's
		// revision has moved on.
		long long base_item_revision{0};
	};

	struct unsaved_copy_record
	{
		long long     owner_id{0};
		std::string   entity_kind_name;
		long long     entity_id{0};
		std::string   snapshot_json;
		std::string   placements_json;
		std::string   album_changes_json;
		Wt::WDateTime saved_at;
		bool          photo_removed{false};
		int           copy_version{0};
		long long     base_item_revision{0};
		std::string   raw_fields_json;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, owner_id, "owner_id");
			Wt::Dbo::field(a, entity_kind_name, "entity_kind");
			Wt::Dbo::field(a, entity_id, "entity_id");
			Wt::Dbo::field(a, snapshot_json, "snapshot_json");
			Wt::Dbo::field(a, placements_json, "placements_json");
			Wt::Dbo::field(a, album_changes_json, "album_changes_json");
			Wt::Dbo::field(a, saved_at, "saved_at");
			Wt::Dbo::field(a, photo_removed, "photo_removed");
			Wt::Dbo::field(a, copy_version, "copy_version");
			Wt::Dbo::field(a, base_item_revision, "base_item_revision");
			Wt::Dbo::field(a, raw_fields_json, "raw_fields_json");
		}
	};

	// What a working-copy store did (draft_db::store_working).
	enum class store_outcome
	{
		// Written: the copy is new, or holds the payload now.
		stored,
		// Nothing to write: the copy already holds it, or there is no copy
		// and the payload is its base.
		unchanged,
		// The payload is its base again: the copy was deleted.
		ended,
		// The stored copy is not the one this tab loaded (another tab or
		// window has stored since, or the copy was ended since): nothing
		// written. The tab stops storing.
		other_tab,
		// As other_tab, but what moved the copy on was a person-photo
		// takedown (strip_key_from_unsaved): nothing written, and the
		// copy_version is the stripped copy's. The editor puts the stripped
		// fields back, keeps the rest of its typing, takes that version and
		// shows the note (Task 3).
		photo_removed,
		// The database refused; nothing written. Logged.
		failed
	};

	struct store_result
	{
		store_outcome outcome{store_outcome::failed};
		// The copy's version now: what the tab sends with its next store. 0
		// when there is no copy (unchanged with none, ended). For
		// other_tab the stored copy's (0 for none), for failed the one the
		// tab sent.
		int copy_version{0};
	};

	// One Submit for review, kept (draft changes and review spec): what was
	// submitted and the live payload it was compared with, so an old review
	// comment's link still shows what it was about. Numbered 1, 2, … per
	// item. A record, not content: no image key in one is "in use" (never in
	// keys_in_use, keys_named_by, image_keys_of, tray_keys_in_use or a
	// worklist), and a deleted image's key is taken out of both payloads
	// (strip_key_from_drafts).
	struct submission
	{
		long long     id{0};
		entity_kind   kind{entity_kind::page};
		long long     entity_id{0};
		int           number{0};
		draft_payload submitted;
		draft_payload live;
		long long     submitted_by{0};
		Wt::WDateTime submitted_at;
	};

	// A submission's number and who submitted it when, without its payloads:
	// what the review task's author and links need (latest_submission_info).
	struct submission_info
	{
		int           number{0};
		long long     submitted_by{0};
		Wt::WDateTime submitted_at;
	};

	// What draft_db::set_sent_back did.
	enum class sent_back_write
	{
		marked,
		// There is no draft to mark.
		no_draft,
		// The draft is no longer the version the coach read.
		changed,
		// The database refused (logged).
		failed,
	};

	// What a Submit hands draft_db::save beside the draft: the live payload
	// the submission was compared with, and who submitted it.
	struct submission_record
	{
		draft_payload live;
		long long     submitter{0};
	};

	// A coach sent the draft back to its drafters: stored on the draft until
	// the next Submit (a save with a submission_record) or the draft's
	// discard.
	struct sent_back
	{
		long long     by{0};
		Wt::WDateTime at;
	};

	// The image keys one draft uses: for a page draft, its snapshot's image
	// sections (content::section_asset_key_is_image: never a gallery's
	// album name); for a robot draft its hero and for a sponsor draft its
	// logo; every placement's key; and every photo an album change
	// adds. A removal is not a use, the draft takes that photo away. A
	// snapshot that does not parse contributes nothing. The one derivation
	// of "keys a draft uses": the worklists, the Photos tab's "in a draft"
	// and the tray's key uniqueness all read it.
	std::set<std::string> image_keys_of(const draft_entry& draft);
	// The same rule over a working copy's payload: a copy counts as a use
	// of its images as a draft does (a tray photo it places cannot be
	// deleted, and the worklists count it).
	std::set<std::string> image_keys_of(const unsaved_copy& copy);
	// image_keys_of and every key an album state's base holds (a photo the
	// draft removed, whose words wait there for Undo): every key the draft
	// names at all. What an image's delete takes out of drafts and copies,
	// and what keys_in_use counts, so a new tray photo is never given one.
	std::set<std::string> keys_named_by(const draft_entry& draft);
	std::set<std::string> keys_named_by(const unsaved_copy& copy);
	// What a deleted image leaves of a payload of `kind`: `key` out
	// of a page section's image key, a robot's hero and a sponsor's logo
	// (cleared), and every placement of it and every album state's photo of
	// it, in `photos` and in `base`, dropped; the rest as it was. strip_key_from_unsaved applies it to every copy, and an
	// open editor to its own typing when a store finds the takedown.
	draft_payload strip_key_from_payload(entity_kind kind, draft_payload payload, const std::string& key);

	// The draft domain's schema version, and its migrations: 2 adds
	// draft_submission and draft_sent_back.
	inline constexpr int                 draft_schema_version = 2;
	std::vector<db::migrator::migration> draft_migrations();

	// The only class that touches content_draft (domain "draft"): at most one
	// draft per (entity_kind, entity_id).
	class draft_db
	{
	public:
		explicit draft_db(const std::string& db_path);

		std::optional<draft_entry> find(entity_kind kind, long long entity_id);

		// expected_version is the version the editor loaded, or nullopt when
		// it loaded no draft. Nullopt inserts, and is stale when a row now
		// exists; a value updates only a row still at that version (two
		// Submit presses racing). Checked and written under BEGIN IMMEDIATE.
		// The version written is the item's revision, which this save raises
		// (item_revision): it never repeats for the item, a discard and a
		// new draft included, so an old tab's version never matches a later
		// draft.
		// A working copy's own staleness is its item revision
		// (stale_copy_refusal), asked before this.
		//
		// `tray_keys`: the tray photos Submit's checks accepted the draft's
		// keys for (draft_refusal::tray_keys). Each is looked for in
		// photo_tray (the same database) under the same lock, before
		// anything is written, and a key no longer there is photo_gone: a
		// coach's Delete between the checks and this save cannot leave the
		// draft naming a photo that is gone.
		//
		// `record`: a Submit for review's submission. Written only when the
		// save succeeds, in its transaction, numbered one more than the item's
		// last, and it clears the item's sent-back state; a refused save
		// writes neither. A save without one keeps the sent-back state.
		draft_save save(entity_kind kind, long long entity_id, const draft_payload& payload,
		                std::optional<int> expected_version, long long actor, long long based_on_revision,
		                const std::set<std::string>&     tray_keys = {},
		                std::optional<submission_record> record    = std::nullopt);

		// `only_version`, when given: deleted only while the row is still that
		// version (a publish discards the draft it published, never one saved
		// again while it ran). False when there was nothing (matching) to delete.
		// A discard clears the item's sent-back state; its submissions stay.
		bool discard(entity_kind kind, long long entity_id, std::optional<int> only_version = std::nullopt);

		// ── Submissions and the sent-back state ─────────────────────────────
		// The item's submissions, oldest first.
		std::vector<submission>   submissions(entity_kind kind, long long entity_id);
		std::optional<submission> find_submission(entity_kind kind, long long entity_id, int number);
		// The item's last submission alone (one row read, its payloads parsed),
		// and the same row's number and submitter with no payload read at all.
		std::optional<submission>      latest_submission(entity_kind kind, long long entity_id);
		std::optional<submission_info> latest_submission_info(entity_kind kind, long long entity_id);
		// Every item's submission `number` of `kind` whose submitted or live
		// snapshot text holds `text` (a narrowing read: the caller parses what
		// it is looking for). How an old link naming a page's former slug
		// finds the page.
		std::vector<submission> submissions_holding(entity_kind kind, int number, const std::string& text);
		// Marks the item's draft sent back by `by`, at `at` (now when not
		// given; a Send back whose task step failed puts a prior mark back
		// with its own time), again when it already was, under BEGIN
		// IMMEDIATE and only while the draft is still `draft_version`, the
		// version the coach's Send back read: a Submit since (which cleared
		// any mark) is `changed`, and nothing is written. no_draft when there
		// is none; failed when the database refused (logged).
		sent_back_write          set_sent_back(entity_kind kind, long long entity_id, long long by, int draft_version,
		                                       std::optional<Wt::WDateTime> at = std::nullopt);
		std::optional<sent_back> sent_back_of(entity_kind kind, long long entity_id);
		// Takes the sent-back mark away (a Send back whose task could not be
		// moved puts the draft back as it was). With `only`, only while the
		// stored mark is that one (its sender and time): a mark written since
		// by someone else stays. False when the database refused (logged);
		// nothing to take away is success.
		bool unmark_sent_back(entity_kind kind, long long entity_id, std::optional<sent_back> only = std::nullopt);
		// The item was deleted: its submissions and its sent-back row go,
		// under BEGIN IMMEDIATE. Called after the item's delete has committed;
		// never throws, and a failure (a transaction already open on this
		// session included) is logged and answers false, never undoing the
		// delete.
		bool forget_item(entity_kind kind, long long entity_id) noexcept;

		// Newest saved first.
		std::vector<draft_entry> all();

		// Keys of from_tray placements over every draft and working copy, and
		// every album state photo a photo_tray row names now (an album photo
		// carries no tray mark).
		std::set<std::string> tray_keys_in_use();
		// keys_named_by over every draft and working copy.
		std::set<std::string> keys_in_use();

		// ── The item revision (table item_revision) ─────────────────────────
		// One number per item, raised by every draft save and discard (here,
		// in their own transaction) and every publish, unpublish, History
		// revert and re-point (their callers, through the locked form). A
		// working copy records it when first stored; the copy is stale once
		// it has moved on. 0 for an item never raised.
		long long item_revision(entity_kind kind, long long entity_id);
		// In a transaction of its own, or inside one already open on this
		// store's session. Throws what the database throws.
		void raise_item_revision(entity_kind kind, long long entity_id);
		// After a live write has committed (a publish, an unpublish, a
		// History revert, a re-point): raise_item_revision, which never
		// throws. A failure is logged and answers false; the live write
		// stands, and a working copy begun before it is then not seen as
		// stale until the item's next raise.
		bool raise_after_live_write(entity_kind kind, long long entity_id) noexcept;
		// The caller must hold a write (BEGIN IMMEDIATE) transaction: the
		// read-then-upsert under a deferred one is the lost-update window
		// immediate_sqlite3 exists to close.
		// Inside a transaction the caller holds on `session`, which may be
		// any session over the same database file (a content write's own),
		// so the raise commits or rolls back with that write. Raw SQL, so
		// the session need not map anything of the draft domain; a database
		// whose draft domain was never opened has no copies to make stale,
		// and nothing is raised. Throws what the database throws.
		static void raise_item_revision_locked(Wt::Dbo::Session& session, entity_kind kind, long long entity_id);

		// ── The working copy (table unsaved_copy) ───────────────────────────
		// Stores the owner's typing as their working copy of the item, under
		// BEGIN IMMEDIATE. `base` is what the copy is measured against (the
		// shared draft's payload, else live's); `loaded_copy_version` the
		// copy version this tab holds (0 for none). With a copy stored: one
		// whose version is not `loaded_copy_version` is other_tab (nothing
		// written, the copy kept even when the payload is the base); a
		// payload equal to it is unchanged; one equal to `base` ends the
		// copy (ended); else it is replaced, keeping its base_item_revision,
		// with a new copy_version. With none: a payload equal to `base`
		// writes nothing (unchanged), whatever version the tab holds; a
		// `loaded_copy_version` other than 0 is other_tab (the copy was
		// ended since, by Submit, Publish or a discard, and this is typing
		// from before it); else a copy is made with base_item_revision the
		// item's revision now. A copy version is issued from copy_counter,
		// one more than any issued before for that owner and item, so it
		// never repeats after a copy ends and begins again. A takedown
		// (strip_key_from_unsaved) issues one too, and a tab holding an
		// older version then gets photo_removed rather than other_tab while
		// the stripped copy is unstored-over. Every write stamps
		// saved_at and clears photo_removed. Runs no Save-draft checks.
		// Never throws: a failure is logged and answers failed.
		store_result store_working(long long owner, entity_kind kind, long long entity_id,
		                           const draft_payload& payload, const draft_payload& base, int loaded_copy_version);

		// ── Reading and ending working copies ───────────────────────────────
		std::optional<unsaved_copy> find_unsaved(long long owner, entity_kind kind, long long entity_id);
		// The discards below never throw: each follows a write that has
		// already succeeded (a Submit, a publish, a delete), whose handler
		// must still finish. A failure is logged and answers false, and the
		// copy stays until its owner ends it.
		bool discard_unsaved(long long owner, entity_kind kind, long long entity_id);
		// Every owner's copy of the item: the item is being deleted.
		bool discard_unsaved_for_item(entity_kind kind, long long entity_id);
		// A deleted image (a person-photo takedown, or a delete on Media)
		// overrides working copies: `key` leaves every copy that names it
		// (keys_named_by; strip_key_from_payload), and the rest of each copy
		// stays. False when it could not be written.
		bool strip_key_from_unsaved(const std::string& key);
		// The same for saved drafts: `key` out of every draft naming it
		// (keys_named_by), the version kept. An image's delete refuses while
		// a draft uses the key, so what this takes is a base's photo (one the
		// draft removed). Every submission's submitted and live payloads lose
		// it too. False when it could not be written.
		bool strip_key_from_drafts(const std::string& key);
		// Every copy of every owner, newest saved first. For the image-use
		// readers only; a screen shows a person their own (find_unsaved).
		std::vector<unsaved_copy> all_unsaved();

		// A removed account's copies, deleted on the session handed in --
		// auth::user_db's own, inside remove_user's transaction (see
		// user_db::add_removal_hook for why it must be that session). Raw
		// SQL, so src/auth needs nothing of src/admin and the user_db's
		// session need not map unsaved_copy. northtown_app installs it as a
		// removal hook on each session's user_db, beside the contact
		// inbox's, so every account removal takes the account's copies
		// along in its own transaction, whoever calls remove_user.
		static void purge_unsaved_of(long long owner, Wt::Dbo::Session& session);

	private:
		// store_working's body, whose BEGIN IMMEDIATE may throw.
		store_result store_working_locked(long long owner, entity_kind kind, long long entity_id,
		                                  const draft_payload& payload, const draft_payload& base,
		                                  int loaded_copy_version);

		// This thread's connection for the draft domain, shared with every other
		// draft_db on the same file (db/shared_connection.hpp); this object opens
		// nothing of its own. Guarded writes ask it for BEGIN IMMEDIATE
		// (db::read_then_write) before their transaction opens.
		db::shared_domain m_shared;

		Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }
		db::immediate_sqlite3& conn() const { return m_shared.conn(); }
	};
} // namespace admin
