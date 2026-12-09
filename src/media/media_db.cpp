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
		e.id       = r.id();
		e.key      = r->key;
		e.path     = r->path;
		e.alt_text = r->alt_text;
		e.credit   = r->credit;
		e.width    = r->width;
		e.height   = r->height;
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

	// Version 3's table, generated rather than written, as contact's
	// read_mark_creation_sql() is: a fresh database gets it from
	// createTables() and an upgraded one from this, from the same generator.
	std::string place_creation_sql()
	{
		Wt::Dbo::Session scratch;
		scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
		scratch.mapClass<place_record>("place");
		return scratch.tableCreationSql();
	}

	// One row per place: upsert_place serialises its find-then-insert, and
	// the index is what makes a second row impossible (find_place's
	// resultValue() throws on two). Built by version 3 on an upgraded
	// database and by the constructor on a fresh one.
	constexpr const char* place_index_sql = "create unique index if not exists idx_place_place on place (place)";

	bool has_column(Wt::Dbo::Session& session, const std::string& table, const std::string& column)
	{
		return session.query<int>("select count(*) from pragma_table_info(?) where name = ?")
		         .bind(table)
		         .bind(column)
		         .resultValue() != 0;
	}

	// The three word columns, each added only if missing: a database whose
	// tables came from today's records already has them.
	void add_words_columns(Wt::Dbo::Session& session, const std::string& table)
	{
		if(!has_column(session, table, "alt_text"))
		{
			session.execute("alter table \"" + table + "\" add column \"alt_text\" text not null default ''");
		}
		if(!has_column(session, table, "credit"))
		{
			session.execute("alter table \"" + table + "\" add column \"credit\" text not null default ''");
		}
		if(!has_column(session, table, "decorative"))
		{
			session.execute("alter table \"" + table + "\" add column \"decorative\" boolean not null default 0");
		}
	}

	// Version 3 gives every place its own words (alt text per use): the
	// three word columns on media_item, alumni and staff, each guarded on
	// pragma_table_info for the same reason, and the place table, guarded on
	// sqlite_master as contact version 2's table is. It copies no words: the
	// manifest is the source of truth, and the next scan fills them in.
	void words_for_each_place(Wt::Dbo::Session& session)
	{
		for(const auto* const table: {"media_item", "alumni", "staff"})
		{
			add_words_columns(session, table);
		}
		const auto already =
		  session.query<int>("select count(*) from sqlite_master where type = 'table' and name = 'place'")
		    .resultValue();
		if(already == 0)
		{
			session.execute(place_creation_sql());
		}
		session.execute(place_index_sql);
	}

	// The media domain's first real migration. Every deployed northtown.db is
	// stamped "media" = 1, and its staff rows are upserted and pruned on each
	// scan rather than rebuilt, so the column is added where they already
	// are. Guarded on pragma_table_info, as tasks version 3 is: a new column
	// on an existing table, and SQLite answers a second ADD COLUMN with an
	// error rather than a no-op.
	std::vector<db::migrator::migration> media_migrations()
	{
		return {db::migrator::migration{
		          2, "Staff photos: staff.asset_key", [](Wt::Dbo::Session& session) {
			          const auto already =
			            session.query<int>("select count(*) from pragma_table_info('staff') where name = 'asset_key'")
			              .resultValue();
			          if(already == 0)
			          {
				          session.execute("alter table \"staff\" add column \"asset_key\" text not null default ''");
			          }
		          }},
		        db::migrator::migration{3, "Alt text per use: words on each place, and the place table",
		                                words_for_each_place},
		        // Whether an image's smaller copy is on disk (media/small_copy.hpp),
		        // which the next scan fills in. Guarded on pragma_table_info as
		        // version 2 is.
		        db::migrator::migration{4, "Images: whether a smaller copy is on disk", [](Wt::Dbo::Session& session) {
			        if(!has_column(session, "asset", "small_copy"))
			        {
				        session.execute("alter table \"asset\" add column \"small_copy\" boolean not null default 0");
			        }
		        }}};
	}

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

media_db::media_db(const std::string& db_path)
{
	auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
	m_conn    = conn.get();
	db::open_domain(
	  m_dbo, std::move(conn), "media",
	  [](Wt::Dbo::Session& session) {
		  session.mapClass<asset_record>("asset");
		  session.mapClass<media_item_record>("media_item");
		  session.mapClass<alumni_record>("alumni");
		  session.mapClass<staff_record>("staff");
		  session.mapClass<place_record>("place");
	  },
	  media_migrations());
	// createTables() builds no index: a fresh database gets the place key's
	// here (an upgraded one from version 3; "if not exists" either way).
	Wt::Dbo::Transaction t{m_dbo};
	m_dbo.execute(place_index_sql);
	t.commit();
}

void media_db::in_one_write(const std::function<void()>& writes)
{
	db::read_then_write t{*m_conn, m_dbo};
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
	return m_conn->transactions_opened();
}

void media_db::upsert_asset(const asset_entry& e)
{
	db::read_then_write t{*m_conn, m_dbo}; // find, then insert or update: the write lock first
	auto                 existing = m_dbo.find<asset_record>().where("key = ?").bind(e.key).resultValue();
	if(!existing)
	{
		auto r   = std::make_unique<asset_record>();
		r->key   = e.key;
		existing = m_dbo.add(std::move(r));
	}
	set_if_changed(existing, &asset_record::path, e.path);
	set_if_changed(existing, &asset_record::alt_text, e.alt_text);
	set_if_changed(existing, &asset_record::credit, e.credit);
	set_if_changed(existing, &asset_record::width, e.width);
	set_if_changed(existing, &asset_record::height, e.height);
	set_if_changed(existing, &asset_record::small_copy, e.small_copy);
}

void media_db::upsert_media_item(const media_item_entry& e)
{
	db::read_then_write t{*m_conn, m_dbo}; // find, then insert or update: the write lock first
	auto                 existing = m_dbo.find<media_item_record>()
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
		r->album     = e.album;
		existing     = m_dbo.add(std::move(r));
	}
	set_if_changed(existing, &media_item_record::year, e.year);
	set_if_changed(existing, &media_item_record::album, e.album);
	set_if_changed(existing, &media_item_record::caption, e.caption);
	set_if_changed(existing, &media_item_record::ordinal, e.ordinal);
	set_words(existing, e.words);
}

void media_db::upsert_alumni(const alumni_entry& e)
{
	db::read_then_write t{*m_conn, m_dbo}; // find, then insert or update: the write lock first
	auto                 existing =
	  m_dbo.find<alumni_record>().where("name = ? and grad_year = ?").bind(e.name).bind(e.grad_year).resultValue();
	if(!existing)
	{
		auto r       = std::make_unique<alumni_record>();
		r->name      = e.name;
		r->grad_year = e.grad_year;
		existing     = m_dbo.add(std::move(r));
	}
	set_if_changed(existing, &alumni_record::team_role, e.team_role);
	set_if_changed(existing, &alumni_record::note, e.note);
	set_if_changed(existing, &alumni_record::asset_key, e.asset_key);
	set_if_changed(existing, &alumni_record::published, e.published);
	set_words(existing, e.words);
}

void media_db::upsert_staff(const staff_entry& e)
{
	db::read_then_write t{*m_conn, m_dbo}; // find, then insert or update: the write lock first
	auto                 existing =
	  m_dbo.find<staff_record>().where("name = ? and role = ?").bind(e.name).bind(e.role).resultValue();
	if(!existing)
	{
		auto r   = std::make_unique<staff_record>();
		r->name  = e.name;
		r->role  = e.role;
		existing = m_dbo.add(std::move(r));
	}
	set_if_changed(existing, &staff_record::email, e.email);
	set_if_changed(existing, &staff_record::ordinal, e.ordinal);
	set_if_changed(existing, &staff_record::published, e.published);
	set_if_changed(existing, &staff_record::asset_key, e.asset_key);
	set_words(existing, e.words);
}

void media_db::upsert_place(const media::place_entry& e)
{
	const auto           place = media::to_string(e.key);
	db::read_then_write t{*m_conn, m_dbo}; // find, then insert or update: the write lock first
	auto                 existing = m_dbo.find<place_record>().where("place = ?").bind(place).resultValue();
	if(!existing)
	{
		auto r   = std::make_unique<place_record>();
		r->place = place;
		existing = m_dbo.add(std::move(r));
	}
	set_if_changed(existing, &place_record::image_key, e.image_key);
	set_words(existing, e.words);
}

int media_db::prune_assets(const std::vector<std::string>& keep_keys)
{
	const std::unordered_set<std::string> keep{keep_keys.begin(), keep_keys.end()};
	return prune<asset_record>(*m_conn, m_dbo, [&](const Wt::Dbo::ptr<asset_record>& r) { return keep.contains(r->key); });
}

int media_db::prune_staff(const std::vector<std::pair<std::string, std::string>>& keep_name_role)
{
	const std::set<std::pair<std::string, std::string>> keep{keep_name_role.begin(), keep_name_role.end()};
	return prune<staff_record>(
	  *m_conn, m_dbo, [&](const Wt::Dbo::ptr<staff_record>& r) { return keep.contains({r->name, r->role}); });
}

int media_db::prune_alumni(const std::vector<std::pair<std::string, int>>& keep_name_year)
{
	const std::set<std::pair<std::string, int>> keep{keep_name_year.begin(), keep_name_year.end()};
	return prune<alumni_record>(
	  *m_conn, m_dbo, [&](const Wt::Dbo::ptr<alumni_record>& r) { return keep.contains({r->name, r->grad_year}); });
}

int media_db::prune_media_items(const std::vector<std::pair<std::string, std::string>>& keep_asset_key_album)
{
	const std::set<std::pair<std::string, std::string>> keep{keep_asset_key_album.begin(), keep_asset_key_album.end()};
	return prune<media_item_record>(
	  *m_conn, m_dbo, [&](const Wt::Dbo::ptr<media_item_record>& r) { return keep.contains({r->asset_key, r->album}); });
}

int media_db::prune_places(const std::vector<media::place_key>& keep_places)
{
	std::unordered_set<std::string> keep;
	for(const auto& key: keep_places)
	{
		keep.insert(media::to_string(key));
	}
	return prune<place_record>(*m_conn, m_dbo, [&](const Wt::Dbo::ptr<place_record>& r) { return keep.contains(r->place); });
}

std::optional<media::place_entry> media_db::find_place(const media::place_key& key)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           r = m_dbo.find<place_record>().where("place = ?").bind(media::to_string(key)).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r, key);
}

std::optional<asset_entry> media_db::find_asset(const std::string& key)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           r = m_dbo.find<asset_record>().where("key = ?").bind(key).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r);
}

std::vector<media_item_entry> media_db::load_album(const std::string& album)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results =
	  m_dbo.find<media_item_record>().where("album = ?").bind(album).orderBy("ordinal").resultList();

	return db::collect(results, [](const auto& r) { return to_entry(r); });
}

std::vector<std::string> media_db::load_album_names()
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results = m_dbo.find<media_item_record>().orderBy("year desc, album").resultList();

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
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results = m_dbo.find<asset_record>().resultList();

	return db::collect(results, [](const auto& r) { return r->path; });
}

std::vector<alumni_entry> media_db::load_alumni(bool published_only)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 query = m_dbo.find<alumni_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	query.orderBy("grad_year desc, name");

	return db::collect(query.resultList(), [](const auto& r) { return to_entry(r); });
}

std::vector<staff_entry> media_db::load_staff(bool published_only)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 query = m_dbo.find<staff_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	query.orderBy("ordinal, name");

	return db::collect(query.resultList(), [](const auto& r) { return to_entry(r); });
}
