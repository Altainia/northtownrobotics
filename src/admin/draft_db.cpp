#include "draft_db.hpp"

#include <Wt/Dbo/Transaction.h>

#include <algorithm>
#include <iostream>
#include <memory>
#include <mutex>
#include <tuple>

#include <Wt/Dbo/backend/Sqlite3.h>

#include "admin/album_state.hpp"
#include "content/section_types.hpp"
#include "db/immediate_transaction.hpp"
#include "db/open.hpp"

namespace admin
{
	// One row per item ever raised. Mapped so a
	// fresh database gets it from createTables(); read and written only by
	// raw SQL (item_revision, raise_item_revision_locked), so no session
	// caches a row another session's raise has changed.
	struct item_revision_record
	{
		std::string entity_kind_name;
		long long   entity_id{0};
		long long   revision{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, entity_kind_name, "entity_kind");
			Wt::Dbo::field(a, entity_id, "entity_id");
			Wt::Dbo::field(a, revision, "revision");
		}
	};
	// The last working-copy version issued for one owner's copy of one item,
	// kept after the copy ends, so a copy begun
	// again never takes a version a tab still holds. Raw SQL only, as
	// item_revision's.
	struct copy_counter_record
	{
		long long   owner_id{0};
		std::string entity_kind_name;
		long long   entity_id{0};
		int         last_version{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, owner_id, "owner_id");
			Wt::Dbo::field(a, entity_kind_name, "entity_kind");
			Wt::Dbo::field(a, entity_id, "entity_id");
			Wt::Dbo::field(a, last_version, "last_version");
		}
	};
} // namespace admin

namespace Wt::Dbo
{
	template<>
	struct dbo_traits<admin::copy_counter_record>: public dbo_default_traits
	{
		static const char* versionField() { return nullptr; }
	};

	// No optimistic-locking column: raise_item_revision_locked's raw upsert
	// is the only writer.
	template<>
	struct dbo_traits<admin::item_revision_record>: public dbo_default_traits
	{
		static const char* versionField() { return nullptr; }
	};
} // namespace Wt::Dbo

namespace admin
{
	namespace
	{
		bool table_exists(Wt::Dbo::Session& session, const std::string& table);

		// The live album `album`, read from the image list's mirror in the
		// same database file, inside the caller's transaction: what an old
		// draft's album changes are applied to. A database with no image
		// list (no media_item table) has an empty album, and a read that
		// fails is logged (never the album's name) and read as empty.
		std::vector<album_photo> live_album(Wt::Dbo::Session& session, const std::string& album)
		{
			std::vector<album_photo> out;
			try
			{
				if(!table_exists(session, "media_item"))
				{
					return out;
				}
				using row_type = std::tuple<std::string, std::string, std::string, std::string, int>;
				const auto rows =
				  session.query<row_type>("select asset_key, caption, alt_text, credit, decorative from media_item")
				    .where("album = ?")
				    .bind(album)
				    .orderBy("ordinal, id")
				    .resultList();
				for(const auto& [key, caption, alt_text, credit, decorative]: rows)
				{
					out.push_back(album_photo{
					  .key     = key,
					  .caption = caption,
					  .words   = media::place_words{.alt_text = alt_text, .credit = credit, .decorative = decorative != 0}});
				}
			}
			catch(const Wt::Dbo::Exception& e)
			{
				static std::once_flag logged;
				std::call_once(logged, [&e] {
					std::cerr << "draft_db: an old draft's album could not be read, so it is read as empty: " << e.what()
					          << "\n";
				});
				out.clear();
			}
			return out;
		}

		// The album column into `payload`: the new form as it is; the old
		// form (an array of album changes) applied to the live album now,
		// folding its album:<name> placements into the photos they describe.
		// The next write stores the new form.
		void read_albums(Wt::Dbo::Session& session, const std::string& text, draft_payload& payload)
		{
			auto read = read_album_json(text);
			if(!read.is_legacy)
			{
				payload.album_states = std::move(read.states);
				return;
			}
			payload.album_states =
			  states_from_legacy(read.legacy, payload.placements,
			                     [&session](const std::string& album) { return live_album(session, album); });
		}

		std::optional<draft_entry> to_entry(Wt::Dbo::Session& session, const Wt::Dbo::ptr<draft_record>& row)
		{
			const auto kind = entity_kind_from_string(row->entity_kind_name);
			if(!kind)
			{
				std::cerr << "draft_db: skipping draft " << row.id() << " with unrecognized entity_kind '"
				          << row->entity_kind_name << "'\n";
				return std::nullopt;
			}

			draft_entry e;
			e.id                    = row.id();
			e.kind                  = *kind;
			e.entity_id             = row->entity_id;
			e.payload.snapshot_json = row->snapshot_json;
			e.payload.placements    = placements_from_json(row->placements_json);
			read_albums(session, row->album_changes_json, e.payload);
			e.based_on_revision = row->based_on_revision;
			e.created_by        = row->created_by;
			e.created_at        = row->created_at;
			e.saved_by          = row->saved_by;
			e.saved_at          = row->saved_at;
			e.version           = row->version;
			return e;
		}

		std::optional<unsaved_copy> to_copy(Wt::Dbo::Session& session, const Wt::Dbo::ptr<unsaved_copy_record>& row)
		{
			const auto kind = entity_kind_from_string(row->entity_kind_name);
			if(!kind)
			{
				std::cerr << "draft_db: skipping unsaved copy " << row.id() << " with unrecognized entity_kind '"
				          << row->entity_kind_name << "'\n";
				return std::nullopt;
			}
			unsaved_copy c;
			c.owner                 = row->owner_id;
			c.kind                  = *kind;
			c.entity_id             = row->entity_id;
			c.payload.snapshot_json = row->snapshot_json;
			c.payload.placements    = placements_from_json(row->placements_json);
			read_albums(session, row->album_changes_json, c.payload);
			c.payload.raw_fields = raw_fields_from_json(row->raw_fields_json);
			c.saved_at           = row->saved_at;
			c.photo_removed      = row->photo_removed;
			c.copy_version       = row->copy_version;
			c.base_item_revision = row->base_item_revision;
			return c;
		}

		// After a write that failed: what the session still holds unflushed
		// (a removal or a change whose flush threw) is dropped, or the next
		// query's autoflush would throw it again and every later call on this
		// session would fail too.
		void forget_unflushed(Wt::Dbo::Session& session) noexcept
		{
			try
			{
				session.discardUnflushed();
			}
			catch(...)
			{
				// Nothing more to drop; the caller has already logged.
			}
		}

		bool table_exists(Wt::Dbo::Session& session, const std::string& table)
		{
			return session.query<int>("select count(*) from sqlite_master where type = 'table' and name = ?")
			         .bind(table)
			         .resultValue() > 0;
		}

		bool unsaved_table_exists(Wt::Dbo::Session& session)
		{
			return table_exists(session, "unsaved_copy");
		}

		// The next working-copy version for the owner's copy of the item,
		// recorded as issued, inside the caller's write transaction: one more
		// than every version issued for it before (and than `current`, a
		// stored row's, which the counter already covers), so it never
		// repeats across the copy's ends and beginnings.
		int next_copy_version(Wt::Dbo::Session& session, long long owner, entity_kind kind, long long entity_id,
		                      int current)
		{
			const std::string kind_name{to_string(kind)};
			const int         issued = session
			                     .query<int>("select coalesce(max(last_version), 0) from copy_counter where "
			                                 "owner_id = ? and entity_kind = ? and entity_id = ?")
			                     .bind(owner)
			                     .bind(kind_name)
			                     .bind(entity_id)
			                     .resultValue();
			const int next = std::max(issued, current) + 1;
			session
			  .execute("insert into copy_counter (owner_id, entity_kind, entity_id, last_version) values (?, ?, ?, ?) "
			           "on conflict (owner_id, entity_kind, entity_id) do update set last_version = "
			           "excluded.last_version")
			  .bind(owner)
			  .bind(kind_name)
			  .bind(entity_id)
			  .bind(next);
			return next;
		}

		// The item's revision, read on `session` inside the caller's
		// transaction: 0 for an item never raised.
		long long revision_of(Wt::Dbo::Session& session, entity_kind kind, long long entity_id)
		{
			return session
			  .query<long long>("select coalesce(max(revision), 0) from item_revision where entity_kind = ? and "
			                    "entity_id = ?")
			  .bind(std::string{to_string(kind)})
			  .bind(entity_id)
			  .resultValue();
		}

		// The image keys a payload of `kind` uses: the rule image_keys_of
		// states, shared by a draft and a working copy.
		std::set<std::string> payload_image_keys(entity_kind kind, const draft_payload& payload)
		{
			std::set<std::string> keys;
			if(kind == entity_kind::page)
			{
				if(const auto snap = page_from_json(payload.snapshot_json); snap.has_value())
				{
					for(const auto& section: snap->sections)
					{
						if(!section.asset_key.empty() && content::section_asset_key_is_image(section.type))
						{
							keys.insert(section.asset_key);
						}
					}
				}
			}
			// A robot's hero and a sponsor's logo are keys the snapshot names as
			// it is, with or without a placement (one a coach typed has none).
			else if(kind == entity_kind::robot)
			{
				if(const auto robot = robot_from_json(payload.snapshot_json);
				   robot.has_value() && !robot->hero_asset_key.empty())
				{
					keys.insert(robot->hero_asset_key);
				}
			}
			else if(kind == entity_kind::sponsor)
			{
				if(const auto sponsor = sponsor_from_json(payload.snapshot_json);
				   sponsor.has_value() && !sponsor->logo_asset_key.empty())
				{
					keys.insert(sponsor->logo_asset_key);
				}
			}
			for(const auto& p: payload.placements)
			{
				if(!p.key.empty())
				{
					keys.insert(p.key);
				}
			}
			// Every photo an album state holds; one only in its base (removed)
			// is not a use.
			for(const auto& state: payload.album_states)
			{
				for(const auto& photo: state.photos)
				{
					if(!photo.key.empty())
					{
						keys.insert(photo.key);
					}
				}
			}
			return keys;
		}

		// payload_image_keys and every key an album state's base holds: what
		// a payload names at all, so what a deleted image's key must leave
		// (a base keeps a removed photo's words for Undo) and what a new
		// tray photo may not be given.
		std::set<std::string> payload_named_keys(entity_kind kind, const draft_payload& payload)
		{
			auto keys = payload_image_keys(kind, payload);
			for(const auto& state: payload.album_states)
			{
				for(const auto& photo: state.base)
				{
					if(!photo.key.empty())
					{
						keys.insert(photo.key);
					}
				}
			}
			return keys;
		}

		void insert_tray_keys(std::set<std::string>& keys, const draft_payload& payload)
		{
			for(const auto& p: payload.placements)
			{
				if(p.from_tray)
				{
					keys.insert(p.key);
				}
			}
		}

		// Every photo of every album state: an album photo carries no tray
		// mark, so tray_keys_in_use keeps those the tray holds now.
		void insert_album_keys(std::set<std::string>& keys, const draft_payload& payload)
		{
			for(const auto& state: payload.album_states)
			{
				for(const auto& photo: state.photos)
				{
					keys.insert(photo.key);
				}
			}
		}
	} // namespace

	namespace
	{
		// Once per thread for each database (db/shared_connection.hpp).
		void open_draft(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			db::open_domain(session, std::move(conn), "draft", [](Wt::Dbo::Session& session) {
				session.mapClass<draft_record>("content_draft");
				session.mapClass<unsaved_copy_record>("unsaved_copy");
				session.mapClass<item_revision_record>("item_revision");
				session.mapClass<copy_counter_record>("copy_counter");
			});

			// One revision row per item, which raise_item_revision_locked's
			// upsert relies on. Nothing can have written a duplicate (the upsert
			// is the only writer), so this cannot fail as the copy index can.
			{
				Wt::Dbo::Transaction t{session};
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_item_revision_item ON item_revision "
				                "(entity_kind, entity_id)");
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_copy_counter_item ON copy_counter "
				                "(owner_id, entity_kind, entity_id)");
				t.commit();
			}

			// createTables() makes no index of its own: one copy per owner per
			// item, which store_working relies on. Guarded rather than left to throw,
			// because draft_db is constructed once per session; it can fail only
			// on duplicate rows already present.
			try
			{
				Wt::Dbo::Transaction t{session};
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_unsaved_copy_owner_item ON unsaved_copy "
				                "(owner_id, entity_kind, entity_id)");
				t.commit();
			}
			catch(const Wt::Dbo::Exception& e)
			{
				std::cerr << "draft_db: could not create the unsaved_copy uniqueness index -- this database likely "
				             "already holds duplicate (owner_id, entity_kind, entity_id) rows; delete the duplicates, "
				             "then restart so the index can be created. Original error: "
				          << e.what() << "\n";
			}
		}
	} // namespace

	draft_db::draft_db(const std::string& db_path): m_shared{db_path, "draft", open_draft} {}

	std::optional<draft_entry> draft_db::find(entity_kind kind, long long entity_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           row = dbo()
		                   .find<draft_record>()
		                   .where("entity_kind = ?")
		                   .bind(std::string{to_string(kind)})
		                   .where("entity_id = ?")
		                   .bind(entity_id)
		                   .resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		return to_entry(dbo(), row);
	}

	draft_save draft_db::save(entity_kind kind, long long entity_id, const draft_payload& payload,
	                          std::optional<int> expected_version, long long actor, long long based_on_revision,
	                          const std::set<std::string>& tray_keys)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return draft_save::failed;
		}

		try
		{
			// Under the write lock, so no Delete on the Photos tab can come
			// between this read and the write below.
			for(const auto& key: tray_keys)
			{
				const int held = dbo().query<int>("select count(*) from photo_tray").where("photo_key = ?").bind(key);
				if(held == 0)
				{
					guard->rollback();
					return draft_save::photo_gone;
				}
			}

			const std::string kind_name{to_string(kind)};
			auto              row = dbo()
			             .find<draft_record>()
			             .where("entity_kind = ?")
			             .bind(kind_name)
			             .where("entity_id = ?")
			             .bind(entity_id)
			             .resultValue();
			const auto now = Wt::WDateTime::currentDateTime();

			if(!expected_version)
			{
				if(row)
				{
					return draft_save::stale;
				}
				auto fresh                = std::make_unique<draft_record>();
				fresh->entity_kind_name   = kind_name;
				fresh->entity_id          = entity_id;
				fresh->snapshot_json      = payload.snapshot_json;
				fresh->placements_json    = placements_to_json(payload.placements);
				fresh->album_changes_json = album_states_to_json(payload.album_states);
				fresh->based_on_revision  = based_on_revision;
				fresh->created_by         = actor;
				fresh->created_at         = now;
				fresh->saved_by           = actor;
				fresh->saved_at           = now;
				fresh->version            = 1;
				dbo().add(std::move(fresh));
				dbo().flush();
			}
			else
			{
				if(!row || row->version != *expected_version)
				{
					return draft_save::stale;
				}
				auto m                = row.modify();
				m->snapshot_json      = payload.snapshot_json;
				m->placements_json    = placements_to_json(payload.placements);
				m->album_changes_json = album_states_to_json(payload.album_states);
				m->based_on_revision  = based_on_revision;
				m->saved_by           = actor;
				m->saved_at           = now;
				m->version            = *expected_version + 1;
				dbo().flush();
			}
			raise_item_revision_locked(dbo(), kind, entity_id);
			guard->commit();
			return draft_save::saved;
		}
		catch(const std::exception& e)
		{
			std::cerr << "draft_db: save failed: " << e.what() << "\n";
			// Nothing a failed write queued may reach the session's next
			// transaction (db/immediate_transaction.hpp).
			guard->rollback();
			return draft_save::failed;
		}
	}

	bool draft_db::discard(entity_kind kind, long long entity_id, std::optional<int> only_version)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return false;
		}
		auto row = dbo()
		             .find<draft_record>()
		             .where("entity_kind = ?")
		             .bind(std::string{to_string(kind)})
		             .where("entity_id = ?")
		             .bind(entity_id)
		             .resultValue();
		if(!row || (only_version.has_value() && row->version != *only_version))
		{
			return false;
		}
		row.remove();
		dbo().flush();
		raise_item_revision_locked(dbo(), kind, entity_id);
		guard->commit();
		return true;
	}

	long long draft_db::item_revision(entity_kind kind, long long entity_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		return revision_of(dbo(), kind, entity_id);
	}

	void draft_db::raise_item_revision(entity_kind kind, long long entity_id)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			// A transaction is already open on this session: raise inside it.
			raise_item_revision_locked(dbo(), kind, entity_id);
			return;
		}
		raise_item_revision_locked(dbo(), kind, entity_id);
		guard->commit();
	}

	bool draft_db::raise_after_live_write(entity_kind kind, long long entity_id) noexcept
	{
		try
		{
			raise_item_revision(kind, entity_id);
			return true;
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: the revision of " << to_string(kind) << " " << entity_id
			          << " was not raised after a live change: " << e.what() << "\n";
		}
		catch(...)
		{
			std::cerr << "admin: the revision of " << to_string(kind) << " " << entity_id
			          << " was not raised after a live change\n";
		}
		return false;
	}

	void draft_db::raise_item_revision_locked(Wt::Dbo::Session& session, entity_kind kind, long long entity_id)
	{
		if(!table_exists(session, "item_revision"))
		{
			return;
		}
		session
		  .execute("insert into item_revision (entity_kind, entity_id, revision) values (?, ?, 1) "
		           "on conflict (entity_kind, entity_id) do update set revision = revision + 1")
		  .bind(std::string{to_string(kind)})
		  .bind(entity_id);
	}

	store_result draft_db::store_working(long long owner, entity_kind kind, long long entity_id,
	                                     const draft_payload& payload, const draft_payload& base,
	                                     int loaded_copy_version)
	{
		try
		{
			return store_working_locked(owner, kind, entity_id, payload, base, loaded_copy_version);
		}
		catch(const std::exception& e)
		{
			// BEGIN IMMEDIATE itself refused (the lock not had in time).
			std::cerr << "draft_db: storing a working copy failed: " << e.what() << "\n";
			forget_unflushed(dbo());
			return {store_outcome::failed, loaded_copy_version};
		}
	}

	store_result draft_db::store_working_locked(long long owner, entity_kind kind, long long entity_id,
	                                            const draft_payload& payload, const draft_payload& base,
	                                            int loaded_copy_version)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return {store_outcome::failed, loaded_copy_version};
		}
		try
		{
			const std::string kind_name{to_string(kind)};
			auto              row = dbo()
			             .find<unsaved_copy_record>()
			             .where("owner_id = ?")
			             .bind(owner)
			             .where("entity_kind = ?")
			             .bind(kind_name)
			             .where("entity_id = ?")
			             .bind(entity_id)
			             .resultValue();
			if(!row)
			{
				if(payload == base)
				{
					return {store_outcome::unchanged, 0};
				}
				if(loaded_copy_version != 0)
				{
					return {store_outcome::other_tab, 0};
				}
			}
			else
			{
				if(row->copy_version != loaded_copy_version)
				{
					// A takedown moved it on (and no store has since): the tab
					// is told that, not that another tab is editing.
					return {row->photo_removed ? store_outcome::photo_removed : store_outcome::other_tab, row->copy_version};
				}
				const auto stored = to_copy(dbo(), row);
				if(stored.has_value() && stored->payload == payload)
				{
					return {store_outcome::unchanged, row->copy_version};
				}
				if(payload == base)
				{
					row.remove();
					dbo().flush();
					guard->commit();
					return {store_outcome::ended, 0};
				}
			}

			// Whole milliseconds (all the database keeps), and always later
			// than the copy it replaces, even for two stores in one
			// millisecond: the editor's note says when the copy was stored.
			auto stamp = Wt::WDateTime{
			  std::chrono::time_point_cast<std::chrono::milliseconds>(Wt::WDateTime::currentDateTime().toTimePoint())};
			if(row && stamp <= row->saved_at)
			{
				stamp = row->saved_at.addMSecs(1);
			}
			const int  version = next_copy_version(dbo(), owner, kind, entity_id, row ? row->copy_version : 0);
			const auto fill    = [&](unsaved_copy_record& r) {
        r.snapshot_json      = payload.snapshot_json;
        r.placements_json    = placements_to_json(payload.placements);
        r.album_changes_json = album_states_to_json(payload.album_states);
        r.raw_fields_json    = raw_fields_to_json(payload.raw_fields);
        r.saved_at           = stamp;
        r.photo_removed      = false;
        r.copy_version       = version;
			};
			if(row)
			{
				fill(*row.modify());
			}
			else
			{
				// Filled before add(): a modify() on a row just added leaves it
				// in the session's dirty list after the commit.
				auto fresh                = std::make_unique<unsaved_copy_record>();
				fresh->owner_id           = owner;
				fresh->entity_kind_name   = kind_name;
				fresh->entity_id          = entity_id;
				fresh->base_item_revision = revision_of(dbo(), kind, entity_id);
				fill(*fresh);
				dbo().add(std::move(fresh));
			}
			dbo().flush();
			guard->commit();
			return {store_outcome::stored, version};
		}
		catch(const std::exception& e)
		{
			std::cerr << "draft_db: storing a working copy failed: " << e.what() << "\n";
			// Caught here, so the guard would COMMIT on scope exit whatever
			// was flushed before the failure: roll it back (which also
			// forgets the session's cached changes).
			guard->rollback();
			return {store_outcome::failed, loaded_copy_version};
		}
	}

	std::vector<draft_entry> draft_db::all()
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           rows = dbo().find<draft_record>().orderBy("saved_at desc, id desc").resultList();

		std::vector<draft_entry> out;
		for(const auto& row: rows)
		{
			if(auto entry = to_entry(dbo(), row))
			{
				out.push_back(std::move(*entry));
			}
		}
		return out;
	}

	std::set<std::string> draft_db::tray_keys_in_use()
	{
		std::set<std::string> keys;
		std::set<std::string> album_keys;
		for(const auto& d: all())
		{
			insert_tray_keys(keys, d.payload);
			insert_album_keys(album_keys, d.payload);
		}
		for(const auto& c: all_unsaved())
		{
			insert_tray_keys(keys, c.payload);
			insert_album_keys(album_keys, c.payload);
		}
		// Only an album photo the tray holds now: drafter_visible_keys merges
		// this set, and a coach's album photo (a staff photo, say) is not a
		// drafter's to see.
		std::erase_if(album_keys, [&keys](const std::string& key) { return keys.contains(key); });
		if(!album_keys.empty())
		{
			Wt::Dbo::Transaction t{dbo()};
			if(table_exists(dbo(), "photo_tray"))
			{
				for(const auto& key: album_keys)
				{
					if(dbo().query<int>("select count(*) from photo_tray").where("photo_key = ?").bind(key) > 0)
					{
						keys.insert(key);
					}
				}
			}
		}
		return keys;
	}

	std::set<std::string> draft_db::keys_in_use()
	{
		std::set<std::string> keys;
		for(const auto& d: all())
		{
			keys.merge(keys_named_by(d));
		}
		for(const auto& c: all_unsaved())
		{
			keys.merge(keys_named_by(c));
		}
		return keys;
	}

	std::optional<unsaved_copy> draft_db::find_unsaved(long long owner, entity_kind kind, long long entity_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           row = dbo()
		                   .find<unsaved_copy_record>()
		                   .where("owner_id = ?")
		                   .bind(owner)
		                   .where("entity_kind = ?")
		                   .bind(std::string{to_string(kind)})
		                   .where("entity_id = ?")
		                   .bind(entity_id)
		                   .resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		return to_copy(dbo(), row);
	}

	bool draft_db::discard_unsaved(long long owner, entity_kind kind, long long entity_id)
	{
		try
		{
			Wt::Dbo::Transaction t{dbo()};
			dbo()
			  .execute("delete from unsaved_copy where owner_id = ? and entity_kind = ? and entity_id = ?")
			  .bind(owner)
			  .bind(std::string{to_string(kind)})
			  .bind(entity_id);
			t.commit();
			return true;
		}
		catch(const std::exception& e)
		{
			std::cerr << "draft_db: discarding an unsaved copy failed: " << e.what() << "\n";
			forget_unflushed(dbo());
			return false;
		}
	}

	bool draft_db::discard_unsaved_for_item(entity_kind kind, long long entity_id)
	{
		try
		{
			Wt::Dbo::Transaction t{dbo()};
			dbo()
			  .execute("delete from unsaved_copy where entity_kind = ? and entity_id = ?")
			  .bind(std::string{to_string(kind)})
			  .bind(entity_id);
			t.commit();
			return true;
		}
		catch(const std::exception& e)
		{
			std::cerr << "draft_db: discarding a deleted item's unsaved copies failed: " << e.what() << "\n";
			forget_unflushed(dbo());
			return false;
		}
	}

	bool draft_db::discard_unsaved_for_owner(long long owner)
	{
		try
		{
			Wt::Dbo::Transaction t{dbo()};
			purge_unsaved_of(owner, dbo());
			t.commit();
			return true;
		}
		catch(const std::exception& e)
		{
			std::cerr << "draft_db: discarding an account's unsaved copies failed: " << e.what() << "\n";
			forget_unflushed(dbo());
			return false;
		}
	}

	bool draft_db::strip_key_from_unsaved(const std::string& key)
	{
		if(key.empty())
		{
			return true;
		}
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return false;
		}
		try
		{
			for(auto row: dbo().find<unsaved_copy_record>().resultList())
			{
				const auto copy = to_copy(dbo(), row);
				if(!copy.has_value() || !keys_named_by(*copy).contains(key))
				{
					continue;
				}
				const draft_payload payload = strip_key_from_payload(copy->kind, copy->payload, key);

				auto m                = row.modify();
				m->snapshot_json      = payload.snapshot_json;
				m->placements_json    = placements_to_json(payload.placements);
				m->album_changes_json = album_states_to_json(payload.album_states);
				m->photo_removed      = true;
				// Moved on, so an open tab's next store, still holding the
				// key, is refused (store_outcome::photo_removed) rather than
				// writing it back.
				m->copy_version = next_copy_version(dbo(), row->owner_id, copy->kind, row->entity_id, row->copy_version);
			}
			dbo().flush();
			guard->commit();
			return true;
		}
		catch(const std::exception& e)
		{
			std::cerr << "draft_db: removing an image from unsaved copies failed: " << e.what() << "\n";
			// Caught here, so the guard would COMMIT on scope exit whatever
			// was flushed before the failure: roll it back (which also
			// forgets the session's cached changes).
			guard->rollback();
			return false;
		}
	}

	bool draft_db::strip_key_from_drafts(const std::string& key)
	{
		if(key.empty())
		{
			return true;
		}
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return false;
		}
		try
		{
			for(auto row: dbo().find<draft_record>().resultList())
			{
				const auto draft = to_entry(dbo(), row);
				if(!draft.has_value() || !keys_named_by(*draft).contains(key))
				{
					continue;
				}
				const draft_payload payload = strip_key_from_payload(draft->kind, draft->payload, key);

				// No new version: nothing a person typed changed, and a tab
				// holding the draft would otherwise be refused for it.
				auto m                = row.modify();
				m->snapshot_json      = payload.snapshot_json;
				m->placements_json    = placements_to_json(payload.placements);
				m->album_changes_json = album_states_to_json(payload.album_states);
			}
			dbo().flush();
			guard->commit();
			return true;
		}
		catch(const std::exception& e)
		{
			std::cerr << "draft_db: removing an image from drafts failed: " << e.what() << "\n";
			guard->rollback();
			return false;
		}
	}

	std::vector<unsaved_copy> draft_db::all_unsaved()
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           rows = dbo().find<unsaved_copy_record>().orderBy("saved_at desc, id desc").resultList();

		std::vector<unsaved_copy> out;
		for(const auto& row: rows)
		{
			if(auto copy = to_copy(dbo(), row))
			{
				out.push_back(std::move(*copy));
			}
		}
		return out;
	}

	void draft_db::purge_unsaved_of(long long owner, Wt::Dbo::Session& session)
	{
		// A database whose draft domain was never opened has no copies.
		if(unsaved_table_exists(session))
		{
			session.execute("delete from unsaved_copy where owner_id = ?").bind(owner);
		}
	}

	draft_payload strip_key_from_payload(entity_kind kind, draft_payload payload, const std::string& key)
	{
		switch(kind)
		{
		case entity_kind::page:
			if(auto snap = page_from_json(payload.snapshot_json); snap.has_value())
			{
				for(auto& section: snap->sections)
				{
					if(section.asset_key == key && content::section_asset_key_is_image(section.type))
					{
						section.asset_key.clear();
					}
				}
				payload.snapshot_json = to_draft_json(*snap);
			}
			break;
		case entity_kind::robot:
			if(auto robot = robot_from_json(payload.snapshot_json); robot.has_value() && robot->hero_asset_key == key)
			{
				robot->hero_asset_key.clear();
				payload.snapshot_json = to_json(*robot);
			}
			break;
		case entity_kind::sponsor:
			if(auto sponsor = sponsor_from_json(payload.snapshot_json);
			   sponsor.has_value() && sponsor->logo_asset_key == key)
			{
				sponsor->logo_asset_key.clear();
				payload.snapshot_json = to_json(*sponsor);
			}
			break;
		case entity_kind::event:
			break;
		}
		std::erase_if(payload.placements, [&key](const placement& p) { return p.key == key; });
		for(auto& state: payload.album_states)
		{
			std::erase_if(state.photos, [&key](const album_photo& p) { return p.key == key; });
			// The base too: a removed photo's words wait there for Undo, and
			// they describe a photo that is gone.
			std::erase_if(state.base, [&key](const album_photo& p) { return p.key == key; });
		}
		return payload;
	}

	std::set<std::string> image_keys_of(const draft_entry& draft)
	{
		return payload_image_keys(draft.kind, draft.payload);
	}

	std::set<std::string> image_keys_of(const unsaved_copy& copy)
	{
		return payload_image_keys(copy.kind, copy.payload);
	}

	std::set<std::string> keys_named_by(const draft_entry& draft)
	{
		return payload_named_keys(draft.kind, draft.payload);
	}

	std::set<std::string> keys_named_by(const unsaved_copy& copy)
	{
		return payload_named_keys(copy.kind, copy.payload);
	}
} // namespace admin
