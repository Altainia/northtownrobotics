#pragma once

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "db/migrator.hpp"

// Opening a domain's database: connect, map, migrate — in that order.
//
// Seven constructors did this by hand (content_db, media_db, contact_db,
// mail::queue, revision_db, user_db, task_db), and five of them carried the
// same warning paragraph word for word:
//
//     db::migrator::run calls session.createTables() itself on a brand-new
//     database and stamps the baseline version. Calling createTables() here
//     first would hide that, leaving the domain permanently at version 0.
//
// A comment repeated five times is a rule that wants one home, and this one is
// worth more than a comment: a domain stuck at version 0 does not fail, it
// simply never receives another migration, and the database that then drifts
// is the one holding the team's entire task board — which docs/known-issues.md
// and CLAUDE.md both say must never be deleted and re-seeded. Going through
// open_domain makes the ordering unavailable to get wrong rather than merely
// documented.
namespace db
{
	// `map` registers the domain's classes on the session; it runs after the
	// connection is set and before any migration.
	//
	// The connection is a parameter rather than something built here because
	// three domains (revision_db, user_db, task_db) need db::immediate_sqlite3
	// specifically, and each keeps a non-owning pointer to it so it can ask
	// for BEGIN IMMEDIATE on its own read-compare-write transactions.
	template<class Map>
	void open_domain(Wt::Dbo::Session&                       session,
	                 std::unique_ptr<Wt::Dbo::SqlConnection> connection,
	                 std::string_view                        domain,
	                 Map                                     map,
	                 const std::vector<migrator::migration>& migrations = {})
	{
		session.setConnection(std::move(connection));
		map(session);
		migrator::run(session, std::string{domain}, migrations);
	}

	// The common case: a plain SQLite connection this function opens itself.
	template<class Map>
	void open_domain(Wt::Dbo::Session&                       session,
	                 const std::string&                      db_path,
	                 std::string_view                        domain,
	                 Map                                     map,
	                 const std::vector<migrator::migration>& migrations = {})
	{
		// An immediate_sqlite3 like every other connection here, for its
		// busy timeout (db::busy_timeout_ms) as much as its BEGIN IMMEDIATE.
		open_domain(session, std::make_unique<immediate_sqlite3>(db_path), domain, map, migrations);
	}
} // namespace db
