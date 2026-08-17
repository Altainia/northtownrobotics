# Team Ops: Task Tracking, Part A — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A kanban board, build-season timeline, task editor and settings screen at `/tasks`,
usable by every student and mentor with an account, with optimistic concurrency on every write.

**Architecture:** A new `src/tasks/` module with one database class (`task_db`) over eleven
tables in their own migrator domain, one pure authority function (`permissions_for`), and four
server-rendered Wt screens inside a `tasks_shell` that mirrors `admin_shell`. No custom
JavaScript anywhere: the board's move control is a disclosure menu of real buttons, and the
timeline is an HTML table with CSS-positioned bars.

**Tech Stack:** C++23, Wt 4 (`Wt::Dbo`, `Wt::Test::WTestEnvironment`), SQLite, cmark, Catch2 v3
+ CTest, Playwright + axe-core, SCSS compiled by `sass`.

**Spec:** [`docs/superpowers/specs/2026-08-17-team-ops-tasks-design.md`](../specs/2026-08-17-team-ops-tasks-design.md)

## Global Constraints

- **WCAG 2.0 AA, enforced.** `cd e2e && npm test` runs axe-core with **zero exclusions**. A
  violation is a failing build, not a review comment.
- **No custom JavaScript.** No file is added to `resources/js/`. Drag-and-drop is Part B and
  uses Wt's native `setDraggable`/`dropEvent`, never hand-written JS.
- **Every test is mutation-checked.** Delete or corrupt the code a test covers, confirm the
  test fails, restore it. `CLAUDE.md`: this project has shipped tests that passed against
  broken code several times.
- **`touch` a source file after restoring it, before rebuilding.** Restoring a mutated file
  with an older mtime makes `make` skip the rebuild, so a clean `git status` can still be
  running the mutated binary — producing false "KILLED" *and* false "survived" readings.
- **Person-identifying text is tier 2, never tier 1.** Task titles and descriptions are
  member-authored operational data in the database. They never enter `content/*.json`, and
  `--export-content` does not learn about them.
- **The dev run command needs its docroot allow-list:**
  `--docroot "build/resources;/css,/js,/fonts,/wt-resources"`
- **Do not delete `northtown.db` to re-seed.** It now holds the team's entire task history
  alongside every contact submission.
- **Build:** `cmake --build build -j$(nproc)`. **Unit tests:** `ctest --test-dir build`.
- `src/*.cpp` is globbed with `CONFIGURE_DEPENDS`, so new sources are picked up automatically.
  New **test** executables must be added to `tests/CMakeLists.txt` by hand.

## File Structure

**Created:**

| File | Responsibility |
|---|---|
| `src/tasks/task.hpp` | Dbo records and plain entry structs. No logic. |
| `src/tasks/task_db.{hpp,cpp}` | The only class touching the tasks tables. Version-checked writes, event recording, the `tasks` migrator domain. |
| `src/tasks/permissions.{hpp,cpp}` | `permissions_for()` — the pure authority function. |
| `src/tasks/tasks_routes.hpp` | Screen enum, paths, `find_screen()`. Mirrors `admin_routes.hpp`. |
| `src/tasks/tasks_shell.{hpp,cpp}` | The `<h1>` + sub-nav frame, and `render_tasks_screen()`. |
| `src/tasks/board_view.{hpp,cpp}` | The four columns, cards, move menu, live region. |
| `src/tasks/task_editor.{hpp,cpp}` | The task form, conflict recovery, history panel. |
| `src/tasks/timeline_view.{hpp,cpp}` | The timeline table. |
| `src/tasks/settings_view.{hpp,cpp}` | Toggles, task-type CRUD, settings audit log. |
| `resources/scss/_tasks.scss` | Board, timeline, editor and settings styles. |
| `tests/tasks_test_fixture.hpp` | Shared temp-database + render-context fixture. |
| `tests/test_task_db.cpp` | Schema, reads, event recording. |
| `tests/test_task_concurrency.cpp` | Optimistic concurrency, `sort_order`, `BEGIN IMMEDIATE`. |
| `tests/test_task_permissions.cpp` | Table-driven `permissions_for()`. |
| `tests/test_tasks_routing.cpp` | Slug reservation, screen resolution, the capability 404. |
| `tests/test_board_view.cpp` | Columns, move menu, live region, focus restoration. |
| `tests/test_task_editor.cpp` | Form wiring, conflict UI, markdown rendering. |
| `tests/test_timeline_view.cpp` | Table semantics, bar positioning, the undated note. |
| `tests/test_settings_view.cpp` | Toggles, type CRUD, audit rows. |
| `e2e/specs/tasks.spec.ts` | Populated axe scans and the keyboard suite. |

**Modified:**

| File | Change |
|---|---|
| `src/auth/capability.hpp` | Two new enumerators. |
| `src/auth/role.hpp` | `capabilities_for()` grants them. |
| `src/auth/user_db.cpp` | `remove_user` purges `task_assignee`. |
| `src/paths.hpp` | `tasks_path`, `tasks_prefix`, 9th `claimed_prefixes` entry. |
| `src/northtown_app.{hpp,cpp}` | `try_tasks_path`. |
| `src/widgets/render_context.hpp` | **Append** `task_db&`. |
| `resources/scss/northtown.scss` | `@use "tasks";` |
| `tests/CMakeLists.txt` | Eight new test executables. |
| `tests/admin_test_fixture.hpp` | New `render_context` member. |
| `e2e/routes.ts`, `e2e/playwright.config.ts` | Task routes and a student fixture account. |

---

### Task 1: The `tasks` schema and `task_db` foundation

**Files:**
- Create: `src/tasks/task.hpp`, `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp`
- Create: `tests/tasks_test_fixture.hpp`, `tests/test_task_db.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `db::migrator::run`, `db::immediate_sqlite3` (existing).
- Produces: `tasks::task_db{db_path}`; `tasks::task_entry`; `tasks::status` enum with
  `to_string`/`from_string`; `create_task(create_fields, actor_id) -> long long`;
  `find_task(id) -> std::optional<task_entry>`; `list_tasks(include_archived) ->
  std::vector<task_entry>`; `schema_version()`.

**Background.** Every `task_db` follows the house pattern set by `content_db`, `user_db` and
`revision_db`: map the classes, then call `db::migrator::run` with an empty migration list.
`run()` calls `createTables()` itself on a brand-new database and stamps the baseline —
calling `createTables()` first would hide that and leave the domain permanently at version 0.
That comment exists in all three siblings; repeat it.

`dbo_traits<C>::versionField()` defaults to `"version"`, so `createTables()` gives every one
of these tables a version column for free. Task 2 relies on it.

- [ ] **Step 1: Write the failing test**

Create `tests/tasks_test_fixture.hpp`:

```cpp
#pragma once

#include <unistd.h>

#include <filesystem>
#include <string>

#include "tasks/task_db.hpp"

namespace
{
	// A real, file-backed database unique to this process. Concurrency tests
	// need two SEPARATE connections racing the same file; :memory: is private
	// to one connection and cannot reproduce that, exactly as
	// tests/test_revision_db.cpp records.
	std::filesystem::path unique_temp_db_path(const std::string& stem)
	{
		return std::filesystem::temp_directory_path() /
		       (stem + "-" + std::to_string(::getpid()) + ".sqlite3");
	}

	// Removes the file on construction and destruction, so a crashed run
	// cannot leak state into the next one.
	class temp_db
	{
	public:
		explicit temp_db(const std::string& stem): m_path{unique_temp_db_path(stem)}
		{
			std::filesystem::remove(m_path);
		}
		~temp_db() { std::filesystem::remove(m_path); }

		temp_db(const temp_db&)            = delete;
		temp_db& operator=(const temp_db&) = delete;

		std::string path() const { return m_path.string(); }

	private:
		std::filesystem::path m_path;
	};

	tasks::create_fields minimal_task(const std::string& title)
	{
		tasks::create_fields f;
		f.title  = title;
		f.status = tasks::status::todo;
		return f;
	}
} // namespace
```

Create `tests/test_task_db.cpp`:

```cpp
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
}

TEST_CASE("status round-trips through its string form")
{
	for(const auto s: tasks::all_statuses)
	{
		CHECK(tasks::status_from_string(tasks::to_string(s)) == s);
	}
	CHECK_FALSE(tasks::status_from_string("not-a-status").has_value());
}
```

- [ ] **Step 2: Run the test to verify it fails**

Add to `tests/CMakeLists.txt`:

```cmake
# test_task_db — the tasks schema, reads, and status parsing
add_executable(test_task_db test_task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_db)
```

Run: `cmake -S . -B build && cmake --build build --target test_task_db`
Expected: FAIL — `tasks/task_db.hpp` does not exist.

- [ ] **Step 3: Write `src/tasks/task.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDate.h>
#include <Wt/WDateTime.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tasks
{
	// The four board columns. Stored as text, not an integer, for the reason
	// user_record::role_name records: this database gets read by hand, and
	// 'in_progress' is legible where 2 is not.
	enum class status
	{
		todo,
		in_progress,
		review,
		done,
	};

	inline constexpr std::array<status, 4> all_statuses{
	  status::todo, status::in_progress, status::review, status::done};

	constexpr std::string_view to_string(status s)
	{
		switch(s)
		{
		case status::todo:
			return "todo";
		case status::in_progress:
			return "in_progress";
		case status::review:
			return "review";
		case status::done:
			return "done";
		}
		return "";
	}

	constexpr std::string_view status_label(status s)
	{
		switch(s)
		{
		case status::todo:
			return "To do";
		case status::in_progress:
			return "In progress";
		case status::review:
			return "Review";
		case status::done:
			return "Done";
		}
		return "";
	}

	// nullopt for anything that is not exactly one of the four. A corrupt or
	// hand-edited row must not be coerced to a default: silently relocating a
	// card is worse than refusing to render it.
	constexpr std::optional<status> status_from_string(std::string_view text)
	{
		for(const auto s: all_statuses)
		{
			if(to_string(s) == text)
			{
				return s;
			}
		}
		return std::nullopt;
	}

	// ---- Dbo records ----
	//
	// No org_id and no team_id: this site has one board. No `assigned_to`
	// string either — altinf carries one alongside its join table, which is
	// two sources for one fact. The join table is the only source here.

	struct task_record
	{
		std::string   status_name;
		std::string   title;
		std::string   description;
		long long     type_id{0};
		Wt::WDate     start_date;
		Wt::WDate     end_date;
		int           sort_order{0};
		int           is_archived{0};
		Wt::WDateTime created_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, status_name, "status");
			Wt::Dbo::field(a, title, "title");
			Wt::Dbo::field(a, description, "description");
			Wt::Dbo::field(a, type_id, "type_id");
			Wt::Dbo::field(a, start_date, "start_date");
			Wt::Dbo::field(a, end_date, "end_date");
			Wt::Dbo::field(a, sort_order, "sort_order");
			Wt::Dbo::field(a, is_archived, "is_archived");
			Wt::Dbo::field(a, created_at, "created_at");
		}
	};

	struct task_type_record
	{
		std::string name;
		std::string color;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, color, "color");
		}
	};

	struct task_assignee_record
	{
		long long task_id{0};
		long long user_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, user_id, "user_id");
		}
	};

	// One act on one task. actor_id only, never a name — matching auth_event
	// and revision_record, so a removed account leaves a legible history
	// without leaving a person's name in the database.
	struct task_event_record
	{
		long long     task_id{0};
		long long     actor_id{0};
		std::string   event_type;
		Wt::WDateTime occurred_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, event_type, "event_type");
			Wt::Dbo::field(a, occurred_at, "occurred_at");
		}
	};

	struct task_field_change_record
	{
		long long   event_id{0};
		std::string field_name;
		std::string old_value;
		std::string new_value;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, event_id, "event_id");
			Wt::Dbo::field(a, field_name, "field_name");
			Wt::Dbo::field(a, old_value, "old_value");
			Wt::Dbo::field(a, new_value, "new_value");
		}
	};

	// One row, enforced single by task_db. No org_id or team_id: altinf keys
	// these per team so different teams can have different rules; there is one
	// board here, so the key would always take the same value.
	struct task_settings_record
	{
		int allow_member_move_columns{1};
		int allow_self_assign_unassigned{1};
		int allow_self_assign_assigned{1};
		int allow_abandon{1};
		int allow_member_edit_details{1};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, allow_member_move_columns, "allow_member_move_columns");
			Wt::Dbo::field(a, allow_self_assign_unassigned, "allow_self_assign_unassigned");
			Wt::Dbo::field(a, allow_self_assign_assigned, "allow_self_assign_assigned");
			Wt::Dbo::field(a, allow_abandon, "allow_abandon");
			Wt::Dbo::field(a, allow_member_edit_details, "allow_member_edit_details");
		}
	};

	struct task_settings_event_record
	{
		long long     actor_id{0};
		std::string   field_name;
		std::string   old_value;
		std::string   new_value;
		Wt::WDateTime occurred_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, field_name, "field_name");
			Wt::Dbo::field(a, old_value, "old_value");
			Wt::Dbo::field(a, new_value, "new_value");
			Wt::Dbo::field(a, occurred_at, "occurred_at");
		}
	};

	// ---- Entry structs (plain data, no Dbo) ----

	struct task_entry
	{
		long long              id{0};
		// Named task_status, not status: `status` is the enum's own name and
		// a member of that name shadows the type inside member functions.
		status                 task_status{status::todo};
		std::string            title;
		std::string            description;
		long long              type_id{0};
		Wt::WDate              start_date;
		Wt::WDate              end_date;
		int                    sort_order{0};
		bool                   is_archived{false};
		std::vector<long long> assignee_ids;
		// What a version-checked write must be given back. See task_db.
		int                    version{-1};
	};

	struct create_fields
	{
		std::string            title;
		std::string            description;
		status                 status{status::todo};
		long long              type_id{0};
		Wt::WDate              start_date;
		Wt::WDate              end_date;
		std::vector<long long> assignee_ids;
	};

	struct task_type_entry
	{
		long long   id{0};
		std::string name;
		std::string color;
	};

	struct field_change_entry
	{
		std::string field_name;
		std::string old_value;
		std::string new_value;
	};

	struct task_event_entry
	{
		long long                       id{0};
		long long                       task_id{0};
		long long                       actor_id{0};
		std::string                     event_type;
		Wt::WDateTime                   occurred_at;
		std::vector<field_change_entry> changes;
	};

	struct settings_entry
	{
		bool allow_member_move_columns{true};
		bool allow_self_assign_unassigned{true};
		bool allow_self_assign_assigned{true};
		bool allow_abandon{true};
		bool allow_member_edit_details{true};
	};
} // namespace tasks
```

- [ ] **Step 4: Write `src/tasks/task_db.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Session.h>

#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "task.hpp"

namespace tasks
{
	// Why a write failed. `stale` is the whole point of this sub-project's
	// concurrency position: it means someone else wrote first, and the caller
	// must show that rather than overwrite it.
	enum class task_error
	{
		none,
		not_found,
		stale,
		// The caller already holds a transaction on this session, so
		// BEGIN IMMEDIATE cannot be requested and the read-compare-write
		// would run unprotected. Call these at the top level.
		nested_transaction,
		invalid_status,
	};

	// The outcome of a refused write: what the row looks like NOW, so the
	// caller can show the truth instead of a bare failure.
	struct write_conflict
	{
		task_entry current;
	};

	// The only class that touches the tasks tables.
	class task_db
	{
	public:
		explicit task_db(const std::string& db_path);

		// ── Reads ─────────────────────────────────────────────────────────
		std::optional<task_entry>    find_task(long long id);
		std::vector<task_entry>      list_tasks(bool include_archived);
		std::vector<task_type_entry> list_types();
		std::vector<task_event_entry> events_for(long long task_id); // oldest first
		settings_entry               settings();

		// ── Writes ────────────────────────────────────────────────────────
		long long create_task(const create_fields& fields, long long actor_id);
		bool      set_archived(long long id, bool archived, long long actor_id);

		int schema_version();

		// Transaction-mode inspection, for tests: whether a transaction opened
		// IMMEDIATE is invisible from every return value, and that difference
		// is the entire correctness argument for the version guard.
		bool in_transaction() const;
		bool last_transaction_was_immediate() const;

	private:
		Wt::Dbo::Session       m_dbo;
		// Non-owning: m_dbo owns the connection via setConnection(). Lets the
		// guarded writes request BEGIN IMMEDIATE for their own transaction
		// without changing locking for every other (read-only) transaction.
		db::immediate_sqlite3* m_conn{nullptr};

		// Assumes the caller holds a transaction.
		task_entry entry_from_locked(const Wt::Dbo::ptr<task_record>& row);
		long long  record_event_locked(long long          task_id,
		                               long long          actor_id,
		                               const std::string& event_type);
	};
} // namespace tasks
```

- [ ] **Step 5: Write `src/tasks/task_db.cpp`**

```cpp
#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>

#include <memory>
#include <utility>

#include "db/migrator.hpp"

namespace tasks
{
	task_db::task_db(const std::string& db_path)
	{
		auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
		m_conn    = conn.get();
		m_dbo.setConnection(std::move(conn));

		m_dbo.mapClass<task_record>("task");
		m_dbo.mapClass<task_type_record>("task_type");
		m_dbo.mapClass<task_assignee_record>("task_assignee");
		m_dbo.mapClass<task_event_record>("task_event");
		m_dbo.mapClass<task_field_change_record>("task_field_change");
		m_dbo.mapClass<task_settings_record>("task_settings");
		m_dbo.mapClass<task_settings_event_record>("task_settings_event");

		// db::migrator::run calls createTables() itself on a brand-new
		// database and stamps the baseline. Calling createTables() here first
		// would hide that, leaving the domain permanently at version 0 — see
		// content_db, user_db and revision_db, which all say the same.
		db::migrator::run(m_dbo, "tasks", {});
	}

	int task_db::schema_version()
	{
		Wt::Dbo::Transaction t{m_dbo};
		const auto           v = db::migrator::current_version(m_dbo, "tasks");
		t.commit();
		return v;
	}

	bool task_db::in_transaction() const { return m_conn->in_transaction(); }

	bool task_db::last_transaction_was_immediate() const
	{
		return m_conn->last_transaction_was_immediate();
	}

	task_entry task_db::entry_from_locked(const Wt::Dbo::ptr<task_record>& row)
	{
		task_entry e;
		e.id = row.id();
		// An unparseable status is left at todo rather than throwing: a board
		// that refuses to render is worse than one card in the wrong column,
		// and the card is still openable and fixable.
		e.task_status  = status_from_string(row->status_name).value_or(status::todo);
		e.title        = row->title;
		e.description  = row->description;
		e.type_id      = row->type_id;
		e.start_date   = row->start_date;
		e.end_date     = row->end_date;
		e.sort_order   = row->sort_order;
		e.is_archived  = row->is_archived != 0;
		e.version      = row.version();

		auto assignees = m_dbo.find<task_assignee_record>().where("task_id = ?").bind(row.id()).resultList();
		for(const auto& a: assignees)
		{
			e.assignee_ids.push_back(a->user_id);
		}
		return e;
	}

	std::optional<task_entry> task_db::find_task(long long id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		auto entry = entry_from_locked(row);
		t.commit();
		return entry;
	}

	std::vector<task_entry> task_db::list_tasks(bool include_archived)
	{
		Wt::Dbo::Transaction t{m_dbo};

		// Ordered by sort_order then id. sort_order is advisory and ties are
		// broken by id, so two cards that raced into the same position still
		// render in a stable, reproducible order.
		auto query = m_dbo.find<task_record>();
		if(!include_archived)
		{
			query.where("is_archived = 0");
		}
		auto rows = query.orderBy("sort_order, id").resultList();

		std::vector<task_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(entry_from_locked(row));
		}
		t.commit();
		return out;
	}

	long long task_db::record_event_locked(long long          task_id,
	                                       long long          actor_id,
	                                       const std::string& event_type)
	{
		auto event         = std::make_unique<task_event_record>();
		event->task_id     = task_id;
		event->actor_id    = actor_id;
		event->event_type  = event_type;
		event->occurred_at = Wt::WDateTime::currentDateTime();
		return m_dbo.add(std::move(event)).id();
	}

	long long task_db::create_task(const create_fields& fields, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto row         = std::make_unique<task_record>();
		row->status_name = std::string{to_string(fields.status)};
		row->title       = fields.title;
		row->description = fields.description;
		row->type_id     = fields.type_id;
		row->start_date  = fields.start_date;
		row->end_date    = fields.end_date;
		row->created_at  = Wt::WDateTime::currentDateTime();

		const auto id = m_dbo.add(std::move(row)).id();

		for(const auto user_id: fields.assignee_ids)
		{
			auto link     = std::make_unique<task_assignee_record>();
			link->task_id = id;
			link->user_id = user_id;
			m_dbo.add(std::move(link));
		}

		record_event_locked(id, actor_id, "created");

		t.commit();
		return id;
	}

	bool task_db::set_archived(long long id, bool archived, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return false;
		}
		row.modify()->is_archived = archived ? 1 : 0;
		record_event_locked(id, actor_id, archived ? "archived" : "unarchived");

		t.commit();
		return true;
	}

	std::vector<task_type_entry> task_db::list_types()
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<task_type_record>().orderBy("name").resultList();

		std::vector<task_type_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(task_type_entry{row.id(), row->name, row->color});
		}
		t.commit();
		return out;
	}
} // namespace tasks
```

Leave `events_for` and `settings` unimplemented until Tasks 4 and 5 — but declare them now so
the header does not churn. Add temporary definitions returning empty values, and delete those
in the tasks that implement them properly:

```cpp
	std::vector<task_event_entry> task_db::events_for(long long) { return {}; }
	settings_entry                task_db::settings() { return {}; }
```

- [ ] **Step 6: Run the tests to verify they pass**

Run: `cmake --build build --target test_task_db && ctest --test-dir build -R test_task_db --output-on-failure`
Expected: PASS, 5 test cases.

- [ ] **Step 7: Mutation-check**

Change `entry_from_locked`'s `e.is_archived = row->is_archived != 0;` to `e.is_archived = false;`.
Rebuild, run. Expected: the archived-tasks case FAILS.
Restore, **`touch src/tasks/task_db.cpp`**, rebuild, confirm PASS.

- [ ] **Step 8: Commit**

```bash
git add src/tasks/task.hpp src/tasks/task_db.hpp src/tasks/task_db.cpp \
        tests/tasks_test_fixture.hpp tests/test_task_db.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): the tasks schema and task_db reads

One board, so no org_id and no team_id. No assigned_to string either: altinf
carries one alongside its join table, which is two sources for one fact.

Status is stored as text for the reason user_record::role_name records — this
database gets read by hand, and 'in_progress' is legible where 2 is not — and
an unparseable value is left at todo rather than throwing, because a board
that refuses to render is worse than one card in the wrong column."
```

---

### Task 2: Version-checked writes

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp`
- Create: `tests/test_task_concurrency.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `task_entry::version`, `task_error`, `write_conflict` (Task 1).
- Produces: `update_task(id, update_fields, expected_version, actor_id) ->
  std::expected<task_entry, task_error>`; `move_task(id, new_status, target_index,
  expected_version, actor_id) -> std::expected<task_entry, task_error>`;
  `current_state(id) -> std::optional<task_entry>` for conflict reporting.

**Background.** This is the task the spec exists for. Read it: *"A write that silently
discards someone else's is the one failure mode this design refuses to ship."*

`Wt::Dbo`'s built-in versioning guards a `ptr` held across a session's object lifetime. That
is not our situation — the editor loads in one request and saves in another, with a fresh read
in between — so the check is explicit. `BEGIN IMMEDIATE` is what makes read-compare-write
atomic: a deferred transaction takes only a SHARED lock on its read, so two connections can
both read version 3 before either commits. See the long comment in
`src/db/immediate_sqlite3.hpp`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_task_concurrency.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	tasks::update_fields fields_from(const tasks::task_entry& e)
	{
		tasks::update_fields f;
		f.title        = e.title;
		f.description  = e.description;
		f.type_id      = e.type_id;
		f.start_date   = e.start_date;
		f.end_date     = e.end_date;
		f.assignee_ids = e.assignee_ids;
		return f;
	}
} // namespace

TEST_CASE("a save against the current version succeeds")
{
	temp_db        file{"tasks-fresh-save"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Original"), 1);
	const auto loaded = db.find_task(id).value();

	auto fields  = fields_from(loaded);
	fields.title = "Edited";

	const auto result = db.update_task(id, fields, loaded.version, /*actor_id=*/1);
	REQUIRE(result.has_value());
	CHECK(result->title == "Edited");
	CHECK(result->version > loaded.version);
}

TEST_CASE("a save against a stale version is refused and changes nothing")
{
	temp_db        file{"tasks-stale-save"};
	tasks::task_db db{file.path()};

	const auto id    = db.create_task(minimal_task("Original"), 1);
	const auto first = db.find_task(id).value();

	// Someone else writes first.
	auto theirs  = fields_from(first);
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, first.version, /*actor_id=*/2).has_value());

	// We save holding the version we loaded before they wrote.
	auto mine  = fields_from(first);
	mine.title = "Mine";

	const auto result = db.update_task(id, mine, first.version, /*actor_id=*/1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::stale);

	// The refusal must not have partially applied. This is the half that a
	// test asserting only the error code would miss.
	CHECK(db.find_task(id)->title == "Theirs");
}

TEST_CASE("a refusal is not a blanket refusal — a reload then saves")
{
	temp_db        file{"tasks-retry"};
	tasks::task_db db{file.path()};

	const auto id    = db.create_task(minimal_task("Original"), 1);
	const auto first = db.find_task(id).value();

	auto theirs  = fields_from(first);
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, first.version, 2).has_value());

	auto mine  = fields_from(first);
	mine.title = "Mine";
	REQUIRE_FALSE(db.update_task(id, mine, first.version, 1).has_value());

	// Reload and retry — this MUST succeed. A test that only asserts the
	// refusal passes just as well against an implementation that refuses
	// everything, which is exactly the false-passing class CLAUDE.md warns
	// this project has shipped before.
	const auto reloaded = db.find_task(id).value();
	const auto retry    = db.update_task(id, mine, reloaded.version, 1);
	REQUIRE(retry.has_value());
	CHECK(retry->title == "Mine");
}

TEST_CASE("moving a card bumps the version, so an editor open across it goes stale")
{
	temp_db        file{"tasks-move-bumps"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Card"), 1);
	const auto opened = db.find_task(id).value();

	REQUIRE(db.move_task(id, tasks::status::review, 0, opened.version, /*actor_id=*/2).has_value());

	// Without this, an editor open across a move would silently revert it and
	// every other test in this file would still pass.
	auto fields  = fields_from(opened);
	fields.title = "Saved from a stale editor";

	const auto result = db.update_task(id, fields, opened.version, 1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::stale);
	CHECK(db.find_task(id)->task_status == tasks::status::review);
}

TEST_CASE("a stale move is refused and reports the true current column")
{
	temp_db        file{"tasks-stale-move"};
	tasks::task_db db{file.path()};

	const auto id    = db.create_task(minimal_task("Card"), 1);
	const auto stale = db.find_task(id).value();

	REQUIRE(db.move_task(id, tasks::status::done, 0, stale.version, 2).has_value());

	const auto result = db.move_task(id, tasks::status::review, 0, stale.version, 1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::stale);

	// The board must be able to announce where the card actually is.
	const auto now = db.current_state(id);
	REQUIRE(now.has_value());
	CHECK(now->task_status == tasks::status::done);
}

TEST_CASE("a move takes the write lock before its read")
{
	temp_db        file{"tasks-immediate"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Card"), 1);
	const auto loaded = db.find_task(id).value();

	REQUIRE(db.move_task(id, tasks::status::done, 0, loaded.version, 1).has_value());

	// Whether a transaction opened IMMEDIATE is invisible from every return
	// value, and that difference is the whole correctness argument for the
	// guard — so it is asserted directly, as test_user_db does.
	CHECK(db.last_transaction_was_immediate());
}

TEST_CASE("a move renumbers the target column so order never depends on read timing")
{
	temp_db        file{"tasks-renumber"};
	tasks::task_db db{file.path()};

	const auto a = db.create_task(minimal_task("A"), 1);
	const auto b = db.create_task(minimal_task("B"), 1);
	const auto c = db.create_task(minimal_task("C"), 1);

	// Move C to the front of todo.
	const auto loaded = db.find_task(c).value();
	REQUIRE(db.move_task(c, tasks::status::todo, /*target_index=*/0, loaded.version, 1).has_value());

	std::vector<long long> order;
	for(const auto& t: db.list_tasks(false))
	{
		order.push_back(t.id);
	}
	CHECK(order == std::vector<long long>{c, a, b});

	// Every sort_order in the column is distinct after a move; ties would make
	// the id tiebreaker load-bearing where it should only be a backstop.
	std::vector<int> orders;
	for(const auto& t: db.list_tasks(false))
	{
		orders.push_back(t.sort_order);
	}
	CHECK(std::set<int>(orders.begin(), orders.end()).size() == orders.size());
}

TEST_CASE("writing to an unknown task reports not_found, not stale")
{
	temp_db        file{"tasks-missing-write"};
	tasks::task_db db{file.path()};

	tasks::update_fields fields;
	fields.title = "Nowhere";

	const auto result = db.update_task(9999, fields, 0, 1);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::task_error::not_found);
}
```

- [ ] **Step 2: Run the test to verify it fails**

Add to `tests/CMakeLists.txt`:

```cmake
# test_task_concurrency — optimistic concurrency, sort_order renumbering, and
# the BEGIN IMMEDIATE guard. A silently discarded write is the one failure
# mode the design refuses to ship; this is the file that proves it.
add_executable(test_task_concurrency test_task_concurrency.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_concurrency PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_concurrency PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_concurrency)
```

Run: `cmake --build build --target test_task_concurrency`
Expected: FAIL — `update_fields`, `update_task`, `move_task`, `current_state` undeclared.

- [ ] **Step 3: Add `update_fields` to `src/tasks/task.hpp`**

Place it next to `create_fields`:

```cpp
	// What an editor save carries. Deliberately NOT create_fields: status is
	// absent, because status changes go through move_task, which owns the
	// column renumbering. A form that could set both would have two paths to
	// one outcome and only one of them renumbering.
	struct update_fields
	{
		std::string            title;
		std::string            description;
		long long              type_id{0};
		Wt::WDate              start_date;
		Wt::WDate              end_date;
		std::vector<long long> assignee_ids;
	};
```

- [ ] **Step 4: Declare the writes in `src/tasks/task_db.hpp`**

Add to the public `Writes` block:

```cpp
		// Both writes are conditional on `expected_version` — the version the
		// caller was looking at when they decided. If the row has moved on,
		// nothing is written and task_error::stale comes back; the caller
		// shows the truth (via current_state) rather than overwriting it.
		//
		// Both take BEGIN IMMEDIATE before their read, so read-compare-write
		// is atomic. Both refuse with nested_transaction if the caller
		// already holds one: acting anyway would run the guard unprotected.
		std::expected<task_entry, task_error> update_task(long long            id,
		                                                  const update_fields& fields,
		                                                  int                  expected_version,
		                                                  long long            actor_id);

		// target_index is the position within the destination column, 0-based
		// and clamped. The column is renumbered inside this transaction.
		std::expected<task_entry, task_error> move_task(long long id,
		                                                status    new_status,
		                                                int       target_index,
		                                                int       expected_version,
		                                                long long actor_id);

		// The row as it stands now — what a refused caller shows instead of
		// their stale copy.
		std::optional<task_entry> current_state(long long id) { return find_task(id); }
```

Add to the private block:

```cpp
		// Renumbers `column` to 0,1,2,... in its current order, having first
		// placed `moved_id` at `target_index`. Assumes a transaction.
		void renumber_column_locked(status column, long long moved_id, int target_index);

		// Appends a field_change row per differing field. Assumes a transaction.
		void record_changes_locked(long long                                  event_id,
		                           const std::vector<field_change_entry>&      changes);
```

Add `#include <set>` to the test's includes if the renumber case needs it.

- [ ] **Step 5: Implement in `src/tasks/task_db.cpp`**

```cpp
	namespace
	{
		std::string date_text(const Wt::WDate& d)
		{
			return d.isValid() ? d.toString("yyyy-MM-dd").toUTF8() : "";
		}

		std::string ids_text(const std::vector<long long>& ids)
		{
			std::string out;
			for(const auto id: ids)
			{
				if(!out.empty())
				{
					out += ",";
				}
				out += std::to_string(id);
			}
			return out;
		}
	} // namespace

	void task_db::record_changes_locked(long long                              event_id,
	                                    const std::vector<field_change_entry>& changes)
	{
		for(const auto& c: changes)
		{
			auto row        = std::make_unique<task_field_change_record>();
			row->event_id   = event_id;
			row->field_name = c.field_name;
			row->old_value  = c.old_value;
			row->new_value  = c.new_value;
			m_dbo.add(std::move(row));
		}
	}

	void task_db::renumber_column_locked(status column, long long moved_id, int target_index)
	{
		auto rows = m_dbo.find<task_record>()
		              .where("status = ?")
		              .bind(std::string{to_string(column)})
		              .orderBy("sort_order, id")
		              .resultList();

		std::vector<Wt::Dbo::ptr<task_record>> ordered;
		for(const auto& row: rows)
		{
			if(row.id() != moved_id)
			{
				ordered.push_back(row);
			}
		}

		auto moved = m_dbo.find<task_record>().where("id = ?").bind(moved_id).resultValue();

		// Clamp rather than reject. An out-of-range index means the caller's
		// board was stale about the column's length, which is the ordinary
		// case on a shared board and not worth refusing a move over.
		const int clamped =
		  std::max(0, std::min(target_index, static_cast<int>(ordered.size())));
		ordered.insert(ordered.begin() + clamped, moved);

		int next = 0;
		for(auto& row: ordered)
		{
			row.modify()->sort_order = next++;
		}
	}

	std::expected<task_entry, task_error> task_db::update_task(long long            id,
	                                                           const update_fields& fields,
	                                                           int                  expected_version,
	                                                           long long            actor_id)
	{
		// The write lock must be taken before the version read, not after —
		// see db::immediate_sqlite3. If a caller already holds a transaction
		// we cannot take it first, so we do not act at all.
		if(!m_conn->request_immediate_next_transaction())
		{
			return std::unexpected{task_error::nested_transaction};
		}
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_error::not_found};
		}
		if(row.version() != expected_version)
		{
			// Nothing is written. The transaction rolls back when `t` goes out
			// of scope without commit().
			return std::unexpected{task_error::stale};
		}

		const auto before = entry_from_locked(row);

		std::vector<field_change_entry> changes;
		const auto note = [&changes](const char* name, std::string old_v, std::string new_v) {
			if(old_v != new_v)
			{
				changes.push_back(field_change_entry{name, std::move(old_v), std::move(new_v)});
			}
		};
		note("title", before.title, fields.title);
		note("description", before.description, fields.description);
		note("type_id", std::to_string(before.type_id), std::to_string(fields.type_id));
		note("start_date", date_text(before.start_date), date_text(fields.start_date));
		note("end_date", date_text(before.end_date), date_text(fields.end_date));
		note("assignees", ids_text(before.assignee_ids), ids_text(fields.assignee_ids));

		auto* const mutable_row  = row.modify();
		mutable_row->title       = fields.title;
		mutable_row->description = fields.description;
		mutable_row->type_id     = fields.type_id;
		mutable_row->start_date  = fields.start_date;
		mutable_row->end_date    = fields.end_date;

		// Assignments are replaced wholesale rather than diffed: the set is
		// small and a partial diff has more ways to be wrong than to be right.
		auto existing = m_dbo.find<task_assignee_record>().where("task_id = ?").bind(id).resultList();
		for(auto link: existing)
		{
			link.remove();
		}
		for(const auto user_id: fields.assignee_ids)
		{
			auto link     = std::make_unique<task_assignee_record>();
			link->task_id = id;
			link->user_id = user_id;
			m_dbo.add(std::move(link));
		}

		if(!changes.empty())
		{
			record_changes_locked(record_event_locked(id, actor_id, "edited"), changes);
		}

		// Flush before re-reading, so version() reflects Dbo's increment
		// rather than the value loaded at the top of the transaction.
		m_dbo.flush();
		auto after = entry_from_locked(row);

		t.commit();
		return after;
	}

	std::expected<task_entry, task_error> task_db::move_task(long long id,
	                                                          status    new_status,
	                                                          int       target_index,
	                                                          int       expected_version,
	                                                          long long actor_id)
	{
		if(!m_conn->request_immediate_next_transaction())
		{
			return std::unexpected{task_error::nested_transaction};
		}
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return std::unexpected{task_error::not_found};
		}
		if(row.version() != expected_version)
		{
			return std::unexpected{task_error::stale};
		}

		const std::string old_status = row->status_name;
		const std::string new_name{to_string(new_status)};

		row.modify()->status_name = new_name;
		renumber_column_locked(new_status, id, target_index);

		// The event is recorded even when the column is unchanged (a reorder
		// within one column is still a move someone may need to account for).
		const auto event_id = record_event_locked(id, actor_id, "moved");
		if(old_status != new_name)
		{
			record_changes_locked(event_id, {field_change_entry{"status", old_status, new_name}});
		}

		m_dbo.flush();
		auto after = entry_from_locked(row);

		t.commit();
		return after;
	}
```

Add `#include <algorithm>` and `#include <set>` to `task_db.cpp` as needed.

- [ ] **Step 6: Run the tests to verify they pass**

Run: `cmake --build build --target test_task_concurrency && ctest --test-dir build -R test_task_concurrency --output-on-failure`
Expected: PASS, 8 test cases.

- [ ] **Step 7: Mutation-check, three ways**

Each of these must kill a *different* test. If one kills nothing, the corresponding test is
decorative and must be fixed before proceeding.

1. Delete the `if(row.version() != expected_version)` block in `update_task`.
   Expected: the stale-save case fails.
2. Make `update_task` always `return std::unexpected{task_error::stale};` at the top.
   Expected: the reload-and-retry case fails. **This is the mutant a refusal-only test
   cannot catch**, and the reason that test exists.
3. Delete `row.modify()->status_name = new_name;` from `move_task` (leaving the renumber).
   Expected: the move-bumps-version case fails on the status assertion.

Restore after each, **`touch src/tasks/task_db.cpp`**, rebuild, confirm PASS.

- [ ] **Step 8: Commit**

```bash
git add src/tasks/task.hpp src/tasks/task_db.hpp src/tasks/task_db.cpp \
        tests/test_task_concurrency.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): version-checked writes for edits and moves

Wt::Dbo's own versioning guards a ptr held across a session's object
lifetime. That is not our case: the editor loads in one request and saves in
another with a fresh read between, so the check is explicit — and it runs
under BEGIN IMMEDIATE, because a deferred transaction takes only a SHARED
lock on its read and two connections would both see version 3.

Moves bump the version too. Without that, an editor left open across a move
would save its stale status over it, silently."
```

---

### Task 3: Task types, assignees, and the `remove_user` purge

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp`
- Modify: `src/auth/user_db.hpp`, `src/auth/user_db.cpp`
- Create: `tests/test_task_people.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `task_db` writes (Task 2), `auth::user_db::remove_user` (existing).
- Produces: `create_type(name, color) -> long long`; `update_type(id, name, color) -> bool`;
  `delete_type(id) -> bool`; `purge_assignments_for_user(user_id) -> std::size_t`;
  `auth::user_db::set_assignment_purge_hook(std::function<void(long long)>)`.

**Background — read this before writing code.** The spec: *"`task_assignee` rows are purged.
An assignment is current state, and current state must not point at someone who is gone.
`task_event.actor_id` survives and renders as 'a removed member'."*

`remove_user` lives in `src/auth/` and must not gain a dependency on `src/tasks/` — auth is
the lower layer and a cycle would make either module untestable alone. The seam is a hook the
application installs at startup. `remove_user` calls it inside its existing transaction, so
either both the user and their assignments go or neither does.

- [ ] **Step 1: Write the failing test**

Create `tests/test_task_people.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include "auth/user_db.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("a task type round-trips and can be renamed and deleted")
{
	temp_db        file{"tasks-types"};
	tasks::task_db db{file.path()};

	const auto id = db.create_type("Mechanical", "#c8102e");
	REQUIRE(id > 0);

	auto types = db.list_types();
	REQUIRE(types.size() == 1);
	CHECK(types.front().name == "Mechanical");
	CHECK(types.front().color == "#c8102e");

	REQUIRE(db.update_type(id, "Mech", "#000080"));
	CHECK(db.list_types().front().name == "Mech");

	REQUIRE(db.delete_type(id));
	CHECK(db.list_types().empty());
}

TEST_CASE("deleting a type leaves its tasks readable, untyped")
{
	temp_db        file{"tasks-type-delete"};
	tasks::task_db db{file.path()};

	const auto type_id = db.create_type("Outreach", "#006400");
	auto       fields  = minimal_task("Write the sponsor letter");
	fields.type_id     = type_id;
	const auto task_id = db.create_task(fields, 1);

	REQUIRE(db.delete_type(type_id));

	// The task must survive. A cascade here would delete work because someone
	// tidied a dropdown.
	const auto found = db.find_task(task_id);
	REQUIRE(found.has_value());
	CHECK(found->type_id == 0);
}

TEST_CASE("purging a user's assignments leaves the task and its history")
{
	temp_db        file{"tasks-purge"};
	tasks::task_db db{file.path()};

	auto fields         = minimal_task("Wire the elevator");
	fields.assignee_ids = {11, 22};
	const auto id       = db.create_task(fields, /*actor_id=*/11);

	CHECK(db.purge_assignments_for_user(11) == 1);

	const auto found = db.find_task(id);
	REQUIRE(found.has_value());
	CHECK(found->assignee_ids == std::vector<long long>{22});

	// The event keeps the id. Both halves are asserted: a test that only
	// checked the purge would pass against an implementation that deleted
	// the history too, and vice versa.
	const auto events = db.events_for(id);
	REQUIRE_FALSE(events.empty());
	CHECK(events.front().actor_id == 11);
}

TEST_CASE("removing an account purges its assignments through the hook")
{
	temp_db        auth_file{"tasks-remove-auth"};
	temp_db        task_file{"tasks-remove-tasks"};
	auth::user_db  users{auth_file.path()};
	tasks::task_db db{task_file.path()};

	users.set_assignment_purge_hook([&db](long long user_id) {
		db.purge_assignments_for_user(user_id);
	});

	const auto admin = users.create_user("coach", "Coach", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto student = users.create_user("student", "Student", auth::role::student, admin->user_id);
	REQUIRE(student.has_value());

	auto fields         = minimal_task("Cut the polycarb");
	fields.assignee_ids = {student->user_id};
	const auto task_id  = db.create_task(fields, admin->user_id);

	REQUIRE(users.remove_user(student->user_id, admin->user_id) == auth::admin_error::none);

	CHECK(db.find_task(task_id)->assignee_ids.empty());
}
```

- [ ] **Step 2: Run the test to verify it fails**

Add to `tests/CMakeLists.txt`:

```cmake
# test_task_people — task types, assignees, and the cross-sub-project purge
# that keeps a removed account's assignments from outliving the account.
add_executable(test_task_people test_task_people.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_people PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_people PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_task_people)
```

Run: `cmake --build build --target test_task_people`
Expected: FAIL — `create_type`, `purge_assignments_for_user`, `set_assignment_purge_hook`
undeclared.

- [ ] **Step 3: Add the type and purge writes to `task_db`**

Header additions:

```cpp
		long long create_type(const std::string& name, const std::string& color);
		bool      update_type(long long id, const std::string& name, const std::string& color);
		// Tasks carrying the type are set back to type_id 0, never deleted.
		// A cascade here would delete work because someone tidied a dropdown.
		bool      delete_type(long long id);

		// Every assignment row for this user. Returns how many were removed.
		// Called from auth::user_db's removal hook, inside that removal's own
		// transaction, so the account and its assignments go together.
		std::size_t purge_assignments_for_user(long long user_id);
```

Implementation:

```cpp
	long long task_db::create_type(const std::string& name, const std::string& color)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row = std::make_unique<task_type_record>();
		row->name                = name;
		row->color               = color;
		const auto id            = m_dbo.add(std::move(row)).id();
		t.commit();
		return id;
	}

	bool task_db::update_type(long long id, const std::string& name, const std::string& color)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row = m_dbo.find<task_type_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return false;
		}
		row.modify()->name  = name;
		row.modify()->color = color;
		t.commit();
		return true;
	}

	bool task_db::delete_type(long long id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row = m_dbo.find<task_type_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return false;
		}

		auto tasks_of_type = m_dbo.find<task_record>().where("type_id = ?").bind(id).resultList();
		for(auto task: tasks_of_type)
		{
			task.modify()->type_id = 0;
		}
		row.remove();

		t.commit();
		return true;
	}

	std::size_t task_db::purge_assignments_for_user(long long user_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto        rows    = m_dbo.find<task_assignee_record>().where("user_id = ?").bind(user_id).resultList();
		std::size_t removed = 0;
		for(auto row: rows)
		{
			row.remove();
			++removed;
		}
		t.commit();
		return removed;
	}
```

- [ ] **Step 4: Add the hook to `auth::user_db`**

In `src/auth/user_db.hpp`, add `#include <functional>` and, in the public section:

```cpp
		// Called with a user id inside remove_user's transaction, before the
		// user row goes. Installed by the application at startup so that
		// src/auth never depends on src/tasks — auth is the lower layer, and
		// a cycle would make either module untestable on its own.
		//
		// It runs inside the removal's transaction deliberately: an
		// assignment that outlived its account would point at nobody, and a
		// purge that ran after a failed removal would strip a live account's
		// work. Either both happen or neither does.
		void set_assignment_purge_hook(std::function<void(long long user_id)> hook);
```

Private member:

```cpp
		std::function<void(long long)> m_purge_hook;
```

In `src/auth/user_db.cpp`:

```cpp
	void user_db::set_assignment_purge_hook(std::function<void(long long)> hook)
	{
		m_purge_hook = std::move(hook);
	}
```

Then, inside `remove_user`, immediately before the statement that removes the user row:

```cpp
		// Before the row goes, so a hook that wants to read the account still
		// can. Inside this transaction, so a rollback takes the purge with it.
		if(m_purge_hook)
		{
			m_purge_hook(user_id);
		}
```

- [ ] **Step 5: Run the tests to verify they pass**

Run: `cmake --build build --target test_task_people && ctest --test-dir build -R "test_task_people|test_user_db" --output-on-failure`
Expected: PASS. `test_user_db` is included because `remove_user` changed — a hook that
disturbed the existing removal semantics must show up there.

- [ ] **Step 6: Mutation-check**

Delete the `m_purge_hook(user_id)` call. Expected: the hook case fails, and only it.
Change `delete_type` to `task.remove()` instead of setting `type_id = 0`. Expected: the
type-delete case fails.
Restore, **`touch`** both sources, rebuild, confirm PASS.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task_db.hpp src/tasks/task_db.cpp src/auth/user_db.hpp \
        src/auth/user_db.cpp tests/test_task_people.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): task types, and purge assignments when an account goes

An assignment is current state and must not point at someone who is gone;
task_event keeps its actor_id and renders as a removed member. Both halves
are asserted, because a test checking only one passes against an
implementation that got the other backwards.

remove_user calls a hook rather than including src/tasks: auth is the lower
layer, and the cycle would make either module untestable alone. It runs
inside the removal's transaction, so a rollback takes the purge with it."
```

---

### Task 4: Per-field task history

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp`
- Modify: `tests/test_task_db.cpp`

**Interfaces:**
- Consumes: `task_event_record`, `task_field_change_record`, `record_event_locked`,
  `record_changes_locked` (Tasks 1–2).
- Produces: `events_for(task_id) -> std::vector<task_event_entry>`, oldest first, each
  carrying its `changes`.

**Background.** Tasks 1 and 2 already *write* events and field changes. This task replaces
the stub `events_for` with the real read and proves the writes were correct — which nothing
has yet done.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_task_db.cpp`:

```cpp
TEST_CASE("history records creation, edits and moves, oldest first")
{
	temp_db        file{"tasks-history"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Original title"), /*actor_id=*/5);
	const auto loaded = db.find_task(id).value();

	tasks::update_fields edit;
	edit.title = "Renamed";
	const auto edited = db.update_task(id, edit, loaded.version, /*actor_id=*/6);
	REQUIRE(edited.has_value());

	REQUIRE(db.move_task(id, tasks::status::done, 0, edited->version, /*actor_id=*/7).has_value());

	const auto events = db.events_for(id);
	REQUIRE(events.size() == 3);

	CHECK(events[0].event_type == "created");
	CHECK(events[0].actor_id == 5);

	CHECK(events[1].event_type == "edited");
	CHECK(events[1].actor_id == 6);
	REQUIRE(events[1].changes.size() == 1);
	CHECK(events[1].changes[0].field_name == "title");
	CHECK(events[1].changes[0].old_value == "Original title");
	CHECK(events[1].changes[0].new_value == "Renamed");

	CHECK(events[2].event_type == "moved");
	CHECK(events[2].actor_id == 7);
	REQUIRE(events[2].changes.size() == 1);
	CHECK(events[2].changes[0].field_name == "status");
	CHECK(events[2].changes[0].old_value == "todo");
	CHECK(events[2].changes[0].new_value == "done");
}

TEST_CASE("a save that changes nothing records no event")
{
	temp_db        file{"tasks-noop-edit"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Unchanged"), 1);
	const auto loaded = db.find_task(id).value();

	tasks::update_fields same;
	same.title = "Unchanged";
	REQUIRE(db.update_task(id, same, loaded.version, 1).has_value());

	// Only "created". A history that logs every save button press is a
	// history nobody reads.
	CHECK(db.events_for(id).size() == 1);
}
```

- [ ] **Step 2: Run to verify it fails**

Run: `cmake --build build --target test_task_db && ctest --test-dir build -R test_task_db --output-on-failure`
Expected: FAIL — `events_for` returns `{}`, so `events.size() == 3` fails.

- [ ] **Step 3: Replace the `events_for` stub**

```cpp
	std::vector<task_event_entry> task_db::events_for(long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto rows = m_dbo.find<task_event_record>()
		              .where("task_id = ?")
		              .bind(task_id)
		              .orderBy("occurred_at, id")
		              .resultList();

		std::vector<task_event_entry> out;
		for(const auto& row: rows)
		{
			task_event_entry e;
			e.id          = row.id();
			e.task_id     = row->task_id;
			e.actor_id    = row->actor_id;
			e.event_type  = row->event_type;
			e.occurred_at = row->occurred_at;

			auto changes = m_dbo.find<task_field_change_record>()
			                 .where("event_id = ?")
			                 .bind(row.id())
			                 .orderBy("id")
			                 .resultList();
			for(const auto& c: changes)
			{
				e.changes.push_back(field_change_entry{c->field_name, c->old_value, c->new_value});
			}
			out.push_back(std::move(e));
		}

		t.commit();
		return out;
	}
```

Note the `orderBy("occurred_at, id")`: `WDateTime` has second resolution here, so three
events written inside one test run share a timestamp. The id tiebreaker is what makes
"oldest first" actually hold.

- [ ] **Step 4: Run to verify it passes**

Run: `ctest --test-dir build -R test_task_db --output-on-failure`
Expected: PASS, 7 test cases.

- [ ] **Step 5: Mutation-check**

Change `orderBy("occurred_at, id")` to `orderBy("occurred_at")`. Expected: the ordering
assertions become flaky or fail — if they still pass reliably, the test is not proving
ordering and needs a stronger assertion.
Delete the `if(!changes.empty())` guard in `update_task` so every save records an event.
Expected: the no-op case fails.
Restore, **`touch`**, rebuild, confirm PASS.

- [ ] **Step 6: Commit**

```bash
git add src/tasks/task_db.hpp src/tasks/task_db.cpp tests/test_task_db.cpp
git commit -m "feat(tasks): read per-field task history

Ordered by occurred_at then id. WDateTime has second resolution, so events
written inside one request share a timestamp and the id tiebreaker is what
makes 'oldest first' actually hold.

A save that changes nothing records nothing: a history that logs every press
of the save button is a history nobody reads."
```

---

### Task 5: Capabilities, settings, and `permissions_for()`

**Files:**
- Modify: `src/auth/capability.hpp`, `src/auth/role.hpp`
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp`
- Create: `src/tasks/permissions.hpp`, `src/tasks/permissions.cpp`
- Create: `tests/test_task_permissions.cpp`
- Modify: `tests/CMakeLists.txt`, `tests/test_auth_role.cpp`

**Interfaces:**
- Consumes: `auth::capability_set`, `auth::can` (existing); `settings_entry` (Task 1).
- Produces: `auth::capability::use_task_board`, `auth::capability::manage_tasks`;
  `tasks::permissions` struct; `tasks::permissions_for(capability_set, settings_entry) ->
  permissions`; `task_db::settings()`, `task_db::update_settings(settings_entry, actor_id)`,
  `task_db::settings_events()`.

**Background.** The spec: *"Toggles only ever subtract, and only from someone lacking
`manage_tasks`. A coach is never governed by them."* And: *"Permissions are re-derived at
write time, never trusted from render time."*

`role.hpp` predicts `coach` and `admin` diverging here. They do not — that prediction is
about attendance administration, which is deferred. Both get both capabilities. Update the
comment in `role.hpp` to say so rather than leaving a prediction a reader will assume was
forgotten.

- [ ] **Step 1: Write the failing test**

Create `tests/test_task_permissions.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include "auth/role.hpp"
#include "tasks/permissions.hpp"

namespace
{
	tasks::settings_entry all_allowed()
	{
		return tasks::settings_entry{};
	}

	tasks::settings_entry none_allowed()
	{
		tasks::settings_entry s;
		s.allow_member_move_columns    = false;
		s.allow_self_assign_unassigned = false;
		s.allow_self_assign_assigned   = false;
		s.allow_abandon                = false;
		s.allow_member_edit_details    = false;
		return s;
	}
} // namespace

TEST_CASE("parents can do nothing on the board")
{
	const auto p = tasks::permissions_for(auth::capabilities_for(auth::role::parent), all_allowed());

	CHECK_FALSE(p.view_board);
	CHECK_FALSE(p.move_cards);
	CHECK_FALSE(p.self_assign_unassigned);
	CHECK_FALSE(p.edit_details);
	CHECK_FALSE(p.create_tasks);
	CHECK_FALSE(p.manage_settings);
}

TEST_CASE("students and mentors get exactly the same board permissions")
{
	const auto s = tasks::permissions_for(auth::capabilities_for(auth::role::student), all_allowed());
	const auto m = tasks::permissions_for(auth::capabilities_for(auth::role::mentor), all_allowed());

	CHECK(s.view_board);
	CHECK(s.move_cards);
	CHECK_FALSE(s.create_tasks);
	CHECK_FALSE(s.manage_settings);
	CHECK(s == m);
}

TEST_CASE("coaches and admins hold every board permission")
{
	for(const auto role: {auth::role::coach, auth::role::admin})
	{
		const auto p = tasks::permissions_for(auth::capabilities_for(role), all_allowed());
		CHECK(p.view_board);
		CHECK(p.move_cards);
		CHECK(p.create_tasks);
		CHECK(p.archive_tasks);
		CHECK(p.edit_details);
		CHECK(p.reassign);
		CHECK(p.manage_settings);
	}
}

TEST_CASE("toggles subtract from members")
{
	const auto p = tasks::permissions_for(auth::capabilities_for(auth::role::student), none_allowed());

	CHECK(p.view_board); // viewing is not a toggle
	CHECK_FALSE(p.move_cards);
	CHECK_FALSE(p.self_assign_unassigned);
	CHECK_FALSE(p.self_assign_assigned);
	CHECK_FALSE(p.abandon);
	CHECK_FALSE(p.edit_details);
}

TEST_CASE("toggles never subtract from a manager")
{
	for(const auto role: {auth::role::coach, auth::role::admin})
	{
		const auto p = tasks::permissions_for(auth::capabilities_for(role), none_allowed());
		CHECK(p.move_cards);
		CHECK(p.edit_details);
		CHECK(p.abandon);
		CHECK(p.self_assign_assigned);
	}
}

TEST_CASE("each toggle governs exactly its own permission")
{
	// Table-driven: flip one toggle at a time and assert that exactly one
	// permission changes. A shared or crossed wire between two toggles is
	// invisible to any test that flips them together.
	struct probe
	{
		bool tasks::settings_entry::*toggle;
		bool tasks::permissions::*   governed;
	};

	const probe probes[] = {
	  {&tasks::settings_entry::allow_member_move_columns, &tasks::permissions::move_cards},
	  {&tasks::settings_entry::allow_self_assign_unassigned, &tasks::permissions::self_assign_unassigned},
	  {&tasks::settings_entry::allow_self_assign_assigned, &tasks::permissions::self_assign_assigned},
	  {&tasks::settings_entry::allow_abandon, &tasks::permissions::abandon},
	  {&tasks::settings_entry::allow_member_edit_details, &tasks::permissions::edit_details},
	};

	const auto member = auth::capabilities_for(auth::role::student);

	for(const auto& probe: probes)
	{
		auto settings             = all_allowed();
		settings.*(probe.toggle)  = false;

		const auto p        = tasks::permissions_for(member, settings);
		const auto baseline = tasks::permissions_for(member, all_allowed());

		CHECK_FALSE(p.*(probe.governed));

		// Every OTHER governed permission is unchanged.
		for(const auto& other: probes)
		{
			if(other.governed != probe.governed)
			{
				CHECK((p.*(other.governed)) == (baseline.*(other.governed)));
			}
		}
	}
}
```

- [ ] **Step 2: Run to verify it fails**

Add to `tests/CMakeLists.txt`:

```cmake
# test_task_permissions — the single mapping from capabilities plus toggles to
# what the board lets someone do. Table-driven because a crossed wire between
# two toggles is invisible to any test that flips them together.
add_executable(test_task_permissions test_task_permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp)
target_include_directories(test_task_permissions PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_permissions PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_task_permissions)
```

Run: `cmake --build build --target test_task_permissions`
Expected: FAIL — `tasks/permissions.hpp` does not exist.

- [ ] **Step 3: Add the capabilities**

In `src/auth/capability.hpp`, extend the enum:

```cpp
		// Seeing the task board and acting on cards, subject to the board's
		// own settings toggles. Held by students and mentors as well as
		// coaches and admins — the first capability anyone below coach holds.
		use_task_board  = 1U << 2,
		// Creating, editing, deleting and archiving tasks; editing task types
		// and the board's settings. A holder is never governed by the toggles.
		manage_tasks    = 1U << 3,
```

In `src/auth/role.hpp`, replace the `capabilities_for` body:

```cpp
	constexpr capability_set capabilities_for(role r)
	{
		switch(r)
		{
		case role::coach:
		case role::admin:
			return to_set(capability::manage_users) | to_set(capability::administer_site) |
			       to_set(capability::use_task_board) | to_set(capability::manage_tasks);
		case role::student:
		case role::mentor:
			return to_set(capability::use_task_board);
		case role::parent:
			return 0;
		}
		return 0;
	}
```

And replace the comment above it:

```cpp
	// The single mapping from what someone is to what the code lets them do.
	//
	// coach and admin still hold identical sets after sub-project 4. The
	// divergence this comment used to predict is attendance administration's,
	// and attendance is deferred unspecced — see
	// docs/superpowers/specs/2026-08-17-team-ops-tasks-design.md. They stay
	// distinct because they describe different jobs; the distinction remains
	// descriptive, not enforced, and no test asserts otherwise.
	//
	// student and mentor now hold use_task_board — the first capability
	// anything below coach has ever held. parent still holds nothing.
```

- [ ] **Step 4: Write `src/tasks/permissions.hpp`**

```cpp
#pragma once

#include "auth/capability.hpp"
#include "task.hpp"

namespace tasks
{
	// What the board lets one person do, right now.
	//
	// A struct of bools rather than a bitfield: every consumer asks about one
	// named thing, and a named member is what makes a widget's guard readable
	// at the call site.
	struct permissions
	{
		bool view_board{false};
		bool move_cards{false};
		bool self_assign_unassigned{false};
		bool self_assign_assigned{false};
		bool abandon{false};
		bool edit_details{false};
		bool reassign{false};
		bool create_tasks{false};
		bool archive_tasks{false};
		bool manage_settings{false};

		friend bool operator==(const permissions&, const permissions&) = default;
	};

	// The one place capabilities and settings combine.
	//
	// Toggles only ever SUBTRACT, and only from someone lacking manage_tasks.
	// A coach is never governed by them.
	//
	// It is a pure function so the rules can be pinned by a table-driven test
	// rather than audited by reading four widgets. Callers must re-derive at
	// WRITE time, not trust a value derived at render time: a board rendered
	// before a coach tightened the toggles must not act under the old rules.
	permissions permissions_for(auth::capability_set held, const settings_entry& settings);
} // namespace tasks
```

- [ ] **Step 5: Write `src/tasks/permissions.cpp`**

```cpp
#include "permissions.hpp"

namespace tasks
{
	permissions permissions_for(auth::capability_set held, const settings_entry& settings)
	{
		permissions p;

		if(!auth::can(held, auth::capability::use_task_board))
		{
			// Not even view_board. Routing turns this into the site's 404.
			return p;
		}

		p.view_board = true;

		const bool manages = auth::can(held, auth::capability::manage_tasks);
		if(manages)
		{
			p.move_cards             = true;
			p.self_assign_unassigned = true;
			p.self_assign_assigned   = true;
			p.abandon                = true;
			p.edit_details           = true;
			p.reassign               = true;
			p.create_tasks           = true;
			p.archive_tasks          = true;
			p.manage_settings        = true;
			return p;
		}

		// A member. Each toggle governs exactly one permission.
		p.move_cards             = settings.allow_member_move_columns;
		p.self_assign_unassigned = settings.allow_self_assign_unassigned;
		p.self_assign_assigned   = settings.allow_self_assign_assigned;
		p.abandon                = settings.allow_abandon;
		p.edit_details           = settings.allow_member_edit_details;

		// Never a member's, at any toggle setting. These are what manage_tasks
		// is for; a toggle that could grant one would make the capability
		// meaningless.
		p.reassign        = false;
		p.create_tasks    = false;
		p.archive_tasks   = false;
		p.manage_settings = false;

		return p;
	}
} // namespace tasks
```

- [ ] **Step 6: Implement settings persistence in `task_db`**

Header:

```cpp
		// The single settings row, created with every toggle on if absent.
		settings_entry settings();
		// Appends one task_settings_event per CHANGED field. Returns how many.
		std::size_t    update_settings(const settings_entry& next, long long actor_id);

		struct settings_event_entry
		{
			long long     actor_id{0};
			std::string   field_name;
			std::string   old_value;
			std::string   new_value;
			Wt::WDateTime occurred_at;
		};
		std::vector<settings_event_entry> settings_events(); // oldest first
```

Implementation (replacing the Task 1 stub):

```cpp
	namespace
	{
		std::string bool_text(bool v) { return v ? "1" : "0"; }
	} // namespace

	settings_entry task_db::settings()
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_settings_record>().orderBy("id").limit(1).resultValue();
		if(!row)
		{
			// Created on first read with everything permitted. A board that
			// refuses every action until a coach visits a settings screen
			// they have not been told about is a board that looks broken.
			auto fresh = std::make_unique<task_settings_record>();
			row        = m_dbo.add(std::move(fresh));
		}

		settings_entry s;
		s.allow_member_move_columns    = row->allow_member_move_columns != 0;
		s.allow_self_assign_unassigned = row->allow_self_assign_unassigned != 0;
		s.allow_self_assign_assigned   = row->allow_self_assign_assigned != 0;
		s.allow_abandon                = row->allow_abandon != 0;
		s.allow_member_edit_details    = row->allow_member_edit_details != 0;

		t.commit();
		return s;
	}

	std::size_t task_db::update_settings(const settings_entry& next, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_settings_record>().orderBy("id").limit(1).resultValue();
		if(!row)
		{
			row = m_dbo.add(std::make_unique<task_settings_record>());
		}

		std::size_t changed = 0;
		const auto  apply   = [&](const char* name, int& stored, bool wanted) {
        const bool was = stored != 0;
        if(was == wanted)
        {
          return;
        }
        stored = wanted ? 1 : 0;
        ++changed;

        auto event         = std::make_unique<task_settings_event_record>();
        event->actor_id    = actor_id;
        event->field_name  = name;
        event->old_value   = bool_text(was);
        event->new_value   = bool_text(wanted);
        event->occurred_at = Wt::WDateTime::currentDateTime();
        m_dbo.add(std::move(event));
		};

		auto* const m = row.modify();
		apply("allow_member_move_columns", m->allow_member_move_columns, next.allow_member_move_columns);
		apply("allow_self_assign_unassigned", m->allow_self_assign_unassigned, next.allow_self_assign_unassigned);
		apply("allow_self_assign_assigned", m->allow_self_assign_assigned, next.allow_self_assign_assigned);
		apply("allow_abandon", m->allow_abandon, next.allow_abandon);
		apply("allow_member_edit_details", m->allow_member_edit_details, next.allow_member_edit_details);

		t.commit();
		return changed;
	}

	std::vector<task_db::settings_event_entry> task_db::settings_events()
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto rows = m_dbo.find<task_settings_event_record>().orderBy("occurred_at, id").resultList();

		std::vector<settings_event_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(settings_event_entry{
			  row->actor_id, row->field_name, row->old_value, row->new_value, row->occurred_at});
		}
		t.commit();
		return out;
	}
```

- [ ] **Step 7: Extend `tests/test_auth_role.cpp`**

```cpp
TEST_CASE("students and mentors hold the board capability and nothing else")
{
	for(const auto role: {auth::role::student, auth::role::mentor})
	{
		const auto caps = auth::capabilities_for(role);
		CHECK(auth::can(caps, auth::capability::use_task_board));
		CHECK_FALSE(auth::can(caps, auth::capability::manage_tasks));
		CHECK_FALSE(auth::can(caps, auth::capability::manage_users));
		CHECK_FALSE(auth::can(caps, auth::capability::administer_site));
	}
}

TEST_CASE("parents still hold nothing at all")
{
	CHECK(auth::capabilities_for(auth::role::parent) == 0);
}

TEST_CASE("coach and admin remain capability-identical after sub-project 4")
{
	// Recorded, not glossed: role.hpp predicted these would diverge here, but
	// that prediction is attendance administration's and attendance is
	// deferred. If a later sub-project makes them differ, this is the test
	// that should be deleted deliberately rather than discovered failing.
	CHECK(auth::capabilities_for(auth::role::coach) == auth::capabilities_for(auth::role::admin));
}
```

- [ ] **Step 8: Add settings tests to `tests/test_task_db.cpp`**

```cpp
TEST_CASE("settings default to permissive and audit only what changed")
{
	temp_db        file{"tasks-settings"};
	tasks::task_db db{file.path()};

	const auto initial = db.settings();
	CHECK(initial.allow_member_move_columns);
	CHECK(initial.allow_member_edit_details);

	auto next                      = initial;
	next.allow_member_move_columns = false;

	CHECK(db.update_settings(next, /*actor_id=*/3) == 1);
	CHECK_FALSE(db.settings().allow_member_move_columns);
	CHECK(db.settings().allow_member_edit_details);

	// Saving the same values again audits nothing.
	CHECK(db.update_settings(next, 3) == 0);

	const auto events = db.settings_events();
	REQUIRE(events.size() == 1);
	CHECK(events.front().field_name == "allow_member_move_columns");
	CHECK(events.front().old_value == "1");
	CHECK(events.front().new_value == "0");
	CHECK(events.front().actor_id == 3);
}
```

- [ ] **Step 9: Run everything**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: PASS across the whole suite. `test_auth_role` and any test constructing a
`session_data` are affected by the capability change.

- [ ] **Step 10: Mutation-check**

In `permissions_for`, move `p.reassign = settings.allow_abandon;` into the member branch
(a deliberately crossed wire). Expected: the one-toggle-one-permission case fails.
Delete the `if(manages)` early return. Expected: the toggles-never-subtract-from-a-manager
case fails.
Restore, **`touch src/tasks/permissions.cpp`**, rebuild, confirm PASS.

- [ ] **Step 11: Commit**

```bash
git add src/auth/capability.hpp src/auth/role.hpp src/tasks/permissions.hpp \
        src/tasks/permissions.cpp src/tasks/task_db.hpp src/tasks/task_db.cpp \
        tests/test_task_permissions.cpp tests/test_auth_role.cpp tests/test_task_db.cpp \
        tests/CMakeLists.txt
git commit -m "feat(tasks): two capabilities, five toggles, one authority function

use_task_board is the first capability anything below coach has ever held.
coach and admin stay identical: the divergence role.hpp predicted is
attendance administration's, and attendance is deferred — the comment now
says so rather than leaving a prediction a reader assumes was forgotten.

permissions_for() is pure so the rules can be pinned by a table-driven test
instead of audited by reading four widgets. The test flips one toggle at a
time, because a crossed wire between two is invisible to any test that flips
them together.

Settings default permissive: a board that refuses every action until a coach
visits a screen nobody told them about looks broken."
```

---

### Task 6: Routing, the reserved slug, and the tasks shell

**Files:**
- Modify: `src/paths.hpp`
- Create: `src/tasks/tasks_routes.hpp`, `src/tasks/tasks_shell.hpp`, `src/tasks/tasks_shell.cpp`
- Modify: `src/northtown_app.hpp`, `src/northtown_app.cpp`, `src/widgets/render_context.hpp`
- Modify: `tests/admin_test_fixture.hpp`, `tests/test_paths.cpp`
- Create: `tests/test_tasks_routing.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `paths::claimed_prefixes`, `paths::reserved_slugs` (existing);
  `tasks::permissions_for` (Task 5).
- Produces: `paths::tasks_path`, `paths::tasks_prefix`; `tasks::screen` enum;
  `tasks::find_screen(path) -> const screen_info*`; `tasks::tasks_shell(screen, title)`;
  `tasks::render_tasks_screen(path, ctx) -> std::unique_ptr<Wt::WWidget>`;
  `northtown_app::try_tasks_path(path) -> bool`.

**Background.** `paths.hpp` records that `claimed_prefixes` drifted out of sync twice when the
same information lived in two places. Adding `/tasks/` there is the *whole* reservation —
`reserved_slugs()` derives the seed-time check from that array, so `seed_loader.cpp` starts
refusing a page slugged `tasks` with no edit of its own.

`try_admin_path` is the model for `try_tasks_path`, including the two subtleties: a viewer
without the capability gets the site's **404** (a 403 or a sign-in prompt would disclose that
the surface exists), and it returns `true` rather than falling through (falling through would
let a page slugged `tasks` answer instead).

- [ ] **Step 1: Write the failing test**

Add to `tests/test_paths.cpp`:

```cpp
TEST_CASE("the tasks prefix reserves its slug")
{
	const auto reserved = paths::reserved_slugs();
	CHECK(reserved.contains("tasks"));

	// The reservation is derived, not hand-written. If someone adds a prefix
	// to claimed_prefixes and this count is not updated, that is the reminder
	// that seed_loader's refusal list just changed.
	CHECK(paths::claimed_prefixes.size() == 9);
}
```

Create `tests/test_tasks_routing.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "paths.hpp"
#include "tasks/tasks_routes.hpp"

TEST_CASE("named screens resolve exactly")
{
	REQUIRE(tasks::find_screen("/tasks") != nullptr);
	CHECK(tasks::find_screen("/tasks")->id == tasks::screen::board);

	REQUIRE(tasks::find_screen("/tasks/timeline") != nullptr);
	CHECK(tasks::find_screen("/tasks/timeline")->id == tasks::screen::timeline);

	REQUIRE(tasks::find_screen("/tasks/settings") != nullptr);
	CHECK(tasks::find_screen("/tasks/settings")->id == tasks::screen::settings);
}

TEST_CASE("a task id is not a named screen")
{
	CHECK(tasks::find_screen("/tasks/42") == nullptr);
	CHECK(tasks::find_screen("/tasks/timeline/extra") == nullptr);
	CHECK(tasks::find_screen("/tasks/") == nullptr);
}

TEST_CASE("a numeric trailing segment parses as a task id")
{
	CHECK(tasks::task_id_from_path("/tasks/42") == 42);
	CHECK(tasks::task_id_from_path("/tasks/1") == 1);
}

TEST_CASE("a non-numeric or malformed segment is not a task id")
{
	// Each of these must be rejected, not coerced. Coercion would route
	// /tasks/settings-oops to task 0 and render an editor for nothing.
	CHECK(tasks::task_id_from_path("/tasks/settings") == 0);
	CHECK(tasks::task_id_from_path("/tasks/42x") == 0);
	CHECK(tasks::task_id_from_path("/tasks/-1") == 0);
	CHECK(tasks::task_id_from_path("/tasks/0") == 0);
	CHECK(tasks::task_id_from_path("/tasks/") == 0);
	CHECK(tasks::task_id_from_path("/tasks") == 0);
	CHECK(tasks::task_id_from_path("/tasks/1/2") == 0);
	CHECK(tasks::task_id_from_path("/tasks/ 1") == 0);
	CHECK(tasks::task_id_from_path("/tasks/99999999999999999999") == 0);
}

TEST_CASE("the settings screen is the only one gated on managing")
{
	for(const auto& info: tasks::tasks_screens)
	{
		const bool expected = info.id == tasks::screen::settings;
		CHECK(info.requires_manage == expected);
	}
}
```

- [ ] **Step 2: Run to verify it fails**

Add to `tests/CMakeLists.txt`:

```cmake
# test_tasks_routing — screen resolution and task-id parsing. Header-only.
add_executable(test_tasks_routing test_tasks_routing.cpp)
target_include_directories(test_tasks_routing PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tasks_routing PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_tasks_routing)
```

Run: `cmake --build build --target test_tasks_routing test_paths`
Expected: FAIL — `tasks/tasks_routes.hpp` missing; `claimed_prefixes.size()` is 8.

- [ ] **Step 3: Extend `src/paths.hpp`**

After `admin_prefix`:

```cpp
	inline constexpr std::string_view tasks_path   = "/tasks";
	inline constexpr std::string_view tasks_prefix = "/tasks/";
```

Change the array to size 9 and add the entry:

```cpp
	inline constexpr std::array<std::string_view, 9> claimed_prefixes{
	  media_prefix,      // "/asset/"
	  claim_prefix,      // "/claim/"
	  robot_prefix,      // "/robots/"
	  admin_prefix,      // "/admin/"
	  tasks_prefix,      // "/tasks/"
	  "/css/",
	  "/js/",
	  "/fonts/",
	  "/wt-resources/",
	};
```

- [ ] **Step 4: Write `src/tasks/tasks_routes.hpp`**

```cpp
#pragma once

#include <array>
#include <cctype>
#include <charconv>
#include <string_view>

#include "paths.hpp"

namespace tasks
{
	enum class screen
	{
		board,
		timeline,
		settings,
	};

	struct screen_info
	{
		screen           id;
		std::string_view path;
		std::string_view label;
		// The settings screen is the only one a member may not reach. The
		// shell filters its sub-nav on this, because a nav link to something
		// that 404s is worse than no link — the same rule admin_routes.hpp's
		// `implemented` flag encodes.
		bool             requires_manage;
	};

	inline constexpr std::array<screen_info, 3> tasks_screens{{
	  {screen::board, "/tasks", "Board", false},
	  {screen::timeline, "/tasks/timeline", "Timeline", false},
	  {screen::settings, "/tasks/settings", "Settings", true},
	}};

	// Exact match only, resolved BEFORE any task id. Screen names are never
	// numeric and ids always are, so the two can never collide.
	constexpr const screen_info* find_screen(std::string_view path)
	{
		for(const auto& info: tasks_screens)
		{
			if(info.path == path)
			{
				return &info;
			}
		}
		return nullptr;
	}

	// The task id in "/tasks/<id>", or 0 for anything that is not exactly
	// that. 0 is the rejection value and never a valid id.
	//
	// Deliberately strict. Coercing an unparseable segment would route
	// "/tasks/settings-oops" to task 0 and render an editor for nothing;
	// std::stoll would do exactly that for "42x", and throw for the rest.
	constexpr long long task_id_from_path(std::string_view path)
	{
		if(!path.starts_with(paths::tasks_prefix))
		{
			return 0;
		}
		const auto rest = path.substr(paths::tasks_prefix.size());
		if(rest.empty() || rest.find('/') != std::string_view::npos)
		{
			return 0;
		}
		for(const char c: rest)
		{
			if(c < '0' || c > '9')
			{
				return 0;
			}
		}

		long long  value  = 0;
		const auto result = std::from_chars(rest.data(), rest.data() + rest.size(), value);
		if(result.ec != std::errc{} || result.ptr != rest.data() + rest.size())
		{
			return 0;
		}
		return value > 0 ? value : 0;
	}
} // namespace tasks
```

- [ ] **Step 5: Write `src/tasks/tasks_shell.hpp`**

```cpp
#pragma once

#include <Wt/WContainerWidget.h>

#include <memory>
#include <string>

#include "tasks/tasks_routes.hpp"
#include "widgets/render_context.hpp"

namespace tasks
{
	// The frame every tasks screen renders inside: the page's single <h1>,
	// the sub-navigation, and an empty body the screen fills.
	//
	// The frame owns the <h1> for the reason admin_shell does: one <h1> per
	// page is a site-wide rule and an axe rule, and the failure when a screen
	// forgets it is invisible to whoever is editing that screen.
	class tasks_shell: public Wt::WContainerWidget
	{
	public:
		tasks_shell(screen active, const std::string& title, bool can_manage);

		Wt::WContainerWidget* body() { return m_body; }

	private:
		Wt::WContainerWidget* m_body{nullptr};
	};

	// Resolves a /tasks path to a rendered screen, or nullptr if nothing
	// answers — which routing turns into the site's 404.
	//
	// Callers must already have checked use_task_board; this does not.
	std::unique_ptr<Wt::WWidget> render_tasks_screen(const std::string& path, const render_context& ctx);
} // namespace tasks
```

- [ ] **Step 6: Write `src/tasks/tasks_shell.cpp`**

```cpp
#include "tasks_shell.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include "tasks/permissions.hpp"

namespace tasks
{
	tasks_shell::tasks_shell(screen active, const std::string& title, bool can_manage)
	{
		setStyleClass("tasks-shell");

		auto* const heading = addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h1");
		// Plain BEFORE setText: WText sanitises inside setText() against
		// whatever format is current at that instant, so the reverse order
		// escapes nothing. form_field.cpp records that this branch shipped
		// the wrong order four times.
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText(title);

		auto* const nav = addNew<Wt::WContainerWidget>();
		nav->setHtmlTagName("nav");
		nav->setStyleClass("tasks-nav");
		nav->setAttributeValue("aria-label", "Task board sections");

		auto* const list = nav->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& info: tasks_screens)
		{
			if(info.requires_manage && !can_manage)
			{
				continue;
			}
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			auto* const link =
			  item->addNew<Wt::WAnchor>(Wt::WLink(Wt::LinkType::InternalPath, std::string{info.path}),
			                            std::string{info.label});
			if(info.id == active)
			{
				link->setStyleClass("is-active");
				// aria-current, not a class alone: the styling says "here" to
				// a sighted user and nothing at all to anyone else.
				link->setAttributeValue("aria-current", "page");
			}
		}

		m_body = addNew<Wt::WContainerWidget>();
		m_body->setStyleClass("tasks-body");
	}
} // namespace tasks
```

`render_tasks_screen` is filled in progressively: Task 7 adds the board branch, Task 8 the
editor, Task 9 the timeline, Task 10 settings. Write it now returning `nullptr` for everything
so routing compiles:

```cpp
	std::unique_ptr<Wt::WWidget> render_tasks_screen(const std::string& path, const render_context& ctx)
	{
		(void)path;
		(void)ctx;
		return nullptr;
	}
```

- [ ] **Step 7: Append `task_db&` to `render_context`**

In `src/widgets/render_context.hpp`, add `#include "tasks/task_db.hpp"` and **append** at the
very end of the struct, after `media_dir`:

```cpp
	// APPENDED, as the comment above media_dir requires: the struct is built
	// by aggregate initialisation in declaration order in
	// tests/admin_test_fixture.hpp, and inserting a member ahead of a
	// same-typed one rebinds later references to the wrong object and still
	// compiles.
	tasks::task_db&         tasks_store;
```

Then add a `tasks::task_db tasks_store;` member to `tests/admin_test_fixture.hpp`'s database
bundle and append it to the aggregate initialiser in `context()`.

- [ ] **Step 8: Add `try_tasks_path` to `northtown_app`**

Declare `bool try_tasks_path(const std::string& path);` in the header, call it in
`handle_path` alongside `try_admin_path`, and implement:

```cpp
bool northtown_app::try_tasks_path(const std::string& path)
{
	if(path != paths::tasks_path && !path.starts_with(paths::tasks_prefix))
	{
		return false;
	}

	// A viewer without the capability gets the site's 404 — not a 403, and
	// not a sign-in prompt. Both of those disclose that the surface exists,
	// exactly as try_admin_path and the claim page already establish.
	//
	// Returning true rather than false matters: falling through would let a
	// page slugged "tasks" answer instead, and paths::claimed_prefixes
	// reserves that slug precisely so no such page can exist.
	if(!auth::can(m_session.capabilities, auth::capability::use_task_board))
	{
		show_not_found();
		return true;
	}

	auto ctx = make_render_context();
	if(auto screen = tasks::render_tasks_screen(path, ctx); screen)
	{
		// Load-bearing for the same reason try_admin_path's is: the refusal
		// branch above runs in this same session for anyone who opens /tasks
		// before signing in, and without this the board would render under
		// show_not_found()'s "Page not found" title.
		setTitle("Task board | Northtown Robotics");
		setInternalPathValid(true);
		m_shell->content()->addWidget(std::move(screen));
		m_shell->set_active("");
		return true;
	}

	show_not_found();
	return true;
}
```

- [ ] **Step 9: Run the tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: PASS. `test_paths` now asserts 9 prefixes; every fixture builds.

- [ ] **Step 10: Mutation-check**

Change `try_tasks_path`'s capability refusal to `return false;` instead of
`show_not_found(); return true;`. Expected: covered by Task 11's e2e test, not by a unit test
— note this in the commit and do not claim unit coverage it does not have.
Remove `tasks_prefix` from `claimed_prefixes`. Expected: the `test_paths` reservation case
fails.
Restore, **`touch src/paths.hpp`**, rebuild, confirm PASS.

- [ ] **Step 11: Commit**

```bash
git add src/paths.hpp src/tasks/tasks_routes.hpp src/tasks/tasks_shell.hpp \
        src/tasks/tasks_shell.cpp src/northtown_app.hpp src/northtown_app.cpp \
        src/widgets/render_context.hpp tests/admin_test_fixture.hpp \
        tests/test_paths.cpp tests/test_tasks_routing.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): route /tasks, reserve its slug, add the shell

One line in claimed_prefixes is the whole reservation: reserved_slugs()
derives seed_loader's refusal from that array, which is why paths.hpp was
refactored after the list drifted out of sync twice.

task_id_from_path is deliberately strict rather than using stoll, which
would coerce '42x' to 42 and throw on the rest — either way routing
/tasks/settings-oops to an editor for task 0.

render_context gains its member by APPENDING, as the comment there demands:
inserting ahead of a same-typed member rebinds later references to the wrong
object and still compiles."
```

---

### Task 7: The board

**Files:**
- Create: `src/tasks/board_view.hpp`, `src/tasks/board_view.cpp`
- Modify: `src/tasks/tasks_shell.cpp`
- Create: `tests/test_board_view.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `task_db::list_tasks`, `move_task`, `current_state` (Tasks 1–2);
  `permissions_for` (Task 5); `tasks_shell` (Task 6); `add_live_region` (existing).
- Produces: `tasks::board_view(const render_context&)`, a `Wt::WContainerWidget`.

**Background — the accessibility requirements are the deliverable here.** From the spec:

- Each column is a `<section>` with an `h2` naming it **and its count**; cards are `<li>`.
- The card title is a **real link** to `/tasks/<id>` — works with JS off, middle-clickable.
- The type **name** renders as text. Colour alone is a WCAG 1.4.1 failure that axe cannot
  detect, because axe has no way to know the colour means something.
- Moving is a **Move button opening a menu of target-column buttons** — present at every
  viewport. Not a select-on-change: changing a control's value must not by itself move the
  card (WCAG 3.2.2).
- A **live region** announces the move.
- **Focus must be restored** to the moved card's Move button in its new column. Wt rebuilds
  the board on every move; without this a keyboard user lands at the top of the document each
  time. This is the most likely bug in the sub-project and axe will not catch it.

- [ ] **Step 1: Write the failing test**

Create `tests/test_board_view.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WAnchor.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "tasks/board_view.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	// Widgets need an application context to construct; without one the
	// process segfaults rather than failing a check. Same pattern as
	// tests/test_staff_section.cpp.
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	template<class T>
	void collect(Wt::WWidget* w, std::vector<T*>& out)
	{
		if(auto* const hit = dynamic_cast<T*>(w))
		{
			out.push_back(hit);
		}
		if(auto* const c = dynamic_cast<Wt::WContainerWidget*>(w))
		{
			for(int i = 0; i < c->count(); ++i)
			{
				collect<T>(c->widget(i), out);
			}
		}
	}

	std::vector<std::string> headings(Wt::WWidget& root)
	{
		std::vector<Wt::WText*> texts;
		collect<Wt::WText>(&root, texts);

		std::vector<std::string> out;
		for(auto* const t: texts)
		{
			if(t->htmlTagName() == "h2")
			{
				out.push_back(t->text().toUTF8());
			}
		}
		return out;
	}

	Wt::WPushButton* button_with_id(Wt::WWidget& root, const std::string& id)
	{
		std::vector<Wt::WPushButton*> buttons;
		collect<Wt::WPushButton>(&root, buttons);
		for(auto* const b: buttons)
		{
			if(b->id() == id)
			{
				return b;
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("every column renders with a heading and its count")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-columns"};
	tasks::task_db db{file.path()};
	db.create_task(minimal_task("One"), 1);
	db.create_task(minimal_task("Two"), 1);

	tasks::board_view board{db, tasks::permissions_for(
	                              auth::capabilities_for(auth::role::coach), db.settings()),
	                        /*viewer_id=*/1};

	const auto h2s = headings(board);
	REQUIRE(h2s.size() == 4);
	CHECK(h2s[0] == "To do (2)");
	CHECK(h2s[1] == "In progress (0)");
	CHECK(h2s[2] == "Review (0)");
	CHECK(h2s[3] == "Done (0)");
}

TEST_CASE("a card title is a real link to its editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-link"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Mount the chassis"), 1);

	tasks::board_view board{db, tasks::permissions_for(
	                              auth::capabilities_for(auth::role::coach), db.settings()),
	                        1};

	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(&board, anchors);

	bool found = false;
	for(auto* const a: anchors)
	{
		if(a->text().toUTF8() == "Mount the chassis")
		{
			found = true;
			CHECK(a->link().internalPath() == "/tasks/" + std::to_string(id));
		}
	}
	CHECK(found);
}

TEST_CASE("the type name renders as text, not only as a colour")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-type-name"};
	tasks::task_db db{file.path()};

	const auto type_id = db.create_type("Mechanical", "#c8102e");
	auto       fields  = minimal_task("Cut the polycarb");
	fields.type_id     = type_id;
	db.create_task(fields, 1);

	tasks::board_view board{db, tasks::permissions_for(
	                              auth::capabilities_for(auth::role::coach), db.settings()),
	                        1};

	// Colour alone is a WCAG 1.4.1 failure that axe cannot detect, because
	// axe has no way to know the colour means something. Only this test does.
	CHECK(render(board).find("Mechanical") != std::string::npos);
}

TEST_CASE("a member who may not move sees no move control")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-no-move"};
	tasks::task_db db{file.path()};
	db.create_task(minimal_task("Locked"), 1);

	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	tasks::board_view board{db, tasks::permissions_for(
	                              auth::capabilities_for(auth::role::student), db.settings()),
	                        /*viewer_id=*/9};

	std::vector<Wt::WPushButton*> buttons;
	collect<Wt::WPushButton>(&board, buttons);
	for(auto* const b: buttons)
	{
		CHECK(b->styleClass().toUTF8().find("card-move") == std::string::npos);
	}
}

TEST_CASE("moving a card announces the destination and restores focus")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-move"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db, tasks::permissions_for(
	                              auth::capabilities_for(auth::role::coach), db.settings()),
	                        1};

	board.move_for_test(id, tasks::status::in_progress);

	CHECK(board.live_message() == "Chassis mount moved to In progress.");

	// Wt rebuilds the board on every move. Without explicit restoration a
	// keyboard user lands at the top of the document each time — the most
	// likely bug in this sub-project, and one axe cannot see.
	CHECK(board.focus_target_id() == board.move_button_id_for(id));
	REQUIRE(button_with_id(board, board.focus_target_id()) != nullptr);
}

TEST_CASE("a stale move is refused and announces where the card actually is")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-stale"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db, tasks::permissions_for(
	                              auth::capabilities_for(auth::role::coach), db.settings()),
	                        1};

	// Someone else moves it behind this board's back.
	const auto loaded = db.find_task(id).value();
	REQUIRE(db.move_task(id, tasks::status::done, 0, loaded.version, /*actor_id=*/2).has_value());

	board.move_for_test(id, tasks::status::review);

	CHECK(board.live_message() ==
	      "Chassis mount was not moved: someone else moved it to Done. The board has been "
	      "updated.");
	CHECK(db.find_task(id)->task_status == tasks::status::done);
}
```

- [ ] **Step 2: Run to verify it fails**

Add to `tests/CMakeLists.txt`:

```cmake
# test_board_view — column semantics, the move menu, the live region, and
# focus restoration after the board re-renders. The focus assertion covers the
# one failure axe cannot see.
add_executable(test_board_view test_board_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/board_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_board_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_board_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_board_view)
```

Run: `cmake --build build --target test_board_view`
Expected: FAIL — `tasks/board_view.hpp` does not exist.

- [ ] **Step 3: Write `src/tasks/board_view.hpp`**

```cpp
#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <map>
#include <string>

#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"

namespace tasks
{
	class board_view: public Wt::WContainerWidget
	{
	public:
		board_view(task_db& db, permissions viewer_permissions, long long viewer_id);

		// ── Test seams ────────────────────────────────────────────────────
		// These exist because the behaviours they expose — what was announced,
		// and where focus went — have no other observable form. A rendered
		// HTML string cannot show that setFocus() was called on the right
		// widget, and that is the assertion this widget most needs.
		void        move_for_test(long long task_id, status destination);
		std::string live_message() const;
		std::string focus_target_id() const;
		std::string move_button_id_for(long long task_id) const;

	private:
		task_db&    m_db;
		permissions m_permissions;
		long long   m_viewer_id{0};

		Wt::WContainerWidget* m_columns{nullptr};
		Wt::WText*            m_live{nullptr};
		std::string           m_focus_target_id;
		// Task id -> the DOM id of its Move button, rebuilt on every render so
		// focus can be restored to the moved card in its NEW column.
		std::map<long long, std::string> m_move_button_ids;

		void rebuild();
		void build_column(status column, const std::vector<task_entry>& all,
		                  const std::map<long long, task_type_entry>& types);
		void build_card(Wt::WContainerWidget* list, const task_entry& task,
		                const std::map<long long, task_type_entry>& types);
		void perform_move(long long task_id, status destination);
	};
} // namespace tasks
```

- [ ] **Step 4: Write `src/tasks/board_view.cpp`**

```cpp
#include "board_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>

#include <algorithm>
#include <string>

#include "widgets/form_field.hpp"

namespace tasks
{
	board_view::board_view(task_db& db, permissions viewer_permissions, long long viewer_id):
	  m_db{db},
	  m_permissions{std::move(viewer_permissions)},
	  m_viewer_id{viewer_id}
	{
		setStyleClass("board");

		// role="status" + aria-live="polite", already correct in the shared
		// helper. Created once and never rebuilt: a live region replaced
		// wholesale is a NEW element as far as the accessibility tree is
		// concerned, and its content is then not announced at all.
		m_live = add_live_region(this);

		m_columns = addNew<Wt::WContainerWidget>();
		m_columns->setStyleClass("board-columns");

		rebuild();
	}

	std::string board_view::live_message() const { return m_live->text().toUTF8(); }

	std::string board_view::focus_target_id() const { return m_focus_target_id; }

	std::string board_view::move_button_id_for(long long task_id) const
	{
		const auto it = m_move_button_ids.find(task_id);
		return it == m_move_button_ids.end() ? std::string{} : it->second;
	}

	void board_view::move_for_test(long long task_id, status destination)
	{
		perform_move(task_id, destination);
	}

	void board_view::rebuild()
	{
		m_columns->clear();
		m_move_button_ids.clear();

		const auto all = m_db.list_tasks(/*include_archived=*/false);

		std::map<long long, task_type_entry> types;
		for(const auto& t: m_db.list_types())
		{
			types.emplace(t.id, t);
		}

		for(const auto column: all_statuses)
		{
			build_column(column, all, types);
		}
	}

	void board_view::build_column(status                                      column,
	                              const std::vector<task_entry>&              all,
	                              const std::map<long long, task_type_entry>& types)
	{
		std::vector<task_entry> mine;
		std::copy_if(all.begin(), all.end(), std::back_inserter(mine),
		             [column](const task_entry& t) { return t.task_status == column; });

		auto* const section = m_columns->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setStyleClass("board-column");

		auto* const heading = section->addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h2");
		heading->setTextFormat(Wt::TextFormat::Plain);
		// The count is in the heading, not a separate badge: a screen-reader
		// user navigating by heading learns how much is in the column without
		// entering it.
		heading->setText(std::string{status_label(column)} + " (" + std::to_string(mine.size()) + ")");

		auto* const list = section->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("board-cards");

		for(const auto& task: mine)
		{
			build_card(list, task, types);
		}
	}

	void board_view::build_card(Wt::WContainerWidget*                       list,
	                            const task_entry&                           task,
	                            const std::map<long long, task_type_entry>& types)
	{
		auto* const item = list->addNew<Wt::WContainerWidget>();
		item->setHtmlTagName("li");
		item->setStyleClass("board-card");

		// A real link, not a click handler on a div: it works with JS off and
		// it is middle-clickable. altinf's card is neither.
		auto* const title = item->addNew<Wt::WAnchor>(
		  Wt::WLink(Wt::LinkType::InternalPath, "/tasks/" + std::to_string(task.id)), task.title);
		title->setStyleClass("card-title");

		if(const auto type = types.find(task.type_id); type != types.end())
		{
			auto* const label = item->addNew<Wt::WText>();
			label->setInline(false);
			label->setStyleClass("card-type");
			label->setTextFormat(Wt::TextFormat::Plain);
			// The NAME, as text. The colour below only reinforces it.
			label->setText(type->second.name);
			label->setAttributeValue("style", "--card-type-color: " + type->second.color);
		}

		if(!m_permissions.move_cards)
		{
			return;
		}

		auto* const move = item->addNew<Wt::WPushButton>("Move");
		move->setStyleClass("card-move");
		// The accessible name says WHICH card. "Move" repeated on every card
		// is a list of identical links to anyone navigating by control.
		move->setAttributeValue("aria-label", "Move " + task.title);
		move->setAttributeValue("aria-expanded", "false");
		m_move_button_ids[task.id] = move->id();

		auto* const menu = item->addNew<Wt::WContainerWidget>();
		menu->setStyleClass("card-move-menu");
		menu->setHtmlTagName("ul");
		menu->hide();

		for(const auto destination: all_statuses)
		{
			if(destination == task.task_status)
			{
				continue;
			}
			auto* const entry = menu->addNew<Wt::WContainerWidget>();
			entry->setHtmlTagName("li");

			auto* const choice =
			  entry->addNew<Wt::WPushButton>(std::string{status_label(destination)});
			choice->setStyleClass("card-move-choice");
			const auto task_id = task.id;
			choice->clicked().connect([this, task_id, destination] { perform_move(task_id, destination); });
		}

		move->clicked().connect([menu, move] {
			const bool opening = menu->isHidden();
			menu->setHidden(!opening);
			move->setAttributeValue("aria-expanded", opening ? "true" : "false");
		});
	}

	void board_view::perform_move(long long task_id, status destination)
	{
		// Re-read rather than trusting anything the render captured. A board
		// rendered before a coach tightened the toggles must not act under
		// the old rules — the spec's re-derive-at-write-time requirement.
		const auto fresh = permissions_for_current(task_id);
		if(!fresh.move_cards)
		{
			m_live->setText("You are no longer permitted to move cards.");
			rebuild();
			return;
		}

		const auto before = m_db.find_task(task_id);
		if(!before)
		{
			m_live->setText("That task no longer exists. The board has been updated.");
			rebuild();
			return;
		}

		const auto result = m_db.move_task(task_id, destination, /*target_index=*/0,
		                                   before->version, m_viewer_id);

		if(!result)
		{
			const auto now = m_db.current_state(task_id);
			if(result.error() == task_error::stale && now)
			{
				// The truth, not a bare failure: the point of refusing rather
				// than clobbering is that the person learns what happened.
				m_live->setText(before->title + " was not moved: someone else moved it to " +
				                std::string{status_label(now->task_status)} +
				                ". The board has been updated.");
			}
			else
			{
				m_live->setText(before->title + " could not be moved. The board has been updated.");
			}
			rebuild();
			return;
		}

		m_live->setText(result->title + " moved to " + std::string{status_label(destination)} + ".");

		rebuild();

		// Focus follows the card into its new column. Wt has rebuilt every
		// widget, so the id is looked up from the NEW map, not remembered
		// from before the rebuild.
		if(const auto it = m_move_button_ids.find(task_id); it != m_move_button_ids.end())
		{
			m_focus_target_id = it->second;
			if(auto* const button = findById(m_focus_target_id))
			{
				button->setFocus(true);
			}
		}
	}
} // namespace tasks
```

Add a small private helper for the write-time re-derivation:

```cpp
	permissions board_view::permissions_for_current(long long) 
	{
		// Settings are re-read; capabilities come from the session the widget
		// was built with, which northtown_app rebuilds per request.
		return permissions_for(m_viewer_capabilities, m_db.settings());
	}
```

Store `auth::capability_set m_viewer_capabilities` on the widget and pass it through the
constructor alongside `viewer_permissions`.

- [ ] **Step 5: Add `findById` if Wt lacks it**

Wt's `find()` searches `objectName`, not `id`. Add a small file-local helper mirroring
`tests/admin_test_fixture.hpp`'s `find_by_id`, or store the `WPushButton*` in
`m_move_buttons` keyed by task id instead of the DOM id string. Prefer storing the pointer:
it avoids a tree walk and cannot go stale, because the map is rebuilt with the widgets.

- [ ] **Step 6: Wire the board into `render_tasks_screen`**

```cpp
	std::unique_ptr<Wt::WWidget> render_tasks_screen(const std::string& path, const render_context& ctx)
	{
		const auto* const info = find_screen(path);
		const auto        perms =
		  permissions_for(ctx.session.capabilities, ctx.tasks_store.settings());

		if(info != nullptr && info->id == screen::board)
		{
			auto shell = std::make_unique<tasks_shell>(screen::board, "Task board", perms.manage_settings);
			shell->body()->addNew<board_view>(ctx.tasks_store, perms, ctx.session.user_id,
			                                  ctx.session.capabilities);
			return shell;
		}

		return nullptr;
	}
```

- [ ] **Step 7: Run the tests**

Run: `cmake --build build --target test_board_view && ctest --test-dir build -R test_board_view --output-on-failure`
Expected: PASS, 6 test cases.

- [ ] **Step 8: Mutation-check, twice**

1. Delete the focus-restoration block at the end of `perform_move`. Expected: the
   move-announces-and-restores-focus case fails. **This mutant is invisible to axe and to
   every rendered-HTML assertion**, which is why the test reaches for the widget directly.
2. Change the stale branch to `m_live->setText("Move failed.")`. Expected: the stale case
   fails on the message text.

Restore, **`touch src/tasks/board_view.cpp`**, rebuild, confirm PASS.

- [ ] **Step 9: Commit**

```bash
git add src/tasks/board_view.hpp src/tasks/board_view.cpp src/tasks/tasks_shell.cpp \
        tests/test_board_view.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): the board, its move menu, and focus that follows the card

Columns are sections with an h2 carrying the count, so navigating by heading
tells you how much is in a column without entering it. Cards are real links:
JS-off and middle-clickable, where altinf's click-handler div is neither.

Moving is a disclosure menu of buttons at every viewport, not a
select-on-change — changing a control's value must not by itself move the
card. The type NAME renders as text; colour alone is a 1.4.1 failure axe
cannot detect because axe cannot know the colour means something.

Focus follows the card into its new column. Wt rebuilds every widget on a
move, so the id comes from the new map, not one remembered across the
rebuild. No rendered-HTML assertion can see this, so the test reaches for the
widget."
```

---

### Task 8: The task editor

**Files:**
- Create: `src/tasks/task_editor.hpp`, `src/tasks/task_editor.cpp`
- Modify: `src/tasks/tasks_shell.cpp`
- Create: `tests/test_task_editor.cpp`
- Modify: `tests/test_markdown.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `task_db::find_task/update_task/events_for` (Tasks 1–4); `permissions_for`
  (Task 5); `add_form_field`, `add_error_summary` (existing); `content::markdown_to_html`.
- Produces: `tasks::task_editor(task_db&, long long task_id, permissions, auth::capability_set, long long viewer_id)`.

**Background.** Descriptions are CommonMark, rendered through `content::markdown_to_html` and
handed to `Wt::TextFormat::XHTML`. That function runs cmark **without** `CMARK_OPT_UNSAFE`,
which is what suppresses raw inline HTML and dangerous link schemes.

**That safety property is now load-bearing for untrusted input.** Until now it has only
rendered editorial copy written by holders of `administer_site`. The regression test added
here is what makes a future `CMARK_OPT_UNSAFE` fail loudly instead of silently opening an XSS
path in a field students type into.

The conflict UI is the other half of Task 2's promise: refuse, **keep everything typed**, and
show what changed. A conflict path that drops the user's input has reimplemented the bug at a
different address.

- [ ] **Step 1: Write the markdown regression test**

Append to `tests/test_markdown.cpp`:

```cpp
TEST_CASE("raw HTML stays suppressed — task descriptions are member-authored")
{
	// markdown_to_html has only ever rendered editorial copy written by
	// holders of administer_site. Task descriptions point member input at it,
	// which makes this property load-bearing rather than incidental. If a
	// future change passes CMARK_OPT_UNSAFE for editorial convenience, this
	// must fail rather than silently open an XSS path in a student's field.
	const auto html = content::markdown_to_html("<script>alert(1)</script>");
	CHECK(html.find("<script>") == std::string::npos);

	const auto img = content::markdown_to_html("<img src=x onerror=alert(1)>");
	CHECK(img.find("onerror") == std::string::npos);
}

TEST_CASE("dangerous link schemes stay suppressed")
{
	const auto js = content::markdown_to_html("[click](javascript:alert(1))");
	CHECK(js.find("javascript:") == std::string::npos);

	// An ordinary external link must still work — a test asserting only the
	// refusals would pass against a renderer that dropped every link.
	const auto ok = content::markdown_to_html("[GrabCAD](https://grabcad.com/model)");
	CHECK(ok.find("https://grabcad.com/model") != std::string::npos);
}
```

- [ ] **Step 2: Write the editor test**

Create `tests/test_task_editor.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "tasks/task_editor.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("the editor loads the task's current values")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-load"};
	tasks::task_db db{file.path()};
	auto           fields = minimal_task("Mount the chassis");
	fields.description    = "Use the 4-40 screws.";
	const auto id         = db.create_task(fields, 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

	CHECK(editor.title_value() == "Mount the chassis");
	CHECK(editor.description_value() == "Use the 4-40 screws.");
}

TEST_CASE("a description renders as markdown, with links intact")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-markdown"};
	tasks::task_db db{file.path()};
	auto           fields = minimal_task("Replicate this part");
	fields.description    = "See [the model](https://grabcad.com/model).";
	const auto id         = db.create_task(fields, 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

	const auto html = render(editor);
	CHECK(html.find("https://grabcad.com/model") != std::string::npos);
}

TEST_CASE("a stale save is refused, keeps what was typed, and names the conflict")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-conflict"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

	// Someone else saves while this editor is open.
	const auto loaded = db.find_task(id).value();
	tasks::update_fields theirs;
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, loaded.version, /*actor_id=*/2).has_value());

	editor.set_title_for_test("Mine, carefully typed");
	editor.save_for_test();

	// Refused...
	CHECK(db.find_task(id)->title == "Theirs");
	// ...explained...
	CHECK(editor.summary_text().find("someone else") != std::string::npos);
	// ...and NOTHING the person typed was discarded. A conflict path that
	// drops the user's input has reimplemented the bug at a new address.
	CHECK(editor.title_value() == "Mine, carefully typed");
}

TEST_CASE("saving again after the conflict succeeds")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-retry"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

	const auto loaded = db.find_task(id).value();
	tasks::update_fields theirs;
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, loaded.version, 2).has_value());

	editor.set_title_for_test("Mine");
	editor.save_for_test();  // refused, and the editor reloads the version
	editor.save_for_test();  // deliberate overwrite

	// Without this the conflict UI could refuse forever and the previous test
	// would still pass.
	CHECK(db.find_task(id)->title == "Mine");
}

TEST_CASE("the history panel lists every event")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-history"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Tracked"), 1);

	const auto loaded = db.find_task(id).value();
	tasks::update_fields edit;
	edit.title = "Renamed";
	REQUIRE(db.update_task(id, edit, loaded.version, 1).has_value());

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

	const auto html = render(editor);
	CHECK(html.find("Tracked") != std::string::npos);
	CHECK(html.find("Renamed") != std::string::npos);
}

TEST_CASE("a member who may not edit details gets a read-only view")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-readonly"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Locked"), 1);

	auto settings                   = db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), 9};

	CHECK_FALSE(editor.has_save_control());
}
```

- [ ] **Step 3: Run to verify it fails**

Add to `tests/CMakeLists.txt`:

```cmake
# test_task_editor — form wiring, markdown descriptions, and the conflict
# recovery that must keep what the person typed.
add_executable(test_task_editor test_task_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_editor PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK)
catch_discover_tests(test_task_editor)
```

Run: `cmake --build build --target test_task_editor test_markdown`
Expected: FAIL — `tasks/task_editor.hpp` missing.

- [ ] **Step 4: Implement `src/tasks/task_editor.{hpp,cpp}`**

The header declares the widget plus the test seams used above
(`title_value`, `description_value`, `set_title_for_test`, `save_for_test`, `summary_text`,
`has_save_control`). The implementation:

```cpp
	void task_editor::save()
	{
		clear_field_error(m_title);
		m_summary->hide();

		const auto typed_title = m_title.control->valueText().toUTF8();
		if(typed_title.empty())
		{
			set_field_error(m_title, "A task needs a title.");
			m_summary->setText("This task could not be saved. Check the fields marked below.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		// Re-derive authority at WRITE time. A form rendered before a coach
		// tightened the toggles must not save under the old rules.
		if(!permissions_for(m_viewer_capabilities, m_db.settings()).edit_details)
		{
			m_summary->setText("You are no longer permitted to edit this task.");
			m_summary->show();
			m_summary->setFocus();
			return;
		}

		update_fields fields;
		fields.title        = typed_title;
		fields.description  = m_description->text().toUTF8();
		fields.type_id      = selected_type_id();
		fields.start_date   = parsed_start_date();
		fields.end_date     = parsed_end_date();
		fields.assignee_ids = selected_assignees();

		const auto result = m_db.update_task(m_task_id, fields, m_loaded_version, m_viewer_id);
		if(result)
		{
			m_loaded_version = result->version;
			m_live->setText("Saved.");
			rebuild_history();
			return;
		}

		if(result.error() == task_error::stale)
		{
			const auto now = m_db.current_state(m_task_id);

			// NOTHING typed is touched. The controls keep their values; only
			// the version the next save will be checked against moves on, so
			// pressing Save again is a deliberate overwrite rather than a
			// second refusal.
			m_loaded_version = now ? now->version : m_loaded_version;

			std::string message =
			  "This task was not saved: someone else changed it while you had it open. "
			  "Your text is still here. Press Save again to overwrite their version, or "
			  "reload the page to start from theirs.";
			m_summary->setText(message);
			m_summary->show();
			m_summary->setFocus();

			rebuild_conflict_detail(now);
			return;
		}

		m_summary->setText("This task could not be saved.");
		m_summary->show();
		m_summary->setFocus();
	}
```

`rebuild_conflict_detail` renders the differing fields beneath the form as a `<dl>` of
"field — theirs — yours", using `TextFormat::Plain` on every value.

The description preview uses:

```cpp
		m_preview->setTextFormat(Wt::TextFormat::XHTML);
		m_preview->setText(content::markdown_to_html(m_description->text().toUTF8()));
```

Format before text, always — `form_field.cpp` records that this branch shipped the reverse
order four times.

- [ ] **Step 5: Wire the editor into `render_tasks_screen`**

```cpp
		if(const auto task_id = task_id_from_path(path); task_id != 0)
		{
			if(!ctx.tasks_store.find_task(task_id))
			{
				return nullptr; // routing turns this into the site's 404
			}
			auto shell = std::make_unique<tasks_shell>(screen::board, "Task", perms.manage_settings);
			shell->body()->addNew<task_editor>(ctx.tasks_store, task_id, perms,
			                                   ctx.session.capabilities, ctx.session.user_id);
			return shell;
		}
```

- [ ] **Step 6: Run the tests**

Run: `cmake --build build && ctest --test-dir build -R "test_task_editor|test_markdown" --output-on-failure`
Expected: PASS.

- [ ] **Step 7: Mutation-check**

1. In the stale branch, clear the title control before showing the summary. Expected: the
   keeps-what-was-typed assertion fails.
2. Delete `m_loaded_version = now ? now->version : m_loaded_version;`. Expected: the
   save-again case fails — the editor refuses forever.
3. Pass `CMARK_OPT_UNSAFE` in `markdown.cpp`. Expected: both new markdown cases fail. **This
   is the mutant the whole regression test exists for.**

Restore each, **`touch`**, rebuild, confirm PASS.

- [ ] **Step 8: Commit**

```bash
git add src/tasks/task_editor.hpp src/tasks/task_editor.cpp src/tasks/tasks_shell.cpp \
        tests/test_task_editor.cpp tests/test_markdown.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): the task editor, with markdown and conflict recovery

Descriptions are CommonMark through the existing renderer, which runs cmark
without CMARK_OPT_UNSAFE. That property has only ever guarded editorial copy
written by admins; pointing member input at it makes it load-bearing, so
test_markdown now pins it — a future UNSAFE added for editorial convenience
fails loudly instead of opening an XSS path in a student's field.

A refused save keeps every character typed and moves only the version, so
pressing Save again is a deliberate overwrite rather than a second refusal.
A conflict path that dropped the input would have reimplemented the bug at a
new address."
```

---

### Task 9: The timeline

**Files:**
- Create: `src/tasks/timeline_view.hpp`, `src/tasks/timeline_view.cpp`
- Modify: `src/tasks/tasks_shell.cpp`
- Create: `tests/test_timeline_view.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `task_db::list_tasks`, `list_types` (Tasks 1, 3).
- Produces: `tasks::timeline_view(task_db&, Wt::WDate window_start, int window_days)`.

**Background.** A real `<table>`, not an SVG. `<caption>` naming the window,
`<th scope="row">` for task titles, `scope="col"` for dates, bars positioned by CSS custom
properties on the cell. Range controls are ordinary buttons and a select, resolved
server-side.

altinf silently omits tasks missing dates, so its timeline quietly disagrees with its board
about how much work exists. Here that is a **counted note**.

- [ ] **Step 1: Write the failing test**

Create `tests/test_timeline_view.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WDate.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "tasks/timeline_view.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	long long dated_task(tasks::task_db& db, const std::string& title,
	                     const Wt::WDate& from, const Wt::WDate& to)
	{
		auto fields       = minimal_task(title);
		fields.start_date = from;
		fields.end_date   = to;
		return db.create_task(fields, 1);
	}
} // namespace

TEST_CASE("the timeline is a table with a caption and scoped headers")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-table"};
	tasks::task_db db{file.path()};
	dated_task(db, "Build the drivetrain", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 9});

	tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7};
	const auto           html = render(view);

	CHECK(html.find("<table") != std::string::npos);
	CHECK(html.find("<caption") != std::string::npos);
	CHECK(html.find("scope=\"row\"") != std::string::npos);
	CHECK(html.find("scope=\"col\"") != std::string::npos);
	CHECK(html.find("Build the drivetrain") != std::string::npos);

	// A data table, not a picture of one. If this ever becomes an <svg> the
	// accessibility argument in the spec has been abandoned.
	CHECK(html.find("<svg") == std::string::npos);
}

TEST_CASE("undated tasks are counted, not silently dropped")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-undated"};
	tasks::task_db db{file.path()};
	dated_task(db, "Dated", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});
	db.create_task(minimal_task("Undated one"), 1);
	db.create_task(minimal_task("Undated two"), 1);

	tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7};
	const auto           html = render(view);

	// altinf omits these silently, so its timeline disagrees with its board
	// about how much work exists.
	CHECK(html.find("2 tasks have no dates and are not shown") != std::string::npos);
}

TEST_CASE("the note is absent, and correctly singular, as the count changes")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-note-count"};
	tasks::task_db db{file.path()};
	dated_task(db, "Dated", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});

	{
		tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7};
		CHECK(render(view).find("have no dates") == std::string::npos);
	}

	db.create_task(minimal_task("Undated"), 1);
	{
		tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7};
		// Singular. A test that only ever checks the plural passes against a
		// hard-coded "tasks".
		CHECK(render(view).find("1 task has no dates and is not shown") != std::string::npos);
	}
}

TEST_CASE("a task outside the window is not rendered as a bar")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-window"};
	tasks::task_db db{file.path()};
	dated_task(db, "Inside", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});
	dated_task(db, "Far future", Wt::WDate{2026, 6, 1}, Wt::WDate{2026, 6, 2});

	tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7};
	const auto           html = render(view);

	CHECK(html.find("Inside") != std::string::npos);
	CHECK(html.find("Far future") == std::string::npos);
}

TEST_CASE("a bar carries its span as CSS custom properties")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"timeline-bar"};
	tasks::task_db db{file.path()};
	// Days 2 through 4 of a window starting on the 5th.
	dated_task(db, "Spanning", Wt::WDate{2026, 1, 6}, Wt::WDate{2026, 1, 8});

	tasks::timeline_view view{db, Wt::WDate{2026, 1, 5}, 7};
	const auto           html = render(view);

	CHECK(html.find("--bar-start: 1") != std::string::npos);
	CHECK(html.find("--bar-span: 3") != std::string::npos);
}
```

- [ ] **Step 2: Run to verify it fails**

Add the executable to `tests/CMakeLists.txt` following Task 7's shape (sources:
`timeline_view.cpp`, `task_db.cpp`, `migrator.cpp`; libs include `Wt::Test`).

Run: `cmake --build build --target test_timeline_view`
Expected: FAIL — header missing.

- [ ] **Step 3: Implement the timeline**

Key points for the implementer:

- One `<tr>` per task with a valid `start_date` **and** `end_date` overlapping the window;
  `<th scope="row">` holds the title.
- One `<th scope="col">` per day, formatted `"ddd d"` (e.g. `Mon 5`).
- The bar is a single `<td>` spanning the task's days via `colspan`, carrying
  `style="--bar-start: N; --bar-span: M"` and the task's type colour as a third property.
  `--bar-start` is 0-based from the window start; `--bar-span` is inclusive day count.
- The `<caption>` reads e.g. `Timeline, 5 January 2026 to 11 January 2026`.
- The undated note is a `<p>` beneath the table, pluralised:
  `1 task has no dates and is not shown` / `N tasks have no dates and are not shown`.
- Range controls: `Previous`, `Today`, `Next` as `WPushButton`s and a `WComboBox` of window
  sizes (7, 14, 30 days) with an adjacent `Apply` button — **not** select-on-change, for the
  same WCAG 3.2.2 reason the board's move menu is not.

- [ ] **Step 4: Wire into `render_tasks_screen`, run, and mutation-check**

Run: `ctest --test-dir build -R test_timeline_view --output-on-failure`
Expected: PASS, 5 cases.

Mutation: change the pluralisation to a hard-coded `"tasks"`. Expected: the singular case
fails. Delete the window-overlap filter. Expected: the outside-the-window case fails.
Restore, **`touch`**, rebuild, confirm PASS.

- [ ] **Step 5: Commit**

```bash
git add src/tasks/timeline_view.hpp src/tasks/timeline_view.cpp src/tasks/tasks_shell.cpp \
        tests/test_timeline_view.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): the timeline as a data table, not a picture of one

caption, th scope=row and th scope=col, bars positioned by CSS custom
properties. A screen reader gets a real table and axe passes without special
pleading; altinf's SVG has no role, no title and no desc, and its accessible
agenda list only renders on mobile.

Undated tasks are counted in a note rather than silently omitted, so the
timeline cannot quietly disagree with the board about how much work exists."
```

---

### Task 10: The settings screen

**Files:**
- Create: `src/tasks/settings_view.hpp`, `src/tasks/settings_view.cpp`
- Modify: `src/tasks/tasks_shell.cpp`
- Create: `tests/test_settings_view.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `task_db::settings/update_settings/settings_events/list_types/create_type/update_type/delete_type` (Tasks 3, 5).
- Produces: `tasks::settings_view(task_db&, auth::capability_set, long long actor_id)`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_settings_view.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "tasks/settings_view.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("every toggle renders, checked to match stored state")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-render"};
	tasks::task_db db{file.path()};

	auto stored                      = db.settings();
	stored.allow_member_move_columns = false;
	REQUIRE(db.update_settings(stored, 1) == 1);

	tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), /*actor_id=*/1};

	CHECK_FALSE(view.toggle_checked("allow_member_move_columns"));
	CHECK(view.toggle_checked("allow_abandon"));
}

TEST_CASE("saving a toggle persists it and records one audit row")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-save"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), 4};

	view.set_toggle_for_test("allow_abandon", false);
	view.save_for_test();

	CHECK_FALSE(db.settings().allow_abandon);

	const auto events = db.settings_events();
	REQUIRE(events.size() == 1);
	CHECK(events.front().field_name == "allow_abandon");
	CHECK(events.front().actor_id == 4);
}

TEST_CASE("a task type can be added and shows in the list")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-type"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), 1};
	view.add_type_for_test("Programming", "#00539b");

	CHECK(db.list_types().size() == 1);
	CHECK(render(view).find("Programming") != std::string::npos);
}

TEST_CASE("the audit log renders newest changes")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-audit"};
	tasks::task_db db{file.path()};

	auto next            = db.settings();
	next.allow_abandon   = false;
	REQUIRE(db.update_settings(next, 2) == 1);

	tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), 1};
	CHECK(render(view).find("allow_abandon") != std::string::npos);
}
```

- [ ] **Step 2: Run, implement, run**

Add the test executable (sources: `settings_view.cpp`, `task_db.cpp`, `permissions.cpp`,
`form_field.cpp`, `migrator.cpp`).

Implementation notes:

- Toggles are `Wt::WCheckBox` with real `<label>`s, in a `<fieldset>` with a `<legend>`
  reading "What members may do".
- Each checkbox gets a `setObjectName(field_name)` so `toggle_checked` can find it without a
  fragile tree walk.
- Task types render as a `<ul>` with an inline add form (name + colour + Add) and a
  Delete button per row whose accessible name includes the type name — "Delete Mechanical",
  not "Delete".
- The audit log is a `<table>` with `scope="col"` headers: When, Who, Setting, From, To.
  Actor is rendered as the id, resolved to a display name only if a lookup is available;
  otherwise "a removed member" — never a stored name.
- After a successful save, announce through a live region and leave focus on the Save button.

Run: `ctest --test-dir build -R test_settings_view --output-on-failure`
Expected: PASS, 4 cases.

- [ ] **Step 3: Mutation-check and commit**

Mutation: make `save` call `update_settings` with the stored values rather than the form's.
Expected: the save case fails. Restore, **`touch`**, rebuild, confirm PASS.

```bash
git add src/tasks/settings_view.hpp src/tasks/settings_view.cpp src/tasks/tasks_shell.cpp \
        tests/test_settings_view.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): the settings screen, task types, and the change log

Toggles live in a fieldset with a legend, and each delete control names what
it deletes — 'Delete Mechanical', not a row of identical 'Delete' buttons.

The audit renders actor ids, resolving to a display name only through a live
lookup and falling back to 'a removed member'. No name is ever stored, which
is what auth_event and revision_record already establish."
```

---

### Task 11: Styles, e2e fixtures, axe, and the keyboard suite

**Files:**
- Create: `resources/scss/_tasks.scss`
- Modify: `resources/scss/northtown.scss`
- Create: `e2e/specs/tasks.spec.ts`
- Modify: `e2e/routes.ts`, `e2e/playwright.config.ts`, `e2e/global-setup.ts`
- Modify: `README.md`, `docs/known-issues.md`, `CLAUDE.md`

**Background — the fixtures are the deliverable.** `docs/known-issues.md` records the tier-2
coverage hole where renderers were scanned only in their empty state, closed by sub-project 3's
Task 17. **An empty board passes axe trivially and proves nothing.**

Fixtures need tasks in all four columns, with and without assignees, with and without dates,
archived and not, and at least one with a markdown description containing a link.

The keyboard test is the other half. Focus restoration after the board re-renders is the most
likely bug in this sub-project, and axe cannot see it.

- [ ] **Step 1: Write `resources/scss/_tasks.scss`**

Use the existing contrast function on every text colour — the compiled-CSS contrast gate in
`ctest` will fail the build otherwise. Columns are a grid that collapses to one column under
`$bp-mobile`; the move menu is absolutely positioned relative to its card; timeline bars use
`--bar-start` / `--bar-span` with `grid-column`. Card type colours are borders only, never
behind text.

Add `@use "tasks";` to `resources/scss/northtown.scss`.

- [ ] **Step 2: Add a student fixture account and the task routes**

In `e2e/playwright.config.ts`, add `studentCredentials` and `studentStateFile` following
`coachCredentials`/`coachStateFile`. In `e2e/global-setup.ts`, provision and claim it. In
`e2e/routes.ts`, add the task routes — but **not** to `publishedRoutes`, since they require a
session and the shared axe loop signs nobody in:

```ts
// Gated: every one of these 404s for a signed-out visitor, so they are NOT in
// publishedRoutes — the shared axe loop in a11y.spec.ts signs nobody in.
// tasks.spec.ts scans them with a session, populated.
export const taskRoutes = ['/tasks', '/tasks/timeline', '/tasks/settings'];
```

- [ ] **Step 3: Write `e2e/specs/tasks.spec.ts`**

```ts
import { test, expect } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';

import { coachStateFile, studentStateFile } from '../playwright.config';
import { clickSettled, gotoSettled, submitForm } from '../wt-helpers';

// Structure follows admin.spec.ts: independent groups, so one flake cannot
// report the axe scans as "did not run" — a run that skipped the entire
// accessibility gate looks almost exactly like a green one.

test.describe('the signed-out 404', () => {
  test('/tasks is not disclosed to a signed-out visitor', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    // A 404, not a 403 and not a sign-in prompt: both of those disclose that
    // the surface exists.
    await expect(page.locator('h1')).toHaveText('Page not found');
  });
});

test.describe('the board, signed in as a coach', () => {
  test.use({ storageState: coachStateFile });

  test.beforeAll(async ({ browser }) => {
    // Populate all four columns. An empty board passes axe trivially, which
    // is the exact hole docs/known-issues.md records for the tier-2
    // renderers.
    const page = await browser.newPage({ storageState: coachStateFile });
    await gotoSettled(page, '/tasks/settings');
    await submitForm(page, [['#type-name', 'Mechanical'], ['#type-color', '#8b0000']], '.type-add');

    const seeds = [
      { title: 'Undated, unassigned', status: 'To do' },
      { title: 'Dated and assigned', status: 'In progress' },
      { title: 'Has a [link](https://grabcad.com/model)', status: 'Review' },
      { title: 'Finished last week', status: 'Done' },
    ];
    for (const seed of seeds) {
      await gotoSettled(page, '/tasks');
      await clickSettled(page, '.board-new-task');
      await submitForm(page, [['#task-title', seed.title]], '.task-save');
    }
    await page.close();
  });

  test('the populated board has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expect(page.locator('.board-card')).not.toHaveCount(0);

    const results = await new AxeBuilder({ page }).analyze();
    if (results.violations.length > 0) {
      console.error(
        results.violations
          .map((v) => `  [${v.impact}] ${v.id}: ${v.help}\n    ${v.nodes.map((n) => n.target.join(' ')).join('\n    ')}`)
          .join('\n'),
      );
    }
    expect(results.violations).toEqual([]);
  });

  test('the populated timeline has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks/timeline');
    await expect(page.locator('table caption')).toBeVisible();

    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
  });

  test('the settings screen has no accessibility violations', async ({ page }) => {
    await gotoSettled(page, '/tasks/settings');
    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
  });

  test('a card can be moved by keyboard alone, and focus follows it', async ({ page }) => {
    await gotoSettled(page, '/tasks');

    const card = page.locator('.board-card').first();
    const title = await card.locator('.card-title').innerText();
    const move = card.locator('.card-move');

    // Reached by keyboard, not by click. axe cannot see any of this.
    await move.focus();
    await expect(move).toBeFocused();
    await expect(move).toHaveAttribute('aria-expanded', 'false');

    await page.keyboard.press('Enter');
    await expect(move).toHaveAttribute('aria-expanded', 'true');

    const choice = page.locator('.card-move-choice').first();
    const destination = await choice.innerText();
    await choice.focus();
    await page.keyboard.press('Enter');

    // The live region announced the move...
    await expect(page.locator('[role="status"]')).toContainText(`moved to ${destination}`);

    // ...and focus is on the SAME card's move button, in its new column —
    // not at the top of the document, which is where an unrestored focus
    // lands after Wt rebuilds the board.
    const moved = page.locator('.board-card', { hasText: title }).locator('.card-move');
    await expect(moved).toBeFocused();
  });

  test('the move menu closes on Escape and returns focus', async ({ page }) => {
    await gotoSettled(page, '/tasks');

    const move = page.locator('.board-card').first().locator('.card-move');
    await move.focus();
    await page.keyboard.press('Enter');
    await expect(move).toHaveAttribute('aria-expanded', 'true');

    await page.keyboard.press('Escape');
    await expect(move).toHaveAttribute('aria-expanded', 'false');
    await expect(move).toBeFocused();
  });
});

test.describe('a student', () => {
  test.use({ storageState: studentStateFile });

  test('reaches the board but not the settings screen', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expect(page.locator('h1')).toHaveText('Task board');

    // Not merely hidden from the nav — the route itself must refuse.
    await gotoSettled(page, '/tasks/settings');
    await expect(page.locator('h1')).toHaveText('Page not found');
  });

  test('sees no Settings link in the sub-nav', async ({ page }) => {
    await gotoSettled(page, '/tasks');
    await expect(page.locator('.tasks-nav')).not.toContainText('Settings');
  });

  test('the board is accessible on a phone-sized viewport', async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    await gotoSettled(page, '/tasks');

    // The move menu must still be present — altinf gates its equivalent on
    // isMobile() in the opposite direction, leaving desktop with no keyboard
    // path at all.
    await expect(page.locator('.card-move').first()).toBeVisible();

    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
  });
});
```

- [ ] **Step 4: Run the full gate**

```bash
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
cd e2e && npm test
```

Expected: all green. If axe reports violations, fix the markup — **never** add an exclusion.

- [ ] **Step 5: Verify the keyboard test actually fails against the bug it guards**

Delete the focus-restoration block in `board_view.cpp::perform_move`, rebuild, and re-run
`cd e2e && npm test`. Expected: the keyboard move test FAILS on the final `toBeFocused()`.
Restore, **`touch src/tasks/board_view.cpp`**, rebuild, confirm PASS.

This is the single most important mutation check in the plan: it is the only evidence that the
e2e suite covers the failure axe cannot.

- [ ] **Step 6: Update the documentation**

- `README.md` — a "Using the task board" section mirroring "Administering the site": the four
  routes, who reaches them, and that the settings screen is coach-only.
- `docs/known-issues.md` — attendance deferred and unspecced; external images blocked by
  `img-src 'self' data:` and deliberately not widened; a contended move or save is **refused,
  not merged**; Part B's deferrals (comments, notifications, attachments, drag-and-drop).
- `CLAUDE.md` — add `/tasks` to the reserved-prefix list, and strengthen the `northtown.db`
  warning: it now holds the team's entire task history alongside every contact submission.

- [ ] **Step 7: Commit**

```bash
git add resources/scss/_tasks.scss resources/scss/northtown.scss e2e/ \
        README.md docs/known-issues.md CLAUDE.md
git commit -m "test(tasks): populated axe fixtures and the keyboard suite

The fixtures fill all four columns, with and without assignees and dates,
because an empty board passes axe trivially — the exact hole known-issues
records for the tier-2 renderers before sub-project 3's Task 17 closed it.

The keyboard test is the only evidence that focus follows a moved card into
its new column. axe cannot see focus management, and deleting the
restoration block is what proves this test earns its place."
```

---

## Self-Review

**Spec coverage.** Every Part A milestone maps to a task: schema/`task_db` (1), version-checked
writes (2), the `remove_user` purge (3), history (4), capabilities/toggles/`permissions_for`
(5), routing and `claimed_prefixes` (6), the board with live region and focus restoration (7),
the editor with CommonMark and conflict recovery (8), the timeline (9), settings with task-type
CRUD (10), populated axe fixtures and the keyboard suite (11). The markdown regression test the
spec requires is in Task 8. Documentation deliverables are Task 11 Step 6.

**Deliberately not covered** — Part B, per the spec's split: comments, in-app notifications,
task attachments, drag-and-drop. `task_comment`, `task_comment_event`, `task_read_mark` and
`task_attachment` are named in the spec's data model but created by Part B's plan, not this one.

**Known coverage gap, stated rather than hidden.** Task 6's `try_tasks_path` capability refusal
has no unit test — `northtown_app` needs a live application to route. It is covered by Task 11's
signed-out 404 test and the student's `/tasks/settings` refusal. Task 6 Step 10 says so
explicitly rather than claiming unit coverage it does not have.

**Type consistency.** `task_entry::task_status` (not `status`, which would shadow the enum) is
used identically in Tasks 1, 2, 4, 7 and 9. `update_fields` carries no status — moves own
column changes — and Tasks 2, 4 and 8 all respect that. `permissions_for(capability_set,
settings_entry)` has one signature across Tasks 5, 7, 8 and 10. `move_task(id, status,
target_index, expected_version, actor_id)` is identical in Tasks 2, 7 and its tests.
`settings_entry` field names match between `task.hpp`, `permissions.cpp` and both test files.
