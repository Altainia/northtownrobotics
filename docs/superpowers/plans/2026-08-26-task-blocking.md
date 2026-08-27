# Task Blocking Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let a task declare that other tasks block it, show that on the board, and notify a
blocked task's watchers when it becomes blocked or unblocked.

**Architecture:** A `task_blocker` many-to-many join table is the single source; blocked-ness is
derived (a live blocker is one that is neither Done nor archived), never stored. Four write
paths — `add_blocker`, `remove_blocker`, `move_task`, `set_archived_flag` — snapshot the
affected tasks' blocked-ness inside their existing transaction and write `blocked` / `unblocked`
`task_event` rows for whichever flipped, which the existing derived-notification query picks up
with no new notification code.

**Tech Stack:** C++23, Wt 4 (Wt::Dbo over SQLite), Catch2 v3, `Wt::Test::WTestEnvironment` for
widget tests, SCSS compiled at build time, Playwright + axe-core for e2e.

**Spec:** `docs/superpowers/specs/2026-08-26-task-blocking-design.md`

## Global Constraints

- **`tasks` schema goes to version 4.** Every `tasks` migration must be idempotent — version 4
  is guarded on `select count(*) from sqlite_master where type='table' and name='task_blocker'`.
- **Indexes live OUTSIDE the migration**, in the `CREATE INDEX` block at the end of the
  `task_db` constructor, so fresh and upgraded databases gain them identically and
  `test_task_migration.cpp`'s schema-equality test stays valid.
- **`task_blocker_record` uses plain scalar fields only — never `Wt::Dbo::ptr` or `belongsTo`.**
  The generated-SQL migration depends on Dbo emitting no foreign keys for unmapped tables.
- **`setTextFormat(Wt::TextFormat::Plain)` is called BEFORE `setText()`**, always, for any
  person-typed text. This branch has shipped the reverse order five times.
- **Blocking is advisory.** No write path anywhere refuses a move, an edit, an assignment or an
  archive because a task is blocked.
- **Text is the accessible signal; colour and icon only reinforce it.** The card badge always
  carries the words "Blocked by N".
- **Colour reuses `$pair-warning` (`$warning-ink` on `$warning-tint`).** No new colour pair, so
  no new entry in `emit-contrast-pairs` and no change to the contrast gate.
- **Every control that appears only after an action gets an entry in
  `e2e/specs/a11y-states.spec.ts`.** The route sweep is blind to it; this has failed five times.
- **Validate every new test** by deleting the code it covers, confirming it fails, restoring the
  file, and running `touch` on it before rebuilding — a restored file with an older mtime makes
  `make` skip the rebuild and the reading is false in both directions.
- Build: `cmake --build build -j$(nproc)`. Tests: `ctest --test-dir build`. E2E: `cd e2e && npm test`.

## File Structure

**Create:**
- `tests/test_task_blockers.cpp` — the link store: add, remove, refusals, cycle walk, reads.
- `tests/test_task_blocking_transitions.cpp` — the four call sites emitting `blocked` / `unblocked`.
- `tests/test_blockers_section.cpp` — the editor fieldset under `WTestEnvironment`.

**Modify:**
- `src/tasks/task.hpp` — `task_blocker_record`, `blocker_entry`.
- `src/tasks/task_db.hpp` — four new `task_error` values, six new members, two new private helpers.
- `src/tasks/task_db.cpp` — migration 4, two indexes, the reads, the writes, the transition
  helper, and the `move_task` / `set_archived_flag` call sites.
- `src/tasks/board_view.hpp` / `.cpp` — the badge.
- `src/tasks/task_editor.hpp` / `.cpp` — the Blocked-by fieldset and the timeline label map.
- `src/tasks/notifications_view.cpp` — the verb-phrase map.
- `resources/scss/_tasks.scss` — `.card-blocked`, `.board-card.is-blocked`, `.task-editor-blockers`.
- `tests/CMakeLists.txt` — three new targets; `test_board_view` and `test_task_editor` unchanged
  (both already link `${NTR_TASK_DB_SRC}`).
- `tests/test_task_migration.cpp` — the version-4 upgrade and the idempotency re-run.
- `tests/test_board_view.cpp` — the badge assertions.
- `tests/test_task_notifications.cpp` — the watcher-yes / actor-no assertion.
- `e2e/specs/tasks.spec.ts` — the add/remove/unblock flow.
- `e2e/specs/a11y-states.spec.ts` — three states.
- `CLAUDE.md`, `docs/known-issues.md`, `README.md`.

All new `task_db` code goes in `task_db.cpp`, not `task_db_collab.cpp`: blocking is a Part A
concern (tasks and their columns), and `task_db_collab.cpp` is the comments/watching/attachments
half. No new source file is added to `src/tasks/`, so `${NTR_TASK_DB_SRC}` does not change and
no existing test target's source list needs editing.

---

### Task 1: The table, the migration, and the indexes

**Files:**
- Modify: `src/tasks/task.hpp` (after `task_attachment_record`, before the entry structs)
- Modify: `src/tasks/task_db.cpp` (the anonymous namespace at the top; the constructor)
- Test: `tests/test_task_migration.cpp`

**Interfaces:**
- Consumes: nothing.
- Produces: `tasks::task_blocker_record` with fields `long long blocked_task_id`,
  `long long blocker_task_id`, persisted as columns `blocked_task_id` and `blocker_task_id` in
  table `task_blocker`. Indexes `idx_task_blocker_pair` (unique, `(blocked_task_id,
  blocker_task_id)`) and `idx_task_blocker_blocker` (`blocker_task_id`). `task_db::schema_version()`
  returns `4`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_task_migration.cpp`:

```cpp
TEST_CASE("a fresh database is stamped at tasks version 4", "[migration]")
{
	temp_db db{"task-migration-v4"};
	tasks::task_db store{db.path()};
	REQUIRE(store.schema_version() == 4);
}

TEST_CASE("the task_blocker table exists on a fresh database", "[migration]")
{
	temp_db db{"task-migration-v4-fresh"};
	{
		tasks::task_db store{db.path()};
	}
	const auto columns = columns_of(db.path(), "task_blocker");
	REQUIRE(columns.count("blocked_task_id integer 0") == 1);
	REQUIRE(columns.count("blocker_task_id integer 0") == 1);
}

// The guard CLAUDE.md requires: a second construction re-runs nothing, and a
// third that re-applied the CREATE TABLE would throw out of the constructor.
TEST_CASE("the tasks migration list is idempotent across reopens", "[migration]")
{
	temp_db db{"task-migration-v4-twice"};
	{
		tasks::task_db first{db.path()};
		REQUIRE(first.schema_version() == 4);
	}
	{
		tasks::task_db second{db.path()};
		REQUIRE(second.schema_version() == 4);
	}
	{
		tasks::task_db third{db.path()};
		REQUIRE(third.schema_version() == 4);
	}
	// FOUR, not three: Wt::Dbo gives every mapped class a surrogate "id" and
	// a "version" column of its own, as `select sql from sqlite_master where
	// name = 'task_assignee'` shows for the join table this one is modelled
	// on. A third-and-final construction re-running the CREATE TABLE would
	// throw out of the constructor rather than change this number, which is
	// why the three reopens above are the actual assertion.
	REQUIRE(columns_of(db.path(), "task_blocker").size() == 4);
}

// The real upgrade path: a database stamped at version 1 with only Part A's
// tables takes every delta in one run, so version 4's CREATE TABLE must not
// collide with anything version 2 or 3 did.
TEST_CASE("a version-1 database upgrades all the way to 4", "[migration]")
{
	temp_db db{"task-migration-v1-to-v4"};
	build_part_a_database(db.path()); // existing helper in this file
	{
		tasks::task_db store{db.path()};
		REQUIRE(store.schema_version() == 4);
	}
	REQUIRE(columns_of(db.path(), "task_blocker").count("blocker_task_id integer 0") == 1);
}
```

`build_part_a_database` is this file's existing helper (`tests/test_task_migration.cpp:137`) —
it builds a database holding Part A's seven tables stamped at version 1, which is production's
shape. Use it; do not add a second helper that does the same thing. The tag is `[migration]`,
matching every other case in this file.

Also add, to the file's existing fresh-vs-upgraded schema-equality test, nothing at all: it
compares `schema_of()` wholesale and will cover `task_blocker` and both indexes automatically.

- [ ] **Step 2: Run the tests to verify they fail**

```bash
cmake --build build -j$(nproc) --target test_task_migration && \
  ./build/tests/test_task_migration "[migration]"
```

Expected: FAIL — `schema_version()` returns 3, and `columns_of(..., "task_blocker")` is empty.

- [ ] **Step 3: Add the record**

In `src/tasks/task.hpp`, immediately after `task_attachment_record` and before the
`// ---- Entry structs` banner:

```cpp
	// A many-to-many edge: blocker_task_id stands in the way of
	// blocked_task_id. Plain scalars and no belongsTo, deliberately — the
	// version-4 migration generates this table's SQL from a scratch session
	// that maps ONLY this class, and a belongsTo would make Dbo emit a
	// foreign key referencing a table that session has never seen. The same
	// constraint part_b_creation_sql() records for all seven Part B records.
	//
	// There is no is_blocked column anywhere, and that is the whole design:
	// a task is blocked iff it has an edge whose blocker is neither Done nor
	// archived. See the spec, and task_assignee_record above, which refuses
	// the same duplication for assignments.
	struct task_blocker_record
	{
		long long blocked_task_id{0};
		long long blocker_task_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, blocked_task_id, "blocked_task_id");
			Wt::Dbo::field(a, blocker_task_id, "blocker_task_id");
		}
	};
```

- [ ] **Step 4: Add migration 4 and map the class**

In `src/tasks/task_db.cpp`, in the anonymous namespace, after `part_b_creation_sql()`:

```cpp
		// Version 4's table, generated the same way version 2's seven are and
		// for the same reason: an upgraded database and a fresh one (which
		// gets this from createTables()) come from one generator and cannot
		// disagree. One class, so one CREATE TABLE and no splitting loop.
		std::string blocker_creation_sql()
		{
			Wt::Dbo::Session scratch;
			scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
			scratch.mapClass<task_blocker_record>("task_blocker");
			return scratch.tableCreationSql();
		}
```

Add to the vector returned by `task_migrations()`, after the version-3 entry:

```cpp
			        db::migrator::migration{
			          4, "Blocking: a task_blocker join table",
			          [](Wt::Dbo::Session& session) {
				          // Guarded for the reason version 3 is guarded, in its
				          // other form: a database still at version 1 applies
				          // every delta in ONE run, and CLAUDE.md requires every
				          // tasks migration to be idempotent regardless. Unlike
				          // version 3 the collision is not with version 2's
				          // generated SQL -- task_blocker is a new table nothing
				          // else creates -- it is with this migration running
				          // twice, which SQLite answers with an error rather
				          // than a no-op.
				          const auto already =
				            session
				              .query<int>("select count(*) from sqlite_master where type = 'table' "
				                          "and name = 'task_blocker'")
				              .resultValue();
				          if(already == 0)
				          {
					          session.execute(blocker_creation_sql());
				          }
			          }}};
```

In the constructor, after `m_dbo.mapClass<task_attachment_record>("task_attachment");`:

```cpp
		m_dbo.mapClass<task_blocker_record>("task_blocker");
```

In the constructor's `try` block, after the two existing `CREATE INDEX` lines:

```cpp
			// The uniqueness guarantee behind add_blocker's own duplicate
			// check, exactly as idx_task_watch_user_task is: the application
			// check produces the typed error, the index is what makes it
			// true under two sessions racing.
			m_dbo.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_task_blocker_pair ON task_blocker "
			              "(blocked_task_id, blocker_task_id)");
			// The lookup every move and every archive runs to find the tasks
			// whose blocked-ness might have just changed. Not a uniqueness
			// guarantee — a blocker legitimately blocks many tasks.
			m_dbo.execute("CREATE INDEX IF NOT EXISTS idx_task_blocker_blocker ON task_blocker "
			              "(blocker_task_id)");
```

Extend that block's existing `catch` message to name `task_blocker` alongside the other three
tables, so an operator reading it knows where else to look for duplicates.

- [ ] **Step 5: Run the tests to verify they pass**

```bash
cmake --build build -j$(nproc) --target test_task_migration && \
  ./build/tests/test_task_migration "[migration]"
```

Expected: PASS, all four cases.

- [ ] **Step 6: Run the whole suite**

```bash
cmake --build build -j$(nproc) && ctest --test-dir build
```

Expected: PASS. The fresh-vs-upgraded schema-equality test is the one to watch — a failure there
means the index went inside the migration instead of the constructor.

- [ ] **Step 7: Validate the tests**

Comment out the version-4 entry in `task_migrations()`, rebuild, and confirm the four new cases
fail. Restore it, then:

```bash
touch src/tasks/task_db.cpp && cmake --build build -j$(nproc) --target test_task_migration
```

- [ ] **Step 8: Commit**

```bash
git add src/tasks/task.hpp src/tasks/task_db.cpp tests/test_task_migration.cpp
git commit -m "feat(tasks): a task_blocker join table, and tasks schema version 4

Two scalar columns and no belongsTo, so version 4's SQL can be generated
from a scratch session that maps only this class -- the constraint
part_b_creation_sql already records for Part B's seven.

Guarded on sqlite_master rather than on the version stamp: a database
still at version 1 applies every delta in one run, and CLAUDE.md requires
every tasks migration to be idempotent regardless.

Both indexes go in the constructor, not the migration, so a fresh
database and an upgraded one gain them identically and the
schema-equality test stays meaningful."
```

---

### Task 2: Reading blockers

**Files:**
- Modify: `src/tasks/task.hpp` (entry structs)
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp`
- Create: `tests/test_task_blockers.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `tasks::task_blocker_record` (Task 1).
- Produces:
  - `struct tasks::blocker_entry { long long id; std::string title; status task_status; bool is_archived; bool satisfied() const; }`
  - `std::vector<blocker_entry> task_db::blockers_of(long long task_id)` — ordered by blocker id.
  - `std::map<long long, std::vector<long long>> task_db::live_blockers()` — keyed by blocked
    task id; only unsatisfied blockers; a task with none has **no key**.
  - `bool task_db::is_blocked_locked(long long task_id)` (private).
  - `std::vector<long long> task_db::dependents_of_locked(long long blocker_id)` (private).

- [ ] **Step 1: Write the failing tests**

Create `tests/test_task_blockers.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	// One database, one actor, and the three tasks nearly every case below
	// needs. Blocking is a relation between tasks, so a fixture with fewer
	// than three cannot express a chain.
	struct blocker_fixture
	{
		temp_db        db{"task-blockers"};
		tasks::task_db store{db.path()};

		static constexpr long long actor = 7;

		long long a{0}; // the blocked one, in most cases
		long long b{0};
		long long c{0};

		blocker_fixture()
		{
			a = store.create_task(minimal_task("Wire the intake"), actor);
			b = store.create_task(minimal_task("Print the bracket"), actor);
			c = store.create_task(minimal_task("Order the belts"), actor);
			REQUIRE(a != 0);
			REQUIRE(b != 0);
			REQUIRE(c != 0);
		}

		// move_task needs the current version, and every case here moves a
		// task it has just read.
		void move_to(long long id, tasks::status where)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			const auto moved = store.move_task(id, where, 0, now->version, actor);
			REQUIRE(moved.has_value());
		}

		void archive(long long id)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			const auto done = store.archive_task(id, now->version, actor, std::nullopt);
			REQUIRE(done.has_value());
		}
	};
} // namespace

TEST_CASE("a task with no links has no blockers", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.blockers_of(f.a).empty());
	REQUIRE(f.store.live_blockers().empty());
}

TEST_CASE("blockers_of reports the blocker's title and state", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());

	const auto listed = f.store.blockers_of(f.a);
	REQUIRE(listed.size() == 1);
	REQUIRE(listed[0].id == f.b);
	REQUIRE(listed[0].title == "Print the bracket");
	REQUIRE(listed[0].task_status == tasks::status::todo);
	REQUIRE(listed[0].is_archived == false);
	REQUIRE(listed[0].satisfied() == false);
}

TEST_CASE("live_blockers keys only tasks that are actually blocked", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());

	const auto live = f.store.live_blockers();
	REQUIRE(live.size() == 1);
	REQUIRE(live.at(f.a) == std::vector<long long>{f.b});
	REQUIRE(live.count(f.b) == 0);
}

TEST_CASE("a Done blocker drops out of live_blockers but stays in blockers_of",
          "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	f.move_to(f.b, tasks::status::done);

	REQUIRE(f.store.live_blockers().empty());

	const auto listed = f.store.blockers_of(f.a);
	REQUIRE(listed.size() == 1);
	REQUIRE(listed[0].satisfied() == true);
}

TEST_CASE("an archived blocker drops out of live_blockers but stays in blockers_of",
          "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	f.archive(f.b);

	REQUIRE(f.store.live_blockers().empty());

	const auto listed = f.store.blockers_of(f.a);
	REQUIRE(listed.size() == 1);
	REQUIRE(listed[0].is_archived == true);
	REQUIRE(listed[0].satisfied() == true);
}

TEST_CASE("one task can have several blockers, and one blocker several tasks",
          "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	REQUIRE(f.store.add_blocker(f.a, f.c, blocker_fixture::actor).has_value());

	const auto extra = f.store.create_task(minimal_task("Cut the plate"), blocker_fixture::actor);
	REQUIRE(f.store.add_blocker(extra, f.b, blocker_fixture::actor).has_value());

	const auto live = f.store.live_blockers();
	REQUIRE(live.at(f.a).size() == 2);
	REQUIRE(live.at(extra) == std::vector<long long>{f.b});
}
```

Note these call `add_blocker`, which Task 3 implements. That is deliberate: this task writes the
reads and the test file, Task 3 makes every case here go green. Until then the file will not
compile, which is exactly the failure Step 2 expects.

- [ ] **Step 2: Add the CMake target**

In `tests/CMakeLists.txt`, next to `test_task_notifications`:

```cmake
# test_task_blockers — the link store: the join table, its refusals (self,
# duplicate, satisfied, cycle) and the two reads the board and the editor use.
# Not the transitions: those are test_task_blocking_transitions, because a
# refusal and a notification fail for entirely different reasons and a single
# binary covering both says less when it goes red.
add_executable(test_task_blockers test_task_blockers.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_blockers PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_blockers PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_blockers)
```

- [ ] **Step 3: Run to verify it fails**

```bash
cmake -S . -B build && cmake --build build -j$(nproc) --target test_task_blockers
```

Expected: FAIL to compile — `blockers_of`, `live_blockers` and `add_blocker` are not members of
`tasks::task_db`.

- [ ] **Step 4: Add `blocker_entry`**

In `src/tasks/task.hpp`, after `struct settings_entry`:

```cpp
	// One link, as the editor renders it. Carries the blocker's own state so
	// a satisfied blocker can be shown MARKED rather than hidden: hiding it
	// would make a row vanish from the screen while the link is still in the
	// table, and reopening the blocker would bring it back from nowhere.
	struct blocker_entry
	{
		long long   id{0}; // the blocker task
		std::string title;
		status      task_status{status::todo};
		bool        is_archived{false};

		// The predicate the whole feature turns on. Not stored anywhere —
		// see task_blocker_record.
		bool satisfied() const { return is_archived || task_status == status::done; }
	};
```

- [ ] **Step 5: Declare and implement the reads**

In `src/tasks/task_db.hpp`, public, after `events_for`:

```cpp
		// Every link on one task, oldest first, satisfied ones included.
		// The editor's list; NOT what the board asks.
		std::vector<blocker_entry> blockers_of(long long task_id);

		// Board-wide: for each task that is blocked RIGHT NOW, the ids of the
		// blockers standing in its way. A task with no live blocker has no
		// key at all, so `count()` is the blocked test and `.at().size()` is
		// the badge's number.
		//
		// Two queries and an in-memory pass rather than a join, matching
		// unread_for's own choice: the board is fifty people and hundreds of
		// tasks, and a loop that can be checked by reading matters more here
		// than a query plan. board_view calls this once per rebuild, so the
		// alternative it replaces is one query per card.
		std::map<long long, std::vector<long long>> live_blockers();
```

Private, next to `task_is_archived_locked`:

```cpp
		// Whether this task has at least one link whose blocker is neither
		// Done nor archived. The derived predicate, at the point every write
		// path samples it. Assumes the caller holds a transaction.
		bool is_blocked_locked(long long task_id);

		// The tasks THIS one blocks — the exact set whose blocked-ness a
		// write to `blocker_id` can change, and so the only rows the
		// transition helper ever has to re-examine. Assumes the caller holds
		// a transaction.
		std::vector<long long> dependents_of_locked(long long blocker_id);
```

In `src/tasks/task_db.cpp`, after `events_for`:

```cpp
	std::vector<blocker_entry> task_db::blockers_of(long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto links = m_dbo.find<task_blocker_record>()
		               .where("blocked_task_id = ?")
		               .bind(task_id)
		               .orderBy("id")
		               .resultList();

		std::vector<blocker_entry> out;
		for(const auto& link: links)
		{
			auto row = m_dbo.find<task_record>().where("id = ?").bind(link->blocker_task_id).resultValue();
			if(!row)
			{
				// Tasks are archived, never deleted, so this cannot happen
				// today. Skipping rather than emitting a titleless row: unlike
				// all_attachments, where a missing task would hide the very
				// file a takedown is looking for, a link to a task that does
				// not exist blocks nothing and has nothing to show.
				continue;
			}
			blocker_entry e;
			e.id          = link->blocker_task_id;
			e.title       = row->title;
			e.is_archived = row->is_archived;
			// entry_from_locked's own fallback, and for its reason: an
			// unparseable status is a database this code cannot speak for,
			// and todo is the column a reader will look in first.
			e.task_status = status_from_string(row->status_name).value_or(status::todo);
			out.push_back(std::move(e));
		}
		t.commit();
		return out;
	}

	std::map<long long, std::vector<long long>> task_db::live_blockers()
	{
		Wt::Dbo::Transaction t{m_dbo};

		// Every task's state first, in one query, so the link loop below asks
		// no questions of the database at all.
		std::map<long long, bool> satisfied;
		for(const auto& row: m_dbo.find<task_record>().resultList())
		{
			satisfied[row.id()] =
			  row->is_archived || status_from_string(row->status_name) == status::done;
		}

		std::map<long long, std::vector<long long>> out;
		for(const auto& link: m_dbo.find<task_blocker_record>().orderBy("id").resultList())
		{
			const auto state = satisfied.find(link->blocker_task_id);
			if(state == satisfied.end() || state->second)
			{
				continue; // gone, Done or archived — not standing in anything's way
			}
			out[link->blocked_task_id].push_back(link->blocker_task_id);
		}
		t.commit();
		return out;
	}

	bool task_db::is_blocked_locked(long long task_id)
	{
		auto links = m_dbo.find<task_blocker_record>()
		               .where("blocked_task_id = ?")
		               .bind(task_id)
		               .resultList();
		for(const auto& link: links)
		{
			auto row = m_dbo.find<task_record>().where("id = ?").bind(link->blocker_task_id).resultValue();
			if(!row)
			{
				continue;
			}
			if(!row->is_archived && status_from_string(row->status_name) != status::done)
			{
				return true;
			}
		}
		return false;
	}

	std::vector<long long> task_db::dependents_of_locked(long long blocker_id)
	{
		std::vector<long long> out;
		auto links = m_dbo.find<task_blocker_record>()
		               .where("blocker_task_id = ?")
		               .bind(blocker_id)
		               .orderBy("id")
		               .resultList();
		for(const auto& link: links)
		{
			out.push_back(link->blocked_task_id);
		}
		return out;
	}
```

Add `#include <map>` to `task_db.hpp` if it is not already there.

- [ ] **Step 6: Run to confirm the reads compile and the file still fails on `add_blocker`**

```bash
cmake --build build -j$(nproc) --target test_task_blockers
```

Expected: FAIL to compile, now only on `add_blocker`. That is the handoff to Task 3.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task.hpp src/tasks/task_db.hpp src/tasks/task_db.cpp \
        tests/test_task_blockers.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): read a task's blockers, and the board's whole blocked set

blockers_of lists every link with the blocker's own state, satisfied ones
included, so the editor can mark one rather than hide it -- hiding would
make a row vanish while the link is still in the table.

live_blockers answers the board in two queries and an in-memory pass
rather than one query per card, matching unread_for's own choice: a loop
that can be checked by reading beats a query plan at this board's size.

The test file calls add_blocker, which lands next; it does not compile
yet, deliberately."
```

---

### Task 3: Adding and removing links, with the transition helper

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp`
- Test: `tests/test_task_blockers.cpp` (extend), `tests/test_task_blocking_transitions.cpp` (create)
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `blockers_of`, `live_blockers`, `is_blocked_locked`, `dependents_of_locked` (Task 2);
  `record_event_locked`, `record_changes_locked` (existing).
- Produces:
  - `task_error::blocker_self`, `task_error::blocker_exists`, `task_error::blocker_cycle`,
    `task_error::blocker_satisfied`.
  - `std::expected<void, task_error> task_db::add_blocker(long long blocked_id, long long blocker_id, long long actor_id)`
  - `std::expected<void, task_error> task_db::remove_blocker(long long blocked_id, long long blocker_id, long long actor_id)`
  - Private `void task_db::record_blocking_transitions_locked(const std::vector<long long>& affected, const std::map<long long, bool>& before, long long actor_id)`
  - Private `std::map<long long, bool> task_db::sample_blocked_locked(const std::vector<long long>& ids)`
  - Event types `"blocker_added"`, `"blocker_removed"`, `"blocked"`, `"unblocked"`, each with one
    `task_field_change` row whose `field_name` is `"blocker"`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_task_blockers.cpp`:

```cpp
TEST_CASE("a task cannot block itself", "[task_blockers]")
{
	blocker_fixture f;
	const auto added = f.store.add_blocker(f.a, f.a, blocker_fixture::actor);
	REQUIRE_FALSE(added.has_value());
	REQUIRE(added.error() == tasks::task_error::blocker_self);
	REQUIRE(f.store.blockers_of(f.a).empty());
}

TEST_CASE("the same link cannot be added twice", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());

	const auto again = f.store.add_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(again.has_value());
	REQUIRE(again.error() == tasks::task_error::blocker_exists);
	REQUIRE(f.store.blockers_of(f.a).size() == 1);
}

TEST_CASE("a Done task cannot be added as a blocker", "[task_blockers]")
{
	blocker_fixture f;
	f.move_to(f.b, tasks::status::done);

	const auto added = f.store.add_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(added.has_value());
	REQUIRE(added.error() == tasks::task_error::blocker_satisfied);
}

TEST_CASE("an archived task cannot be added as a blocker", "[task_blockers]")
{
	blocker_fixture f;
	f.archive(f.b);

	const auto added = f.store.add_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(added.has_value());
	REQUIRE(added.error() == tasks::task_error::blocker_satisfied);
}

TEST_CASE("an archived task's own links are frozen", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	f.archive(f.a);

	const auto added = f.store.add_blocker(f.a, f.c, blocker_fixture::actor);
	REQUIRE_FALSE(added.has_value());
	REQUIRE(added.error() == tasks::task_error::archived);

	const auto removed = f.store.remove_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(removed.has_value());
	REQUIRE(removed.error() == tasks::task_error::archived);
}

TEST_CASE("a link whose blocker was archived can still be removed", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	f.archive(f.b);

	REQUIRE(f.store.remove_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	REQUIRE(f.store.blockers_of(f.a).empty());
}

TEST_CASE("a direct cycle is refused", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());

	const auto back = f.store.add_blocker(f.b, f.a, blocker_fixture::actor);
	REQUIRE_FALSE(back.has_value());
	REQUIRE(back.error() == tasks::task_error::blocker_cycle);
}

TEST_CASE("a three-link cycle is refused", "[task_blockers]")
{
	blocker_fixture f;
	// b blocks a, c blocks b. Closing the loop means a blocking c.
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	REQUIRE(f.store.add_blocker(f.b, f.c, blocker_fixture::actor).has_value());

	const auto close = f.store.add_blocker(f.c, f.a, blocker_fixture::actor);
	REQUIRE_FALSE(close.has_value());
	REQUIRE(close.error() == tasks::task_error::blocker_cycle);
}

TEST_CASE("the cycle walk follows satisfied links too", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	// b is finished, so the link is satisfied -- but it is still an edge, and
	// reopening b would close the loop for real.
	f.move_to(f.b, tasks::status::done);

	const auto back = f.store.add_blocker(f.b, f.a, blocker_fixture::actor);
	REQUIRE_FALSE(back.has_value());
	REQUIRE(back.error() == tasks::task_error::blocker_cycle);
}

TEST_CASE("a missing task is not found", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, 999999, blocker_fixture::actor).error() ==
	        tasks::task_error::not_found);
	REQUIRE(f.store.add_blocker(999999, f.a, blocker_fixture::actor).error() ==
	        tasks::task_error::not_found);
}

TEST_CASE("removing a link that is not there is not found", "[task_blockers]")
{
	blocker_fixture f;
	const auto removed = f.store.remove_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(removed.has_value());
	REQUIRE(removed.error() == tasks::task_error::not_found);
}
```

Create `tests/test_task_blocking_transitions.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	struct transition_fixture
	{
		temp_db        db{"task-blocking-transitions"};
		tasks::task_db store{db.path()};

		static constexpr long long actor = 7;

		long long a{0}; // blocked
		long long b{0}; // blocker

		transition_fixture()
		{
			a = store.create_task(minimal_task("Wire the intake"), actor);
			b = store.create_task(minimal_task("Print the bracket"), actor);
			REQUIRE(store.add_blocker(a, b, actor).has_value());
		}

		void move_to(long long id, tasks::status where)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			REQUIRE(store.move_task(id, where, 0, now->version, actor).has_value());
		}

		void archive(long long id)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			REQUIRE(store.archive_task(id, now->version, actor, std::nullopt).has_value());
		}

		void unarchive(long long id)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			REQUIRE(store.unarchive_task(id, now->version, actor).has_value());
		}

		// Every event of one type on one task, oldest first. The assertion
		// these tests actually make is about COUNT and ORDER, so a filtered
		// list beats a "contains" check: an unblocked written twice is a
		// duplicate notification, and "contains" would call that correct.
		std::vector<tasks::task_event_entry> events_of(long long task_id, const std::string& type)
		{
			std::vector<tasks::task_event_entry> out;
			for(const auto& e: store.events_for(task_id))
			{
				if(e.event_type == type)
				{
					out.push_back(e);
				}
			}
			return out;
		}
	};
} // namespace

TEST_CASE("adding the first blocker records blocker_added and blocked", "[task_transitions]")
{
	transition_fixture f;

	const auto added = f.events_of(f.a, "blocker_added");
	REQUIRE(added.size() == 1);
	REQUIRE(added[0].changes.size() == 1);
	REQUIRE(added[0].changes[0].field_name == "blocker");
	REQUIRE(added[0].changes[0].new_value == "Print the bracket");

	const auto blocked = f.events_of(f.a, "blocked");
	REQUIRE(blocked.size() == 1);
	REQUIRE(blocked[0].changes[0].new_value == "Print the bracket");
}

TEST_CASE("a second blocker records blocker_added but not a second blocked",
          "[task_transitions]")
{
	transition_fixture f;
	const auto c = f.store.create_task(minimal_task("Order the belts"), transition_fixture::actor);
	REQUIRE(f.store.add_blocker(f.a, c, transition_fixture::actor).has_value());

	REQUIRE(f.events_of(f.a, "blocker_added").size() == 2);
	REQUIRE(f.events_of(f.a, "blocked").size() == 1);
}

TEST_CASE("moving the blocker to Done unblocks the dependent", "[task_transitions]")
{
	transition_fixture f;
	f.move_to(f.b, tasks::status::done);

	const auto unblocked = f.events_of(f.a, "unblocked");
	REQUIRE(unblocked.size() == 1);
	REQUIRE(unblocked[0].changes.size() == 1);
	REQUIRE(unblocked[0].changes[0].field_name == "blocker");
	REQUIRE(unblocked[0].changes[0].old_value == "Print the bracket");
	REQUIRE(unblocked[0].actor_id == transition_fixture::actor);
}

TEST_CASE("moving the blocker back out of Done re-blocks the dependent", "[task_transitions]")
{
	transition_fixture f;
	f.move_to(f.b, tasks::status::done);
	f.move_to(f.b, tasks::status::in_progress);

	REQUIRE(f.events_of(f.a, "unblocked").size() == 1);
	REQUIRE(f.events_of(f.a, "blocked").size() == 2); // the add, then the reopen
}

TEST_CASE("archiving the blocker unblocks, unarchiving re-blocks", "[task_transitions]")
{
	transition_fixture f;
	f.archive(f.b);
	REQUIRE(f.events_of(f.a, "unblocked").size() == 1);

	f.unarchive(f.b);
	REQUIRE(f.events_of(f.a, "blocked").size() == 2);
}

TEST_CASE("moving a blocker between two unfinished columns changes nothing",
          "[task_transitions]")
{
	transition_fixture f;
	f.move_to(f.b, tasks::status::in_progress);
	f.move_to(f.b, tasks::status::review);

	REQUIRE(f.events_of(f.a, "unblocked").empty());
	REQUIRE(f.events_of(f.a, "blocked").size() == 1);
}

TEST_CASE("removing the last blocker records blocker_removed and unblocked",
          "[task_transitions]")
{
	transition_fixture f;
	REQUIRE(f.store.remove_blocker(f.a, f.b, transition_fixture::actor).has_value());

	REQUIRE(f.events_of(f.a, "blocker_removed").size() == 1);
	const auto unblocked = f.events_of(f.a, "unblocked");
	REQUIRE(unblocked.size() == 1);
	REQUIRE(unblocked[0].changes[0].old_value == "Print the bracket");
}

TEST_CASE("removing one of two blockers records no unblocked", "[task_transitions]")
{
	transition_fixture f;
	const auto c = f.store.create_task(minimal_task("Order the belts"), transition_fixture::actor);
	REQUIRE(f.store.add_blocker(f.a, c, transition_fixture::actor).has_value());

	REQUIRE(f.store.remove_blocker(f.a, f.b, transition_fixture::actor).has_value());

	REQUIRE(f.events_of(f.a, "blocker_removed").size() == 1);
	REQUIRE(f.events_of(f.a, "unblocked").empty());
}

TEST_CASE("an archived dependent gets no transition events", "[task_transitions]")
{
	transition_fixture f;
	f.archive(f.a); // the BLOCKED one is frozen
	const auto before = f.events_of(f.a, "unblocked").size();

	f.move_to(f.b, tasks::status::done);

	REQUIRE(f.events_of(f.a, "unblocked").size() == before);
}

TEST_CASE("the blocker's own timeline records nothing about blocking",
          "[task_transitions]")
{
	transition_fixture f;
	f.move_to(f.b, tasks::status::done);

	REQUIRE(f.events_of(f.b, "blocker_added").empty());
	REQUIRE(f.events_of(f.b, "blocked").empty());
	REQUIRE(f.events_of(f.b, "unblocked").empty());
}
```

In `tests/CMakeLists.txt`, beside `test_task_blockers`:

```cmake
# test_task_blocking_transitions — the blocked/unblocked events the four write
# paths emit, and the ones they must NOT emit. Separate from test_task_blockers
# because a refusal and a missing notification fail for different reasons.
add_executable(test_task_blocking_transitions test_task_blocking_transitions.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_blocking_transitions PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_blocking_transitions PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_blocking_transitions)
```

- [ ] **Step 2: Run to verify they fail**

```bash
cmake -S . -B build && cmake --build build -j$(nproc) --target test_task_blockers test_task_blocking_transitions
```

Expected: FAIL to compile — `add_blocker`, `remove_blocker` and the four `task_error` values do
not exist.

- [ ] **Step 3: Add the error values**

In `src/tasks/task_db.hpp`, inside `enum class task_error`, after `blank_body`:

```cpp
		// A task named as its own blocker. Caught before the cycle walk,
		// which would find it too — a separate value because "this task
		// blocks itself" and "these two block each other" are different
		// mistakes and deserve different words on screen.
		blocker_self,
		// This exact link already exists. The application-level half of
		// idx_task_blocker_pair, which is what makes it true under two
		// sessions racing.
		blocker_exists,
		// Adding the link would make a task reachable from itself. The walk
		// follows every link, satisfied ones included: a Done blocker still
		// closes the loop the moment somebody reopens it.
		blocker_cycle,
		// The proposed BLOCKER is already Done or archived, so the link would
		// be satisfied the moment it was written -- no badge, no event, no
		// notification, nothing on screen until somebody reopened it. The
		// editor's picker does not offer one; this is the backstop for the
		// race where a blocker finishes between the form rendering and the
		// click. Distinct from `archived`, which is the BLOCKED task's own
		// freeze.
		blocker_satisfied,
```

- [ ] **Step 4: Declare the writes and the helpers**

In `src/tasks/task_db.hpp`, public, after `unarchive_task`:

```cpp
		// Link `blocker_id` in front of `blocked_id`. Writes a
		// "blocker_added" event on the BLOCKED task, plus a "blocked" event
		// if this is what tipped it from unblocked to blocked.
		//
		// Refuses: not_found (either task), archived (the blocked task is
		// frozen), blocker_self, blocker_exists, blocker_satisfied (the
		// blocker is already Done or archived), blocker_cycle.
		//
		// Immediate, not part of the editor's version-checked Save: a graph
		// does not fit in update_fields, and the conflict UI would have to
		// learn to merge one. The attachment precedent, from
		// comment_thread.cpp.
		std::expected<void, task_error> add_blocker(long long blocked_id, long long blocker_id,
		                                            long long actor_id);

		// Unlink. Writes "blocker_removed", plus "unblocked" if that was the
		// last live blocker.
		//
		// Refuses only not_found and archived, and archived only for the
		// BLOCKED task: removing a link whose blocker has since been
		// archived or finished is ordinary tidying of a live task, and
		// forbidding it would strand the link forever.
		std::expected<void, task_error> remove_blocker(long long blocked_id, long long blocker_id,
		                                               long long actor_id);
```

Private, after `dependents_of_locked`:

```cpp
		// is_blocked_locked for each id, as it stands right now. The
		// "before" half of every transition. Assumes a transaction.
		std::map<long long, bool> sample_blocked_locked(const std::vector<long long>& ids);

		// The heart of the feature, and the ONLY place blocked/unblocked
		// events are written. Recomputes is_blocked_locked for each id and
		// writes an event for every one whose answer changed from `before`.
		//
		// Archived tasks are skipped: they are frozen, and a notification
		// about work nobody can act on is noise.
		//
		// `subject_title` is the task named in the event's field change —
		// the blocker that caused the flip. Assumes a transaction, and must
		// be called INSIDE the caller's own, so a refusal that rolls back
		// the write rolls back the notification with it.
		void record_blocking_transitions_locked(const std::vector<long long>& affected,
		                                        const std::map<long long, bool>& before,
		                                        long long                        actor_id,
		                                        const std::string&               subject_title);
```

- [ ] **Step 5: Implement**

In `src/tasks/task_db.cpp`, after `live_blockers`:

```cpp
	std::map<long long, bool> task_db::sample_blocked_locked(const std::vector<long long>& ids)
	{
		std::map<long long, bool> out;
		for(const long long id: ids)
		{
			out[id] = is_blocked_locked(id);
		}
		return out;
	}

	void task_db::record_blocking_transitions_locked(const std::vector<long long>&    affected,
	                                                 const std::map<long long, bool>& before,
	                                                 long long                        actor_id,
	                                                 const std::string&               subject_title)
	{
		for(const long long id: affected)
		{
			// Frozen: an archived task's history stops, and telling its
			// watchers about work nobody can pick up is noise.
			if(task_is_archived_locked(id))
			{
				continue;
			}

			const auto was = before.find(id);
			if(was == before.end())
			{
				continue; // never sampled — not this write's business
			}

			const bool now = is_blocked_locked(id);
			if(now == was->second)
			{
				continue;
			}

			const auto event_id = record_event_locked(id, actor_id, now ? "blocked" : "unblocked");
			// The blocker's title goes in new_value when it started blocking
			// and old_value when it stopped, so the timeline reads as a
			// gain or a loss the same way every other field change does.
			record_changes_locked(event_id,
			                      {now ? field_change_entry{"blocker", "", subject_title}
			                           : field_change_entry{"blocker", subject_title, ""}});
		}
	}

	std::expected<void, task_error>
	task_db::add_blocker(long long blocked_id, long long blocker_id, long long actor_id)
	{
		if(blocked_id == blocker_id)
		{
			return std::unexpected{task_error::blocker_self};
		}
		// The write lock before the reads, as every other guarded write here
		// does: the check-then-insert below is only atomic under BEGIN
		// IMMEDIATE, and a caller already holding a transaction gets a
		// refusal rather than an unprotected guard.
		if(!m_conn->request_immediate_next_transaction())
		{
			return std::unexpected{task_error::nested_transaction};
		}
		Wt::Dbo::Transaction t{m_dbo};

		auto blocked = m_dbo.find<task_record>().where("id = ?").bind(blocked_id).resultValue();
		auto blocker = m_dbo.find<task_record>().where("id = ?").bind(blocker_id).resultValue();
		if(!blocked || !blocker)
		{
			return std::unexpected{task_error::not_found};
		}
		if(blocked->is_archived)
		{
			return std::unexpected{task_error::archived};
		}
		if(blocker->is_archived || status_from_string(blocker->status_name) == status::done)
		{
			return std::unexpected{task_error::blocker_satisfied};
		}

		auto existing = m_dbo.find<task_blocker_record>()
		                  .where("blocked_task_id = ? and blocker_task_id = ?")
		                  .bind(blocked_id)
		                  .bind(blocker_id)
		                  .resultValue();
		if(existing)
		{
			return std::unexpected{task_error::blocker_exists};
		}

		if(blocks_transitively_locked(blocked_id, blocker_id))
		{
			return std::unexpected{task_error::blocker_cycle};
		}

		const auto before = sample_blocked_locked({blocked_id});

		auto link             = std::make_unique<task_blocker_record>();
		link->blocked_task_id = blocked_id;
		link->blocker_task_id = blocker_id;
		m_dbo.add(std::move(link));
		m_dbo.flush();

		const auto event_id = record_event_locked(blocked_id, actor_id, "blocker_added");
		record_changes_locked(event_id, {field_change_entry{"blocker", "", blocker->title}});

		record_blocking_transitions_locked({blocked_id}, before, actor_id, blocker->title);

		t.commit();
		return {};
	}

	std::expected<void, task_error>
	task_db::remove_blocker(long long blocked_id, long long blocker_id, long long actor_id)
	{
		if(!m_conn->request_immediate_next_transaction())
		{
			return std::unexpected{task_error::nested_transaction};
		}
		Wt::Dbo::Transaction t{m_dbo};

		auto link = m_dbo.find<task_blocker_record>()
		              .where("blocked_task_id = ? and blocker_task_id = ?")
		              .bind(blocked_id)
		              .bind(blocker_id)
		              .resultValue();
		if(!link)
		{
			return std::unexpected{task_error::not_found};
		}
		// Only the BLOCKED task's freeze applies. A blocker that has since
		// been archived is exactly the link somebody wants to clear.
		if(task_is_archived_locked(blocked_id))
		{
			return std::unexpected{task_error::archived};
		}

		// Read before the delete: after it, there is nothing to name.
		auto blocker = m_dbo.find<task_record>().where("id = ?").bind(blocker_id).resultValue();
		const std::string title = blocker ? blocker->title : std::string{};

		const auto before = sample_blocked_locked({blocked_id});

		link.remove();
		m_dbo.flush();

		const auto event_id = record_event_locked(blocked_id, actor_id, "blocker_removed");
		record_changes_locked(event_id, {field_change_entry{"blocker", title, ""}});

		record_blocking_transitions_locked({blocked_id}, before, actor_id, title);

		t.commit();
		return {};
	}
```

Add the cycle walk to the anonymous-namespace-free part of the file as a private member. Declare
in `task_db.hpp` beside the other `_locked` helpers:

```cpp
		// Whether `from` already blocks `to`, directly or through any chain.
		// Iterative rather than recursive, and with a visited set, so a
		// database that somehow already holds a cycle cannot hang the site
		// while this is checking whether to allow another one.
		//
		// Follows EVERY link, satisfied ones included: a Done blocker is
		// still an edge, and reopening it is a supported move here.
		bool blocks_transitively_locked(long long from, long long to);
```

Implement in `task_db.cpp`:

```cpp
	bool task_db::blocks_transitively_locked(long long from, long long to)
	{
		// Walking forward along "X blocks Y": adding "blocker blocks blocked"
		// closes a loop exactly when `blocked` already blocks `blocker`.
		std::set<long long>    seen{from};
		std::vector<long long> frontier{from};
		while(!frontier.empty())
		{
			const long long current = frontier.back();
			frontier.pop_back();
			for(const long long next: dependents_of_locked(current))
			{
				if(next == to)
				{
					return true;
				}
				if(seen.insert(next).second)
				{
					frontier.push_back(next);
				}
			}
		}
		return false;
	}
```

Add `#include <set>` to `task_db.cpp` if it is not already there.

- [ ] **Step 6: Run to verify they pass**

```bash
cmake --build build -j$(nproc) --target test_task_blockers test_task_blocking_transitions && \
  ./build/tests/test_task_blockers && ./build/tests/test_task_blocking_transitions
```

Expected: PASS. The move/archive transition cases will still FAIL — those call sites land in
Task 4. Confirm that the failures are exactly: "moving the blocker to Done unblocks", "moving the
blocker back out of Done re-blocks", "archiving the blocker unblocks, unarchiving re-blocks",
"moving a blocker between two unfinished columns changes nothing", and "an archived dependent
gets no transition events". Every other case must be green.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task_db.hpp src/tasks/task_db.cpp \
        tests/test_task_blockers.cpp tests/test_task_blocking_transitions.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): add and remove blocker links, and the transition helper

Four refusals, each its own task_error so the editor can say which
mistake was made: blocker_self, blocker_exists, blocker_satisfied and
blocker_cycle. blocker_satisfied is the backstop for the race where a
blocker finishes between the picker rendering and the click -- the
picker does not offer a Done or archived task at all.

The cycle walk is iterative with a visited set: a database that somehow
already holds a cycle must not hang the site while this decides whether
to allow another one. It follows satisfied links too, because a Done
blocker is still an edge and reopening it is supported here.

record_blocking_transitions_locked is the only place blocked/unblocked
are written, and it runs INSIDE the caller's transaction so a rollback
takes the notification with it. move_task and set_archived_flag are not
wired to it yet; their five transition cases still fail."
```

---

### Task 4: Wiring `move_task` and `set_archived_flag`

**Files:**
- Modify: `src/tasks/task_db.cpp` (`move_task`, `set_archived_flag`)
- Test: `tests/test_task_blocking_transitions.cpp` (already written in Task 3)

**Interfaces:**
- Consumes: `dependents_of_locked`, `sample_blocked_locked`,
  `record_blocking_transitions_locked` (Task 3).
- Produces: no new API. `move_task` and `set_archived_flag` gain cross-task event writes.

- [ ] **Step 1: Run the tests to confirm the five still fail**

```bash
./build/tests/test_task_blocking_transitions
```

Expected: FAIL on exactly the five move/archive cases named in Task 3 Step 6.

- [ ] **Step 2: Wire `move_task`**

In `src/tasks/task_db.cpp`, in `move_task`, immediately after the version check and before
`const std::string old_status = row->status_name;`:

```cpp
		// The tasks THIS one blocks, and whether each is blocked right now.
		// Sampled before the status changes, because that is the only moment
		// the "before" answer exists. Empty for the overwhelming majority of
		// moves — a task that blocks nothing samples nothing.
		const auto dependents     = dependents_of_locked(id);
		const auto blocked_before = sample_blocked_locked(dependents);
		const std::string moved_title = row->title;
```

And immediately AFTER the existing `m_dbo.flush();` — not before it:

```cpp
		// Moving into or out of Done is what changes a dependent's answer.
		//
		// AFTER the flush, and that ordering is load-bearing: the helper
		// re-reads task_record through is_blocked_locked, and the new
		// status_name has to be in the database for that read to see it.
		// Called before the flush, this would recompute against the OLD
		// status, find no change, and write nothing at all -- a silent
		// no-op, not a crash.
		//
		// Still inside the transaction: if the commit below fails, the
		// notification goes with the move that would have caused it.
		record_blocking_transitions_locked(dependents, blocked_before, actor_id, moved_title);
```

- [ ] **Step 3: Wire `set_archived_flag`**

In `set_archived_flag`, immediately after the version check and before the archive-note block:

```cpp
		const auto dependents     = dependents_of_locked(id);
		const auto blocked_before = sample_blocked_locked(dependents);
		const std::string subject_title = row->title;
```

And immediately AFTER the existing `m_dbo.flush();` that follows
`record_event_locked(id, actor_id, archived ? "archived" : "unarchived");` — before
`auto after = entry_from_locked(row);`:

```cpp
		// Archiving satisfies every link this task stands in; unarchiving
		// reinstates them. After the flush, for the reason move_task's own
		// placement comment gives: is_blocked_locked re-reads task_record,
		// and is_archived has to be in the database for that read to see
		// it. Before the flush this writes nothing and reports nothing.
		record_blocking_transitions_locked(dependents, blocked_before, actor_id, subject_title);
```

- [ ] **Step 4: Run to verify they pass**

```bash
cmake --build build -j$(nproc) --target test_task_blocking_transitions && \
  ./build/tests/test_task_blocking_transitions
```

Expected: PASS, all cases.

- [ ] **Step 5: Run the whole suite**

```bash
cmake --build build -j$(nproc) && ctest --test-dir build
```

Expected: PASS. Watch `test_task_db`, `test_archive_view` and `test_board_view` — a task with no
dependents must produce byte-identical behaviour to before.

- [ ] **Step 6: Validate the tests**

Comment out the `record_blocking_transitions_locked` call in `move_task`, rebuild, and confirm the
move cases fail while the archive cases still pass. Restore, `touch src/tasks/task_db.cpp`, then
do the same for `set_archived_flag`.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task_db.cpp
git commit -m "feat(tasks): moving or archiving a blocker notifies what it was blocking

Both sample their dependents' blocked-ness before the write and let the
transition helper compare after, inside the same transaction. A task that
blocks nothing samples nothing, so the overwhelming majority of moves are
unchanged.

This is the first write here whose notification fan-out is unbounded by
anything the actor can see: archiving a task that blocks twenty others
notifies every watcher of each. Recorded in known-issues rather than
capped -- at this board's size it is not a volume problem, and a cap
would drop notifications somebody is waiting for."
```

---

### Task 5: The words on screen for the four new events

**Files:**
- Modify: `src/tasks/task_editor.cpp` (`event_type_label`, `field_label`)
- Modify: `src/tasks/notifications_view.cpp` (`verb_phrase`)
- Test: `tests/test_task_notifications.cpp`

**Interfaces:**
- Consumes: the four event types (Tasks 3–4).
- Produces: no new API. `unread_for` already returns these kinds; this task makes them legible.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_task_notifications.cpp` (match the file's existing fixture — read the top of
it and reuse the helper that creates a watcher and a task rather than adding a second one):

```cpp
TEST_CASE("an unblocked task notifies its watcher and not the actor",
          "[task_notifications]")
{
	temp_db        db{"task-notifications-unblocked"};
	tasks::task_db store{db.path()};

	constexpr long long watcher = 11;
	constexpr long long mover   = 22;

	const auto a = store.create_task(minimal_task("Wire the intake"), mover);
	const auto b = store.create_task(minimal_task("Print the bracket"), mover);
	REQUIRE(store.add_blocker(a, b, mover).has_value());

	store.set_watching(watcher, a, true);
	store.mark_read(watcher, a); // everything so far is old news

	const auto now = store.find_task(b);
	REQUIRE(now.has_value());
	REQUIRE(store.move_task(b, tasks::status::done, 0, now->version, mover).has_value());

	const auto feed = store.unread_for(watcher, 0);
	REQUIRE(feed.size() == 1);
	REQUIRE(feed[0].task_id == a);
	REQUIRE(feed[0].kind == "unblocked");
	REQUIRE(feed[0].actor_id == mover);

	// The person who cleared it is told nothing, even if they watch it:
	// unread_for skips a viewer's own actions, and this must be no exception.
	store.set_watching(mover, a, true);
	REQUIRE(store.unread_for(mover, 0).empty());
}
```

If `mark_read` and the surrounding second-resolution timing need a `sleep`, follow the pattern
this file already uses — its existing cases document why.

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j$(nproc) --target test_task_notifications && \
  ./build/tests/test_task_notifications "[task_notifications]"
```

Expected: FAIL — most likely on `feed.size() == 1` if the read mark and the move land in the same
second. If so, add the same `sleep` the file's other cases use, and re-run; the point of the case
is the `kind` and the actor exclusion.

- [ ] **Step 3: Add the labels**

In `src/tasks/task_editor.cpp`, in `event_type_label`, before the fallback:

```cpp
			if(event_type == "blocker_added") return "Blocker added";
			if(event_type == "blocker_removed") return "Blocker removed";
			if(event_type == "blocked") return "Blocked";
			if(event_type == "unblocked") return "Unblocked";
```

In the same file's `field_label`, add the one field name these four write:

```cpp
			if(field_name == "blocker") return "Blocker";
```

(Place it alongside the other field names; if `field_label` is a map rather than a chain, add the
entry in that form instead — match what is there.)

In `src/tasks/notifications_view.cpp`, in `verb_phrase`, before the fallback:

```cpp
			if(kind == "blocked")
			{
				return "blocked this task";
			}
			if(kind == "unblocked")
			{
				return "unblocked this task";
			}
			// The link edits reach this feed too — a watcher who is told a
			// task is blocked should be able to see the link that did it in
			// the same list, rather than only the state it produced.
			if(kind == "blocker_added")
			{
				return "added a blocker to this task";
			}
			if(kind == "blocker_removed")
			{
				return "removed a blocker from this task";
			}
```

Also update the comment above `verb_phrase` and the `notification_entry` comment in
`src/tasks/task.hpp` to list the four new kinds — both enumerate the fixed set, and a stale list
is how the next person concludes a kind is unreachable.

- [ ] **Step 4: Run to verify it passes**

```bash
cmake --build build -j$(nproc) && ctest --test-dir build
```

Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add src/tasks/task_editor.cpp src/tasks/notifications_view.cpp src/tasks/task.hpp \
        tests/test_task_notifications.cpp
git commit -m "feat(tasks): spell out the four blocking events in both label maps

unread_for needed no changes at all -- blocked/unblocked are ordinary
task_event rows, so the badge, the notifications page and the mail digest
picked them up the moment task_db started writing them. What was missing
was words: a raw 'unblocked' token is a database value, not a sentence.

The link edits get verb phrases too. A watcher told a task is blocked
should find the link that did it in the same list, not only the state it
produced.

Both maps' comments enumerate their fixed set; a stale list is how the
next person concludes a kind is unreachable."
```

---

### Task 6: The board badge

**Files:**
- Modify: `src/tasks/board_view.hpp`, `src/tasks/board_view.cpp`
- Modify: `resources/scss/_tasks.scss`
- Test: `tests/test_board_view.cpp`

**Interfaces:**
- Consumes: `task_db::live_blockers()` (Task 2).
- Produces: a `<span class="card-blocked">` inside `.board-card`, and the class `is-blocked` on
  the card itself. `board_view` gains a private
  `std::map<long long, std::vector<long long>> m_live_blockers`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_board_view.cpp` (reuse the file's existing fixture; read its top and match
how it constructs a `board_view` and searches rendered widgets):

```cpp
TEST_CASE("a blocked card carries the is-blocked class and the count",
          "[board_view]")
{
	board_fixture f;
	const auto blocked = f.store.create_task(minimal_task("Wire the intake"), f.actor);
	const auto blocker = f.store.create_task(minimal_task("Print the bracket"), f.actor);
	REQUIRE(f.store.add_blocker(blocked, blocker, f.actor).has_value());

	auto board = f.build_board();

	const auto card = find_card_for(board.get(), blocked);
	REQUIRE(card != nullptr);
	REQUIRE(card->styleClass().toUTF8().find("is-blocked") != std::string::npos);

	const auto badge = find_descendant_with_class(card, "card-blocked");
	REQUIRE(badge != nullptr);
	REQUIRE(text_of(badge).find("Blocked by 1") != std::string::npos);
}

TEST_CASE("two blockers say two", "[board_view]")
{
	board_fixture f;
	const auto blocked = f.store.create_task(minimal_task("Wire the intake"), f.actor);
	const auto one     = f.store.create_task(minimal_task("Print the bracket"), f.actor);
	const auto two     = f.store.create_task(minimal_task("Order the belts"), f.actor);
	REQUIRE(f.store.add_blocker(blocked, one, f.actor).has_value());
	REQUIRE(f.store.add_blocker(blocked, two, f.actor).has_value());

	auto board = f.build_board();
	REQUIRE(text_of(find_descendant_with_class(find_card_for(board.get(), blocked), "card-blocked"))
	          .find("Blocked by 2") != std::string::npos);
}

TEST_CASE("a card with no live blocker carries neither", "[board_view]")
{
	board_fixture f;
	const auto blocked = f.store.create_task(minimal_task("Wire the intake"), f.actor);
	const auto blocker = f.store.create_task(minimal_task("Print the bracket"), f.actor);
	REQUIRE(f.store.add_blocker(blocked, blocker, f.actor).has_value());

	const auto now = f.store.find_task(blocker);
	REQUIRE(now.has_value());
	REQUIRE(f.store.move_task(blocker, tasks::status::done, 0, now->version, f.actor).has_value());

	auto board = f.build_board();
	const auto card = find_card_for(board.get(), blocked);
	REQUIRE(card->styleClass().toUTF8().find("is-blocked") == std::string::npos);
	REQUIRE(find_descendant_with_class(card, "card-blocked") == nullptr);
}
```

`find_card_for`, `find_descendant_with_class` and `text_of` may not exist in this file. If they
do not, write them at the top of the file as small helpers over `Wt::WWidget::children()` —
`test_board_view.cpp` already walks the tree for the move menu, so follow whatever it does there
rather than introducing a second traversal style.

- [ ] **Step 2: Run to verify they fail**

```bash
cmake --build build -j$(nproc) --target test_board_view && ./build/tests/test_board_view "[board_view]"
```

Expected: FAIL — no `is-blocked` class, no `.card-blocked` widget.

- [ ] **Step 3: Hold the map on the widget**

In `src/tasks/board_view.hpp`, private members:

```cpp
		// Refreshed once per rebuild(), never per card: live_blockers() is
		// two queries for the whole board, and asking it per card would be
		// two hundred.
		std::map<long long, std::vector<long long>> m_live_blockers;
```

Add `#include <map>` and `#include <vector>` if absent.

- [ ] **Step 4: Fill it and render the badge**

In `src/tasks/board_view.cpp`, in `rebuild()`, after the `m_rendered` loop and before the types
loop:

```cpp
		m_live_blockers = m_db.live_blockers();
```

In the anonymous namespace at the top of the file, beside `default_card_type_color`:

```cpp
		// A literal, and the ONLY XHTML-formatted text this widget produces.
		// Safe precisely because it is a compile-time constant with nothing
		// interpolated into it — the moment a person-typed value has to
		// reach an icon, this stops being safe and the icon has to become
		// something else.
		//
		// aria-hidden because the badge's own text already says "Blocked by
		// N"; announcing the glyph as well would say it twice. That text is
		// the accessible signal, exactly as .card-type's NAME is and its
		// colour is not — see _tasks.scss.
		constexpr std::string_view blocked_icon_svg =
		  R"(<svg class="card-blocked-icon" viewBox="0 0 16 16" width="14" height="14" )"
		  R"(aria-hidden="true" focusable="false"><circle cx="8" cy="8" r="6.5" fill="none" )"
		  R"(stroke="currentColor" stroke-width="2"/><line x1="3.6" y1="12.4" x2="12.4" y2="3.6" )"
		  R"(stroke="currentColor" stroke-width="2"/></svg>)";
```

In `build_card`, immediately after the `card-type` block and before the `move_cards` guard:

```cpp
		if(const auto blockers = m_live_blockers.find(task.id); blockers != m_live_blockers.end())
		{
			item->addStyleClass("is-blocked");

			auto* const badge = item->addNew<Wt::WContainerWidget>();
			badge->setInline(false);
			badge->setStyleClass("card-blocked");

			auto* const icon = badge->addNew<Wt::WText>();
			icon->setTextFormat(Wt::TextFormat::XHTML);
			icon->setText(std::string{blocked_icon_svg});

			// The words, and they are what a screen reader gets. Plain
			// before setText, as everywhere else on this board — though
			// nothing here is person-typed, the ordering rule is not
			// conditional on that.
			auto* const words = badge->addNew<Wt::WText>();
			words->setTextFormat(Wt::TextFormat::Plain);
			words->setText("Blocked by " + std::to_string(blockers->second.size()));
		}
```

Add `#include <Wt/WText.h>` and `#include <Wt/WContainerWidget.h>` if absent.

- [ ] **Step 5: Style it**

In `resources/scss/_tasks.scss`, after the `.card-type` block:

```scss
// The WORDS are the accessible signal; the icon is aria-hidden and this
// colour reinforces text that already says "Blocked by N" — the same
// division .card-type states above, where the type NAME carries the meaning
// and --card-type-color only echoes it.
//
// $pair-warning, not a new pair: _variables.scss already describes
// $warning-ink/$warning-tint as reinforcement-only (the draft banner), which
// is exactly this role, and reusing it keeps the contrast gate's inventory
// unchanged.
.card-blocked {
  display: flex;
  align-items: center;
  gap: v.$space-xs;
  margin-top: v.$space-xs;
  padding: v.$space-xs v.$space-sm;
  border-radius: 4px;
  background: v.$bg-warning;
  color: v.$text-warning;
  font-size: 0.875rem;
  font-weight: 600;
}

.card-blocked-icon {
  flex: none;
}

// A thicker, warning-toned border in place of the 1px pale purple. Never the
// only signal — the badge above says it in words — and never a background
// change, which would put every other colour on the card into a pair nobody
// measured.
.board-card.is-blocked {
  border: 2px solid v.$warning-ink;
}
```

- [ ] **Step 6: Run to verify they pass**

```bash
cmake --build build -j$(nproc) && ctest --test-dir build
```

Expected: PASS, including the compiled-CSS contrast gate — which should be unchanged, since no
new pair was declared.

- [ ] **Step 7: Validate the tests**

Delete the `if(const auto blockers = ...)` block from `build_card`, rebuild, confirm the three
new cases fail. Restore, then `touch src/tasks/board_view.cpp` before rebuilding.

- [ ] **Step 8: Commit**

```bash
git add src/tasks/board_view.hpp src/tasks/board_view.cpp resources/scss/_tasks.scss \
        tests/test_board_view.cpp
git commit -m "feat(tasks): a blocked card says so in words, and echoes it in colour

'Blocked by N' is the accessible signal; the icon is aria-hidden and the
border only reinforces it -- the division .card-type already states, where
the type NAME carries the meaning and its colour does not.

The icon is the only XHTML-formatted text this widget produces, and it is
safe precisely because it is a compile-time literal with nothing
interpolated. That is written at the constant, because the next person to
want a dynamic icon needs to know it stops being safe there.

Reuses \$pair-warning rather than declaring a colour pair: variables.scss
already describes it as reinforcement-only for the draft banner, which is
this role exactly, so the contrast gate's inventory is unchanged.

live_blockers() is called once per rebuild, not once per card."
```

---

### Task 7: The editor's Blocked-by fieldset

**Files:**
- Modify: `src/tasks/task_editor.hpp`, `src/tasks/task_editor.cpp`
- Modify: `resources/scss/_tasks.scss`
- Create: `tests/test_blockers_section.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `blockers_of`, `add_blocker`, `remove_blocker`, the four `task_error` values, and
  `permissions::edit_details`.
- Produces: DOM ids `blocker-add` (the `WComboBox`) and `blocker-add-submit` (the button); style
  classes `task-editor-blockers`, `task-editor-blocker`, `task-editor-blocker-satisfied`; each
  Remove button object-named `task-editor-blocker-remove-<id>`.

- [ ] **Step 1: Write the failing tests**

Create `tests/test_blockers_section.cpp`. Model the fixture on `tests/test_task_editor.cpp` —
read it and reuse its construction of a `task_editor` under `Wt::Test::WTestEnvironment`,
including the `auth::user_db&` it takes. The cases:

```cpp
TEST_CASE("the fieldset lists every link, satisfied ones included", "[blockers_section]")
// add two blockers, finish one, open the editor on the blocked task:
//   two rows; the finished one carries "task-editor-blocker-satisfied";
//   both titles appear as text.

TEST_CASE("the picker offers neither this task nor an existing blocker", "[blockers_section]")
// three tasks, one already linked: the combo box holds exactly the third.

TEST_CASE("the picker offers neither a Done task nor an archived one", "[blockers_section]")
// finish one candidate and archive another: the combo box holds neither.

TEST_CASE("adding a blocker through the control writes the link", "[blockers_section]")
// select the candidate, click blocker-add-submit, then assert
//   store.blockers_of(task).size() == 1 AND the fieldset rebuilt with a row.

TEST_CASE("a cycle refusal reaches the live region and writes nothing", "[blockers_section]")
// a already blocks b; open the editor on b and try to add a.
//   the live region text contains "block each other";
//   store.blockers_of(b) stays empty.

TEST_CASE("removing a blocker through the control clears the link", "[blockers_section]")
// click task-editor-blocker-remove-<id>; blockers_of() empties.

TEST_CASE("an archived task's controls are all disabled", "[blockers_section]")
// archive the task, open the editor: the combo box, the Add button and every
// Remove button report isEnabled() == false.

TEST_CASE("a member without edit_details gets no controls", "[blockers_section]")
// build the editor with permissions.edit_details = false: rows still render
// (the list is information), but no Add control and no Remove buttons exist.
```

Add the CMake target, mirroring `test_task_editor`'s source list exactly — read it, because it
links `auth/user_db.cpp`, `auth/password_rules.cpp` and OpenSSL for reasons its comment gives:

```cmake
# test_blockers_section — the task editor's Blocked-by fieldset: what it lists,
# what the picker offers, and which controls the archive freeze and
# edit_details each take away. Separate from test_task_editor, which is already
# the largest widget test here and covers a different form.
```

- [ ] **Step 2: Run to verify they fail**

```bash
cmake -S . -B build && cmake --build build -j$(nproc) --target test_blockers_section && \
  ./build/tests/test_blockers_section
```

Expected: FAIL — the fieldset does not exist.

- [ ] **Step 3: Declare the section**

In `src/tasks/task_editor.hpp`, private:

```cpp
		// The Blocked-by fieldset. Rebuilt in place after every add and
		// remove — those write immediately rather than waiting for Save, so
		// the list on screen must follow them, not the loaded snapshot.
		void build_blockers(Wt::WContainerWidget* parent, const task_entry& loaded);
		void rebuild_blockers();
		void perform_add_blocker();
		void perform_remove_blocker(long long blocker_id);

		Wt::WContainerWidget* m_blockers_section{nullptr};
		Wt::WComboBox*        m_blocker_picker{nullptr};
		// Parallel to the picker's rows: a combo box carries indices, and the
		// id has to come from somewhere. Cleared and refilled with it.
		std::vector<long long> m_blocker_candidates;
```

Add `#include <Wt/WComboBox.h>`.

- [ ] **Step 4: Implement**

In `src/tasks/task_editor.cpp`, call `build_blockers(parent, loaded)` immediately after the
`build_assignees(parent, loaded)` call, and implement:

```cpp
	void task_editor::build_blockers(Wt::WContainerWidget* parent, const task_entry& loaded)
	{
		auto* const fieldset = parent->addNew<Wt::WContainerWidget>();
		fieldset->setHtmlTagName("fieldset");
		fieldset->setStyleClass("task-editor-blockers");
		m_blockers_section = fieldset;

		auto* const legend = fieldset->addNew<Wt::WText>();
		legend->setHtmlTagName("legend");
		legend->setTextFormat(Wt::TextFormat::Plain);
		legend->setText("Blocked by");

		rebuild_blockers();
	}

	void task_editor::rebuild_blockers()
	{
		// Everything but the legend, which is the first child and must
		// survive: a fieldset that loses its legend loses the accessible
		// name for every control inside it.
		while(m_blockers_section->count() > 1)
		{
			m_blockers_section->removeWidget(m_blockers_section->widget(1));
		}
		m_blocker_picker = nullptr;
		m_blocker_candidates.clear();

		const auto listed = m_db.blockers_of(m_task_id);
		if(listed.empty())
		{
			auto* const none = m_blockers_section->addNew<Wt::WText>();
			none->setInline(false);
			none->setTextFormat(Wt::TextFormat::Plain);
			none->setText("Nothing is blocking this task.");
		}

		for(const auto& blocker: listed)
		{
			auto* const row = m_blockers_section->addNew<Wt::WContainerWidget>();
			row->setStyleClass(blocker.satisfied()
			                     ? "task-editor-blocker task-editor-blocker-satisfied"
			                     : "task-editor-blocker");

			// A link, so a blocker can be opened. Plain before setText: a
			// task title is person-typed, and WAnchor defaults to XHTML.
			auto* const title = row->addNew<Wt::WAnchor>(
			  Wt::WLink(Wt::LinkType::InternalPath, "/tasks/" + std::to_string(blocker.id)));
			title->setTextFormat(Wt::TextFormat::Plain);
			title->setText(Wt::WString::fromUTF8(blocker.title));

			// The state IN WORDS beside it. A satisfied blocker is shown
			// marked rather than hidden, and "marked" cannot mean a class
			// alone -- nothing announces a class.
			auto* const state = row->addNew<Wt::WText>();
			state->setTextFormat(Wt::TextFormat::Plain);
			state->setText(blocker.is_archived ? "Archived"
			                                   : std::string{status_label(blocker.task_status)});

			if(m_loaded_archived || !m_permissions.edit_details)
			{
				continue;
			}

			auto* const remove = row->addNew<Wt::WPushButton>("Remove");
			remove->setObjectName("task-editor-blocker-remove-" + std::to_string(blocker.id));
			// WHICH blocker. "Remove" repeated down the list is a set of
			// identical controls to anyone navigating by control -- the rule
			// board_view's card-move button already follows.
			remove->setAttributeValue("aria-label",
			                          Wt::WString::fromUTF8("Remove blocker " + blocker.title));
			const auto blocker_id = blocker.id;
			remove->clicked().connect([this, blocker_id] { perform_remove_blocker(blocker_id); });
		}

		if(m_loaded_archived || !m_permissions.edit_details)
		{
			return;
		}

		auto* const add_row = m_blockers_section->addNew<Wt::WContainerWidget>();
		add_row->setStyleClass("task-editor-blocker-add");

		auto picker = std::make_unique<Wt::WComboBox>();
		picker->setId("blocker-add");
		m_blocker_picker = add_row->addWidget(std::move(picker));

		auto* const picker_label = add_row->addNew<Wt::WLabel>();
		picker_label->setTextFormat(Wt::TextFormat::Plain);
		picker_label->setText("Add a blocker");
		picker_label->setBuddy(m_blocker_picker);

		std::set<long long> already;
		for(const auto& blocker: listed)
		{
			already.insert(blocker.id);
		}

		for(const auto& candidate: m_db.list_tasks(/*include_archived=*/false))
		{
			// Never this task (blocker_self), never an existing link
			// (blocker_exists), never one already finished
			// (blocker_satisfied). Every refusal add_blocker can give for a
			// reason visible from here is a candidate this picker does not
			// offer -- what is left is the cycle, which needs the graph.
			if(candidate.id == m_task_id || already.count(candidate.id) != 0 ||
			   candidate.task_status == status::done)
			{
				continue;
			}
			m_blocker_candidates.push_back(candidate.id);
			m_blocker_picker->addItem(Wt::WString::fromUTF8(candidate.title));
		}

		auto* const submit = add_row->addNew<Wt::WPushButton>("Add blocker");
		submit->setId("blocker-add-submit");
		submit->setStyleClass("button");
		submit->clicked().connect(this, &task_editor::perform_add_blocker);

		if(m_blocker_candidates.empty())
		{
			m_blocker_picker->setEnabled(false);
			submit->setEnabled(false);
		}
	}

	void task_editor::perform_add_blocker()
	{
		const int index = m_blocker_picker->currentIndex();
		if(index < 0 || static_cast<std::size_t>(index) >= m_blocker_candidates.size())
		{
			return;
		}
		const long long blocker_id = m_blocker_candidates[static_cast<std::size_t>(index)];

		const auto added = m_db.add_blocker(m_task_id, blocker_id, m_viewer_id);
		if(!added.has_value())
		{
			// One sentence per refusal, naming the mistake. A cycle in
			// particular has to be explained: "refused" alone leaves someone
			// clicking the same option again.
			switch(added.error())
			{
			case task_error::blocker_cycle:
				announce("Adding this would make the two tasks block each other.");
				break;
			case task_error::blocker_exists:
				announce("That task is already listed as a blocker.");
				break;
			case task_error::blocker_satisfied:
				announce("That task is already finished, so it cannot block anything.");
				break;
			case task_error::archived:
				announce("This task is archived, so its blockers cannot be changed.");
				break;
			default:
				announce("That blocker could not be added.");
				break;
			}
			rebuild_blockers();
			return;
		}

		announce("Blocker added.");
		rebuild_blockers();
	}

	void task_editor::perform_remove_blocker(long long blocker_id)
	{
		const auto removed = m_db.remove_blocker(m_task_id, blocker_id, m_viewer_id);
		announce(removed.has_value() ? "Blocker removed." : "That blocker could not be removed.");
		rebuild_blockers();
	}
```

`announce` stands for whatever this widget already calls to write its live region — read
`task_editor.cpp` and use the existing name and mechanism rather than adding a second one. Same
for `m_viewer_id`, `m_task_id`, `m_permissions` and `m_loaded_archived`: all four already exist
on this class under some name; match them.

Add `#include <set>` and `#include <Wt/WLabel.h>` if absent.

- [ ] **Step 5: Style it**

In `resources/scss/_tasks.scss`, after the editor's assignee styles:

```scss
.task-editor-blockers {
  margin-top: v.$space-md;
  padding: v.$space-sm v.$space-md;
  border: 1px solid v.$purple-pale;
  border-radius: 4px;
}

.task-editor-blocker {
  display: flex;
  align-items: baseline;
  gap: v.$space-sm;
  margin-top: v.$space-xs;
}

// Struck through AND labelled: the row already carries its state as text
// beside the title, because a line through a title is invisible to a screen
// reader and to anyone who cannot see the line.
.task-editor-blocker-satisfied .card-title,
.task-editor-blocker-satisfied a {
  text-decoration: line-through;
  color: v.$text-muted;
}

.task-editor-blocker-add {
  display: flex;
  align-items: center;
  gap: v.$space-sm;
  margin-top: v.$space-sm;
}
```

- [ ] **Step 6: Run to verify they pass**

```bash
cmake --build build -j$(nproc) && ctest --test-dir build
```

Expected: PASS.

- [ ] **Step 7: Validate the tests**

Delete the `build_blockers(parent, loaded)` call, rebuild, confirm every case in
`test_blockers_section` fails. Restore, `touch src/tasks/task_editor.cpp`, rebuild.

- [ ] **Step 8: Commit**

```bash
git add src/tasks/task_editor.hpp src/tasks/task_editor.cpp resources/scss/_tasks.scss \
        tests/test_blockers_section.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): a Blocked-by fieldset on the task editor

Add and Remove write immediately rather than waiting for Save, so the
list rebuilds from the database rather than the loaded snapshot -- the
attachment precedent, and the reason a graph is not in update_fields.

The picker withholds every candidate whose refusal is visible from here:
this task, an existing link, and anything already finished. What is left
is the cycle, which needs the graph -- so that one refusal is explained
in a sentence instead, because 'refused' alone leaves someone clicking
the same option again.

A satisfied blocker is shown struck through AND labelled in words. The
line through a title is invisible to a screen reader, so it cannot be
the only thing saying 'this one is done'."
```

---

### Task 8: End-to-end flow and the three accessibility states

**Files:**
- Modify: `e2e/specs/tasks.spec.ts`
- Modify: `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: the DOM ids and classes from Tasks 6 and 7 — `#blocker-add`,
  `#blocker-add-submit`, `.card-blocked`, `.board-card.is-blocked`, `.task-editor-blockers`.
- Produces: nothing other code reads.

- [ ] **Step 1: Write the e2e flow**

In `e2e/specs/tasks.spec.ts`, following the file's existing conventions for creating tasks and
signing in:

```ts
test('a blocker marks the card, and clearing it unmarks it', async ({ page }) => {
  // Two tasks, then link them through the editor.
  const blocked = await createTask(page, 'E2E blocked task');
  const blocker = await createTask(page, 'E2E blocking task');

  await gotoSettled(page, `/tasks/${blocked}`);
  await page.selectOption('#blocker-add', { label: 'E2E blocking task' });
  await page.click('#blocker-add-submit');
  await expect(page.locator('.task-editor-blockers')).toContainText('E2E blocking task');

  // The board now marks it.
  await gotoSettled(page, '/tasks');
  const card = page.locator('.board-card', { hasText: 'E2E blocked task' });
  await expect(card).toHaveClass(/is-blocked/);
  await expect(card.locator('.card-blocked')).toContainText('Blocked by 1');

  // Finishing the blocker clears the mark.
  await gotoSettled(page, `/tasks/${blocker}`);
  await moveTaskToDone(page, blocker);

  await gotoSettled(page, '/tasks');
  await expect(page.locator('.board-card', { hasText: 'E2E blocked task' }))
    .not.toHaveClass(/is-blocked/);
});

test('a cycle is refused with an explanation', async ({ page }) => {
  const first = await createTask(page, 'E2E cycle first');
  const second = await createTask(page, 'E2E cycle second');

  await gotoSettled(page, `/tasks/${first}`);
  await page.selectOption('#blocker-add', { label: 'E2E cycle second' });
  await page.click('#blocker-add-submit');

  await gotoSettled(page, `/tasks/${second}`);
  await page.selectOption('#blocker-add', { label: 'E2E cycle first' });
  await page.click('#blocker-add-submit');

  await expect(page.locator('[role="status"]')).toContainText('block each other');
  await expect(page.locator('.task-editor-blockers')).not.toContainText('E2E cycle first');
});
```

`createTask`, `gotoSettled` and `moveTaskToDone` stand for whatever this file already uses — read
it and match. If there is no `moveTaskToDone`, drive the card's Move menu the way the existing
move test does.

- [ ] **Step 2: Add the three a11y states**

In `e2e/specs/a11y-states.spec.ts`, append to the `states` array:

```ts
  {
    // The board's blocked badge. Not covered by the route sweep over /tasks:
    // a card only carries it while a link exists AND its blocker is
    // unfinished, and no fixture on any swept route has ever been in that
    // state. The badge is a flex row of an aria-hidden <svg> and its own
    // text, which is a shape nothing else on the board has.
    name: 'the task board with a blocked card',
    session: 'coach',
    reach: async (page) => {
      const blocked = await fixtureTaskPath(page);
      await gotoSettled(page, blocked);
      await page.selectOption('#blocker-add', { index: 0 });
      await page.click('#blocker-add-submit');
      await gotoSettled(page, '/tasks');
      await expect(page.locator('.board-card.is-blocked').first()).toBeVisible();
    },
    present: [
      '.board-card.is-blocked',
      '.board-card.is-blocked .card-blocked',
      '.card-blocked svg[aria-hidden="true"]',
    ],
  },
  {
    // The editor's Blocked-by fieldset, populated. The route sweep loads
    // /tasks/<id>, but the fieldset holds no rows and no Remove buttons until
    // a link exists — and a <fieldset> whose <legend> names a set of
    // per-row controls is exactly the association a scan of the empty state
    // cannot check.
    name: 'the task editor with a populated Blocked-by fieldset',
    session: 'coach',
    reach: async (page) => {
      await gotoSettled(page, await fixtureTaskPath(page));
      await page.selectOption('#blocker-add', { index: 0 });
      await page.click('#blocker-add-submit');
      await expect(page.locator('.task-editor-blocker').first()).toBeVisible();
    },
    present: [
      '.task-editor-blockers legend',
      '.task-editor-blocker',
      '.task-editor-blocker button[aria-label^="Remove blocker "]',
      '#blocker-add',
      'label[for="blocker-add"]',
      '#blocker-add-submit',
    ],
  },
  {
    // The cycle refusal. Reachable only by clicking Add on a link that would
    // close a loop, so nothing before this scanned the fieldset while it was
    // reporting an error at all.
    name: 'the Blocked-by fieldset showing a cycle refusal',
    session: 'coach',
    reach: async (page) => {
      const first = await fixtureTaskPath(page);
      await gotoSettled(page, first);
      await page.selectOption('#blocker-add', { index: 0 });
      const chosen = await page.locator('#blocker-add option').first().textContent();
      await page.click('#blocker-add-submit');
      await expect(page.locator('.task-editor-blocker').first()).toBeVisible();

      // Now the other way round, which must be refused.
      await page.click(`.task-editor-blocker a:has-text("${chosen}")`);
      await expect(page.locator('.task-editor-blockers')).toBeVisible();
      await page.selectOption('#blocker-add', { label: 'Fixture task' });
      await page.click('#blocker-add-submit');
      await expect(page.locator('[role="status"]')).toContainText('block each other');
    },
    present: ['[role="status"]', '.task-editor-blockers'],
  },
```

`fixtureTaskPath` is this file's existing helper; the `'Fixture task'` label in the third state
must be replaced with whatever title that helper's task actually has — read it and use the real
string rather than guessing.

- [ ] **Step 3: Run the e2e suite**

```bash
cd e2e && npm test
```

Expected: PASS, including both axe sweeps with zero exclusions. A `region` violation on the
skip-link means a state was reached by clicking an internal-path link instead of `gotoSettled` —
the false positive `a11y-states.spec.ts` already documents for the editor state.

- [ ] **Step 4: Commit**

```bash
git add e2e/specs/tasks.spec.ts e2e/specs/a11y-states.spec.ts
git commit -m "test(e2e): the blocking flow, and three states the route sweep cannot see

Each of the three exists only after an action: a card carries the badge
only while a link exists and its blocker is unfinished, the fieldset holds
no rows until something is linked, and the cycle refusal needs a click on
a link that would close a loop. Scanning /tasks and /tasks/<id> reaches
none of them, which is the reasoning that has already missed five
controls on this branch."
```

---

### Task 9: Documentation

**Files:**
- Modify: `CLAUDE.md`, `docs/known-issues.md`, `README.md`
- Modify: `docs/superpowers/specs/2026-08-26-task-blocking-design.md` (status line)

**Interfaces:** none.

- [ ] **Step 1: Update `CLAUDE.md`**

- In the read-before-changing list, add the spec:
  `docs/superpowers/specs/2026-08-26-task-blocking-design.md` — sub-project 8, task blocking, and
  why blocked-ness is derived rather than stored.
- In the sub-project status paragraph, record sub-project 8 as complete and merged.
- In the **"Two domains carry real migrations"** hazard, change "the `tasks` one is at version 3"
  to **version 4**, and add version 4 (`task_blocker`) to the list alongside 2 and 3, noting that
  its guard is on `sqlite_master` rather than `pragma_table_info` because it creates a table
  rather than adding a column.
- In the **"Tier-1 content seeds only once"** hazard, add blocker links to the list of things
  `northtown.db` holds that are not reproducible from `content/*.json`.

- [ ] **Step 2: Update `docs/known-issues.md`**

Add a **Blocking** section with these four entries, written in the file's established voice —
what the limit is, and why it was accepted rather than fixed:

1. **A timeline row cannot link to the blocker it names.** The field change carries a title
   snapshot, not an id, because every other field change in this schema is a text snapshot;
   a renamed blocker therefore reads under its old name in history, which is the same
   trade every other field change makes.
2. **There is no reverse view.** Nothing shows what a task blocks. The data is there
   (`dependents_of_locked`); no screen asks for it.
3. **The cycle walk is unbounded.** Depth-first over the whole link graph on every add. Fine at
   this board's size; a depth cap would refuse legitimate links, and memoisation would be code
   with no test pressure behind it.
4. **Archiving or moving a task can now notify people about tasks the actor never opened**, and
   the fan-out is bounded only by how many tasks it blocks. The first write here with that
   property.

- [ ] **Step 3: Update `README.md`**

In the task-board section, add how to add and remove a blocker: open `/tasks/<id>`, choose from
**Add a blocker**, and press **Add blocker**; Remove clears one. Note that blocking is advisory —
a blocked task can still be moved and worked on — and that the badge clears on its own when every
blocker is finished or archived.

- [ ] **Step 4: Mark the spec implemented**

Change the spec's `**Status:**` line to record it as implemented and merged, with the date,
matching how `2026-08-26-task-attachment-review-design.md` words its own.

- [ ] **Step 5: Full verification before claiming done**

```bash
cmake --build build -j$(nproc) && ctest --test-dir build && (cd e2e && npm test)
```

Expected: both suites PASS. Paste the actual summary lines into the commit or the report — do not
claim a pass without the output in front of you.

- [ ] **Step 6: Commit**

```bash
git add CLAUDE.md docs/known-issues.md README.md \
        docs/superpowers/specs/2026-08-26-task-blocking-design.md
git commit -m "docs: sub-project 8's four limits, and tasks at schema version 4

The four are all deliberate: a timeline row that names a blocker cannot
link to it (title snapshots, like every other field change), no reverse
'what does this block' view, an unbounded cycle walk, and the fan-out
where archiving one task notifies the watchers of everything it blocked.

The migration hazard now names version 4 and says why its guard is on
sqlite_master rather than pragma_table_info: it creates a table rather
than adding a column, so version 2's generated SQL cannot already have
produced it."
```

---

## Self-Review

**Spec coverage.** Every section maps to a task: the join table and migration → Task 1; derived
reads → Task 2; the four refusals, the cycle walk and the transition helper → Task 3; the
`move_task` / `set_archived_flag` call sites → Task 4; the label maps and the notification
assertion → Task 5; the badge, `$pair-warning` and the border → Task 6; the fieldset, the picker's
exclusions and the refusal copy → Task 7; the e2e flow and the three mandated a11y states → Task
8; `CLAUDE.md`, `known-issues.md` and `README.md` → Task 9. The spec's "deliberately out of scope"
reverse view is recorded in Task 9's known-issues entry rather than built, as the spec says.

**Type consistency.** `blocker_entry` is defined once (Task 2) and used with the same member names
in Tasks 6 and 7. `add_blocker` / `remove_blocker` keep the argument order
`(blocked_id, blocker_id, actor_id)` in the declaration, both implementations, and all three test
files. `live_blockers()` returns the same `std::map<long long, std::vector<long long>>` in Tasks
2 and 6. The four event-type strings and the single field name `"blocker"` are written identically
in Tasks 3, 4 and 5.

**Known soft spots, flagged rather than papered over.** Three tasks tell the implementer to read an
existing file and match a helper whose exact name this plan does not pin: the Part-A stamping
helper in `test_task_migration.cpp` (Task 1), the widget-tree helpers in `test_board_view.cpp`
(Task 6), and `task_editor`'s live-region call plus its four member names (Task 7). That is
deliberate — inventing a second helper beside an existing one is a worse outcome than looking the
name up — but each is a place where the implementer must read before writing.
