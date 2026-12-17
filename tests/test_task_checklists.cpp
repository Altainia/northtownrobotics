// test_task_checklists — a task's checklists in the tasks domain: the version
// 3 migration (task_checklist and task_checklist_item) and the reads.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "tasks/task_db.hpp"
#include "task_migration_fixture.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	constexpr const char* checklist_tables = "select count(*) from sqlite_master where type = 'table' and name in "
	                                         "('task_checklist', 'task_checklist_item')";
} // namespace

TEST_CASE("checklists: a version 2 tasks database is migrated to 3, backed up first", "[task_checklists]")
{
	const auto fresh_dir = make_dir("task-checklists-migration-fresh");
	const auto fresh     = (fresh_dir / "northtown.db").string();
	open_on_own_thread(fresh);
	REQUIRE(tasks_version(fresh) == 3);
	REQUIRE(raw_int(fresh, checklist_tables) == 2);

	// The same database as the live site holds it: at version 2 with a task.
	const auto old_dir = make_dir("task-checklists-migration-old");
	const auto old     = (old_dir / "northtown.db").string();
	open_on_own_thread(old);
	raw_exec(old,
	         {"drop table task_checklist", "drop table task_checklist_item",
	          "update schema_version set version = 2 where domain = 'tasks'",
	          "insert into task (version, status, title, description, type_id, start_date, end_date, "
	          "sort_order, is_archived, created_at) values (0, 'todo', 'kept', '', 0, null, null, 0, 0, null)"});
	REQUIRE(tasks_version(old) == 2);
	REQUIRE(raw_int(old, checklist_tables) == 0);
	REQUIRE_FALSE(std::filesystem::exists(old_dir / "backups"));

	{
		tasks::task_db migrated{old};
		CHECK(tasks_version(old) == 3);
		CHECK(raw_int(old, checklist_tables) == 2);
		CHECK(columns(old, "task_checklist") == columns(fresh, "task_checklist"));
		CHECK(columns(old, "task_checklist_item") == columns(fresh, "task_checklist_item"));
		const auto kept = migrated.list_tasks(false);
		REQUIRE(kept.size() == 1);
		CHECK(kept.front().title == "kept");
		CHECK(migrated.checklists_for(kept.front().id).empty());
	}

	std::vector<std::filesystem::path> backups;
	for(const auto& entry: std::filesystem::directory_iterator{old_dir / "backups"})
	{
		backups.push_back(entry.path());
	}
	REQUIRE(backups.size() == 1);
	CHECK(backups.front().filename().string().find("-before-tasks-v2-to-v3.db") != std::string::npos);
	CHECK(tasks_version(backups.front().string()) == 2);
	CHECK(raw_int(backups.front().string(), checklist_tables) == 0);

	CHECK_FALSE(std::filesystem::exists(fresh_dir / "backups"));
}

TEST_CASE("checklists: version 3 finds the tables already there and only stamps", "[task_checklists]")
{
	const auto dir  = make_dir("task-checklists-migration-present");
	const auto path = (dir / "northtown.db").string();
	open_on_own_thread(path);
	raw_exec(path, {"update schema_version set version = 2 where domain = 'tasks'"});
	{
		tasks::task_db opened{path};
		CHECK(tasks_version(path) == 3);
		CHECK(raw_int(path, checklist_tables) == 2);
	}
}

TEST_CASE("checklists: reads are empty for a task with none", "[task_checklists]")
{
	temp_db         file{"task-checklists-empty"};
	tasks::task_db  db{file.path()};
	const long long id = db.create_task(minimal_task("Wire the arm"), 3);
	CHECK(db.checklists_for(id).empty());
	CHECK(db.checklist_totals().empty());
	CHECK(db.checklist_text().empty());
}

TEST_CASE("checklists: totals and text count only items of a checklist of their own task", "[task_checklists]")
{
	const auto      dir  = make_dir("task-checklists-orphans");
	const auto      path = (dir / "northtown.db").string();
	tasks::task_db  db{path};
	const long long a    = db.create_task(minimal_task("A"), 3);
	const long long b    = db.create_task(minimal_task("B"), 3);
	const auto      ta   = std::to_string(a);
	const auto      tb   = std::to_string(b);
	const auto      item = [](const std::string& checklist, const std::string& task, const std::string& text,
                       int checked) {
    return "insert into task_checklist_item (version, checklist_id, task_id, text, sort_order, is_checked, "
		            "checked_by, checked_at) values (0, " +
           checklist + ", " + task + ", '" + text + "', 0, " + std::to_string(checked) + ", 0, null)";
	};
	raw_exec(
	  path,
	  {"insert into task_checklist (id, version, task_id, name, sort_order) values (1, 0, " + ta + ", 'Parts', 0)",
	   // A checklist whose task row is gone.
	   "insert into task_checklist (id, version, task_id, name, sort_order) values (2, 0, 999, 'Lost', 0)",
	   item("1", ta, "kept", 1), item("1", ta, "also kept", 0),
	   // Its checklist deleted.
	   item("99", ta, "orphan", 1),
	   // Its checklist is task A's, but it claims task B.
	   item("1", tb, "mismatched", 1)});

	const auto drawn = db.checklists_for(a);
	REQUIRE(drawn.size() == 1);
	REQUIRE(drawn.front().items.size() == 2);
	CHECK(db.checklists_for(b).empty());

	const auto totals = db.checklist_totals();
	CHECK(totals == std::map<long long, tasks::checklist_total>{
	                  {a, {drawn.front().done(), static_cast<int>(drawn.front().items.size())}}});
	CHECK(db.checklist_text() == std::map<long long, std::string>{{a, "Parts\nkept\nalso kept"}});
}
