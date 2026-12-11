#include "tray_db.hpp"

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Transaction.h>

#include <memory>
#include <stdexcept>

#include "db/immediate_transaction.hpp"
#include "db/open.hpp"

namespace media
{
	namespace
	{
		tray_photo to_photo(const Wt::Dbo::ptr<tray_record>& row)
		{
			tray_photo p;
			p.id            = row.id();
			p.key           = row->key;
			p.file          = row->file;
			p.original_name = row->original_name;
			p.uploaded_by   = row->uploaded_by;
			p.uploaded_at   = row->uploaded_at;
			p.width         = row->width;
			p.height        = row->height;
			return p;
		}
	} // namespace

	namespace
	{
		// Once per thread for each database (db/shared_connection.hpp).
		void open_tray(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			db::open_domain(session, std::move(conn), "tray",
			                [](Wt::Dbo::Session& session) { session.mapClass<tray_record>("photo_tray"); });
		}
	} // namespace

	tray_db::tray_db(const std::string& db_path): m_shared{db_path, "tray", open_tray} {}

	long long tray_db::add(const tray_photo& p)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"tray_db::add called from inside an existing transaction on this connection"};
		}

		const int taken =
		  dbo().query<int>("select count(*) from photo_tray").where("photo_key = ?").bind(p.key).resultValue();
		if(taken > 0)
		{
			return 0;
		}

		auto row           = std::make_unique<tray_record>();
		row->key           = p.key;
		row->file          = p.file;
		row->original_name = p.original_name;
		row->uploaded_by   = p.uploaded_by;
		row->uploaded_at   = p.uploaded_at.isValid() ? p.uploaded_at : Wt::WDateTime::currentDateTime();
		row->width         = p.width;
		row->height        = p.height;

		auto ptr = dbo().add(std::move(row));
		dbo().flush();
		const long long id = ptr.id();
		guard->commit();
		return id;
	}

	std::vector<tray_photo> tray_db::list()
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           rows = dbo().find<tray_record>().orderBy("uploaded_at desc, id desc").resultList();

		std::vector<tray_photo> out;
		for(const auto& row: rows)
		{
			out.push_back(to_photo(row));
		}
		return out;
	}

	std::optional<tray_photo> tray_db::find_by_key(const std::string& key)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           row = dbo().find<tray_record>().where("photo_key = ?").bind(key).resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		return to_photo(row);
	}

	std::optional<tray_photo> tray_db::find(long long id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           row = dbo().find<tray_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		return to_photo(row);
	}

	bool tray_db::remove(long long id)
	{
		// Reads, then deletes: the write lock first (BEGIN IMMEDIATE), so the
		// delete waits for another writer rather than failing at once with
		// "database is locked" on promoting a deferred read lock.
		db::read_then_write t{conn(), dbo()};
		auto                row = dbo().find<tray_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return false;
		}
		row.remove();
		t.commit();
		return true;
	}

	std::optional<std::string> tray_db::remove_after(long long                                            id,
	                                                 const std::function<std::string(const tray_photo&)>& before)
	{
		db::read_then_write t{conn(), dbo()};
		try
		{
			auto row = dbo().find<tray_record>().where("id = ?").bind(id).resultValue();
			if(!row)
			{
				return std::nullopt;
			}
			if(auto refused = before(to_photo(row)); !refused.empty())
			{
				return refused;
			}
			row.remove();
			t.commit();
			return std::string{};
		}
		catch(const Wt::Dbo::Exception&)
		{
			// Rolled back and forgotten before it is rethrown: Wt::Dbo
			// re-queues a delete whose commit failed, and this long-lived
			// session's next transaction, even a read, would otherwise apply
			// it after the caller was told the row stayed.
			t.rollback();
			throw;
		}
	}

	std::vector<std::string> tray_db::keys_on(std::string_view yyyy_mm_dd)
	{
		const std::string        prefix = "photo." + std::string{yyyy_mm_dd} + "-";
		std::vector<std::string> out;
		for(const auto& p: list())
		{
			if(p.key.starts_with(prefix))
			{
				out.push_back(p.key);
			}
		}
		return out;
	}
} // namespace media
