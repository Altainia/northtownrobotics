#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>
#include <set>
#include <string>

#include "db/migrator.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

// The tasks schema a fresh database gets: every table from createTables(),
// over the records task_db maps, and the indexes its constructor builds.
namespace
{
	// "name type notnull" for each column, as SQLite reports them.
	std::set<std::string> columns_of(const std::string& path, const std::string& table)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction  t{s};
		std::set<std::string> out;
		for(const auto& row: s.query<std::string>("select name || ' ' || type || ' ' || \"notnull\" "
		                                          "from pragma_table_info('" +
		                                          table + "')")
		                       .resultList())
		{
			out.insert(row);
		}
		return out;
	}

	bool exists(const std::string& path, const std::string& type, const std::string& name)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		return s.query<int>("select count(*) from sqlite_master where type = ? and name = ?")
		         .bind(type)
		         .bind(name)
		         .resultValue() == 1;
	}
} // namespace

TEST_CASE("a fresh tasks database is stamped at its newest version")
{
	temp_db        file{"task-schema-stamp"};
	tasks::task_db store{file.path()};
	CHECK(store.schema_version() == tasks::tasks_schema_version);
}

TEST_CASE("a fresh tasks database has every task table")
{
	temp_db file{"task-schema-tables"};
	{
		tasks::task_db store{file.path()};
	}
	for(const char* table:
	    {"task", "task_type", "task_assignee", "task_event", "task_field_change", "task_settings",
	     "task_settings_event", "task_comment", "task_comment_event", "task_watch", "task_mention",
	     "task_user_prefs", "task_attachment", "task_blocker", "task_notification", "task_review",
	     "task_review_settings", "task_checklist", "task_checklist_item"})
	{
		INFO(table);
		CHECK(exists(file.path(), "table", table));
	}
	CHECK_FALSE(exists(file.path(), "table", "task_read_mark"));
}

TEST_CASE("a fresh tasks database has the columns later features added")
{
	temp_db file{"task-schema-columns"};
	{
		tasks::task_db store{file.path()};
		CHECK(store.settings().max_attachment_mb == 40);
	}
	const auto prefs = columns_of(file.path(), "task_user_prefs");
	CHECK(prefs.contains("digest_at_minutes integer 1"));
	CHECK(prefs.contains("show_read_notifications boolean 1"));
	CHECK(columns_of(file.path(), "task_settings").contains("max_attachment_mb integer 1"));

	// bigint: Wt::Dbo maps a `long long` to BIGINT, as on task_assignee.
	const auto blocker = columns_of(file.path(), "task_blocker");
	CHECK(blocker.contains("blocked_task_id bigint 1"));
	CHECK(blocker.contains("blocker_task_id bigint 1"));

	const auto notification = columns_of(file.path(), "task_notification");
	for(const char* column: {"user_id bigint 1", "task_id bigint 1", "actor_id bigint 1", "kind text 1",
	                         "event_id bigint 1", "comment_id bigint 1", "created_at text 0", "read_at text 0"})
	{
		INFO(column);
		CHECK(notification.contains(column));
	}
}

TEST_CASE("a fresh tasks database has the checklist columns")
{
	temp_db file{"task-schema-checklists"};
	{
		tasks::task_db store{file.path()};
	}
	const auto checklist = columns_of(file.path(), "task_checklist");
	for(const char* column: {"task_id bigint 1", "name text 1", "sort_order integer 1"})
	{
		INFO(column);
		CHECK(checklist.contains(column));
	}
	const auto item = columns_of(file.path(), "task_checklist_item");
	for(const char* column: {"checklist_id bigint 1", "task_id bigint 1", "text text 1", "sort_order integer 1",
	                         "is_checked boolean 1", "checked_by bigint 1", "checked_at text 0"})
	{
		INFO(column);
		CHECK(item.contains(column));
	}
}

TEST_CASE("a fresh tasks database has the constructor's indexes, and a reopen keeps them")
{
	temp_db file{"task-schema-indexes"};
	{
		tasks::task_db store{file.path()};
	}
	REQUIRE_NOTHROW([&] { tasks::task_db again{file.path()}; }());
	for(const char* index:
	    {"idx_task_watch_user_task", "idx_task_user_prefs_user", "idx_task_event_task_id",
	     "idx_task_comment_task_id", "idx_task_blocker_pair", "idx_task_blocker_blocker",
	     "idx_task_notification_source", "idx_task_notification_user_task", "idx_task_checklist_task",
	     "idx_task_checklist_item_checklist", "idx_task_checklist_item_task"})
	{
		INFO(index);
		CHECK(exists(file.path(), "index", index));
	}
}

TEST_CASE("tasks_schema_version is the last tasks migration's version")
{
	// The version a fresh database is stamped at is the last migration's; the constant is
	// raised by hand beside the list, so the two are held together here.
	const auto migrations = tasks::task_migrations();
	REQUIRE_FALSE(migrations.empty());
	CHECK(migrations.back().version == tasks::tasks_schema_version);
}
