#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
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
		migrations.push_back(
		  db::migrator::sql_migration(2, "add extra", "ALTER TABLE widget ADD COLUMN extra TEXT"));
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
