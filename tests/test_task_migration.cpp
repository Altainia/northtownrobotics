#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <map>
#include <string>

#include "db/migrator.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	// Every table AND index this connection holds, "type:name" -> creation
	// SQL, exactly as SQLite recorded it. Keying on type as well as name, and
	// dropping the `type = 'table'` filter, is what lets this catch an index
	// added to the migration but not the fresh path (or vice versa): keying
	// on name alone, two databases with the same 15 tables and differing
	// indexes would still compare equal. `sql is not null` excludes SQLite's
	// implicit per-table autoindexes, which have no DDL text to compare.
	std::map<std::string, std::string> schema_of(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		std::map<std::string, std::string> out;
		auto rows = s.query<std::tuple<std::string, std::string>>(
		               "select type || ':' || name, sql from sqlite_master where sql is not null "
		               "and name not like 'sqlite_%'")
		              .resultList();
		for(const auto& row: rows)
		{
			out[std::get<0>(row)] = std::get<1>(row);
		}
		t.commit();
		return out;
	}

	// A database as it stood at the end of Part A: the seven Part A tables,
	// stamped at the baseline, and nothing else. This is production.
	void build_part_a_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<tasks::task_record>("task");
		s.mapClass<tasks::task_type_record>("task_type");
		s.mapClass<tasks::task_assignee_record>("task_assignee");
		s.mapClass<tasks::task_event_record>("task_event");
		s.mapClass<tasks::task_field_change_record>("task_field_change");
		s.mapClass<tasks::task_settings_record>("task_settings");
		s.mapClass<tasks::task_settings_event_record>("task_settings_event");
		// Exactly what Part A's task_db did: empty migration list, so a
		// fresh file is created and stamped at the baseline.
		db::migrator::run(s, "tasks", {});
	}
} // namespace

TEST_CASE("a Part A database gains Part B's tables", "[migration]")
{
	temp_db file{"tasks-migrate-upgrade"};
	build_part_a_database(file.path());

	REQUIRE(schema_of(file.path()).count("table:task_comment") == 0);

	// Opening a Part B task_db must migrate it.
	{
		tasks::task_db db{file.path()};
		CHECK(db.schema_version() == 2);
	}

	const auto after = schema_of(file.path());
	for(const auto* name: {"task_comment", "task_comment_event", "task_read_mark",
	                       "task_watch", "task_mention", "task_user_prefs",
	                       "task_attachment"})
	{
		INFO("missing table: " << name);
		CHECK(after.count(std::string{"table:"} + name) == 1);
	}
}

TEST_CASE("a migrated database and a fresh one have identical schemas", "[migration]")
{
	// THE test in this task. A fresh database gets its schema from
	// createTables(); an upgraded one gets it from the migration's generated
	// SQL. If the two ever disagree, a query behaves differently on one
	// deployment than the other and nothing else would notice.
	temp_db upgraded{"tasks-migrate-upgraded"};
	temp_db fresh{"tasks-migrate-fresh"};

	build_part_a_database(upgraded.path());
	{
		tasks::task_db db{upgraded.path()};
		REQUIRE(db.schema_version() == 2);
	}
	{
		tasks::task_db db{fresh.path()};
		REQUIRE(db.schema_version() == 2);
	}

	const auto a = schema_of(upgraded.path());
	const auto b = schema_of(fresh.path());

	REQUIRE(a.size() == b.size());
	for(const auto& [name, sql]: b)
	{
		INFO("table: " << name);
		REQUIRE(a.count(name) == 1);
		CHECK(a.at(name) == sql);
	}
}

TEST_CASE("migrating twice is a no-op", "[migration]")
{
	temp_db file{"tasks-migrate-twice"};
	build_part_a_database(file.path());
	{
		tasks::task_db db{file.path()};
		REQUIRE(db.schema_version() == 2);
	}
	// Reopening must not attempt the CREATE TABLEs again — they would throw
	// "table already exists" and take the whole constructor with them.
	REQUIRE_NOTHROW([&] { tasks::task_db db{file.path()}; }());
}

TEST_CASE("a stamp stuck behind its already-created tables recovers instead of throwing", "[migration]")
{
	// Reproduces the state an interrupted migration used to leave behind:
	// db::migrator::run used to stamp schema_version in a transaction
	// SEPARATE from the one that created the migration's tables, so a crash
	// between the two commits left the tables fully present (that create
	// transaction is atomic on its own) but the stamp still at the OLD
	// version. The next start re-ran the migration's CREATE TABLE
	// statements against tables that already existed and threw out of
	// task_db's constructor -- forever, since nothing about that state is
	// self-healing without this fix.
	temp_db file{"tasks-migrate-stamp-behind"};
	build_part_a_database(file.path());
	{
		tasks::task_db db{file.path()};
		REQUIRE(db.schema_version() == 2);
	}

	// Force the database back into that state by hand: tables all present,
	// stamp rolled back to the pre-migration version.
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{s};
		s.execute("UPDATE schema_version SET version = 1 WHERE domain = 'tasks'");
		t.commit();
	}

	// Reopening must recover -- not re-throw "table already exists" -- and
	// land back on the correct version.
	tasks::task_db db{file.path()};
	CHECK(db.schema_version() == 2);
}
