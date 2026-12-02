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

	// The image keys one draft uses: for a page draft, its snapshot's image
	// sections (content::section_asset_key_is_image: never a gallery's
	// album name); for a robot draft its hero and for a sponsor draft its
	// logo; every placement's key; and every photo an album change
	// adds. A removal is not a use, the draft takes that photo away. A
	// snapshot that does not parse contributes nothing. The one derivation
	// of "keys a draft uses": the worklists, the Photos tab's "in a draft"
	// and the tray's key uniqueness all read it.
	std::set<std::string> image_keys_of(const draft_entry& draft);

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
		draft_save save(entity_kind kind, long long entity_id, const draft_payload& payload,
		                std::optional<int> expected_version, long long actor, long long based_on_revision);

		// `only_version`, when given: deleted only while the row is still that
		// version (a publish discards the draft it published, never one saved
		// again while it ran). False when there was nothing (matching) to delete.
		bool discard(entity_kind kind, long long entity_id, std::optional<int> only_version = std::nullopt);

		// Newest saved first.
		std::vector<draft_entry> all();

		// Keys of from_tray placements over every draft.
		std::set<std::string> tray_keys_in_use();
		// image_keys_of over every draft.
		std::set<std::string> keys_in_use();

	private:
		Wt::Dbo::Session       m_dbo;
		db::immediate_sqlite3* m_conn{nullptr};
	};
} // namespace admin
