#include <catch2/catch_test_macros.hpp>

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

TEST_CASE("status round-trips through its string form")
{
	for(const auto s: tasks::all_statuses)
	{
		CHECK(tasks::status_from_string(tasks::to_string(s)) == s);
	}
	CHECK_FALSE(tasks::status_from_string("not-a-status").has_value());
}
