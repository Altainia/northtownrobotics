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
		return e;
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
		return e;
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
	  },
	  media_migrations());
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
	existing.modify()->path     = e.path;
	existing.modify()->alt_text = e.alt_text;
	existing.modify()->credit   = e.credit;
	existing.modify()->width    = e.width;
	existing.modify()->height   = e.height;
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
	existing.modify()->year    = e.year;
	existing.modify()->album   = e.album;
	existing.modify()->caption = e.caption;
	existing.modify()->ordinal = e.ordinal;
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
	existing.modify()->team_role = e.team_role;
	existing.modify()->note      = e.note;
	existing.modify()->asset_key = e.asset_key;
	existing.modify()->published = e.published;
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
	existing.modify()->email     = e.email;
	existing.modify()->ordinal   = e.ordinal;
	existing.modify()->published = e.published;
	existing.modify()->asset_key = e.asset_key;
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
