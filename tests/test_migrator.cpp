#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "db/migrator.hpp"

namespace
{
	// A mapped class is required to exercise the engine honestly: run() branches
	// on whether session.createTables() succeeds, and on a session with no mapped
	// classes createTables() trivially succeeds while creating nothing.
	struct widget_record
	{
		std::string label;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, label, "label");
		}
	};

	std::unique_ptr<Wt::Dbo::Session> in_memory_session(bool map_widget = true)
	{
		auto session = std::make_unique<Wt::Dbo::Session>();
		session->setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
		if(map_widget)
		{
			session->mapClass<widget_record>("widget");
		}
		return session;
	}

	std::vector<db::migrator::migration> add_extra_column()
	{
		std::vector<db::migrator::migration> migrations;
		migrations.push_back(db::migrator::sql_migration(2, "add extra", "ALTER TABLE widget ADD COLUMN extra TEXT"));
		return migrations;
	}
} // namespace

TEST_CASE("current_version is 0 for an unstamped domain")
{
	const auto session = in_memory_session();
	REQUIRE(db::migrator::current_version(*session, "content") == 0);
}

TEST_CASE("a brand-new database gets its schema from createTables and SKIPS the deltas")
{
	// This is the engine's central design decision, and the one most likely to
	// be misread: a fresh database already contains everything the deltas would
	// add, because createTables() builds from the current persist() structs. So
	// run() stamps straight to the latest version and applies nothing.
	const auto session = in_memory_session();

	db::migrator::run(*session, "content", add_extra_column());

	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	Wt::Dbo::Transaction t{*session};
	// Probe for column existence with a SELECT rather than an INSERT: Wt::Dbo
	// adds its own NOT NULL `version` column to every mapped class for
	// optimistic locking, so a raw INSERT that omits it fails for reasons that
	// have nothing to do with what this test is asking.
	//
	// The mapped column exists...
	REQUIRE_NOTHROW(session->query<int>("select count(label) from widget").resultValue());
	// ...but the delta's column does NOT, because the delta was skipped.
	// widget_record has no `extra` field, so createTables() never made one.
	REQUIRE_THROWS(session->query<int>("select count(extra) from widget").resultValue());
}

TEST_CASE("an existing untracked database is assumed to be at baseline, then deltas apply")
{
	// The other branch: tables already exist but were never stamped (a
	// pre-baseline development database). createTables() throws, the engine
	// assumes baseline, and every delta above baseline runs.
	const auto session = in_memory_session();

	{
		Wt::Dbo::Transaction t{*session};
		session->createTables();
	}

	db::migrator::run(*session, "content", add_extra_column());

	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	Wt::Dbo::Transaction t{*session};
	// This time the delta DID run, so the column is there.
	REQUIRE_NOTHROW(session->query<int>("select count(extra) from widget").resultValue());
}

TEST_CASE("deltas apply in version order, and only those above the current version")
{
	const auto session = in_memory_session();

	{
		Wt::Dbo::Transaction t{*session};
		session->createTables();
	}

	// Stamps baseline, then applies v2.
	db::migrator::run(*session, "content", add_extra_column());
	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	// Now a v3 appears. Only v3 should run — re-running v2 would throw
	// "duplicate column name: extra".
	auto migrations = add_extra_column();
	migrations.push_back(
	  db::migrator::sql_migration(3, "add another", "ALTER TABLE widget ADD COLUMN another TEXT"));

	REQUIRE_NOTHROW(db::migrator::run(*session, "content", migrations));
	REQUIRE(db::migrator::current_version(*session, "content") == 3);

	Wt::Dbo::Transaction t{*session};
	REQUIRE_NOTHROW(session->query<int>("select count(extra) from widget").resultValue());
	REQUIRE_NOTHROW(session->query<int>("select count(another) from widget").resultValue());
}

TEST_CASE("run is idempotent — re-running applies nothing")
{
	const auto session = in_memory_session();

	{
		Wt::Dbo::Transaction t{*session};
		session->createTables();
	}

	db::migrator::run(*session, "content", add_extra_column());
	// A second run must not re-execute the ALTER, which would throw.
	REQUIRE_NOTHROW(db::migrator::run(*session, "content", add_extra_column()));
	REQUIRE(db::migrator::current_version(*session, "content") == 2);
}

TEST_CASE("domains track versions independently")
{
	const auto session = in_memory_session();

	db::migrator::run(*session, "content", add_extra_column());

	REQUIRE(db::migrator::current_version(*session, "content") == 2);
	REQUIRE(db::migrator::current_version(*session, "media") == 0);
}

TEST_CASE("an empty migration list stamps the baseline")
{
	// Every *_db wrapper in this project starts with no deltas, so this is the
	// path they all take on a fresh database.
	const auto session = in_memory_session();

	db::migrator::run(*session, "content", {});

	REQUIRE(db::migrator::current_version(*session, "content") == db::migrator::baseline_version);
}

TEST_CASE("adopting an untracked schema never rewinds a version another connection stored")
{
	// Two connections first-contacting a fresh database both read version 0.
	// The first creates the tables and stamps the latest version; the second's
	// createTables() then fails ("already exists", or "locked"), and its
	// catch used to stamp the BASELINE over the first one's latest — an
	// upsert. Every delta above the baseline then replayed against a current
	// schema, and an unguarded one (auth v2's ALTER ... ADD COLUMN) threw
	// "duplicate column name" on every later connection, forever: nobody
	// could sign in until schema_version was repaired by hand.
	const auto session = in_memory_session();
	db::migrator::run(*session, "content", add_extra_column());
	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	// What the losing connection's catch now does.
	CHECK(db::migrator::adopt_untracked_schema(*session, "content") == 2);
	CHECK(db::migrator::current_version(*session, "content") == 2);
}

TEST_CASE("adopting an untracked schema with nothing stored stamps the baseline")
{
	// The case the catch exists for: tables from before the migration system,
	// and no row in schema_version at all.
	const auto session = in_memory_session();
	CHECK(db::migrator::adopt_untracked_schema(*session, "content") == db::migrator::baseline_version);
	CHECK(db::migrator::current_version(*session, "content") == db::migrator::baseline_version);
}

namespace
{
	// Counts real, top-level SQLite commits. A Wt::Dbo::Transaction opened
	// while another is open nests, and its commit() never reaches here.
	class counting_sqlite3 final: public Wt::Dbo::backend::Sqlite3
	{
	public:
		using Wt::Dbo::backend::Sqlite3::Sqlite3;

		void commitTransaction() override
		{
			++commit_count;
			Wt::Dbo::backend::Sqlite3::commitTransaction();
		}

		int commit_count = 0;
	};

	std::vector<db::migrator::migration> add_probe_table()
	{
		return {db::migrator::sql_migration(db::migrator::baseline_version + 1, "probe delta",
		                                    "CREATE TABLE probe_delta (id integer primary key)")};
	}
} // namespace

TEST_CASE("a stamp stuck behind its already-created tables recovers instead of throwing")
{
	// The state an interrupted migration could leave: the delta's tables
	// present, the stamp still at the version before it. Re-running the
	// delta's CREATE TABLE throws "already exists", which run() takes as
	// the delta having landed.
	const auto session = in_memory_session();
	db::migrator::run(*session, "content", {});
	db::migrator::run(*session, "content", add_probe_table());
	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	{
		Wt::Dbo::Transaction t{*session};
		session->execute("UPDATE schema_version SET version = 1 WHERE domain = 'content'");
	}

	REQUIRE_NOTHROW(db::migrator::run(*session, "content", add_probe_table()));
	CHECK(db::migrator::current_version(*session, "content") == 2);
}

TEST_CASE("a failure other than 'already exists' is not taken as the delta having landed")
{
	const auto session = in_memory_session();
	db::migrator::run(*session, "content", {});
	const auto broken = std::vector<db::migrator::migration>{
	  db::migrator::sql_migration(2, "broken", "ALTER TABLE no_such_table ADD COLUMN x TEXT")};
	CHECK_THROWS(db::migrator::run(*session, "content", broken));
	CHECK(db::migrator::current_version(*session, "content") == db::migrator::baseline_version);
}

TEST_CASE("a migration's delta and its version stamp commit as a single transaction")
{
	// With stamp() called while the delta's own transaction is open, its
	// transaction nests, so one delta is ONE top-level commit covering both
	// the DDL and the stamp. Stamped after the commit instead, it would be
	// a second, and a crash between the two would leave the tables present
	// and the stamp behind.
	auto  conn = std::make_unique<counting_sqlite3>(":memory:");
	auto* raw  = conn.get();

	Wt::Dbo::Session s;
	s.setConnection(std::move(conn));

	// Stamped at baseline by hand, so run()'s brand-new-database path
	// (createTables() and its stamp) does not add commits of its own.
	{
		Wt::Dbo::Transaction t{s};
		s.execute("CREATE TABLE IF NOT EXISTS schema_version ("
		          "domain text primary key, version integer not null)");
		s.execute("INSERT INTO schema_version (domain, version) VALUES (?, ?)")
		  .bind(std::string{"probe"})
		  .bind(db::migrator::baseline_version);
		t.commit();
	}

	const int before = raw->commit_count;
	db::migrator::run(s, "probe", add_probe_table());
	const int after = raw->commit_count;

	REQUIRE(db::migrator::current_version(s, "probe") == db::migrator::baseline_version + 1);

	// ensure_version_table(), read_version() and the upgrade backup's
	// look at which file the session holds (none, in memory) commit once
	// each per run(); the delta and its stamp are the fourth.
	CHECK(after - before == 4);
}

TEST_CASE("a stored version above the newest migration is refused, naming the domain and both versions")
{
	// A database from an older development build may be stamped past what
	// this build's list reaches (the ladders that build had were removed).
	// Run under the new numbering it would skip real migrations for good.
	const auto session = in_memory_session();
	db::migrator::run(*session, "content", add_extra_column());
	REQUIRE(db::migrator::current_version(*session, "content") == 2);

	try
	{
		db::migrator::run(*session, "content", {});
		FAIL("run accepted a stored version above the newest migration");
	}
	catch(const std::runtime_error& e)
	{
		const std::string what = e.what();
		CHECK(what.find("'content'") != std::string::npos);
		CHECK(what.find("version 2") != std::string::npos);
		CHECK(what.find("version 1") != std::string::npos);
		// A rollback after a migration: the operator is sent to the backup,
		// never told to throw the database away.
		CHECK(what.find("newer release") != std::string::npos);
		CHECK(what.find("restore the backup") != std::string::npos);
		CHECK(what.find("aside") == std::string::npos);
	}
	// Nothing was rewritten.
	CHECK(db::migrator::current_version(*session, "content") == 2);
}
