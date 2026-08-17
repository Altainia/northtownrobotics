#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "db/migrator.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("a fresh database is stamped at the tasks baseline")
{
	temp_db        file{"tasks-baseline"};
	tasks::task_db db{file.path()};

	CHECK(db.schema_version() == db::migrator::baseline_version);
}

TEST_CASE("a created task is readable back with its fields intact")
{
	temp_db        file{"tasks-create"};
	tasks::task_db db{file.path()};

	auto fields        = minimal_task("Mount the chassis");
	fields.description = "Use the **4-40** screws.";
	fields.status      = tasks::status::in_progress;

	const auto id = db.create_task(fields, /*actor_id=*/7);
	REQUIRE(id > 0);

	const auto found = db.find_task(id);
	REQUIRE(found.has_value());
	CHECK(found->title == "Mount the chassis");
	CHECK(found->description == "Use the **4-40** screws.");
	CHECK(found->task_status == tasks::status::in_progress);
	CHECK_FALSE(found->is_archived);
}

TEST_CASE("an unknown id reads back as nullopt rather than a default task")
{
	temp_db        file{"tasks-missing"};
	tasks::task_db db{file.path()};

	CHECK_FALSE(db.find_task(4242).has_value());
}

TEST_CASE("archived tasks are excluded unless asked for")
{
	temp_db        file{"tasks-archived"};
	tasks::task_db db{file.path()};

	const auto live     = db.create_task(minimal_task("Live"), 1);
	const auto archived = db.create_task(minimal_task("Archived"), 1);
	REQUIRE(db.set_archived(archived, true, 1));

	CHECK(db.list_tasks(/*include_archived=*/false).size() == 1);
	CHECK(db.list_tasks(/*include_archived=*/false).front().id == live);
	CHECK(db.list_tasks(/*include_archived=*/true).size() == 2);

	// list_tasks's exclusion is driven by the SQL WHERE clause alone; this
	// checks the OTHER path an is_archived value reaches a caller through —
	// entry_from_locked's mapping onto task_entry — so a bug confined to that
	// mapping (a field mis-set on every row regardless of the database) does
	// not hide behind the query-level filtering above.
	const auto archived_entry = db.find_task(archived);
	REQUIRE(archived_entry.has_value());
	CHECK(archived_entry->is_archived);
}

TEST_CASE("a task row with an unparseable status still reads back, defaulting to todo")
{
	// This project's database is inspected and hand-edited directly in lieu
	// of an admin UI (docs/known-issues.md), so a status_name that is not one
	// of the four known values is a real possibility on a real row, not a
	// hypothetical — the same premise test_user_db.cpp's corrupted-hash case
	// documents for password_hash.
	temp_db file{"tasks-corrupt-status"};

	long long id = 0;
	{
		tasks::task_db db{file.path()};
		id = db.create_task(minimal_task("Corrupted"), 1);
		REQUIRE(id > 0);
	}

	// A second, independent session touching the same file: the corruption
	// is written directly against the table, the way a hand-edit would be,
	// never through task_db's own write paths.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		session.mapClass<tasks::task_record>("task");

		Wt::Dbo::Transaction t{session};
		auto                 row = session.find<tasks::task_record>().where("id = ?").bind(id).resultValue();
		REQUIRE(row);
		row.modify()->status_name = "not-a-real-status";
		t.commit();
	}

	tasks::task_db db{file.path()};
	const auto     found = db.find_task(id);
	REQUIRE(found.has_value());
	CHECK(found->task_status == tasks::status::todo);
}

TEST_CASE("status round-trips through its string form")
{
	for(const auto s: tasks::all_statuses)
	{
		CHECK(tasks::status_from_string(tasks::to_string(s)) == s);
	}
	CHECK_FALSE(tasks::status_from_string("not-a-status").has_value());
}
