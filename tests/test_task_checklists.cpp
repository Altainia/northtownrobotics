// test_task_checklists — a task's checklists in the tasks domain: the version
// 3 migration (task_checklist and task_checklist_item), the reads and the writes.
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <filesystem>
#include <latch>
#include <map>
#include <string>
#include <thread>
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

namespace
{
	constexpr long long actor = 7;

	struct checklist_fixture
	{
		temp_db        db{"task-checklists-writes"};
		tasks::task_db store{db.path()};
		long long      task{store.create_task(minimal_task("Wire the arm"), actor)};

		long long checklist(const std::string& name) { return store.add_checklist(task, name, actor).value(); }

		std::vector<long long> items(long long checklist_id, const std::vector<std::string>& lines)
		{
			return store.add_items(checklist_id, lines).value();
		}

		std::vector<std::string> names() { return names_on(task); }

		std::vector<std::string> names_on(long long task_id)
		{
			std::vector<std::string> out;
			for(const auto& c: store.checklists_for(task_id))
			{
				out.push_back(c.name);
			}
			return out;
		}

		// The item texts of the task's checklist `checklist_id`.
		std::vector<std::string> texts(long long checklist_id) { return texts_on(task, checklist_id); }

		std::vector<std::string> texts_on(long long task_id, long long checklist_id)
		{
			std::vector<std::string> out;
			for(const auto& c: store.checklists_for(task_id))
			{
				if(c.id == checklist_id)
				{
					for(const auto& i: c.items)
					{
						out.push_back(i.text);
					}
				}
			}
			return out;
		}

		std::vector<long long> item_ids(long long checklist_id)
		{
			std::vector<long long> out;
			for(const auto& c: store.checklists_for(task))
			{
				if(c.id == checklist_id)
				{
					for(const auto& i: c.items)
					{
						out.push_back(i.id);
					}
				}
			}
			return out;
		}

		tasks::checklist_item_entry item(long long item_id)
		{
			for(const auto& c: store.checklists_for(task))
			{
				for(const auto& i: c.items)
				{
					if(i.id == item_id)
					{
						return i;
					}
				}
			}
			FAIL("no item " << item_id);
			return {};
		}

		int version() { return store.find_task(task)->version; }
	};

	bool same_changes(const std::vector<tasks::field_change_entry>& got,
	                  const std::vector<tasks::field_change_entry>& want)
	{
		if(got.size() != want.size())
		{
			return false;
		}
		for(std::size_t i = 0; i < got.size(); ++i)
		{
			if(got[i].field_name != want[i].field_name || got[i].old_value != want[i].old_value ||
			   got[i].new_value != want[i].new_value)
			{
				return false;
			}
		}
		return true;
	}
} // namespace

TEST_CASE("checklists: added in order, named, with an added event that notifies nobody", "[task_checklists]")
{
	checklist_fixture fx;
	fx.store.set_watching(8, fx.task, true);
	const int  version  = fx.version();
	const auto revision = fx.store.board_revision();

	const auto shopping = fx.store.add_checklist(fx.task, "Shopping", actor);
	REQUIRE(shopping.has_value());
	CHECK(fx.store.board_revision() > revision);
	REQUIRE(fx.store.add_checklist(fx.task, "  Tools ", actor).has_value());

	CHECK(fx.names() == std::vector<std::string>{"Shopping", "Tools"});
	CHECK(fx.store.checklists_for(fx.task).front().id == *shopping);

	const auto events = fx.store.events_for(fx.task);
	REQUIRE(events.size() >= 2);
	const auto& first  = events[events.size() - 2];
	const auto& second = events.back();
	CHECK(first.event_type == "checklist_added");
	CHECK(first.actor_id == actor);
	CHECK(same_changes(first.changes, {{"checklist", "", "Shopping"}}));
	CHECK(second.event_type == "checklist_added");
	CHECK(same_changes(second.changes, {{"checklist", "", "Tools"}}));

	CHECK(fx.store.unread_count(8) == 0);
	CHECK(fx.version() == version);
}

TEST_CASE("checklists: name rules and the limit of 20", "[task_checklists]")
{
	checklist_fixture fx;
	CHECK(fx.store.add_checklist(fx.task, "  ", actor).error() == tasks::checklist_error::blank_name);
	CHECK(fx.store.add_checklist(fx.task, std::string(81, 'n'), actor).error() ==
	      tasks::checklist_error::name_too_long);
	for(int i = 0; i < 20; ++i)
	{
		REQUIRE(fx.store.add_checklist(fx.task, "List " + std::to_string(i), actor).has_value());
	}
	CHECK(fx.store.add_checklist(fx.task, "One more", actor).error() == tasks::checklist_error::too_many_checklists);
	CHECK(fx.store.checklists_for(fx.task).size() == 20);
}

TEST_CASE("checklists: rename refuses a stale name and writes nothing for the same name", "[task_checklists]")
{
	checklist_fixture fx;
	fx.store.set_watching(8, fx.task, true);
	const auto id = fx.checklist("Old");
	REQUIRE(fx.store.rename_checklist(id, "Old", "Spares", actor).has_value());
	CHECK(fx.names() == std::vector<std::string>{"Spares"});
	{
		const auto events = fx.store.events_for(fx.task);
		CHECK(events.back().event_type == "checklist_renamed");
		CHECK(same_changes(events.back().changes, {{"checklist", "Old", "Spares"}}));
	}

	CHECK(fx.store.rename_checklist(id, "Old", "New", actor).error() == tasks::checklist_error::stale);
	CHECK(fx.names() == std::vector<std::string>{"Spares"});

	const auto count    = fx.store.events_for(fx.task).size();
	const auto revision = fx.store.board_revision();
	CHECK(fx.store.rename_checklist(id, "Spares", " Spares ", actor).has_value());
	CHECK(fx.store.events_for(fx.task).size() == count);
	CHECK(fx.store.board_revision() == revision);

	CHECK(fx.store.rename_checklist(id, "Spares", " ", actor).error() == tasks::checklist_error::blank_name);
	CHECK(fx.store.rename_checklist(id + 100, "Spares", "X", actor).error() == tasks::checklist_error::stale);
	CHECK(fx.store.unread_count(8) == 0);
}

TEST_CASE("checklists: delete takes its items and records the count", "[task_checklists]")
{
	checklist_fixture fx;
	fx.store.set_watching(8, fx.task, true);
	const auto shopping = fx.checklist("Shopping");
	fx.items(shopping, {"a", "b", "c"});
	const int version = fx.version();

	const auto deleted = fx.store.delete_checklist(shopping, "Shopping", 3, actor);
	REQUIRE(deleted.has_value());
	CHECK(*deleted == 3);
	CHECK(fx.store.checklists_for(fx.task).empty());
	CHECK(raw_int(fx.db.path(), "select count(*) from task_checklist_item") == 0);
	CHECK(fx.store.checklist_totals().empty());
	CHECK(fx.store.checklist_text().empty());
	const auto events = fx.store.events_for(fx.task);
	CHECK(events.back().event_type == "checklist_deleted");
	CHECK(same_changes(events.back().changes, {{"checklist", "Shopping", ""}, {"items", "3", ""}}));
	CHECK(fx.version() == version);

	CHECK(fx.store.delete_checklist(shopping, "Shopping", 3, actor).error() == tasks::checklist_error::stale);
	CHECK(fx.store.unread_count(8) == 0);
}

TEST_CASE("checklists: a delete of a checklist renamed or changed since it was asked about is stale",
          "[task_checklists]")
{
	checklist_fixture fx;
	const auto        shopping = fx.checklist("Shopping");
	fx.items(shopping, {"a", "b"});

	// Renamed elsewhere.
	REQUIRE(fx.store.rename_checklist(shopping, "Shopping", "Groceries", actor).has_value());
	CHECK(fx.store.delete_checklist(shopping, "Shopping", 2, actor).error() == tasks::checklist_error::stale);
	// Items added elsewhere.
	fx.items(shopping, {"c"});
	CHECK(fx.store.delete_checklist(shopping, "Groceries", 2, actor).error() == tasks::checklist_error::stale);
	CHECK(fx.store.checklists_for(fx.task).size() == 1);
	CHECK(fx.store.events_for(fx.task).back().event_type != "checklist_deleted");

	REQUIRE(fx.store.delete_checklist(shopping, "Groceries", 3, actor).has_value());
	CHECK(fx.store.checklists_for(fx.task).empty());
}

TEST_CASE("checklists: after a delete the totals and the drawn lists agree", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        tools    = fx.checklist("Tools");
	const auto        shopping = fx.checklist("Shopping");
	const auto        kept     = fx.items(tools, {"saw", "file"});
	fx.items(shopping, {"a", "b", "c"});
	REQUIRE(fx.store.set_ticked(kept.front(), true, actor).has_value());
	REQUIRE(fx.store.delete_checklist(shopping, "Shopping", 3, actor).has_value());

	const auto drawn = fx.store.checklists_for(fx.task);
	REQUIRE(drawn.size() == 1);
	int done  = 0;
	int total = 0;
	for(const auto& c: drawn)
	{
		done += c.done();
		total += static_cast<int>(c.items.size());
	}
	CHECK(fx.store.checklist_totals() == std::map<long long, tasks::checklist_total>{{fx.task, {done, total}}});
	CHECK(fx.store.checklist_totals().at(fx.task) == tasks::checklist_total{1, 2});
	CHECK(fx.store.checklist_text().at(fx.task) == "Tools\nsaw\nfile");
}

TEST_CASE("checklists: items are added in order, a paste all or nothing", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        cl  = fx.checklist("Shopping");
	const auto        ids = fx.store.add_items(cl, {"Zip ties", " AA batteries "});
	REQUIRE(ids.has_value());
	CHECK(ids->size() == 2);
	CHECK(fx.item_ids(cl) == *ids);
	CHECK(fx.texts(cl) == std::vector<std::string>{"Zip ties", "AA batteries"});

	CHECK(fx.store.add_items(cl, {"ok", std::string(201, 'x')}).error() == tasks::checklist_error::item_too_long);
	CHECK(fx.texts(cl).size() == 2);
	CHECK(fx.store.add_items(cl, {}).error() == tasks::checklist_error::blank_item);
	CHECK(fx.store.add_items(cl, {"ok", " "}).error() == tasks::checklist_error::blank_item);

	std::vector<std::string> more;
	for(int i = 0; i < 197; ++i)
	{
		more.push_back("item " + std::to_string(i));
	}
	REQUIRE(fx.store.add_items(cl, more).has_value());
	REQUIRE(fx.texts(cl).size() == 199);
	CHECK(fx.store.add_items(cl, {"a", "b"}).error() == tasks::checklist_error::too_many_items);
	CHECK(fx.texts(cl).size() == 199);
	CHECK(fx.store.add_items(cl, {"last"}).has_value());
	CHECK(fx.texts(cl).size() == 200);
	CHECK(fx.store.add_items(cl + 100, {"x"}).error() == tasks::checklist_error::stale);
}

TEST_CASE("checklists: an item edited or deleted since it was drawn is refused", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        cl      = fx.checklist("Shopping");
	const auto        item    = fx.items(cl, {"Zip ties"}).front();
	const int         version = fx.version();

	REQUIRE(fx.store.set_ticked(item, true, actor).has_value());
	CHECK(fx.store.edit_item(item, "Zip ties", " Zip ties (100) ").has_value());
	CHECK(fx.texts(cl) == std::vector<std::string>{"Zip ties (100)"});
	CHECK(fx.item(item).checked);
	CHECK(fx.store.edit_item(item, "Zip ties", "Other").error() == tasks::checklist_error::stale);
	CHECK(fx.store.edit_item(item, "Zip ties (100)", " ").error() == tasks::checklist_error::blank_item);
	CHECK(fx.store.delete_item(item, "Zip ties").error() == tasks::checklist_error::stale);
	CHECK(fx.store.delete_item(item, "Zip ties (100)").has_value());
	CHECK(fx.texts(cl).empty());
	CHECK(fx.store.set_ticked(item, true, actor).error() == tasks::checklist_error::stale);
	CHECK(fx.store.edit_item(item, "Zip ties (100)", "Again").error() == tasks::checklist_error::stale);
	CHECK(fx.version() == version);
}

TEST_CASE("checklists: a tick remembers who and when, an untick forgets, a repeat is no write",
          "[task_checklists]")
{
	checklist_fixture fx;
	const auto        cl      = fx.checklist("Shopping");
	const auto        i       = fx.items(cl, {"Zip ties"}).front();
	const int         version = fx.version();
	const auto        events  = fx.store.events_for(fx.task).size();

	REQUIRE(fx.store.set_ticked(i, true, actor).has_value());
	CHECK(fx.item(i).checked);
	CHECK(fx.item(i).checked_by == actor);
	CHECK(fx.item(i).checked_at.isValid());

	const auto revision = fx.store.board_revision();
	CHECK(fx.store.set_ticked(i, true, 9).has_value());
	CHECK(fx.item(i).checked_by == actor);
	CHECK(fx.store.board_revision() == revision);

	REQUIRE(fx.store.set_ticked(i, false, 9).has_value());
	CHECK(fx.store.board_revision() > revision);
	CHECK_FALSE(fx.item(i).checked);
	CHECK(fx.item(i).checked_by == 0);
	CHECK_FALSE(fx.item(i).checked_at.isValid());

	CHECK(fx.store.events_for(fx.task).size() == events);
	CHECK(fx.version() == version);
}

TEST_CASE("checklists: items and checklists move by their neighbours as drawn", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        cl  = fx.checklist("Shopping");
	const auto        ids = fx.items(cl, {"a", "b", "c"});
	const auto        a   = ids[0];
	const auto        b   = ids[1];
	const auto        c   = ids[2];

	REQUIRE(fx.store.move_item(c, 0, {a, b, c}).has_value());
	CHECK(fx.texts(cl) == std::vector<std::string>{"c", "a", "b"});

	fx.items(cl, {"d"});
	REQUIRE(fx.store.move_item(a, 0, {c, a, b}).has_value());
	CHECK(fx.texts(cl) == std::vector<std::string>{"a", "c", "b", "d"});

	REQUIRE(fx.store.delete_item(b, "b").has_value());
	CHECK(fx.store.move_item(a, 2, {a, c, b}).error() == tasks::checklist_error::stale);
	CHECK(fx.texts(cl) == std::vector<std::string>{"a", "c", "d"});

	// An item of another checklist is not one of this list's.
	const auto other = fx.items(fx.checklist("Tools"), {"saw"}).front();
	CHECK(fx.store.move_item(other, 0, {a, other, c}).error() == tasks::checklist_error::stale);

	const auto tools = fx.store.checklists_for(fx.task).back().id;
	const auto spare = fx.checklist("Spares");
	REQUIRE(fx.store.move_checklist(spare, 0, {cl, tools, spare}).has_value());
	CHECK(fx.names() == std::vector<std::string>{"Spares", "Shopping", "Tools"});
	const auto late = fx.checklist("Late");
	REQUIRE(fx.store.move_checklist(cl, 0, {spare, cl, tools}).has_value());
	CHECK(fx.names() == std::vector<std::string>{"Shopping", "Spares", "Tools", "Late"});
	REQUIRE(fx.store.delete_checklist(tools, "Tools", 1, actor).has_value());
	CHECK(fx.store.move_checklist(cl, 2, {cl, spare, tools}).error() == tasks::checklist_error::stale);
	CHECK(fx.names() == std::vector<std::string>{"Shopping", "Spares", "Late"});
	(void)late;
}

TEST_CASE("checklists: drawn by sort order, then id", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        first  = fx.checklist("First");
	const auto        second = fx.checklist("Second");
	const auto        ids    = fx.items(first, {"x", "y", "z"});
	// Ties broken by id; a lower sort_order first whatever its id.
	raw_exec(fx.db.path(), {"update task_checklist set sort_order = 5 where id = " + std::to_string(first),
	                        "update task_checklist set sort_order = 5 where id = " + std::to_string(second),
	                        "update task_checklist_item set sort_order = 1 where id in (" + std::to_string(ids[0]) +
	                          ", " + std::to_string(ids[1]) + ")",
	                        "update task_checklist_item set sort_order = 0 where id = " + std::to_string(ids[2])});
	CHECK(fx.names() == std::vector<std::string>{"First", "Second"});
	CHECK(fx.texts(first) == std::vector<std::string>{"z", "x", "y"});
	raw_exec(fx.db.path(), {"update task_checklist set sort_order = 1 where id = " + std::to_string(second)});
	CHECK(fx.names() == std::vector<std::string>{"Second", "First"});
	CHECK(fx.store.checklist_text().at(fx.task) == "Second\nFirst\nz\nx\ny");
}

TEST_CASE("checklists: apply_ticks writes only the changes it is given", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        cl  = fx.checklist("Shopping");
	const auto        ids = fx.items(cl, {"a", "b", "c"});
	REQUIRE(fx.store.set_ticked(ids[1], true, 9).has_value());

	const auto first = fx.store.apply_ticks(cl, {{ids[0], true}}, actor);
	REQUIRE(first.has_value());
	CHECK(first->applied == 1);
	CHECK(first->gone == 0);
	CHECK(fx.item(ids[0]).checked_by == actor);
	CHECK(fx.item(ids[1]).checked);
	CHECK(fx.item(ids[1]).checked_by == 9);

	REQUIRE(fx.store.delete_item(ids[2], "c").has_value());
	const auto second = fx.store.apply_ticks(cl, {{ids[2], true}, {ids[0], false}}, actor);
	REQUIRE(second.has_value());
	CHECK(second->applied == 1);
	CHECK(second->gone == 1);
	CHECK_FALSE(fx.item(ids[0]).checked);
	CHECK(fx.item(ids[1]).checked);

	// An item of another checklist is gone from this one.
	const auto other = fx.items(fx.checklist("Tools"), {"saw"}).front();
	const auto third = fx.store.apply_ticks(cl, {{other, true}}, actor);
	REQUIRE(third.has_value());
	CHECK(third->applied == 0);
	CHECK(third->gone == 1);
	CHECK_FALSE(fx.item(other).checked);
	CHECK(fx.store.apply_ticks(cl + 100, {{ids[0], true}}, actor).error() == tasks::checklist_error::stale);
}

TEST_CASE("checklists: uncheck all clears every tick, made since included", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        cl  = fx.checklist("Shopping");
	const auto        ids = fx.items(cl, {"a", "b", "c"});
	REQUIRE(fx.store.set_ticked(ids[0], true, actor).has_value());
	REQUIRE(fx.store.set_ticked(ids[2], true, 9).has_value());
	const auto cleared = fx.store.uncheck_all(cl);
	REQUIRE(cleared.has_value());
	CHECK(*cleared == 2);
	for(const auto id: ids)
	{
		CHECK_FALSE(fx.item(id).checked);
		CHECK(fx.item(id).checked_by == 0);
	}
	const auto revision = fx.store.board_revision();
	CHECK(fx.store.uncheck_all(cl).value() == 0);
	CHECK(fx.store.board_revision() == revision);
}

TEST_CASE("checklists: two writers ticking different items both keep their ticks", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        cl   = fx.checklist("Shopping");
	const auto        ids  = fx.items(cl, {"a", "b"});
	const auto        path = fx.db.path();

	std::atomic<int> failures{0};
	std::latch       start{2};
	const auto       writer = [&](long long item, long long who) {
    try
    {
      tasks::task_db own{path};
      start.arrive_and_wait();
      for(int i = 0; i < 25; ++i)
      {
        if(!own.set_ticked(item, i % 2 == 0, who).has_value())
        {
          ++failures;
        }
      }
    }
    catch(...)
    {
      ++failures;
    }
	};
	std::thread one{writer, ids[0], 7};
	std::thread two{writer, ids[1], 9};
	one.join();
	two.join();

	CHECK(failures == 0);
	CHECK(fx.item(ids[0]).checked);
	CHECK(fx.item(ids[0]).checked_by == 7);
	CHECK(fx.item(ids[1]).checked);
	CHECK(fx.item(ids[1]).checked_by == 9);
}

TEST_CASE("checklists: an archived task and a review task refuse every write", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        cl   = fx.checklist("Shopping");
	const auto        item = fx.items(cl, {"Zip ties"}).front();
	REQUIRE(fx.store.archive_task(fx.task, fx.version(), actor).has_value());

	using enum tasks::checklist_error;
	CHECK(fx.store.add_checklist(fx.task, "More", actor).error() == archived);
	CHECK(fx.store.add_items(cl, {"x"}).error() == archived);
	CHECK(fx.store.set_ticked(item, true, actor).error() == archived);
	CHECK(fx.store.apply_ticks(cl, {{item, true}}, actor).error() == archived);
	CHECK(fx.store.uncheck_all(cl).error() == archived);
	CHECK(fx.store.rename_checklist(cl, "Shopping", "Other", actor).error() == archived);
	CHECK(fx.store.delete_checklist(cl, "Shopping", 1, actor).error() == archived);
	CHECK(fx.store.edit_item(item, "Zip ties", "x").error() == archived);
	CHECK(fx.store.delete_item(item, "Zip ties").error() == archived);
	CHECK(fx.store.move_item(item, 0, {item}).error() == archived);
	CHECK(fx.store.move_checklist(cl, 0, {cl}).error() == archived);
	CHECK(fx.names() == std::vector<std::string>{"Shopping"});
	CHECK(fx.texts(cl) == std::vector<std::string>{"Zip ties"});

	const auto review =
	  fx.store.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", actor, {actor});
	REQUIRE(review.has_value());
	CHECK(fx.store.add_checklist(review->id, "Shopping", actor).error() == review_locked);
	CHECK(fx.store.checklists_for(review->id).empty());

	CHECK(fx.store.add_checklist(fx.task + 1000, "Shopping", actor).error() == not_found);
}

TEST_CASE("checklists: totals and text for the board and for search", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        shopping = fx.checklist("Shopping");
	const auto        ids      = fx.items(shopping, {"Zip ties", "AA batteries", "Tape"});
	REQUIRE(fx.store.set_ticked(ids[1], true, actor).has_value());
	const auto tools = fx.checklist("Tools");
	fx.items(tools, {"Saw"});
	REQUIRE(fx.store.set_ticked(fx.item_ids(tools).front(), true, actor).has_value());
	CHECK(fx.store.checklist_totals().at(fx.task) == tasks::checklist_total{2, 4});
	REQUIRE(fx.store.delete_checklist(tools, "Tools", 1, actor).has_value());
	CHECK(fx.store.checklist_totals().at(fx.task) == tasks::checklist_total{1, 3});

	// A task whose only checklist has no item has no total, but its name is searched.
	const long long empty = fx.store.create_task(minimal_task("Empty"), actor);
	REQUIRE(fx.store.add_checklist(empty, "Nothing yet", actor).has_value());
	CHECK_FALSE(fx.store.checklist_totals().contains(empty));
	CHECK(fx.store.checklist_text().at(empty) == "Nothing yet");

	const long long old      = fx.store.create_task(minimal_task("Old"), actor);
	const auto      old_list = fx.store.add_checklist(old, "Packing", actor).value();
	REQUIRE(fx.store.add_items(old_list, {"Rope", "Bags"}).has_value());
	const auto second = fx.store.add_checklist(old, "Spares", actor).value();
	REQUIRE(fx.store.add_items(second, {"Bolts"}).has_value());
	CHECK(fx.store.checklist_totals().at(old) == tasks::checklist_total{0, 3});
	REQUIRE(fx.store.archive_task(old, fx.store.find_task(old)->version, actor).has_value());
	CHECK_FALSE(fx.store.checklist_totals().contains(old));
	CHECK(fx.store.checklist_text().at(old) == "Packing\nRope\nBags\nSpares\nBolts");
	CHECK(fx.store.checklist_text().at(fx.task) == "Shopping\nZip ties\nAA batteries\nTape");
}

TEST_CASE("checklists: copy brings every checklist unticked, in order, and leaves the source", "[task_checklists]")
{
	checklist_fixture fx;
	const auto        shopping = fx.checklist("Shopping");
	const auto        ids      = fx.items(shopping, {"Zip ties", "AA batteries"});
	const auto        tools    = fx.checklist("Tools");
	fx.items(tools, {"Saw", "File"});
	REQUIRE(fx.store.set_ticked(ids[0], true, actor).has_value());
	REQUIRE(fx.store.move_item(ids[1], 0, ids).has_value());
	const int  source_version = fx.version();
	const auto before         = fx.store.checklists_for(fx.task);

	const long long target   = fx.store.create_task(minimal_task("Again"), actor);
	const auto      revision = fx.store.board_revision();
	REQUIRE(fx.store.copy_checklists(fx.task, target).has_value());
	CHECK(fx.store.board_revision() > revision);

	const auto copied = fx.store.checklists_for(target);
	REQUIRE(copied.size() == before.size());
	for(std::size_t c = 0; c < copied.size(); ++c)
	{
		CHECK(copied[c].name == before[c].name);
		CHECK(copied[c].task_id == target);
		CHECK(copied[c].id != before[c].id);
		REQUIRE(copied[c].items.size() == before[c].items.size());
		for(std::size_t i = 0; i < copied[c].items.size(); ++i)
		{
			CHECK(copied[c].items[i].text == before[c].items[i].text);
			CHECK_FALSE(copied[c].items[i].checked);
			CHECK(copied[c].items[i].checked_by == 0);
			CHECK_FALSE(copied[c].items[i].checked_at.isValid());
		}
	}
	CHECK(fx.store.checklists_for(fx.task) == before);
	CHECK(fx.version() == source_version);
	CHECK(fx.store.checklist_totals().at(target) == tasks::checklist_total{0, 4});
	CHECK(fx.store.checklist_text().at(target) == fx.store.checklist_text().at(fx.task));

	using enum tasks::checklist_error;
	REQUIRE(fx.store.archive_task(fx.task, fx.version(), actor).has_value());
	const long long another = fx.store.create_task(minimal_task("Another"), actor);
	REQUIRE(fx.store.copy_checklists(fx.task, another).has_value());
	CHECK(fx.names_on(another) == std::vector<std::string>{"Shopping", "Tools"});

	REQUIRE(fx.store.archive_task(another, fx.store.find_task(another)->version, actor).has_value());
	CHECK(fx.store.copy_checklists(target, another).error() == archived);
	CHECK(fx.store.copy_checklists(target + 1000, target).error() == not_found);
	CHECK(fx.store.copy_checklists(target, target + 1000).error() == not_found);
	const auto review =
	  fx.store.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", actor, {actor});
	REQUIRE(review.has_value());
	CHECK(fx.store.copy_checklists(target, review->id).error() == review_locked);
}

TEST_CASE("checklists: a copy past 20 checklists writes nothing, an empty source raises nothing",
          "[task_checklists]")
{
	checklist_fixture fx;
	for(int i = 0; i < 15; ++i)
	{
		fx.checklist("Source " + std::to_string(i));
	}
	const long long target = fx.store.create_task(minimal_task("Target"), actor);
	for(int i = 0; i < 6; ++i)
	{
		REQUIRE(fx.store.add_checklist(target, "Own " + std::to_string(i), actor).has_value());
	}
	CHECK(fx.store.copy_checklists(fx.task, target).error() == tasks::checklist_error::too_many_checklists);
	CHECK(fx.names_on(target).size() == 6);

	const long long fits = fx.store.create_task(minimal_task("Fits"), actor);
	for(int i = 0; i < 5; ++i)
	{
		REQUIRE(fx.store.add_checklist(fits, "Own " + std::to_string(i), actor).has_value());
	}
	REQUIRE(fx.store.copy_checklists(fx.task, fits).has_value());
	CHECK(fx.names_on(fits).size() == 20);

	const long long empty    = fx.store.create_task(minimal_task("Empty"), actor);
	const auto      revision = fx.store.board_revision();
	CHECK(fx.store.copy_checklists(empty, target).has_value());
	CHECK(fx.store.board_revision() == revision);
	CHECK(fx.names_on(target).size() == 6);
}
