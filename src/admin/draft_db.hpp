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
		}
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

		// ── Unsaved copies (table unsaved_copy) ─────────────────────────────
		std::optional<unsaved_copy> find_unsaved(long long owner, entity_kind kind, long long entity_id);
		// Inserts or replaces the owner's copy of the item, stamped now.
		// base_revision: see unsaved_copy (nullopt when base_version has a
		// value). False when it could not be written.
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
		Wt::Dbo::Session       m_dbo;
		db::immediate_sqlite3* m_conn{nullptr};
	};
} // namespace admin
