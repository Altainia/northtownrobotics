#include "media_db.hpp"

#include "db/immediate_transaction.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
#include <set>
#include <unordered_set>

#include "db/collect.hpp"
#include "db/migrator.hpp"
#include "db/open.hpp"

namespace
{
	// Deletes every row of Record for which keep(row) is false. Loaded into a
	// plain vector first and removed in a second pass, so the removal never
	// runs against a still-open query result.
	template<class Record, class Keep>
	int prune(db::immediate_sqlite3& conn, Wt::Dbo::Session& dbo, Keep&& keep)
	{
		// Reads every row, then removes some: the write lock first (see
		// db::read_then_write).
		db::read_then_write t{conn, dbo};

		std::vector<Wt::Dbo::ptr<Record>> all;
		for(const auto& r: dbo.find<Record>().resultList())
		{
			all.push_back(r);
		}

		int removed = 0;
		for(auto& r: all)
		{
			if(!keep(r))
			{
				r.remove();
				++removed;
			}
		}
		return removed;
	}

	asset_entry to_entry(const Wt::Dbo::ptr<asset_record>& r)
	{
		asset_entry e;
		e.id         = r.id();
		e.key        = r->key;
		e.path       = r->path;
		e.width      = r->width;
		e.height     = r->height;
		e.small_copy = r->small_copy;
		return e;
	}

	template<class Record>
	media::place_words words_of(const Wt::Dbo::ptr<Record>& r)
	{
		return media::place_words{.alt_text = r->alt_text, .credit = r->credit, .decorative = r->decorative};
	}

	// Sets a column only when it differs, so an unchanged row is never
	// modify()'d: modify() marks the row dirty, and a dirty row is written
	// and its version raised at the next flush even when every value is
	// the same.
	template<class Record, class Value>
	void set_if_changed(Wt::Dbo::ptr<Record>& r, Value Record::* field, const Value& value)
	{
		if((*r).*field != value)
		{
			r.modify()->*field = value;
		}
	}

	// Every column of a place's words, replaced whole.
	template<class Record>
	void set_words(Wt::Dbo::ptr<Record>& r, const media::place_words& words)
	{
		set_if_changed(r, &Record::alt_text, words.alt_text);
		set_if_changed(r, &Record::credit, words.credit);
		set_if_changed(r, &Record::decorative, words.decorative);
	}

	media_item_entry to_entry(const Wt::Dbo::ptr<media_item_record>& r)
	{
		media_item_entry e;
		e.id        = r.id();
		e.year      = r->year;
		e.album     = r->album;
		e.caption   = r->caption;
		e.asset_key = r->asset_key;
		e.ordinal   = r->ordinal;
		e.words     = words_of(r);
		return e;
	}

	// One row per place: upsert_place serialises its find-then-insert, and
	// the index is what makes a second row impossible (find_place's
	// resultValue() throws on two). Built by the constructor, since
	// createTables() makes no index.
	constexpr const char* place_index_sql = "create unique index if not exists idx_place_place on place (place)";

	alumni_entry to_entry(const Wt::Dbo::ptr<alumni_record>& r)
	{
		alumni_entry e;
		e.id        = r.id();
		e.name      = r->name;
		e.grad_year = r->grad_year;
		e.team_role = r->team_role;
		e.note      = r->note;
		e.asset_key = r->asset_key;
		e.published = r->published;
		e.words     = words_of(r);
		e.ordinal   = r->ordinal;
		return e;
	}

	staff_entry to_entry(const Wt::Dbo::ptr<staff_record>& r)
	{
		staff_entry e;
		e.id        = r.id();
		e.name      = r->name;
		e.role      = r->role;
		e.email     = r->email;
		e.ordinal   = r->ordinal;
		e.published = r->published;
		e.asset_key = r->asset_key;
		e.words     = words_of(r);
		return e;
	}

	// The row found under `key`: the key it was looked up by, never the
	// stored text parsed again, so no unreadable text can become some other
	// place's key.
	media::place_entry to_entry(const Wt::Dbo::ptr<place_record>& r, const media::place_key& key)
	{
		media::place_entry e;
		e.key       = key;
		e.image_key = r->image_key;
		e.words     = words_of(r);
		return e;
	}
} // namespace

std::vector<db::migrator::migration> media::media_migrations()
{
	// The live site's first schema change. Additive, and guarded: the
	// column is added only when it is not there, so a database that already
	// has it (a fresh one, whose createTables() made it, or one a concurrent
	// first open migrated) is only stamped. Every row keeps its id and its
	// values; ordinal starts at 0 for all, and the startup scan numbers them
	// from the manifest's array.
	return {db::migrator::migration{
	  .version     = 2,
	  .description = "alumni.ordinal: the order within a graduation year",
	  .apply       = [](Wt::Dbo::Session& session) {
      const auto present =
        session.query<int>("select count(*) from pragma_table_info('alumni') where name = 'ordinal'")
          .resultValue();
      if(present == 0)
      {
        session.execute("ALTER TABLE alumni ADD COLUMN ordinal integer not null default 0");
      }
	  }}};
}

namespace
{
	// Once per thread for each database (db/shared_connection.hpp).
	void open_media(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
	{
		db::open_domain(
		  session, std::move(conn), "media",
		  [](Wt::Dbo::Session& s) {
			  s.mapClass<asset_record>("asset");
			  s.mapClass<media_item_record>("media_item");
			  s.mapClass<alumni_record>("alumni");
			  s.mapClass<staff_record>("staff");
			  s.mapClass<place_record>("place");
		  },
		  media::media_migrations());
		// createTables() builds no index: the place key's is made here.
		Wt::Dbo::Transaction t{session};
		session.execute(place_index_sql);
		t.commit();
	}
} // namespace

media_db::media_db(const std::string& db_path): m_shared{db_path, "media", open_media} {}

void media_db::in_one_write(const std::function<void()>& writes)
{
	db::read_then_write t{conn(), dbo()};
	try
	{
		writes();
	}
	catch(...)
	{
		t.rollback();
		throw;
	}
	t.commit();
}

long long media_db::transactions_opened() const
{
	return conn().transactions_opened();
}

void media_db::upsert_asset(const asset_entry& e)
{
	db::read_then_write t{conn(), dbo()}; // find, then insert or update: the write lock first
	auto                existing = dbo().find<asset_record>().where("key = ?").bind(e.key).resultValue();
	if(!existing)
	{
		auto r   = std::make_unique<asset_record>();
		r->key   = e.key;
		existing = dbo().add(std::move(r));
	}
	set_if_changed(existing, &asset_record::path, e.path);
	set_if_changed(existing, &asset_record::width, e.width);
	set_if_changed(existing, &asset_record::height, e.height);
	set_if_changed(existing, &asset_record::small_copy, e.small_copy);
}

void media_db::upsert_media_item(const media_item_entry& e)
{
	db::read_then_write t{conn(), dbo()}; // find, then insert or update: the write lock first
	auto                existing = dbo()
	                  .find<media_item_record>()
	                  .where("asset_key = ? and album = ?")
	                  .bind(e.asset_key)
	                  .bind(e.album)
	                  .resultValue();
	if(!existing)
	{
		auto r       = std::make_unique<media_item_record>();
		r->asset_key = e.asset_key;
		// Set here as well as below, because it is half the identity: an
		// insert that left it to the assignment further down would briefly
		// exist as a row this same function could not find again.
		r->album = e.album;
		existing = dbo().add(std::move(r));
	}
	set_if_changed(existing, &media_item_record::year, e.year);
	set_if_changed(existing, &media_item_record::album, e.album);
	set_if_changed(existing, &media_item_record::caption, e.caption);
	set_if_changed(existing, &media_item_record::ordinal, e.ordinal);
	set_words(existing, e.words);
}

void media_db::upsert_alumni(const alumni_entry& e)
{
	db::read_then_write t{conn(), dbo()}; // find, then insert or update: the write lock first
	auto                existing =
	  dbo().find<alumni_record>().where("name = ? and grad_year = ?").bind(e.name).bind(e.grad_year).resultValue();
	if(!existing)
	{
		auto r       = std::make_unique<alumni_record>();
		r->name      = e.name;
		r->grad_year = e.grad_year;
		existing     = dbo().add(std::move(r));
	}
	set_if_changed(existing, &alumni_record::team_role, e.team_role);
	set_if_changed(existing, &alumni_record::note, e.note);
	set_if_changed(existing, &alumni_record::asset_key, e.asset_key);
	set_if_changed(existing, &alumni_record::published, e.published);
	set_if_changed(existing, &alumni_record::ordinal, e.ordinal);
	set_words(existing, e.words);
}

void media_db::upsert_staff(const staff_entry& e)
{
	db::read_then_write t{conn(), dbo()}; // find, then insert or update: the write lock first
	auto                existing =
	  dbo().find<staff_record>().where("name = ? and role = ?").bind(e.name).bind(e.role).resultValue();
	if(!existing)
	{
		auto r   = std::make_unique<staff_record>();
		r->name  = e.name;
		r->role  = e.role;
		existing = dbo().add(std::move(r));
	}
	set_if_changed(existing, &staff_record::email, e.email);
	set_if_changed(existing, &staff_record::ordinal, e.ordinal);
	set_if_changed(existing, &staff_record::published, e.published);
	set_if_changed(existing, &staff_record::asset_key, e.asset_key);
	set_words(existing, e.words);
}

void media_db::upsert_place(const media::place_entry& e)
{
	const auto          place = media::to_string(e.key);
	db::read_then_write t{conn(), dbo()}; // find, then insert or update: the write lock first
	auto                existing = dbo().find<place_record>().where("place = ?").bind(place).resultValue();
	if(!existing)
	{
		auto r   = std::make_unique<place_record>();
		r->place = place;
		existing = dbo().add(std::move(r));
	}
	set_if_changed(existing, &place_record::image_key, e.image_key);
	set_words(existing, e.words);
}

int media_db::prune_assets(const std::vector<std::string>& keep_keys)
{
	const std::unordered_set<std::string> keep{keep_keys.begin(), keep_keys.end()};
	return prune<asset_record>(conn(), dbo(),
	                           [&](const Wt::Dbo::ptr<asset_record>& r) { return keep.contains(r->key); });
}

int media_db::prune_staff(const std::vector<std::pair<std::string, std::string>>& keep_name_role)
{
	const std::set<std::pair<std::string, std::string>> keep{keep_name_role.begin(), keep_name_role.end()};
	return prune<staff_record>(
	  conn(), dbo(), [&](const Wt::Dbo::ptr<staff_record>& r) { return keep.contains({r->name, r->role}); });
}

int media_db::prune_alumni(const std::vector<std::pair<std::string, int>>& keep_name_year)
{
	const std::set<std::pair<std::string, int>> keep{keep_name_year.begin(), keep_name_year.end()};
	return prune<alumni_record>(
	  conn(), dbo(), [&](const Wt::Dbo::ptr<alumni_record>& r) { return keep.contains({r->name, r->grad_year}); });
}

int media_db::prune_media_items(const std::vector<std::pair<std::string, std::string>>& keep_asset_key_album)
{
	const std::set<std::pair<std::string, std::string>> keep{keep_asset_key_album.begin(),
	                                                         keep_asset_key_album.end()};
	return prune<media_item_record>(conn(), dbo(), [&](const Wt::Dbo::ptr<media_item_record>& r) {
		return keep.contains({r->asset_key, r->album});
	});
}

int media_db::prune_places(const std::vector<media::place_key>& keep_places)
{
	std::unordered_set<std::string> keep;
	for(const auto& key: keep_places)
	{
		keep.insert(media::to_string(key));
	}
	return prune<place_record>(conn(), dbo(),
	                           [&](const Wt::Dbo::ptr<place_record>& r) { return keep.contains(r->place); });
}

std::optional<media::place_entry> media_db::find_place(const media::place_key& key)
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           r = dbo().find<place_record>().where("place = ?").bind(media::to_string(key)).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r, key);
}

std::optional<asset_entry> media_db::find_asset(const std::string& key)
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           r = dbo().find<asset_record>().where("key = ?").bind(key).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r);
}

std::vector<media_item_entry> media_db::load_album(const std::string& album)
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           results =
	  dbo().find<media_item_record>().where("album = ?").bind(album).orderBy("ordinal").resultList();

	return db::collect(results, [](const auto& r) { return to_entry(r); });
}

std::vector<std::string> media_db::load_album_names()
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           results = dbo().find<media_item_record>().orderBy("year desc, album").resultList();

	// Deduplicate against everything seen, not just the previous row: album and
	// year are independent fields, so one album spanning two years interleaves
	// with other albums under "year desc, album" and would otherwise be emitted
	// twice from non-adjacent positions.
	std::vector<std::string>        out;
	std::unordered_set<std::string> seen;
	for(const auto& r: results)
	{
		if(seen.insert(r->album).second)
		{
			out.push_back(r->album);
		}
	}
	return out;
}

std::vector<std::string> media_db::load_asset_paths()
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           results = dbo().find<asset_record>().resultList();

	return db::collect(results, [](const auto& r) { return r->path; });
}

std::vector<alumni_entry> media_db::load_alumni(bool published_only)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 query = dbo().find<alumni_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	// Within a year, the manifest's order (ordinal); then the name, which
	// is the whole order on a database just migrated, until the startup scan
	// numbers its alumni.
	query.orderBy("grad_year desc, ordinal, name");

	return db::collect(query.resultList(), [](const auto& r) { return to_entry(r); });
}

std::vector<staff_entry> media_db::load_staff(bool published_only)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 query = dbo().find<staff_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	query.orderBy("ordinal, name");

	return db::collect(query.resultList(), [](const auto& r) { return to_entry(r); });
}
