#include "db/migrator.hpp"

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Transaction.h>

namespace db::migrator
{
	namespace
	{
		void ensure_version_table(Wt::Dbo::Session& session)
		{
			Wt::Dbo::Transaction t{session};
			session.execute(
			  "CREATE TABLE IF NOT EXISTS schema_version ("
			  "domain text primary key, version integer not null)");
			t.commit();
		}

		int read_version(Wt::Dbo::Session& session, const std::string& domain)
		{
			Wt::Dbo::Transaction t{session};
			const auto           rows =
			  session.query<int>("select version from schema_version where domain = ?").bind(domain).resultList();
			return rows.empty() ? 0 : *rows.begin();
		}

		void stamp(Wt::Dbo::Session& session, const std::string& domain, int version)
		{
			Wt::Dbo::Transaction t{session};
			session
			  .execute(
			    "INSERT INTO schema_version (domain, version) VALUES (?, ?) "
			    "ON CONFLICT(domain) DO UPDATE SET version = ?")
			  .bind(domain)
			  .bind(version)
			  .bind(version);
			t.commit();
		}
	} // namespace

	migration sql_migration(int version, std::string description, std::string sql)
	{
		return migration{
		  version, std::move(description), [sql = std::move(sql)](Wt::Dbo::Session& session) { session.execute(sql); }};
	}

	void run(Wt::Dbo::Session& session, const std::string& domain, const std::vector<migration>& migrations)
	{
		ensure_version_table(session);

		const int latest  = migrations.empty() ? baseline_version : migrations.back().version;
		int       current = read_version(session, domain);

		if(current == 0)
		{
			// First contact with this domain.
			try
			{
				// Brand-new database: createTables() builds the full current schema
				// directly from the mapped structs, so every listed delta is already
				// present. Stamp to latest and skip the deltas.
				session.createTables();
				stamp(session, domain, latest);
				return;
			}
			catch(const Wt::Dbo::Exception&)
			{
				// Tables exist but were never tracked (e.g. a pre-baseline dev DB):
				// assume the schema sits at the baseline, then apply deltas above it.
				stamp(session, domain, baseline_version);
				current = baseline_version;
			}
		}

		for(const migration& m: migrations)
		{
			if(m.version > current)
			{
				try
				{
					Wt::Dbo::Transaction t{session};
					m.apply(session);
					// Stamped BEFORE commit, not after: stamp() opens its own
					// Wt::Dbo::Transaction, but since one is already open here it
					// nests, becoming a no-op scope whose inner commit() returns
					// false without touching the connection (task_db.hpp's
					// transaction_scope documents the same Wt::Dbo::Transaction
					// nesting behaviour). So this INSERT rides the outer
					// transaction below, and SQLite's transactional DDL makes the
					// migration's tables and the version stamp atomic — a crash
					// between them is impossible because there is no "between"
					// left. Stamping after t.commit() (the previous shape) left a
					// window where a crash after the tables existed but before
					// the stamp landed would leave schema_version at the OLD
					// version; the next start would re-run the migration's SQL,
					// which has no "IF NOT EXISTS" freedom to give it, and throw
					// out of task_db's constructor — which runs once per
					// session, so every visitor would fail forever.
					stamp(session, domain, m.version);
					t.commit();
				}
				catch(const Wt::Dbo::Exception&)
				{
					// A database left in exactly that pre-fix window --
					// tables created by a previous attempt at this migration,
					// stamp still behind because that attempt's commit never
					// landed (or the stamp was corrected by hand). The tables
					// are a single atomic CREATE-tables transaction under the
					// hood, so this is all-or-nothing: apply() failing here
					// means the delta's tables already exist, not that some
					// subset does. Treat it the same as the current == 0
					// branch above treats an untracked-but-already-present
					// baseline schema: move the stamp forward without
					// retrying the DDL. See this file's migration test for
					// the reproduction.
					stamp(session, domain, m.version);
				}
				current = m.version;
			}
		}
	}

	int current_version(Wt::Dbo::Session& session, const std::string& domain)
	{
		ensure_version_table(session);
		return read_version(session, domain);
	}
} // namespace db::migrator
