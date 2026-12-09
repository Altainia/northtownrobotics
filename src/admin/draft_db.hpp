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
		failed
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

	// A person's unsaved copy of an item (preview-unsaved spec, "The unsaved
	// copy"): what the editor would save as a draft, kept for its owner alone
	// so they can preview it, leave and come back. One per (owner, kind, item).
	// Not a draft: never in History, --export-content, the drafts list, or
	// anyone else's screen. It ends only on its owner's Save draft, Publish or
	// "Discard them", or when the item or the owner's account is deleted.
	struct unsaved_copy
	{
		long long          owner{0};
		entity_kind        kind{entity_kind::page};
		long long          entity_id{0};
		draft_payload      payload;
		// The draft version it was based on; nullopt when there was no draft.
		// A save from the copy is checked against it, as a stale save is.
		std::optional<int> base_version;
		// With no draft to be based on (base_version nullopt): the live
		// item's newest revision when the copy was first stored (0 for none
		// yet). A save from the copy is stale once the live item has a newer
		// one (a publish, an unpublish, a History revert), as draft_db::save
		// checks; nullopt for a copy stored before migration version 4,
		// which is not checked.
		std::optional<long long> base_revision;
		Wt::WDateTime      saved_at;
		// A person-photo takedown took a photo out of it since it was stored
		// (strip_key_from_unsaved): the editor's note says so. The next store
		// (put_unsaved) clears it.
		bool               photo_removed{false};
		// The working copy (working-copy spec): raised by every store that
		// writes, so a tab holding an older one is another tab (or a store
		// landing after the copy ended) and is refused. 0 for a copy no
		// working-copy store has written yet.
		int                copy_version{0};
		// The item's revision (draft_db::item_revision) when the copy was
		// first stored: Submit and Publish refuse it once the item's
		// revision has moved on.
		long long          base_item_revision{0};
	};

	struct unsaved_copy_record
	{
		long long     owner_id{0};
		std::string   entity_kind_name;
		long long     entity_id{0};
		std::string   snapshot_json;
		std::string   placements_json;
		std::string   album_changes_json;
		// base_version: has_base_version false is "no draft".
		bool          has_base_version{false};
		int           base_version{0};
		Wt::WDateTime saved_at;
		// Draft migration version 3.
		bool          photo_removed{false};
		// Draft migration version 4: base_revision; has_base_revision false
		// is "not recorded".
		bool          has_base_revision{false};
		long long     base_revision{0};
		// Draft migration version 5: the working copy. The three base
		// columns above are read only by the unsaved-copy API
		// (put_unsaved, find_unsaved's base_version and base_revision)
		// that the working copy replaces, and go with it.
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
			Wt::Dbo::field(a, has_base_version, "has_base_version");
			// Not "version": Wt::Dbo adds its own optimistic-locking column of that name.
			Wt::Dbo::field(a, base_version, "base_draft_version");
			Wt::Dbo::field(a, saved_at, "saved_at");
			Wt::Dbo::field(a, photo_removed, "photo_removed");
			Wt::Dbo::field(a, has_base_revision, "has_base_revision");
			Wt::Dbo::field(a, base_revision, "base_revision");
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
		int           copy_version{0};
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
	// The same rule over an unsaved copy's payload: a copy counts as a use
	// of its images as a draft does (a tray photo it places cannot be
	// deleted, and the worklists count it).
	std::set<std::string> image_keys_of(const unsaved_copy& copy);
	// What a person-photo takedown leaves of a payload of `kind`: `key` out
	// of a page section's image key, a robot's hero and a sponsor's logo
	// (cleared), and every placement of it and album add of it dropped; the
	// rest as it was. strip_key_from_unsaved applies it to every copy, and an
	// open editor to its own typing when a store finds the takedown.
	draft_payload strip_key_from_payload(entity_kind kind, draft_payload payload, const std::string& key);

	// The only class that touches content_draft (domain "draft"): at most one
	// draft per (entity_kind, entity_id).
	class draft_db
	{
	public:
		explicit draft_db(const std::string& db_path);

		std::optional<draft_entry> find(entity_kind kind, long long entity_id);

		// expected_version is the version the editor loaded, or nullopt when
		// it loaded no draft. Nullopt inserts, and is stale when a row now
		// exists; a value updates only a row still at that version. Checked
		// and written under BEGIN IMMEDIATE.
		//
		// expected_revision, with a nullopt expected_version: the live
		// revision the typing was based on (an unsaved copy's base_revision).
		// Stale when it is not based_on_revision, which such a caller passes
		// as the live item's newest revision now: something was published,
		// unpublished or reverted since, and the typing would undo it.
		draft_save save(entity_kind kind, long long entity_id, const draft_payload& payload,
		                std::optional<int> expected_version, long long actor, long long based_on_revision,
		                std::optional<long long> expected_revision = std::nullopt);

		// `only_version`, when given: deleted only while the row is still that
		// version (a publish discards the draft it published, never one saved
		// again while it ran). False when there was nothing (matching) to delete.
		bool discard(entity_kind kind, long long entity_id, std::optional<int> only_version = std::nullopt);

		// Newest saved first.
		std::vector<draft_entry> all();

		// Keys of from_tray placements over every draft and unsaved copy.
		std::set<std::string> tray_keys_in_use();
		// image_keys_of over every draft and unsaved copy.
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
		                           const draft_payload& payload, const draft_payload& base,
		                           int loaded_copy_version);

		// ── Unsaved copies (table unsaved_copy) ─────────────────────────────
		std::optional<unsaved_copy> find_unsaved(long long owner, entity_kind kind, long long entity_id);
		// Inserts or replaces the owner's copy of the item, stamped now.
		// base_revision: see unsaved_copy (nullopt when base_version has a
		// value). False when it could not be written. Kept until the editors
		// move to store_working; it raises copy_version and records
		// base_item_revision as store_working does, and keeps the payload's
		// raw fields.
		bool put_unsaved(long long owner, entity_kind kind, long long entity_id, const draft_payload& payload,
		                 std::optional<int> base_version, std::optional<long long> base_revision = std::nullopt);
		// The discards below never throw: each follows a write that has
		// already succeeded (a Save draft, a publish, a delete), whose
		// handler must still finish. A failure is logged and answers false,
		// and the copy stays until its owner ends it.
		bool discard_unsaved(long long owner, entity_kind kind, long long entity_id);
		// The owner's copy only while it is still the one stored at
		// `saved_at` (the copy an editor loaded): a copy another tab of the
		// same person has stored since is kept (and answers true).
		bool discard_unsaved(long long owner, entity_kind kind, long long entity_id, const Wt::WDateTime& saved_at);
		// Every owner's copy of the item: the item is being deleted.
		bool discard_unsaved_for_item(entity_kind kind, long long entity_id);
		// Every copy the owner holds: their account is being deleted.
		bool discard_unsaved_for_owner(long long owner);
		// A person-photo takedown overrides unsaved copies: `key` leaves
		// every copy that names it (a page section's image key, a robot's
		// hero and a sponsor's logo cleared; every placement of it and every
		// album add of it dropped), and the rest of each copy stays. Saved
		// drafts are untouched. False when it could not be written.
		bool strip_key_from_unsaved(const std::string& key);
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

		Wt::Dbo::Session       m_dbo;
		db::immediate_sqlite3* m_conn{nullptr};
	};
} // namespace admin
