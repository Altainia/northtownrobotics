#include "revision_db.hpp"

#include <Wt/Dbo/Transaction.h>

#include <iostream>
#include <memory>
#include <stdexcept>

#include "admin/list_order.hpp"
#include "db/immediate_transaction.hpp"
#include "db/open.hpp"

namespace admin
{
	namespace
	{
		// A row whose stored entity_kind does not parse is a corrupted row —
		// offering a revert from it would restore the wrong entity, so it is
		// skipped and logged rather than coerced to some default kind.
		std::optional<revision_entry> to_entry(const Wt::Dbo::ptr<revision_record>& row)
		{
			const auto kind = entity_kind_from_string(row->entity_kind_name);
			if(!kind)
			{
				std::cerr << "revision_db: skipping revision " << row.id() << " with unrecognized entity_kind '"
				          << row->entity_kind_name << "'\n";
				return std::nullopt;
			}

			revision_entry entry;
			entry.id            = row.id();
			entry.kind          = *kind;
			entry.entity_id     = row->entity_id;
			entry.revision_no   = row->revision_no;
			entry.snapshot_json = row->snapshot_json;
			entry.actor_id      = row->actor_id;
			entry.created_at    = row->created_at;
			entry.summary       = row->summary;
			return entry;
		}
	} // namespace

	namespace
	{
		// Once per thread for each database (db/shared_connection.hpp).
		void open_revision(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			// open_domain, not setConnection/mapClass/run by hand: it is what
			// keeps createTables() from running ahead of the migrator and
			// stranding this domain at version 0. See db/open.hpp.
			db::open_domain(session, std::move(conn), "revision",
			                [](Wt::Dbo::Session& session) { session.mapClass<revision_record>("content_revision"); });
		}
	} // namespace

	revision_db::revision_db(const std::string& db_path): m_shared{db_path, "revision", open_revision} {}

	long long revision_db::record(entity_kind kind, long long entity_id, const std::string& snapshot_json,
	                              long long actor_id, const std::string& summary)
	{
		// Requested before the transaction opens, not after: a plain
		// (deferred) transaction takes no lock at BEGIN, so the read below
		// would take only a SHARED lock that any number of connections can
		// hold at once — two admins saving the same (kind, entity_id) at the
		// same instant could each read the same max and each commit the
		// same revision_no, making the history screen's ordering ambiguous
		// and a revert target unidentifiable. BEGIN IMMEDIATE (via
		// db::immediate_sqlite3) takes the write lock up front instead, so a
		// second caller blocks on the first caller's entire transaction —
		// read, write and commit — rather than racing partway through it.
		//
		// record() is the only method that writes on this connection and is
		// never called while another transaction on it is already open, so
		// this should never fail; refusing loudly rather than silently
		// falling back to a deferred (and therefore racy) transaction is the
		// same choice user_db's change_role() makes for the identical
		// reason.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{"revision_db::record called from inside an existing transaction on this connection"};
		}

		const std::string kind_name{to_string(kind)};
		const int         previous = dbo()
		                       .query<int>("select coalesce(max(revision_no), 0) from content_revision")
		                       .where("entity_kind = ?")
		                       .bind(kind_name)
		                       .where("entity_id = ?")
		                       .bind(entity_id)
		                       .resultValue();

		auto row              = std::make_unique<revision_record>();
		row->entity_kind_name = kind_name;
		row->entity_id        = entity_id;
		row->revision_no      = previous + 1;
		row->snapshot_json    = snapshot_json;
		row->actor_id         = actor_id;
		row->created_at       = Wt::WDateTime::currentDateTime();
		row->summary          = summary;

		auto ptr = dbo().add(std::move(row));
		// Session::flush() runs the pending INSERT so the auto-generated id
		// is populated on ptr: Dbo only flushes automatically before a query
		// or a commit, and neither has happened yet inside this transaction.
		dbo().flush();
		const long long id = ptr.id();

		guard->commit();
		return id;
	}

	bool revision_db::withdraw_reorder(long long revision_id)
	{
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			throw std::logic_error{
			  "revision_db::withdraw_reorder called from inside an existing transaction on this connection"};
		}
		try
		{
			auto row = dbo().find<revision_record>().where("id = ?").bind(revision_id).resultValue();
			// Only a move's row: the summary is what keeps content History
			// append-only.
			if(!row || !is_reorder_summary(row->summary))
			{
				guard->rollback();
				return false;
			}
			row.remove();
			guard->commit();
			return true;
		}
		catch(const std::exception& e)
		{
			guard->rollback();
			std::cerr << "revision_db: the History row " << revision_id
			          << " of a reorder that was not saved could not be removed: " << e.what() << "\n";
			return false;
		}
	}

	std::vector<revision_entry> revision_db::history_for(entity_kind kind, long long entity_id)
	{
		Wt::Dbo::Transaction t{dbo()};

		const std::string kind_name{to_string(kind)};
		const auto        rows = dbo()
		                    .find<revision_record>()
		                    .where("entity_kind = ?")
		                    .bind(kind_name)
		                    .where("entity_id = ?")
		                    .bind(entity_id)
		                    .orderBy("revision_no desc")
		                    .resultList();

		std::vector<revision_entry> entries;
		for(const auto& row: rows)
		{
			if(auto entry = to_entry(row))
			{
				entries.push_back(std::move(*entry));
			}
		}
		return entries;
	}

	std::vector<revision_entry> revision_db::recent(int limit)
	{
		Wt::Dbo::Transaction t{dbo()};

		const auto rows = dbo().find<revision_record>().orderBy("created_at desc, id desc").limit(limit).resultList();

		std::vector<revision_entry> entries;
		for(const auto& row: rows)
		{
			if(auto entry = to_entry(row))
			{
				entries.push_back(std::move(*entry));
			}
		}
		return entries;
	}

	std::optional<revision_entry> revision_db::find_revision(long long revision_id)
	{
		Wt::Dbo::Transaction t{dbo()};

		const auto row = dbo().find<revision_record>().where("id = ?").bind(revision_id).resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		return to_entry(row);
	}

	std::optional<long long> revision_db::latest_revision_id(entity_kind kind, long long entity_id)
	{
		Wt::Dbo::Transaction t{dbo()};

		// A move on a list (reorder_summaries) changes no content: a draft
		// started before it is not older for it, and an item never published
		// is still new. The placeholders are built from the one array.
		std::string not_reorder{"summary not in ("};
		for(std::size_t i = 0; i < reorder_summaries.size(); ++i)
		{
			not_reorder += i == 0 ? "?" : ", ?";
		}
		not_reorder += ")";

		const std::string kind_name{to_string(kind)};
		auto              query = dbo()
		               .query<long long>("select coalesce(max(id), 0) from content_revision")
		               .where("entity_kind = ?")
		               .bind(kind_name)
		               .where("entity_id = ?")
		               .bind(entity_id)
		               .where(not_reorder);
		for(const auto summary: reorder_summaries)
		{
			query.bind(std::string{summary});
		}
		const long long id = query.resultValue();
		if(id == 0)
		{
			return std::nullopt;
		}
		return id;
	}

	int revision_db::schema_version()
	{
		return db::migrator::current_version(dbo(), "revision");
	}
} // namespace admin
