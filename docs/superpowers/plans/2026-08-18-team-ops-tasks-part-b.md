# Team Ops: Task Tracking, Part B — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship the task board's collaboration layer — comments, watching, mentions, in-app
notifications and attachments — on top of a write path whose two known defects are closed
first.

**Architecture:** Seven new tables join the `tasks` migrator domain through the first real
migration this codebase has ever written, and are served by `task_db`'s existing class from a
second translation unit on the same connection. Notifications are *derived* at query time from
`task_event` and `task_comment` against a per-task read watermark, so no notification rows
exist to drift from the history they report. Relevance is an explicit `task_watch` row
carrying `is_watching` as a stored boolean, because an opt-out needs somewhere to live.

**Tech Stack:** C++23, Wt 4.13.1 (`Wt::Dbo`, widgets, `WResource`), SQLite via
`db::immediate_sqlite3`, libcmark (through `content::markdown_to_html`), Catch2 +
`Wt::Test::WTestEnvironment`, Playwright + axe-core, SCSS.

**Spec:** `docs/superpowers/specs/2026-08-17-team-ops-tasks-design.md` — read the **Part B
amendment** section in full before starting. Where it disagrees with the original text, it
wins.

## Global Constraints

Copied from the spec. Every task's requirements implicitly include this section.

- **WCAG 2.0 AA, axe-core with zero exclusions.** An `<img>` with no `alt` attribute fails
  `image-alt` outright; see Task 15 for the rule that keeps attachments both optional-alt and
  compliant.
- **No custom JavaScript.** Every screen is a server-rendered Wt widget. Disclosures are the
  board's move-menu pattern (`aria-expanded`, Escape closes, focus returns), never a popup.
- **Person-identifying text is tier 2.** Audit and event rows are keyed by `actor_id` only,
  never by name. `content/*.json` learns nothing about tasks.
- **Mutation by identity, never by index.** Every write takes an id.
- **Actor authority and permissions are re-derived from the database at write time**, never
  taken from a render-time value or from `session_data`.
- **No write silently discards another.** Version-checked writes return
  `std::expected<…, task_error>` with `task_error::stale`; the caller shows the truth.
- **One connection.** Every tasks table is reached through `task_db`'s own `Wt::Dbo::Session`.
  A second session on the same file cannot promote SHARED→RESERVED while the first holds it,
  and SQLite refuses immediately rather than waiting out the busy timeout. Never introduce a
  second db class for these tables.
- **Read-then-write guards take `BEGIN IMMEDIATE`** through `db::immediate_sqlite3`, and
  refuse with `task_error::nested_transaction` if a transaction is already open.
- **`WText::setTextFormat(Plain)` BEFORE `setText()`**, always. The reverse order escapes
  nothing and silently drops flagged content from the stored text. This shipped four times.
- **Never rebind `row.modify()`'s return value to a named local.** Its mutator marks the row
  dirty in its destructor; a named local outliving `commit()` re-runs the UPDATE on the next
  query. Use the temporary form `row.modify()->field = …`.
- **Every test is mutation-checked**: delete the code it covers, confirm it fails, restore.
  **`touch` the source before rebuilding** — a restored file with an older mtime makes `make`
  skip the rebuild, producing false "KILLED" and false "survived" readings alike.
- **Build:** `cmake --build build -j$(nproc)` · **Unit:** `ctest --test-dir build` ·
  **e2e:** `cd e2e && npm test`
- **Dev run needs its docroot allow-list:**
  `--docroot "build/resources;/css,/js,/fonts,/wt-resources"`

## File Structure

**Created**

| File | Responsibility |
|---|---|
| `src/tasks/task_db_collab.cpp` | Part B's table operations, on `task_db`'s own session. A second translation unit, deliberately **not** a second class |
| `src/tasks/mentions.hpp/.cpp` | `parse_mentions()` — the pure `@display name` parser, testable without a database |
| `src/tasks/comment_thread.hpp/.cpp` | The thread, its form, the "Mentioned:" line, the attachment list |
| `src/tasks/notifications_view.hpp/.cpp` | `/tasks/notifications` |
| `src/tasks/notification_badge.hpp/.cpp` | The header disclosure, built by `northtown_app` and injected into `site_shell` |
| `src/tasks/attachment_guard.hpp/.cpp` | The extension allow-list and the non-image acceptance rule |
| `src/tasks/attachment_resource.hpp/.cpp` | `/attachment/`, mirroring `media_resource`'s hardened headers |
| `tests/test_task_migration.cpp` | The Part A→Part B upgrade path, and schema equality with a fresh database |
| `tests/test_task_comments.cpp` | Comments, the soft delete, and version-checked comment edits |
| `tests/test_task_watch.cpp` | Watching, auto-watch preferences, sticky unwatch |
| `tests/test_mentions.cpp` | The parser, table-driven |
| `tests/test_task_notifications.cpp` | The derived query and the read watermark |
| `tests/test_attachment_guard.cpp` | The allow-list, the sniff, the size cap |
| `tests/test_comment_thread.cpp` | The thread widget, including the `<figure>`/`alt` rule |
| `tests/test_notification_badge.cpp` | The disclosure, and that a non-holder gets nothing |

**Modified**

| File | Change |
|---|---|
| `src/tasks/task.hpp` | Seven Dbo records and their entry structs |
| `src/tasks/task_db.hpp` | Part B's declarations; `comment_error`; the purge's new contract |
| `src/tasks/task_db.cpp` | Migration list; the two defect fixes; seven `mapClass` calls |
| `src/tasks/tasks_routes.hpp` | A fourth screen |
| `src/tasks/tasks_shell.cpp` | Route the notifications screen |
| `src/tasks/task_editor.{hpp,cpp}` | Mount the thread, the watch button, the attachment form |
| `src/widgets/site_shell.{hpp,cpp}` | Accept an injected header widget — no session knowledge |
| `src/widgets/members_section.cpp` | The preferences section |
| `src/northtown_app.cpp` | Build the badge; mount `/attachment/` |
| `src/paths.hpp` | `attachment_prefix`, and a tenth `claimed_prefixes` entry |
| `src/main.cpp` | Mount `attachment_resource` |
| `resources/scss/*` | Styles for the thread, the badge, the notifications screen |
| `tests/CMakeLists.txt` | Eight new test targets |
| `e2e/specs/tasks.spec.ts` | Fixtures and coverage for the new surfaces |
| `README.md`, `docs/known-issues.md`, `CLAUDE.md` | Documentation, incl. the CSP correction |

---

### Task 1: A no-op save writes nothing

`update_task` calls `row.modify()` on all five fields unconditionally, so saving a form with
no actual edits dirties the row and advances its version. `record_changes_locked` correctly
writes no `task_field_change` rows and no event — so the version moves with nothing to explain
it, and the *next* person's save is refused as `stale` with a conflict panel whose "What
changed" `<dl>` renders empty. Empty `<dl>` passes `structured-dlitems`, so no gate catches it.

Fix it at the source: when nothing differs, write nothing at all.

**Files:**
- Modify: `src/tasks/task_db.cpp:498-604` (`update_task`)
- Test: `tests/test_task_concurrency.cpp`

**Interfaces:**
- Consumes: `task_db::update_task(id, fields, expected_version, actor_id)`,
  `task_db::events_for(id)`, `task_db::find_task(id)` — all existing.
- Produces: no signature change. The behavioural contract gains: *a save in which every field
  compares equal performs no write, leaves `version()` untouched, and returns the current
  `task_entry`.*

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_task_concurrency.cpp`:

```cpp
TEST_CASE("a no-op save writes nothing and does not move the version", "[concurrency]")
{
	temp_db      file{"tasks-noop-save"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	const auto loaded = db.find_task(id);
	REQUIRE(loaded.has_value());

	// Exactly what the editor round-trips back when nobody typed anything.
	tasks::update_fields same;
	same.title        = loaded->title;
	same.description  = loaded->description;
	same.type_id      = loaded->type_id;
	same.start_date   = loaded->start_date;
	same.end_date     = loaded->end_date;
	same.assignee_ids = loaded->assignee_ids;

	const auto saved = db.update_task(id, same, loaded->version, 7);
	REQUIRE(saved.has_value());

	SECTION("the version does not move")
	{
		CHECK(saved->version == loaded->version);
		CHECK(db.find_task(id)->version == loaded->version);
	}

	SECTION("no event is recorded")
	{
		// "created" and nothing else.
		const auto events = db.events_for(id);
		REQUIRE(events.size() == 1);
		CHECK(events.front().event_type == "created");
	}

	SECTION("someone else holding the same version is still able to save")
	{
		// THE POINT OF THE WHOLE FIX. Before it, this second save was
		// refused as stale by a first save that changed nothing.
		tasks::update_fields real = same;
		real.title = "Chassis mount v2";
		const auto other = db.update_task(id, real, loaded->version, 9);
		REQUIRE(other.has_value());
		CHECK(other->title == "Chassis mount v2");
	}
}

TEST_CASE("a real save still moves the version and records an event", "[concurrency]")
{
	// The other half. A test asserting only the no-op case passes just as
	// well against an implementation whose version never moves at all —
	// which would disable the entire concurrency guard silently.
	temp_db        file{"tasks-real-save"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Intake"), 7);
	const auto loaded = db.find_task(id);
	REQUIRE(loaded.has_value());

	tasks::update_fields changed;
	changed.title       = "Intake redesign";
	changed.description = loaded->description;
	changed.type_id     = loaded->type_id;
	changed.start_date  = loaded->start_date;
	changed.end_date    = loaded->end_date;

	const auto saved = db.update_task(id, changed, loaded->version, 7);
	REQUIRE(saved.has_value());
	CHECK(saved->version > loaded->version);

	const auto events = db.events_for(id);
	REQUIRE(events.size() == 2);
	CHECK(events.back().event_type == "edited");
	REQUIRE(events.back().changes.size() == 1);
	CHECK(events.back().changes.front().field_name == "title");

	// And the stale path still works, so the fix did not disarm the guard.
	CHECK_FALSE(db.update_task(id, changed, loaded->version, 7).has_value());
}
```

- [ ] **Step 2: Run them and watch the first one fail**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_concurrency "[concurrency]"
```

Expected: **"a no-op save…"** fails — `saved->version` is one greater than `loaded->version`,
and the third section's second save is refused as `stale`. **"a real save…"** should already
pass; if it does not, stop and find out why before changing anything.

- [ ] **Step 3: Return early when nothing differs**

In `src/tasks/task_db.cpp`, immediately after the `note(…)` calls that build `changes` and
**before** the first `row.modify()`, insert:

```cpp
		// Nothing differs: write NOTHING. Not the fields, not the assignee
		// rows, not an event — and so not the version either, because
		// row.modify() is what dirties the row and Wt::Dbo bumps the version
		// on committing a dirty row.
		//
		// This is not an optimisation. Before it, saving an untouched form
		// advanced the version with no field change and no event to explain
		// it, so the NEXT person's save was refused as stale and shown a
		// "What changed" list with nothing in it. An empty <dl> passes
		// axe's structured-dlitems, so no gate caught it.
		//
		// `changes` is already the complete answer to "did anything differ?"
		// — it covers all five fields plus the assignee set, which is every
		// field update_fields carries.
		if(changes.empty())
		{
			auto unchanged = entry_from_locked(row);
			t.commit();
			unchanged.version = row.version();
			return unchanged;
		}
```

Leave everything below it exactly as it is.

- [ ] **Step 4: Run the tests and confirm both pass**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_concurrency "[concurrency]"
```

Expected: PASS, all sections.

- [ ] **Step 5: Mutation-check the fix**

```bash
# Delete the guard's body so the early return never fires.
sed -i 's/if(changes.empty())/if(false)/' src/tasks/task_db.cpp
touch src/tasks/task_db.cpp          # REQUIRED — see Global Constraints
cmake --build build -j$(nproc) && ./build/tests/test_task_concurrency "[concurrency]"
```

Expected: **FAIL** on all three sections of the no-op test. Then restore:

```bash
git checkout src/tasks/task_db.cpp && touch src/tasks/task_db.cpp
cmake --build build -j$(nproc) && ./build/tests/test_task_concurrency "[concurrency]"
```

Expected: PASS again. **Re-apply the Step 3 edit** — `git checkout` discarded it. (Do Step 3,
then this check, in that order, and keep the edit in a scratch file if that is easier.)

- [ ] **Step 6: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: no regressions. `test_task_editor` in particular exercises the conflict panel.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task_db.cpp tests/test_task_concurrency.cpp
git commit -m "fix(tasks): a no-op save writes nothing and leaves the version alone

update_task called row.modify() on all five fields unconditionally, so
saving an untouched form dirtied the row and advanced its version with no
field change and no event to explain it. The next person's save was then
refused as stale and shown a 'What changed' list with nothing in it — an
empty <dl>, which passes axe's structured-dlitems, so no gate caught it.

The change set was already computed before the write; this returns early
when it is empty, writing no fields, no assignee rows and no event. The
third section of the new test is the one that matters: a second writer
holding the same version can still save, which was false before.

Deferred to Part B by Part A's known-issues note. Closed before any Part B
surface is built on this write path.

Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
```

---

### Task 2: The purge bumps versions and records an event

`purge_assignments_on` deletes `task_assignee` rows and never touches `task_record`. Two
consequences, and the plan must fix both:

1. An editor open across the removal still holds a **matching** version, so its next Save
   passes the version check, `assignee_change_permitted` waves the id through (it was in the
   loaded snapshot), and it **re-inserts the orphaned `task_assignee` row** for an account
   that no longer exists.
2. Nothing in the task's history says a removal happened.

This is not a permission bypass and not data loss — be precise about the blast radius when
writing the commit message. It is one orphaned row per affected task and a silent history.

**Files:**
- Modify: `src/tasks/task_db.cpp:412-427` (`purge_assignments_on`), and its declaration
  comment in `src/tasks/task_db.hpp`
- Test: `tests/test_task_people.cpp`

**Interfaces:**
- Consumes: `tasks::purge_assignments_on(Wt::Dbo::Session&, long long user_id)` — existing,
  installed into `auth::user_db` via
  `set_assignment_purge_hook(std::function<void(long long, Wt::Dbo::Session&)>)`.
- Produces: no signature change. New behavioural contract: *for every task the removed user
  was assigned to, the assignee row is deleted, `task.version` is incremented, and one
  `task_event` row of type `"assignee_purged"` with `actor_id = 0` is appended — all on the
  caller's session, inside the caller's transaction.*

**Why raw SQL, still.** `session` here is `auth::user_db`'s own session, which has never
called `mapClass<task_record>()` and has no idea the type exists. `Session::execute()` needs
no mapping. Do **not** reach for a `task_db` here: it would be a second connection to the one
file, and SQLite refuses the SHARED→RESERVED promotion immediately rather than waiting out the
busy timeout — a guaranteed deadlock, not a delay, which would throw and roll the whole
account removal back.

- [ ] **Step 1: Find out how Wt::Dbo spells a timestamp on this connection**

Raw SQL has to write `task_event.occurred_at` in exactly the text format Dbo reads back, or
`events_for()` returns an invalid `WDateTime` and the history is silently unreadable. Do not
guess — measure:

```bash
cat > /tmp/probe_dt.cpp <<'EOF'
#include <iostream>
#include "tasks/task_db.hpp"
int main()
{
	std::filesystem::remove("/tmp/probe.sqlite3");
	tasks::task_db db{"/tmp/probe.sqlite3"};
	tasks::create_fields f; f.title = "probe";
	db.create_task(f, 1);
	// Read the stored text exactly as SQLite holds it.
	std::system("sqlite3 /tmp/probe.sqlite3 \"select occurred_at from task_event\"");
}
EOF
g++ -std=c++23 -I src /tmp/probe_dt.cpp src/tasks/task_db.cpp src/db/*.cpp \
    -lwt -lwtdbo -lwtdbosqlite3 -o /tmp/probe_dt && /tmp/probe_dt
```

Record the output. Wt's SQLite3 backend defaults to `ISO8601AsText`, so expect something of
the shape `2026-08-18T14:03:21.000`. **Use whatever it actually prints** in Step 3, and note it
in a comment. Step 2's test is what holds you to it.

- [ ] **Step 2: Write the failing tests**

Append to `tests/test_task_people.cpp`:

```cpp
TEST_CASE("removing a user bumps every affected task's version", "[people][purge]")
{
	temp_db        file{"tasks-purge-version"};
	tasks::task_db db{file.path()};

	tasks::create_fields f = minimal_task("Chassis mount");
	f.assignee_ids         = {42};
	const auto id          = db.create_task(f, 7);

	const auto before = db.find_task(id);
	REQUIRE(before.has_value());
	REQUIRE(before->assignee_ids.size() == 1);

	// The hook runs on the CALLER's session, inside the caller's
	// transaction — reproduce that shape rather than calling the task_db
	// convenience method, because it is the shape production uses.
	{
		tasks::task_db::transaction_scope scope{db};
		tasks::purge_assignments_on(db.session_for_test(), 42);
		scope.commit();
	}

	const auto after = db.find_task(id);
	REQUIRE(after.has_value());

	SECTION("the assignment is gone")
	{
		CHECK(after->assignee_ids.empty());
	}

	SECTION("the version moved, so an open editor goes stale")
	{
		CHECK(after->version > before->version);

		// The actual defect, stated as behaviour: an editor loaded before
		// the removal must NOT be able to save and resurrect the assignment.
		tasks::update_fields resurrect;
		resurrect.title        = before->title;
		resurrect.description  = before->description;
		resurrect.type_id      = before->type_id;
		resurrect.start_date   = before->start_date;
		resurrect.end_date     = before->end_date;
		resurrect.assignee_ids = before->assignee_ids;   // still holds 42

		const auto refused = db.update_task(id, resurrect, before->version, 7);
		REQUIRE_FALSE(refused.has_value());
		CHECK(refused.error() == tasks::task_error::stale);
		CHECK(db.find_task(id)->assignee_ids.empty());
	}

	SECTION("the history says a removal happened")
	{
		const auto events = db.events_for(id);
		REQUIRE(events.size() == 2);
		CHECK(events.back().event_type == "assignee_purged");
		// actor_id 0 is "the system" — no person pressed this button on
		// this task; it fell out of an account removal elsewhere.
		CHECK(events.back().actor_id == 0);
		// If the raw-SQL timestamp format does not match what Dbo reads,
		// this is the assertion that catches it.
		CHECK(events.back().occurred_at.isValid());
	}
}

TEST_CASE("a task the removed user was not assigned to is untouched", "[people][purge]")
{
	// Without this, an implementation that bumps EVERY task's version
	// passes the test above for entirely the wrong reason.
	temp_db        file{"tasks-purge-scope"};
	tasks::task_db db{file.path()};

	tasks::create_fields mine = minimal_task("Assigned");
	mine.assignee_ids         = {42};
	const auto assigned_id    = db.create_task(mine, 7);
	const auto untouched_id   = db.create_task(minimal_task("Unrelated"), 7);

	const auto before = db.find_task(untouched_id);
	REQUIRE(before.has_value());

	{
		tasks::task_db::transaction_scope scope{db};
		tasks::purge_assignments_on(db.session_for_test(), 42);
		scope.commit();
	}

	CHECK(db.find_task(untouched_id)->version == before->version);
	CHECK(db.events_for(untouched_id).size() == 1);   // "created" only
	CHECK(db.find_task(assigned_id)->assignee_ids.empty());
}
```

This needs one accessor. Add to `src/tasks/task_db.hpp`, in the public section:

```cpp
		// The session this task_db owns. For tests that must reproduce the
		// removal hook's shape — the hook is handed auth::user_db's session,
		// and the whole correctness argument is that the purge runs on the
		// caller's connection rather than opening a second one. Nothing in
		// src/ calls this.
		Wt::Dbo::Session& session_for_test() { return m_dbo; }
```

- [ ] **Step 3: Run them and watch them fail**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_people "[purge]"
```

Expected: the version section fails (version unchanged, and the resurrect save **succeeds**,
which is the bug reproduced), and the history section fails with `events.size() == 1`.

- [ ] **Step 4: Rewrite `purge_assignments_on`**

Replace the body in `src/tasks/task_db.cpp`:

```cpp
	void purge_assignments_on(Wt::Dbo::Session& session, long long user_id)
	{
		// Raw SQL, not a mapped query: `session` is the CALLER's own session
		// (auth::user_db's m_dbo, reached through the removal hook), which
		// has never called mapClass<task_assignee_record>() and has no idea
		// the type exists. Session::execute() needs no mapping — it is SQL
		// text against whatever tables the connection's file actually has.
		// See this function's header comment, and
		// task_db::purge_assignments_for_user's, for why it must be this
		// session and not a second connection.

		// Which tasks are affected must be read BEFORE the delete, or there
		// is nothing left to name.
		const auto affected =
		  session.query<long long>("select task_id from task_assignee where user_id = ?")
		    .bind(user_id)
		    .resultList();
		const std::vector<long long> ids{affected.begin(), affected.end()};

		session.execute("delete from task_assignee where user_id = ?").bind(user_id);

		// Bump the version of every task that just lost an assignment, and
		// say so in its history.
		//
		// Without the bump, an editor opened before the removal still holds
		// a MATCHING version, so its next save passes the version check and
		// re-inserts the orphaned task_assignee row for an account that no
		// longer exists. The bump is what makes that editor go stale and
		// reload instead. This is a plain `version + 1` rather than a
		// row.modify(): Dbo is not mapped on this session, and the version
		// column is an ordinary integer column that Dbo compares on write.
		//
		// occurred_at is written as ISO8601 text because that is what Wt's
		// SQLite3 backend stores WDateTime as by default, and events_for()
		// parses it straight back through Dbo — confirm with the probe in
		// this task's Step 1 if it ever stops round-tripping.
		const std::string now =
		  Wt::WDateTime::currentDateTime().toString("yyyy-MM-ddThh:mm:ss.zzz").toUTF8();

		for(const long long task_id: ids)
		{
			session.execute("update task set version = version + 1 where id = ?").bind(task_id);
			session
			  .execute("insert into task_event (version, task_id, actor_id, event_type, occurred_at) "
			           "values (0, ?, 0, 'assignee_purged', ?)")
			  .bind(task_id)
			  .bind(now);
		}
	}
```

Add `#include <Wt/WDateTime.h>` and `#include <vector>` to `task_db.cpp` if not already
present.

**`actor_id = 0` is "the system"**, matching `user_db`'s existing overload of that value. No
person pressed a button on this task; the event fell out of an account removal elsewhere.

**`version` is bound as 0 in the insert** because the column is `not null` and Dbo starts new
rows at 0. Omitting it makes the insert fail at runtime, not at compile time.

- [ ] **Step 5: Update the header contract**

In `src/tasks/task_db.hpp`, extend `purge_assignments_on`'s comment with:

```cpp
	// It also bumps task.version for every affected task and appends one
	// task_event of type "assignee_purged" (actor_id 0, "the system"), in
	// the same transaction. Without the bump, an editor opened before the
	// removal still holds a matching version, passes the version check on
	// its next save, and re-inserts the orphaned task_assignee row for an
	// account that no longer exists.
```

- [ ] **Step 6: Run the tests**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_people "[purge]"
```

Expected: PASS, all sections of both tests.

- [ ] **Step 7: Mutation-check both halves separately**

Either half alone passes for the wrong reason, so kill them one at a time.

```bash
# (a) Remove the version bump only.
sed -i "s|session.execute(\"update task set version = version + 1 where id = ?\").bind(task_id);||" src/tasks/task_db.cpp
touch src/tasks/task_db.cpp && cmake --build build -j$(nproc)
./build/tests/test_task_people "[purge]"
```
Expected: **FAIL** on "the version moved" — and specifically, the resurrect save succeeds.

```bash
git checkout src/tasks/task_db.cpp && touch src/tasks/task_db.cpp
# Re-apply Steps 4 and 5, then:
# (b) Remove the event insert only.
```
Expected: **FAIL** on "the history says a removal happened", while the version section passes.

Restore, re-apply, and confirm PASS.

- [ ] **Step 8: Run the cross-sub-project test and the whole suite**

```bash
ctest --test-dir build
```

Expected: no regressions. `test_user_db`'s removal tests exercise the hook end to end; if any
now fails, the purge is throwing inside `remove_user`'s transaction and the whole removal is
rolling back — which is the deadlock the header comment warns about, and means something
opened a second connection.

- [ ] **Step 9: Commit**

```bash
git add src/tasks/task_db.cpp src/tasks/task_db.hpp tests/test_task_people.cpp
git commit -m "fix(tasks): the assignment purge bumps versions and records an event

purge_assignments_on deleted task_assignee rows without touching
task_record, so an editor open across an account removal still held a
matching version. Its next save passed the version check,
assignee_change_permitted waved the id through because it was in the
loaded snapshot, and the orphaned assignment was re-inserted for an
account that no longer existed. Nothing in the task's history said a
removal had happened either.

The purge now reads the affected task ids before deleting, then bumps
task.version and appends one 'assignee_purged' event (actor_id 0, the
system) per affected task — all still raw SQL on the caller's session,
inside the caller's transaction, because a second connection to the one
file is the deadlock this function's header documents.

Blast radius of the old behaviour, for the record: one orphaned
task_assignee row per affected task and a silent history. Not a
permission bypass, and not data loss.

The second test is the one that keeps this honest — a task the removed
user was never assigned to must keep its version, or an implementation
that bumps everything passes for the wrong reason.

Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
```

---

### Task 3: Seven tables, and the first migration this codebase has written

**Read this before writing any code.** Every domain in this project currently calls
`db::migrator::run(session, domain, {})` with an **empty** migration list. That works because
each domain's tables have only ever been created all at once, by `createTables()`, on a
database where `schema_version` had no row for that domain.

Part B breaks that assumption for the first time:

| Database | `current` | What `migrator::run` does |
|---|---|---|
| Fresh file | `0` | `createTables()` builds **all fourteen** mapped tables, stamps `latest` |
| Production `northtown.db` | `1` | Skips `createTables()` entirely, applies deltas `> 1` |

So on a real deployment, **the seven new tables exist only if a migration creates them.**
Without one, every Part B query fails at runtime against the database that matters.

The second hazard follows from the first: a fresh database gets its schema from `createTables()`
and an upgraded one gets it from hand-written SQL, so **the two can diverge** — and nothing
would notice until a query behaved differently on one deployment than the other. Step 5's test
is what forbids that, and it is the most important test in this task.

**No indexes are added.** Not because they would not help, but because `createTables()` would
not create them on a fresh database while the migration would on an upgraded one — the exact
divergence above. This board is fifty people and hundreds of tasks; SQLite scans it fine. If
indexes are ever wanted, they go in a migration **and** a matching `execute()` on the fresh
path, together, or not at all.

**Files:**
- Modify: `src/tasks/task.hpp` (seven records + entry structs)
- Modify: `src/tasks/task_db.cpp:16-34` (seven `mapClass` calls, the migration list)
- Create: `tests/test_task_migration.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces, for every later task: the Dbo records `task_comment_record`,
  `task_comment_event_record`, `task_read_mark_record`, `task_watch_record`,
  `task_mention_record`, `task_user_prefs_record`, `task_attachment_record`, and the plain
  entry structs `comment_entry`, `watch_state`, `notification_entry`, `attachment_entry`.
- Produces: `tasks::part_b_migrations()` — the migration list `task_db`'s constructor passes to
  `db::migrator::run`.

- [ ] **Step 1: Add the seven Dbo records**

Append to `src/tasks/task.hpp`, inside `namespace tasks`, after
`task_settings_event_record`:

```cpp
	// ---- Part B records ----

	struct task_comment_record
	{
		long long     task_id{0};
		long long     author_id{0};
		std::string   body;
		// Soft delete: the row stays so a thread that refers to it still
		// reads coherently, and so the audit is not a record of something
		// that no longer exists. The body is cleared when this is set.
		bool          is_deleted{false};
		Wt::WDateTime created_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, author_id, "author_id");
			Wt::Dbo::field(a, body, "body");
			Wt::Dbo::field(a, is_deleted, "is_deleted");
			Wt::Dbo::field(a, created_at, "created_at");
		}
	};

	// Carries old_body/new_body because "who changed what they said" is the
	// question an edit audit exists to answer. actor_id only, never a name —
	// matching task_event and auth_event.
	struct task_comment_event_record
	{
		long long     comment_id{0};
		long long     actor_id{0};
		std::string   event_type; // "posted" | "edited" | "deleted"
		std::string   old_body;
		std::string   new_body;
		Wt::WDateTime occurred_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, comment_id, "comment_id");
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, event_type, "event_type");
			Wt::Dbo::field(a, old_body, "old_body");
			Wt::Dbo::field(a, new_body, "new_body");
			Wt::Dbo::field(a, occurred_at, "occurred_at");
		}
	};

	// The watermark. A missing row means everything on that task is unread.
	struct task_read_mark_record
	{
		long long     user_id{0};
		long long     task_id{0};
		Wt::WDateTime last_read_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, last_read_at, "last_read_at");
		}
	};

	// is_watching is a STORED BOOLEAN, not row presence, and that is
	// load-bearing. Absent means "never engaged", so an auto-watch rule may
	// create a row. Present-and-false means "explicitly unwatched", which
	// ordinary activity must NOT overturn — if an unwatch merely deleted the
	// row, the next auto-watch trigger would silently re-subscribe the person
	// who just opted out, and they would have no way to make it stop.
	//
	// Exactly two acts flip a stored false back to true: the member
	// commenting on the task themselves, and someone mentioning them. Both
	// are deliberate re-engagement.
	struct task_watch_record
	{
		long long user_id{0};
		long long task_id{0};
		bool      is_watching{true};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, is_watching, "is_watching");
		}
	};

	// Resolved to ids at write time, so a later rename does not rewrite
	// history and the notification query never re-parses text.
	struct task_mention_record
	{
		long long comment_id{0};
		long long user_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, comment_id, "comment_id");
			Wt::Dbo::field(a, user_id, "user_id");
		}
	};

	// Per-member, and distinct from task_settings, which is the coach's
	// team-wide row. Both default true; materialised on first write.
	struct task_user_prefs_record
	{
		long long user_id{0};
		bool      watch_on_assign{true};
		bool      watch_on_create{true};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, watch_on_assign, "watch_on_assign");
			Wt::Dbo::field(a, watch_on_create, "watch_on_create");
		}
	};

	// alt_text may be EMPTY, deliberately — unlike the media manifest, whose
	// startup gate refuses an empty one. See the spec's "Attachment alt text
	// is optional": a manifest image goes to the open web, a task attachment
	// is a working photo behind the members gate. comment_thread renders
	// alt="" plus a filename <figcaption> when this is empty, which is what
	// keeps axe's image-alt satisfied without requiring a description.
	//
	// stored_name is derived, NEVER taken from the client. display_name is
	// what the uploader's file was called, shown as text only.
	struct task_attachment_record
	{
		long long     task_id{0};
		long long     uploader_id{0};
		std::string   stored_name;
		std::string   display_name;
		long long     byte_size{0};
		std::string   kind; // "jpeg" | "png" | the allow-listed extension
		std::string   alt_text;
		Wt::WDateTime created_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, uploader_id, "uploader_id");
			Wt::Dbo::field(a, stored_name, "stored_name");
			Wt::Dbo::field(a, display_name, "display_name");
			Wt::Dbo::field(a, byte_size, "byte_size");
			Wt::Dbo::field(a, kind, "kind");
			Wt::Dbo::field(a, alt_text, "alt_text");
			Wt::Dbo::field(a, created_at, "created_at");
		}
	};
```

- [ ] **Step 2: Add the entry structs**

Append to `src/tasks/task.hpp`, after `settings_entry`:

```cpp
	// ---- Part B entry structs ----

	struct comment_entry
	{
		long long              id{0};
		long long              task_id{0};
		long long              author_id{0};
		std::string            body;
		bool                   is_deleted{false};
		Wt::WDateTime          created_at;
		// Resolved mention targets, in insertion order. Rendered as the
		// "Mentioned:" line — the only receipt that a parsed mention
		// resolved at all.
		std::vector<long long> mentioned_ids;
		// What a version-checked comment edit must be given back.
		int                    version{-1};
	};

	struct watch_state
	{
		// Absent from the table entirely: no row, so an auto-watch rule may
		// still create one. Distinct from explicitly_off.
		enum class kind
		{
			absent,
			on,
			explicitly_off,
		};
		kind value{kind::absent};

		bool watching() const { return value == kind::on; }
	};

	struct user_prefs_entry
	{
		bool watch_on_assign{true};
		bool watch_on_create{true};
	};

	// One unread thing, already resolved to what the list needs to render.
	// Derived at query time from task_event and task_comment — there is no
	// notification table, so nothing here is stored.
	struct notification_entry
	{
		long long     task_id{0};
		std::string   task_title;
		long long     actor_id{0};
		// "commented" | "mentioned" | the task_event type ("edited",
		// "moved", "assignee_purged", …)
		std::string   kind;
		Wt::WDateTime occurred_at;
	};

	struct attachment_entry
	{
		long long     id{0};
		long long     task_id{0};
		long long     uploader_id{0};
		std::string   stored_name;
		std::string   display_name;
		long long     byte_size{0};
		std::string   kind;
		std::string   alt_text; // may be empty, by design
		Wt::WDateTime created_at;

		bool is_image() const { return kind == "jpeg" || kind == "png"; }
	};
```

- [ ] **Step 3: Map the seven classes**

In `src/tasks/task_db.cpp`, after the existing seven `mapClass` calls:

```cpp
		m_dbo.mapClass<task_comment_record>("task_comment");
		m_dbo.mapClass<task_comment_event_record>("task_comment_event");
		m_dbo.mapClass<task_read_mark_record>("task_read_mark");
		m_dbo.mapClass<task_watch_record>("task_watch");
		m_dbo.mapClass<task_mention_record>("task_mention");
		m_dbo.mapClass<task_user_prefs_record>("task_user_prefs");
		m_dbo.mapClass<task_attachment_record>("task_attachment");
```

- [ ] **Step 4: Let the migration generate its own SQL — write no literal DDL**

`Wt::Dbo::Session::createTable<C>()` is private; only `tableCreationSql()` is public, and it
returns the SQL for **every** class mapped on that session. That is enough:

> Build a throwaway session, map **only** the seven new classes on it, ask it for its creation
> SQL, and execute that string on the real connection.

The throwaway session is bound to an in-memory SQLite connection purely so Dbo knows the
dialect — it never touches the real database file. The result is that a migrated database and
a fresh one get their Part B tables from **the same generator**, so they are identical by
construction rather than by careful transcription. Task 5's equality test then becomes a
belt-and-braces check rather than the only thing standing between the project and drift.

This works only because every Part B record uses plain scalar fields (`long long task_id`),
never `Wt::Dbo::ptr` with `belongsTo` — so Dbo emits no foreign-key constraints referencing
tables the throwaway session has not mapped. Part A's records are written the same way. **If a
future record uses `belongsTo`, this technique stops being safe** and the generated SQL must be
checked against a full mapping first.

- [ ] **Step 5: Write the migration and its equality test**

Create `tests/test_task_migration.cpp`:

```cpp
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
	// Every table this connection holds, name -> creation SQL, exactly as
	// SQLite recorded it.
	std::map<std::string, std::string> schema_of(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		std::map<std::string, std::string> out;
		auto rows = s.query<std::tuple<std::string, std::string>>(
		               "select name, sql from sqlite_master where type = 'table' "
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

	REQUIRE(schema_of(file.path()).count("task_comment") == 0);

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
		CHECK(after.count(name) == 1);
	}
}

TEST_CASE("a migrated database and a fresh one have identical schemas", "[migration]")
{
	// THE test in this task. A fresh database gets its schema from
	// createTables(); an upgraded one gets it from hand-written SQL. If the
	// two ever disagree, a query behaves differently on one deployment than
	// the other and nothing else would notice.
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
```

- [ ] **Step 6: Run it and watch it fail**

```bash
# Add the target to tests/CMakeLists.txt first, following the
# test_task_db block at line ~813:
#
#   # test_task_migration — the Part A -> Part B upgrade path. Production's
#   # northtown.db takes this path and no other; a fresh file never does.
#   add_executable(test_task_migration test_task_migration.cpp
#     ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
#     ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
#     ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
#     ${CMAKE_SOURCE_DIR}/src/db/immediate_sqlite3.cpp)
#   target_include_directories(test_task_migration PRIVATE ${CMAKE_SOURCE_DIR}/src)
#   target_link_libraries(test_task_migration PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
#   catch_discover_tests(test_task_migration)
#
# (Match the source list of the existing test_task_db block; add
#  task_db_collab.cpp to every tasks target from Task 4 onward.)
cmake --build build -j$(nproc) && ./build/tests/test_task_migration
```

Expected: the upgrade test fails — `schema_version()` is 1 and `task_comment` is absent,
because no migration exists yet.

- [ ] **Step 7: Write the migration**

In `src/tasks/task_db.cpp`, above the constructor:

```cpp
	namespace
	{
		// The first real migration in this codebase. Every domain before
		// Part B ran with an empty list, which works only while a domain's
		// tables are all created at once on a database that has never been
		// stamped.
		//
		// Production's northtown.db is stamped at version 1 and holds Part
		// A's seven tables, so migrator::run SKIPS createTables() entirely
		// for it and applies deltas above 1 — these. Without this list the
		// seven Part B tables exist on a fresh developer database and on no
		// deployed one.
		//
		// The SQL below is COPIED from Wt::Dbo::Session::tableCreationSql()
		// rather than written by hand, so that an upgraded database and a
		// fresh one (which gets these same tables from createTables()) are
		// identical by construction. tests/test_task_migration.cpp asserts
		// that equality table by table; if you edit a record in task.hpp and
		// not this SQL, that test is what tells you.
		//
		// No indexes: createTables() would not create them on a fresh
		// database while this would on an upgraded one, which is precisely
		// the divergence that test exists to forbid.
		// The SQL is GENERATED, not written. A throwaway session mapping
		// only the seven new classes is asked for its creation SQL, and that
		// string is executed on the real connection — so an upgraded
		// database and a fresh one (which gets these tables from
		// createTables()) come from the same generator and cannot disagree.
		//
		// The throwaway session's in-memory connection exists only so Dbo
		// knows the dialect; it never touches the real file.
		//
		// This is safe only because every Part B record uses plain scalar
		// fields rather than Wt::Dbo::ptr/belongsTo, so Dbo emits no foreign
		// key constraints referencing tables this session has not mapped. A
		// future record using belongsTo breaks that assumption.
		std::string part_b_creation_sql()
		{
			Wt::Dbo::Session scratch;
			scratch.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(":memory:"));
			scratch.mapClass<task_comment_record>("task_comment");
			scratch.mapClass<task_comment_event_record>("task_comment_event");
			scratch.mapClass<task_read_mark_record>("task_read_mark");
			scratch.mapClass<task_watch_record>("task_watch");
			scratch.mapClass<task_mention_record>("task_mention");
			scratch.mapClass<task_user_prefs_record>("task_user_prefs");
			scratch.mapClass<task_attachment_record>("task_attachment");
			return scratch.tableCreationSql();
		}

		std::vector<db::migrator::migration> part_b_migrations()
		{
			return {db::migrator::migration{
			  2, "Part B: comments, watching, mentions, notifications, attachments",
			  [](Wt::Dbo::Session& session) {
				  // Statement by statement: Session::execute() takes one.
				  // tableCreationSql() separates them with ";\n".
				  const auto sql = part_b_creation_sql();
				  std::size_t start = 0;
				  while(start < sql.size())
				  {
					  const auto end  = sql.find(";\n", start);
					  const auto stmt = sql.substr(start, end == std::string::npos ? end : end - start);
					  if(stmt.find_first_not_of(" \t\r\n") != std::string::npos)
					  {
						  session.execute(stmt);
					  }
					  if(end == std::string::npos)
					  {
						  break;
					  }
					  start = end + 2;
				  }
			  }}};
		}
	} // namespace
```

Then change the constructor's last line from `db::migrator::run(m_dbo, "tasks", {});` to:

```cpp
		db::migrator::run(m_dbo, "tasks", part_b_migrations());
```

- [ ] **Step 8: Run the tests**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_migration
```

Expected: PASS on all three. If the equality test fails, the statement splitter is the first
place to look — `tableCreationSql()`'s separator is the one assumption in Step 7 that is not
guaranteed by Dbo's API. Print the string and check it before touching anything else.

- [ ] **Step 9: Mutation-check the equality test**

The generated SQL cannot drift from `createTables()` by construction, so mutate the *generator*
instead — that is what the test actually guards now:

```bash
# Drop one mapClass from part_b_creation_sql (e.g. task_mention), so the
# migration creates six tables where createTables() would create seven.
touch src/tasks/task_db.cpp && cmake --build build -j$(nproc)
./build/tests/test_task_migration
```

Expected: **FAIL** on both "a Part A database gains Part B's tables" (naming `task_mention`)
and "identical schemas" (differing sizes). Restore, `touch`, rebuild, confirm PASS. This proves
the test would catch a record added to `task.hpp` and forgotten in the migration — which, with
generation in place, is the one failure mode left.

- [ ] **Step 10: Confirm nothing else regressed**

```bash
ctest --test-dir build
```

Expected: every existing tasks test still passes. They all construct `task_db` on a fresh
file, which now stamps version 2.

- [ ] **Step 11: Commit**

```bash
git add src/tasks/task.hpp src/tasks/task_db.cpp tests/test_task_migration.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): Part B's seven tables, and the first migration

Every domain in this project has run migrator::run with an empty
migration list, which works only while a domain's tables are created all
at once on a never-stamped database. Production's northtown.db is stamped
at tasks version 1 and holds Part A's seven tables, so migrator::run
skips createTables() for it entirely — without a delta, Part B's tables
would exist on fresh developer databases and on no deployed one.

The migration does not contain literal DDL. It builds a throwaway session
mapping only the seven new classes, asks Session::tableCreationSql() for
its SQL, and executes that on the real connection — so an upgraded
database and a fresh one get these tables from the same generator and
cannot disagree. (Session::createTable<C>() is private, or this would be
a one-liner.) It is safe only because every Part B record uses plain
scalar fields rather than belongsTo, so no foreign-key constraint
references a table the throwaway session has not mapped.

test_task_migration still asserts table-by-table equality between an
upgraded and a fresh database. With generation in place that is
belt-and-braces rather than load-bearing, and it still catches the one
failure mode left: a record added to task.hpp and forgotten in the
generator.

No indexes, deliberately: createTables() would not create them on a fresh
database while the migration would on an upgraded one, which is the exact
divergence above. Fifty people and hundreds of tasks scan fine.

task_watch.is_watching is a stored boolean rather than row presence so an
explicit unwatch has somewhere to live; task_attachment.alt_text is
nullable-by-design, unlike the media manifest's.

Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
```

---

### Task 4: Comments — post, list, edit, soft delete

**Files:**
- Create: `src/tasks/task_db_collab.cpp`
- Modify: `src/tasks/task_db.hpp` (declarations, `comment_error`)
- Create: `tests/test_task_comments.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `task_db`'s `m_dbo`, `m_conn`, `db::immediate_sqlite3`.
- Produces:
  - `long long task_db::post_comment(long long task_id, long long author_id, const std::string& body)` — returns the new comment id, 0 if the task does not exist or the body is blank
  - `std::vector<comment_entry> task_db::comments_for(long long task_id)` — oldest first, soft-deleted rows included with an empty body
  - `std::expected<comment_entry, task_error> task_db::edit_comment(long long comment_id, const std::string& body, int expected_version, long long actor_id)`
  - `bool task_db::delete_comment(long long comment_id, long long actor_id)`
  - `std::vector<task_db::comment_event_entry> task_db::comment_events(long long comment_id)`

**The rule that matters:** *posting, editing or deleting a comment never touches
`task_record` and never bumps the task's version.* If it did, every comment would invalidate
every open editor and members would have saves refused as `stale` over work they did nothing
to — training people to click through the guard that exists for real contention. Comment
**edits** are version-checked against the comment's own Dbo version instead.

- [ ] **Step 1: Declare the surface**

Add to `src/tasks/task_db.hpp`, in the public section of `task_db`:

```cpp
		// ── Part B: comments (task_db_collab.cpp) ─────────────────────────
		//
		// NONE of these touch task_record, and none bumps the task's
		// version. A comment is a separate concurrency axis: if conversation
		// dirtied the task row, every comment would invalidate every open
		// editor and refuse the next save as stale over work nobody touched.
		// Comment EDITS are version-checked against the comment's own
		// version instead, with the same refusal and the same "keep what
		// they typed" recovery the task editor uses.

		// 0 if the task does not exist, or the body is empty/whitespace.
		long long post_comment(long long task_id, long long author_id, const std::string& body);

		// Oldest first. Soft-deleted comments are INCLUDED, with an empty
		// body and is_deleted set — the thread still has to render the gap
		// coherently, and a caller that wants them gone can filter.
		std::vector<comment_entry> comments_for(long long task_id);

		// Version-checked, BEGIN IMMEDIATE, refuses inside another
		// transaction — exactly as update_task does, for the same reasons.
		std::expected<comment_entry, task_error>
		edit_comment(long long comment_id, const std::string& body, int expected_version, long long actor_id);

		// Soft: clears the body and sets is_deleted. The row stays so a
		// thread referring to it still reads coherently and the audit is not
		// a record of something that no longer exists. Returns false if the
		// comment is absent or already deleted.
		bool delete_comment(long long comment_id, long long actor_id);

		struct comment_event_entry
		{
			long long     actor_id{0};
			std::string   event_type; // "posted" | "edited" | "deleted"
			std::string   old_body;
			std::string   new_body;
			Wt::WDateTime occurred_at;
		};
		std::vector<comment_event_entry> comment_events(long long comment_id); // oldest first
```

And in the private section:

```cpp
		// Assumes the caller holds a transaction.
		void record_comment_event_locked(long long          comment_id,
		                                 long long          actor_id,
		                                 const std::string& event_type,
		                                 const std::string& old_body,
		                                 const std::string& new_body);
		comment_entry comment_from_locked(const Wt::Dbo::ptr<task_comment_record>& row);
```

- [ ] **Step 2: Write the failing tests**

Create `tests/test_task_comments.cpp`:

```cpp
// test_task_comments — the thread, its audit, and the one rule that keeps
// conversation from tripping the task's concurrency guard.
#include <catch2/catch_test_macros.hpp>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("posting a comment does not touch the task's version", "[comments]")
{
	// The rule the whole design rests on. If a comment bumped the task's
	// version, every comment would invalidate every open editor.
	temp_db        file{"tasks-comment-version"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Chassis mount"), 7);
	const auto before = db.find_task(id);
	REQUIRE(before.has_value());

	REQUIRE(db.post_comment(id, 9, "Bolt pattern looks off") != 0);

	CHECK(db.find_task(id)->version == before->version);

	// Stated as behaviour: an editor loaded before the comment can still save.
	tasks::update_fields fields;
	fields.title       = "Chassis mount v2";
	fields.description = before->description;
	fields.type_id     = before->type_id;
	CHECK(db.update_task(id, fields, before->version, 7).has_value());
}

TEST_CASE("a task edit still bumps the version", "[comments]")
{
	// The other half. Asserting only the above passes against an
	// implementation whose version column never moves at all.
	temp_db        file{"tasks-comment-version-other"};
	tasks::task_db db{file.path()};

	const auto id     = db.create_task(minimal_task("Intake"), 7);
	const auto before = db.find_task(id);

	tasks::update_fields fields;
	fields.title = "Intake redesign";
	REQUIRE(db.update_task(id, fields, before->version, 7).has_value());
	CHECK(db.find_task(id)->version > before->version);
}

TEST_CASE("comments come back oldest first, with their author and body", "[comments]")
{
	temp_db        file{"tasks-comment-list"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	const auto first  = db.post_comment(id, 9, "Bolt pattern looks off");
	const auto second = db.post_comment(id, 11, "Agreed, remeasuring");

	const auto thread = db.comments_for(id);
	REQUIRE(thread.size() == 2);
	CHECK(thread[0].id == first);
	CHECK(thread[0].author_id == 9);
	CHECK(thread[0].body == "Bolt pattern looks off");
	CHECK(thread[1].id == second);
	CHECK(thread[1].created_at.isValid());
}

TEST_CASE("a blank comment is refused", "[comments]")
{
	temp_db        file{"tasks-comment-blank"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 7);

	CHECK(db.post_comment(id, 9, "") == 0);
	CHECK(db.post_comment(id, 9, "   \n\t ") == 0);
	CHECK(db.comments_for(id).empty());
}

TEST_CASE("a comment on a task that does not exist is refused", "[comments]")
{
	temp_db        file{"tasks-comment-orphan"};
	tasks::task_db db{file.path()};
	CHECK(db.post_comment(4242, 9, "into the void") == 0);
}

TEST_CASE("a stale comment edit is refused and keeps the stored body", "[comments]")
{
	temp_db        file{"tasks-comment-stale"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "Bolt pattern looks off");

	const auto loaded = db.comments_for(task_id).front();

	// Someone else edits first.
	REQUIRE(db.edit_comment(comment_id, "Bolt pattern is off by 2mm", loaded.version, 9).has_value());

	// The second writer, still holding the old version, is refused.
	const auto refused = db.edit_comment(comment_id, "never mind", loaded.version, 9);
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error() == tasks::task_error::stale);

	// And nothing was written.
	CHECK(db.comments_for(task_id).front().body == "Bolt pattern is off by 2mm");
}

TEST_CASE("a fresh comment edit succeeds", "[comments]")
{
	// Both halves. A test asserting only the refusal passes just as well
	// against an implementation that refuses everything.
	temp_db        file{"tasks-comment-fresh"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "first");
	const auto loaded     = db.comments_for(task_id).front();

	const auto saved = db.edit_comment(comment_id, "second", loaded.version, 9);
	REQUIRE(saved.has_value());
	CHECK(saved->body == "second");
	CHECK(saved->version > loaded.version);
}

TEST_CASE("deleting a comment keeps the row and clears the body", "[comments]")
{
	temp_db        file{"tasks-comment-delete"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "regrettable");
	REQUIRE(db.post_comment(task_id, 11, "after") != 0);

	REQUIRE(db.delete_comment(comment_id, 9));

	const auto thread = db.comments_for(task_id);
	REQUIRE(thread.size() == 2);          // the row STAYS
	CHECK(thread[0].is_deleted);
	CHECK(thread[0].body.empty());
	CHECK_FALSE(thread[1].is_deleted);

	CHECK_FALSE(db.delete_comment(comment_id, 9));   // already gone
}

TEST_CASE("the comment audit records what was said before an edit", "[comments]")
{
	temp_db        file{"tasks-comment-audit"};
	tasks::task_db db{file.path()};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "original");
	const auto loaded     = db.comments_for(task_id).front();
	REQUIRE(db.edit_comment(comment_id, "revised", loaded.version, 9).has_value());
	REQUIRE(db.delete_comment(comment_id, 3));

	const auto events = db.comment_events(comment_id);
	REQUIRE(events.size() == 3);

	CHECK(events[0].event_type == "posted");
	CHECK(events[0].new_body == "original");

	CHECK(events[1].event_type == "edited");
	CHECK(events[1].old_body == "original");   // "who changed what they said"
	CHECK(events[1].new_body == "revised");

	CHECK(events[2].event_type == "deleted");
	CHECK(events[2].actor_id == 3);            // a coach, not the author
	CHECK(events[2].old_body == "revised");
}
```

- [ ] **Step 3: Run and watch it fail**

Add the `test_task_comments` target to `tests/CMakeLists.txt`, mirroring `test_task_db`'s
block and adding `src/tasks/task_db_collab.cpp` to its sources.

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_comments
```

Expected: compile failure — `post_comment` is declared and not defined.

- [ ] **Step 4: Implement in `src/tasks/task_db_collab.cpp`**

```cpp
// Part B's tables, on task_db's OWN session.
//
// A second translation unit, deliberately NOT a second class. task_db.cpp is
// already the largest file in src/tasks/ and Part B's seven tables would
// roughly double it — but a separate collab_db would mean a second
// Wt::Dbo::Session, and therefore a second connection to the one SQLite file
// every class in this application shares in production (src/main.cpp). The
// second connection could read, but its first write would need to promote a
// SHARED lock to RESERVED while the first connection held one, and SQLite
// refuses that promotion immediately rather than waiting out the busy
// timeout, because it is a guaranteed deadlock rather than a delay. See
// task_db::purge_assignments_for_user's header comment for the full
// mechanism. Splitting the file keeps every tasks write on one connection.

#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/WDateTime.h>

#include <algorithm>
#include <cctype>
#include <memory>

namespace tasks
{
	namespace
	{
		bool is_blank(const std::string& text)
		{
			return std::all_of(text.begin(), text.end(),
			                   [](unsigned char c) { return std::isspace(c) != 0; });
		}
	} // namespace

	void task_db::record_comment_event_locked(long long          comment_id,
	                                          long long          actor_id,
	                                          const std::string& event_type,
	                                          const std::string& old_body,
	                                          const std::string& new_body)
	{
		auto event         = std::make_unique<task_comment_event_record>();
		event->comment_id  = comment_id;
		event->actor_id    = actor_id;
		event->event_type  = event_type;
		event->old_body    = old_body;
		event->new_body    = new_body;
		event->occurred_at = Wt::WDateTime::currentDateTime();
		m_dbo.add(std::move(event));
	}

	comment_entry task_db::comment_from_locked(const Wt::Dbo::ptr<task_comment_record>& row)
	{
		comment_entry e;
		e.id         = row.id();
		e.task_id    = row->task_id;
		e.author_id  = row->author_id;
		e.body       = row->body;
		e.is_deleted = row->is_deleted;
		e.created_at = row->created_at;
		e.version    = row.version();

		auto mentions =
		  m_dbo.find<task_mention_record>().where("comment_id = ?").bind(row.id()).resultList();
		for(const auto& m: mentions)
		{
			e.mentioned_ids.push_back(m->user_id);
		}
		return e;
	}

	long long task_db::post_comment(long long task_id, long long author_id, const std::string& body)
	{
		if(is_blank(body))
		{
			return 0;
		}
		Wt::Dbo::Transaction t{m_dbo};

		// The task must exist. A comment on nothing is a row nothing can
		// ever render, and comments_for() would never return it.
		auto task = m_dbo.find<task_record>().where("id = ?").bind(task_id).resultValue();
		if(!task)
		{
			return 0;
		}

		auto comment        = std::make_unique<task_comment_record>();
		comment->task_id    = task_id;
		comment->author_id  = author_id;
		comment->body       = body;
		comment->created_at = Wt::WDateTime::currentDateTime();
		auto added          = m_dbo.add(std::move(comment));
		m_dbo.flush();
		const long long id = added.id();

		record_comment_event_locked(id, author_id, "posted", "", body);

		// Deliberately NOT touching `task` — see this function's header
		// comment. Mentions and the author's auto-watch are wired in by
		// Task 7, inside this same transaction.
		t.commit();
		return id;
	}

	std::vector<comment_entry> task_db::comments_for(long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<task_comment_record>()
		              .where("task_id = ?")
		              .bind(task_id)
		              .orderBy("id")
		              .resultList();
		std::vector<comment_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(comment_from_locked(row));
		}
		t.commit();
		return out;
	}

	std::expected<comment_entry, task_error> task_db::edit_comment(long long          comment_id,
	                                                               const std::string& body,
	                                                               int                expected_version,
	                                                               long long          actor_id)
	{
		if(is_blank(body))
		{
			return std::unexpected{task_error::not_found};
		}
		// The write lock before the version read, as update_task does.
		if(!m_conn->request_immediate_next_transaction())
		{
			return std::unexpected{task_error::nested_transaction};
		}
		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<task_comment_record>().where("id = ?").bind(comment_id).resultValue();
		if(!row || row->is_deleted)
		{
			return std::unexpected{task_error::not_found};
		}
		if(row.version() != expected_version)
		{
			// Nothing written; the transaction rolls back when t goes out of
			// scope without commit().
			return std::unexpected{task_error::stale};
		}

		const std::string old_body = row->body;
		if(old_body == body)
		{
			// Same discipline as update_task after Task 1: nothing differs,
			// so write nothing — not the body, not an event, and therefore
			// not the version.
			auto unchanged = comment_from_locked(row);
			t.commit();
			unchanged.version = row.version();
			return unchanged;
		}

		// Temporary form only. Never bind row.modify() to a named local:
		// its mutator marks the row dirty in its destructor, and one
		// outliving commit() re-runs the UPDATE on the next query.
		row.modify()->body = body;
		record_comment_event_locked(comment_id, actor_id, "edited", old_body, body);

		m_dbo.flush();
		auto after = comment_from_locked(row);
		t.commit();
		after.version = row.version();
		return after;
	}

	bool task_db::delete_comment(long long comment_id, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<task_comment_record>().where("id = ?").bind(comment_id).resultValue();
		if(!row || row->is_deleted)
		{
			return false;
		}
		const std::string old_body = row->body;
		row.modify()->is_deleted   = true;
		row.modify()->body         = "";
		record_comment_event_locked(comment_id, actor_id, "deleted", old_body, "");
		t.commit();
		return true;
	}

	std::vector<task_db::comment_event_entry> task_db::comment_events(long long comment_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<task_comment_event_record>()
		              .where("comment_id = ?")
		              .bind(comment_id)
		              .orderBy("id")
		              .resultList();
		std::vector<comment_event_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(comment_event_entry{row->actor_id, row->event_type, row->old_body,
			                                  row->new_body, row->occurred_at});
		}
		t.commit();
		return out;
	}
} // namespace tasks
```

- [ ] **Step 5: Run the tests**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_comments
```

Expected: PASS.

- [ ] **Step 6: Mutation-check the version rule**

```bash
# Make post_comment dirty the task row, which is the defect the first
# test exists to forbid.
# In post_comment, before t.commit(), add:  task.modify()->sort_order = task->sort_order;
touch src/tasks/task_db_collab.cpp && cmake --build build -j$(nproc)
./build/tests/test_task_comments
```

Expected: **FAIL** on "posting a comment does not touch the task's version". Restore, `touch`,
rebuild, confirm PASS.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task_db.hpp src/tasks/task_db_collab.cpp tests/test_task_comments.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): comments, their audit, and the soft delete

Part B's table operations live in task_db_collab.cpp — a second
translation unit, deliberately not a second class, because a second
Dbo::Session would be a second connection to the one SQLite file and
SQLite refuses the SHARED->RESERVED promotion immediately rather than
waiting it out. Splitting the file keeps every tasks write on one
connection; splitting the class would deadlock account removal.

Posting, editing and deleting a comment never touch task_record and never
bump the task's version. If they did, every comment would invalidate every
open editor and refuse the next save as stale over work nobody touched,
which trains people to click through the guard that exists for real
contention. Comment edits are version-checked against the comment's own
version instead, with the same refusal.

Deletion is soft: the row stays and the body is cleared, so a thread that
refers to it still reads coherently and the audit is not a record of
something that no longer exists. The audit keeps old_body, because 'who
changed what they said' is the question it exists to answer.

Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
```

---

### Task 5: Watching, preferences, and the sticky unwatch

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db_collab.cpp`, `src/tasks/task_db.cpp`
  (`create_task`/`update_task` auto-watch hooks)
- Create: `tests/test_task_watch.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces:
  - `watch_state task_db::watch_for(long long user_id, long long task_id)`
  - `void task_db::set_watching(long long user_id, long long task_id, bool watching)` — an
    explicit act; `false` stores the negative
  - `void task_db::engage_watch(long long user_id, long long task_id)` — re-engagement
    (own comment, or being mentioned): overwrites a stored `false` back to `true`
  - `void task_db::consider_auto_watch(long long user_id, long long task_id, bool on_create)`
    — respects `task_user_prefs` **and** a stored `false`
  - `std::vector<long long> task_db::watchers_of(long long task_id)`
  - `user_prefs_entry task_db::prefs_for(long long user_id)`
  - `void task_db::set_prefs(long long user_id, const user_prefs_entry& next)`

**The three-state table**, restated because every function above turns on it:

| Row | Meaning | `consider_auto_watch` | `engage_watch` |
|---|---|---|---|
| absent | never engaged | creates it (if the pref allows) | creates it |
| present, `true` | watching | no-op | no-op |
| present, `false` | **explicitly unwatched** | **no-op — the opt-out survives** | **flips to `true`** |

- [ ] **Step 1: Write the failing tests**

Create `tests/test_task_watch.cpp`:

```cpp
// test_task_watch — the three-state watch row. The middle column of the
// design: without a stored negative, an opt-out has nowhere to live and the
// next auto-watch silently re-subscribes the person who just left.
#include <catch2/catch_test_macros.hpp>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("an absent row is not watching, and is not an opt-out", "[watch]")
{
	temp_db        file{"tasks-watch-absent"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 7);

	const auto state = db.watch_for(99, id);
	CHECK(state.value == tasks::watch_state::kind::absent);
	CHECK_FALSE(state.watching());
}

TEST_CASE("creating a task watches it, when the preference allows", "[watch]")
{
	temp_db        file{"tasks-watch-create"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	CHECK(db.watch_for(7, id).watching());

	// Turned off, the next creation does not.
	db.set_prefs(7, tasks::user_prefs_entry{true, false});
	const auto second = db.create_task(minimal_task("Intake"), 7);
	CHECK_FALSE(db.watch_for(7, second).watching());
}

TEST_CASE("being assigned watches the task, when the preference allows", "[watch]")
{
	temp_db        file{"tasks-watch-assign"};
	tasks::task_db db{file.path()};

	tasks::create_fields f = minimal_task("Chassis mount");
	f.assignee_ids         = {42};
	const auto id          = db.create_task(f, 7);
	CHECK(db.watch_for(42, id).watching());

	db.set_prefs(55, tasks::user_prefs_entry{false, true});
	const auto loaded = db.find_task(id);
	tasks::update_fields fields;
	fields.title        = loaded->title;
	fields.description  = loaded->description;
	fields.type_id      = loaded->type_id;
	fields.assignee_ids = {42, 55};
	REQUIRE(db.update_task(id, fields, loaded->version, 7).has_value());

	CHECK_FALSE(db.watch_for(55, id).watching());
}

TEST_CASE("un-assignment does not unwatch", "[watch]")
{
	// Caring how a task lands outlives being the person doing it.
	temp_db        file{"tasks-watch-unassign"};
	tasks::task_db db{file.path()};

	tasks::create_fields f = minimal_task("Chassis mount");
	f.assignee_ids         = {42};
	const auto id          = db.create_task(f, 7);
	REQUIRE(db.watch_for(42, id).watching());

	const auto loaded = db.find_task(id);
	tasks::update_fields fields;
	fields.title        = loaded->title;
	fields.description  = loaded->description;
	fields.type_id      = loaded->type_id;
	fields.assignee_ids = {};
	REQUIRE(db.update_task(id, fields, loaded->version, 7).has_value());

	CHECK(db.watch_for(42, id).watching());
}

TEST_CASE("an explicit unwatch survives ordinary activity", "[watch]")
{
	// THE test. If unwatch merely deleted the row, re-assignment would
	// silently re-subscribe someone who deliberately opted out.
	temp_db        file{"tasks-watch-sticky"};
	tasks::task_db db{file.path()};

	tasks::create_fields f = minimal_task("Chassis mount");
	f.assignee_ids         = {42};
	const auto id          = db.create_task(f, 7);
	REQUIRE(db.watch_for(42, id).watching());

	db.set_watching(42, id, false);
	REQUIRE(db.watch_for(42, id).value == tasks::watch_state::kind::explicitly_off);

	// Re-assignment: an auto-watch trigger that must NOT overturn it.
	db.consider_auto_watch(42, id, /*on_create=*/false);
	CHECK_FALSE(db.watch_for(42, id).watching());

	// Someone else's comment: also must not.
	REQUIRE(db.post_comment(id, 9, "moving this along") != 0);
	CHECK_FALSE(db.watch_for(42, id).watching());
}

TEST_CASE("re-engagement overturns an explicit unwatch", "[watch]")
{
	// The other half. A test asserting only stickiness passes against an
	// implementation where nothing can ever re-watch — which would make a
	// mention a control that silently does nothing.
	temp_db        file{"tasks-watch-reengage"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 7);

	db.set_watching(42, id, false);
	REQUIRE(db.watch_for(42, id).value == tasks::watch_state::kind::explicitly_off);

	db.engage_watch(42, id);
	CHECK(db.watch_for(42, id).watching());
}

TEST_CASE("watchers_of lists only the watching", "[watch]")
{
	temp_db        file{"tasks-watch-list"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 7);

	db.set_watching(9, id, true);
	db.set_watching(11, id, true);
	db.set_watching(13, id, false);

	auto watchers = db.watchers_of(id);
	std::sort(watchers.begin(), watchers.end());
	// 7 created it and so watches by default.
	CHECK(watchers == std::vector<long long>{7, 9, 11});
}

TEST_CASE("preferences default to on and round-trip", "[watch]")
{
	temp_db        file{"tasks-watch-prefs"};
	tasks::task_db db{file.path()};

	const auto initial = db.prefs_for(77);
	CHECK(initial.watch_on_assign);
	CHECK(initial.watch_on_create);

	db.set_prefs(77, tasks::user_prefs_entry{false, true});
	const auto after = db.prefs_for(77);
	CHECK_FALSE(after.watch_on_assign);
	CHECK(after.watch_on_create);

	// Written twice: still one row, not two.
	db.set_prefs(77, tasks::user_prefs_entry{true, false});
	CHECK(db.prefs_for(77).watch_on_assign);
	CHECK_FALSE(db.prefs_for(77).watch_on_create);
}
```

- [ ] **Step 2: Run and watch it fail**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_watch
```

Expected: compile failure on `watch_for`.

- [ ] **Step 3: Implement the watch surface**

Append to `src/tasks/task_db_collab.cpp`:

```cpp
	watch_state task_db::watch_for(long long user_id, long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<task_watch_record>()
		             .where("user_id = ? and task_id = ?")
		             .bind(user_id)
		             .bind(task_id)
		             .resultValue();
		watch_state out;
		if(row)
		{
			out.value = row->is_watching ? watch_state::kind::on : watch_state::kind::explicitly_off;
		}
		t.commit();
		return out;
	}

	void task_db::set_watching(long long user_id, long long task_id, bool watching)
	{
		// An EXPLICIT act. `false` stores the negative rather than deleting
		// the row, which is what makes an opt-out survive the next
		// auto-watch trigger. See task_watch_record's comment.
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<task_watch_record>()
		             .where("user_id = ? and task_id = ?")
		             .bind(user_id)
		             .bind(task_id)
		             .resultValue();
		if(row)
		{
			row.modify()->is_watching = watching;
		}
		else
		{
			auto fresh         = std::make_unique<task_watch_record>();
			fresh->user_id     = user_id;
			fresh->task_id     = task_id;
			fresh->is_watching = watching;
			m_dbo.add(std::move(fresh));
		}
		t.commit();
	}

	void task_db::engage_watch(long long user_id, long long task_id)
	{
		// Re-engagement: the member commented themselves, or someone
		// mentioned them. Both are deliberate, so both overturn a stored
		// false — a mention that could not reach an unwatched member would
		// be a control that silently does nothing.
		set_watching(user_id, task_id, true);
	}

	void task_db::consider_auto_watch(long long user_id, long long task_id, bool on_create)
	{
		// Ordinary activity. Respects BOTH the member's preference and a
		// stored false; unlike engage_watch, this never overturns an
		// explicit opt-out.
		if(watch_for(user_id, task_id).value == watch_state::kind::explicitly_off)
		{
			return;
		}
		const auto prefs = prefs_for(user_id);
		if(on_create ? !prefs.watch_on_create : !prefs.watch_on_assign)
		{
			return;
		}
		set_watching(user_id, task_id, true);
	}

	std::vector<long long> task_db::watchers_of(long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto rows = m_dbo.find<task_watch_record>()
		              .where("task_id = ? and is_watching = ?")
		              .bind(task_id)
		              .bind(true)
		              .resultList();
		std::vector<long long> out;
		for(const auto& row: rows)
		{
			out.push_back(row->user_id);
		}
		t.commit();
		return out;
	}

	user_prefs_entry task_db::prefs_for(long long user_id)
	{
		// Never writes — the all-permissive defaults stand in for a missing
		// row, exactly as task_db::settings() does for task_settings.
		Wt::Dbo::Transaction t{m_dbo};
		auto row =
		  m_dbo.find<task_user_prefs_record>().where("user_id = ?").bind(user_id).resultValue();
		user_prefs_entry out;
		if(row)
		{
			out.watch_on_assign = row->watch_on_assign;
			out.watch_on_create = row->watch_on_create;
		}
		t.commit();
		return out;
	}

	void task_db::set_prefs(long long user_id, const user_prefs_entry& next)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row =
		  m_dbo.find<task_user_prefs_record>().where("user_id = ?").bind(user_id).resultValue();
		if(row)
		{
			row.modify()->watch_on_assign = next.watch_on_assign;
			row.modify()->watch_on_create = next.watch_on_create;
		}
		else
		{
			auto fresh             = std::make_unique<task_user_prefs_record>();
			fresh->user_id         = user_id;
			fresh->watch_on_assign = next.watch_on_assign;
			fresh->watch_on_create = next.watch_on_create;
			m_dbo.add(std::move(fresh));
		}
		t.commit();
	}
```

- [ ] **Step 4: Hook auto-watch into creation and assignment**

These calls sit **outside** the guarded transactions, right after them, because
`consider_auto_watch` opens its own and `update_task`'s guard refuses a nested one.

In `src/tasks/task_db.cpp`, at the end of `create_task`, after its `t.commit()`:

```cpp
		// Auto-watch, after the commit rather than inside it:
		// consider_auto_watch opens its own transaction, and this one has
		// already taken BEGIN IMMEDIATE. A failure here would leave a task
		// with no watcher, which is recoverable by hand; a failure inside
		// would roll the task itself back, which is not what anyone wants.
		consider_auto_watch(actor_id, id, /*on_create=*/true);
		for(const auto user_id: fields.assignee_ids)
		{
			consider_auto_watch(user_id, id, /*on_create=*/false);
		}
```

In `update_task`, after its final `t.commit()` and before the `return`, capture the newly
added assignees first:

```cpp
		// Only the ids that were NOT already assigned — re-saving a form
		// must not re-watch someone who unwatched deliberately. (Their
		// stored false would refuse it anyway; this keeps the intent
		// visible at the call site rather than relying on that.)
		std::vector<long long> newly_assigned;
		for(const auto user_id: fields.assignee_ids)
		{
			const auto& was = before.assignee_ids;
			if(std::find(was.begin(), was.end(), user_id) == was.end())
			{
				newly_assigned.push_back(user_id);
			}
		}
```

then, after `t.commit()`:

```cpp
		for(const auto user_id: newly_assigned)
		{
			consider_auto_watch(user_id, id, /*on_create=*/false);
		}
```

- [ ] **Step 5: Run the tests**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_watch
```

Expected: PASS.

- [ ] **Step 6: Mutation-check the stored negative**

```bash
# Make set_watching(…, false) delete the row instead of storing false —
# the design this task exists to reject.
touch src/tasks/task_db_collab.cpp && cmake --build build -j$(nproc)
./build/tests/test_task_watch
```

Expected: **FAIL** on "an explicit unwatch survives ordinary activity". Restore, `touch`,
rebuild, PASS.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task_db.hpp src/tasks/task_db_collab.cpp src/tasks/task_db.cpp \
        tests/test_task_watch.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): watching, preferences, and the sticky unwatch

task_watch carries is_watching as a stored boolean rather than row
presence, giving three states: absent (never engaged), true (watching),
and false (explicitly unwatched). The third is the reason for the column.
If an unwatch merely deleted the row, the next auto-watch trigger would
silently re-subscribe the person who just opted out and they would have
no way to make it stop.

consider_auto_watch respects both the member's preference and a stored
false. engage_watch — the member's own comment, or being mentioned —
overturns it, because a mention that cannot reach an unwatched member is
a control that silently does nothing.

Un-assignment deliberately does not unwatch: caring how a task lands
outlives being the person doing it.

task_user_prefs is per-member and distinct from task_settings, which is
the coach's team-wide row. Both flags default true, and prefs_for never
writes — the defaults stand in for a missing row, as task_db::settings()
already does.

Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
```

---

### Task 6: `parse_mentions()` — the pure parser

Split out for the same reason `permissions_for()` was: a pure function over a roster and a
body can be pinned by a table-driven test across every ambiguous case, where a parser living
inside the comment widget could only be reached through it.

**Files:**
- Create: `src/tasks/mentions.hpp`, `src/tasks/mentions.cpp`
- Create: `tests/test_mentions.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces: `struct tasks::roster_entry { long long id; std::string display_name; };`
- Produces: `std::vector<long long> tasks::parse_mentions(std::string_view body, const std::vector<roster_entry>& roster, long long author_id)`
  — ids in order of first appearance, deduplicated, self excluded.

- [ ] **Step 1: Write the failing tests**

Create `tests/test_mentions.cpp`:

```cpp
// test_mentions — the @display name parser. Display names are person-typed,
// contain spaces, are not unique, and change; every one of those is a case
// below rather than an assumption.
#include <catch2/catch_test_macros.hpp>

#include "tasks/mentions.hpp"

namespace
{
	const std::vector<tasks::roster_entry> roster{
	  {1, "Alice Nguyen"},
	  {2, "Ben Okoro"},
	  {3, "Alex Smith"},
	  {4, "Alex Smithers"},   // a superstring of another name
	  {5, "Alex Smith"},      // a genuine duplicate of id 3
	};

	std::vector<long long> parse(const std::string& body, long long author = 99)
	{
		return tasks::parse_mentions(body, roster, author);
	}
} // namespace

TEST_CASE("a plain mention resolves", "[mentions]")
{
	CHECK(parse("@Alice Nguyen can you check this") == std::vector<long long>{1});
}

TEST_CASE("longest match wins over a shorter prefix", "[mentions]")
{
	// "Alex Smith" is a prefix of "Alex Smithers"; the longer name must win
	// wherever both would apply, or the wrong person is notified.
	CHECK(parse("@Alex Smithers took this") == std::vector<long long>{4});
	CHECK(parse("@Alex Smith took this") == std::vector<long long>{3, 5});
}

TEST_CASE("a display name shared by two accounts mentions both", "[mentions]")
{
	// Picking one silently would be a coin flip that reaches the wrong
	// person. Both, or the sender has no idea who heard them.
	CHECK(parse("@Alex Smith") == std::vector<long long>{3, 5});
}

TEST_CASE("a self-mention is dropped", "[mentions]")
{
	CHECK(parse("@Alice Nguyen and @Ben Okoro", /*author=*/1) == std::vector<long long>{2});
}

TEST_CASE("an unmatched mention resolves to nobody", "[mentions]")
{
	// The silent-failure case. parse_mentions returning empty is what makes
	// the comment_thread's "Mentioned:" line absent, which is the only
	// signal the author gets that they typed the name wrong.
	CHECK(parse("@Alice Ngyuen check this").empty());
	CHECK(parse("@Nobody At All").empty());
}

TEST_CASE("the same person mentioned twice appears once", "[mentions]")
{
	CHECK(parse("@Ben Okoro and again @Ben Okoro") == std::vector<long long>{2});
}

TEST_CASE("several mentions come back in order of first appearance", "[mentions]")
{
	CHECK(parse("@Ben Okoro then @Alice Nguyen") == std::vector<long long>{2, 1});
}

TEST_CASE("matching is case-insensitive", "[mentions]")
{
	CHECK(parse("@alice nguyen") == std::vector<long long>{1});
	CHECK(parse("@ALICE NGUYEN") == std::vector<long long>{1});
}

TEST_CASE("a mention inside a code fence still resolves", "[mentions]")
{
	// Deliberate. Parsing reads the RAW body, so an @name in a fence
	// mentions. A false positive costs one unwanted notification; a missed
	// mention costs the thing mentions exist for.
	CHECK(parse("```\n@Alice Nguyen\n```") == std::vector<long long>{1});
}

TEST_CASE("degenerate input does not crash or match", "[mentions]")
{
	CHECK(parse("").empty());
	CHECK(parse("@").empty());
	CHECK(parse("no at sign here").empty());
	CHECK(parse("email@example.com").empty());
	CHECK(parse("@Alice Nguy").empty());          // truncated, matches nothing
	CHECK(tasks::parse_mentions("@Alice Nguyen", {}, 99).empty());   // empty roster
}

TEST_CASE("a mention flush against the end of the body resolves", "[mentions]")
{
	CHECK(parse("ping @Ben Okoro") == std::vector<long long>{2});
}
```

- [ ] **Step 2: Run and watch it fail**

Add a `test_mentions` target to `tests/CMakeLists.txt` (sources: `test_mentions.cpp` and
`src/tasks/mentions.cpp` only — no Wt, no database; link `Catch2::Catch2WithMain` alone).

```bash
cmake --build build -j$(nproc) && ./build/tests/test_mentions
```

Expected: compile failure — no `tasks/mentions.hpp`.

- [ ] **Step 3: Write the header**

`src/tasks/mentions.hpp`:

```cpp
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace tasks
{
	// What the parser matches against. Deliberately id + display name only,
	// mirroring auth::user_db::capability_holder — which is already gated on
	// the actor and already withholds usernames from board users.
	struct roster_entry
	{
		long long   id{0};
		std::string display_name;
	};

	// Every account mentioned in `body`, in order of first appearance,
	// deduplicated, with `author_id` excluded.
	//
	// Mentions are `@` followed by a display name, NOT a username: sub-project
	// 2's list_users_with_capability withholds the login-name roster from
	// board users on purpose (a student calling it gets display names only),
	// and a @username affordance would reverse that decision.
	//
	// Four rules, each of which is a test in tests/test_mentions.cpp:
	//
	//  1. LONGEST match wins at each '@'. Display names are person-typed and
	//     one can be a prefix of another ("Alex Smith" / "Alex Smithers");
	//     the longer must win or the wrong person is notified.
	//  2. A display name shared by two accounts mentions BOTH. Picking one
	//     silently would be a coin flip that reaches the wrong person.
	//  3. Case-insensitive.
	//  4. The RAW body is parsed, so an @name inside a code fence still
	//     mentions. A false positive costs one unwanted notification; a
	//     missed mention costs the thing mentions exist for.
	//
	// Two hazards are accepted rather than defended against, both bounded by
	// display names being set by a manage_users holder and not self-chosen:
	// a superstring name wins wherever both apply, and a display name
	// containing '@' or leading punctuation may match unintendedly.
	//
	// Resolution happens at WRITE time and the ids are stored, so a later
	// rename does not rewrite history and no query ever re-parses text.
	std::vector<long long> parse_mentions(std::string_view                 body,
	                                      const std::vector<roster_entry>& roster,
	                                      long long                        author_id);
} // namespace tasks
```

- [ ] **Step 4: Write the implementation**

`src/tasks/mentions.cpp`:

```cpp
#include "mentions.hpp"

#include <algorithm>
#include <cctype>

namespace tasks
{
	namespace
	{
		bool matches_at(std::string_view body, std::size_t pos, std::string_view name)
		{
			if(name.empty() || pos + name.size() > body.size())
			{
				return false;
			}
			for(std::size_t i = 0; i < name.size(); ++i)
			{
				const auto a = std::tolower(static_cast<unsigned char>(body[pos + i]));
				const auto b = std::tolower(static_cast<unsigned char>(name[i]));
				if(a != b)
				{
					return false;
				}
			}
			return true;
		}
	} // namespace

	std::vector<long long> parse_mentions(std::string_view                 body,
	                                      const std::vector<roster_entry>& roster,
	                                      long long                        author_id)
	{
		std::vector<long long> out;

		for(std::size_t i = 0; i < body.size(); ++i)
		{
			if(body[i] != '@')
			{
				continue;
			}
			const std::size_t start = i + 1;

			// Rule 1: the longest display name that matches here.
			std::size_t best = 0;
			for(const auto& entry: roster)
			{
				if(entry.display_name.size() > best && matches_at(body, start, entry.display_name))
				{
					best = entry.display_name.size();
				}
			}
			if(best == 0)
			{
				continue;
			}

			// Rule 2: EVERY account whose name is that match, not the first.
			for(const auto& entry: roster)
			{
				if(entry.display_name.size() != best || !matches_at(body, start, entry.display_name))
				{
					continue;
				}
				if(entry.id == author_id)
				{
					continue; // a self-mention is not a notification
				}
				if(std::find(out.begin(), out.end(), entry.id) == out.end())
				{
					out.push_back(entry.id);
				}
			}

			// Skip the matched name, so a name containing '@' cannot match
			// a second time from inside itself. The loop's ++i does the last
			// step.
			i = start + best - 1;
		}

		return out;
	}
} // namespace tasks
```

- [ ] **Step 5: Run the tests**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_mentions
```

Expected: PASS, all cases.

- [ ] **Step 6: Mutation-check the two rules that carry the design**

```bash
# (a) Break longest-match: stop at the FIRST matching name.
#     Change `entry.display_name.size() > best` to `best == 0`.
touch src/tasks/mentions.cpp && cmake --build build -j$(nproc) && ./build/tests/test_mentions
```
Expected: **FAIL** on "longest match wins over a shorter prefix".

```bash
# (b) Break the duplicate rule: `break` after the first id is pushed.
```
Expected: **FAIL** on "a display name shared by two accounts mentions both". Restore both,
`touch`, rebuild, PASS.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/mentions.hpp src/tasks/mentions.cpp tests/test_mentions.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): parse_mentions, the pure @display-name parser

Split out like permissions_for(): a pure function over a roster and a body
can be pinned across every ambiguous case, where a parser inside the
comment widget could only be reached through it.

Mentions are display names, not usernames — 52c4a0e withholds the
login-name roster from board users on purpose, and a @username affordance
would reverse it. That choice brings ambiguity the tests enumerate rather
than assume away: longest match wins where one name is a prefix of
another, a display name shared by two accounts mentions both rather than
coin-flipping between them, matching is case-insensitive, and the raw
body is parsed so an @name in a code fence still mentions — a false
positive costs one notification, a missed mention costs the feature.

Two hazards accepted and documented in the header: a superstring name
wins wherever both apply, and a display name containing '@' may match
unintendedly. Both bounded by display names being coach-assigned.

Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
```

---

### Task 7: Wire mentions into posting a comment

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db_collab.cpp`
- Modify: `tests/test_task_comments.cpp` (the signature changes — update the existing calls)
- Modify: `tests/CMakeLists.txt` (add `mentions.cpp` to the tasks targets)

**Interfaces:**
- **Changes** Task 4's signature to
  `long long task_db::post_comment(long long task_id, long long author_id, const std::string& body, const std::vector<roster_entry>& roster)`.
  Update Task 4's tests to pass `{}` where they do not care about mentions. This is a
  deliberate signature change, not an oversight: a roster-less overload would let a caller
  silently post a comment whose mentions never resolve.
- Produces: `std::vector<long long> task_db::mentioned_in(long long comment_id)`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_task_comments.cpp`:

```cpp
TEST_CASE("a mention is stored and watches the mentioned member", "[comments][mentions]")
{
	temp_db        file{"tasks-comment-mention"};
	tasks::task_db db{file.path()};
	const std::vector<tasks::roster_entry> roster{{1, "Alice Nguyen"}, {2, "Ben Okoro"}};

	const auto task_id = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id =
	  db.post_comment(task_id, 9, "@Alice Nguyen can you measure this?", roster);
	REQUIRE(comment_id != 0);

	CHECK(db.mentioned_in(comment_id) == std::vector<long long>{1});
	CHECK(db.comments_for(task_id).front().mentioned_ids == std::vector<long long>{1});

	SECTION("the mentioned member now watches the task")
	{
		CHECK(db.watch_for(1, task_id).watching());
	}

	SECTION("so does the author, having engaged deliberately")
	{
		CHECK(db.watch_for(9, task_id).watching());
	}
}

TEST_CASE("a mention overturns an explicit unwatch", "[comments][mentions]")
{
	// The sticky-unwatch exception, end to end. Without it a mention aimed
	// at someone who had unwatched would go nowhere, and the sender would
	// get no signal it was ignored.
	temp_db        file{"tasks-comment-mention-reengage"};
	tasks::task_db db{file.path()};
	const std::vector<tasks::roster_entry> roster{{1, "Alice Nguyen"}};

	const auto task_id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(1, task_id, false);
	REQUIRE(db.watch_for(1, task_id).value == tasks::watch_state::kind::explicitly_off);

	REQUIRE(db.post_comment(task_id, 9, "@Alice Nguyen sorry, one more", roster) != 0);
	CHECK(db.watch_for(1, task_id).watching());
}

TEST_CASE("an ordinary comment does not overturn someone else's unwatch", "[comments][mentions]")
{
	// The other half: only a MENTION re-engages a third party. An unrelated
	// comment must leave the opt-out standing.
	temp_db        file{"tasks-comment-no-reengage"};
	tasks::task_db db{file.path()};
	const std::vector<tasks::roster_entry> roster{{1, "Alice Nguyen"}};

	const auto task_id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(1, task_id, false);

	REQUIRE(db.post_comment(task_id, 9, "moving this along", roster) != 0);
	CHECK_FALSE(db.watch_for(1, task_id).watching());
}

TEST_CASE("an unresolved mention stores nothing", "[comments][mentions]")
{
	temp_db        file{"tasks-comment-mention-miss"};
	tasks::task_db db{file.path()};
	const std::vector<tasks::roster_entry> roster{{1, "Alice Nguyen"}};

	const auto task_id    = db.create_task(minimal_task("Chassis mount"), 7);
	const auto comment_id = db.post_comment(task_id, 9, "@Alice Ngyuen typo", roster);
	REQUIRE(comment_id != 0);

	// No rows, and so no "Mentioned:" line — which is the author's only
	// signal that they got the name wrong.
	CHECK(db.mentioned_in(comment_id).empty());
	CHECK(db.comments_for(task_id).front().mentioned_ids.empty());
}
```

- [ ] **Step 2: Run and watch it fail**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_comments
```

Expected: compile failure — `post_comment` takes three arguments.

- [ ] **Step 3: Extend `post_comment`**

Change the signature in `task_db.hpp` (adding `#include "mentions.hpp"`), then in
`task_db_collab.cpp` insert, after `record_comment_event_locked(id, author_id, "posted", …)`
and before `t.commit()`:

```cpp
		// Mentions resolve HERE, inside the comment's own transaction, so a
		// comment and its mention rows are one atomic fact. The ids are
		// stored rather than the text re-parsed later, so a rename does not
		// rewrite history.
		const auto mentioned = parse_mentions(body, roster, author_id);
		for(const long long user_id: mentioned)
		{
			auto row        = std::make_unique<task_mention_record>();
			row->comment_id = id;
			row->user_id    = user_id;
			m_dbo.add(std::move(row));
		}
```

and after `t.commit()`:

```cpp
		// Both of these are deliberate re-engagement, so both use
		// engage_watch and overturn a stored false — unlike
		// consider_auto_watch, which respects one. A mention that could not
		// reach an unwatched member would be a control that silently does
		// nothing.
		//
		// After the commit, because engage_watch opens its own transaction.
		engage_watch(author_id, task_id);
		for(const long long user_id: mentioned)
		{
			engage_watch(user_id, task_id);
		}
```

`mentioned` must be declared before the transaction closes and still be in scope here — hoist
its declaration above `Wt::Dbo::Transaction t{m_dbo};` and assign inside.

Add `mentioned_in`:

```cpp
	std::vector<long long> task_db::mentioned_in(long long comment_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto rows =
		  m_dbo.find<task_mention_record>().where("comment_id = ?").bind(comment_id).orderBy("id").resultList();
		std::vector<long long> out;
		for(const auto& row: rows)
		{
			out.push_back(row->user_id);
		}
		t.commit();
		return out;
	}
```

- [ ] **Step 4: Update Task 4's existing calls**

Every `db.post_comment(id, actor, "…")` in `tests/test_task_comments.cpp` gains a final `{}`.

- [ ] **Step 5: Run the tests**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_comments
```

Expected: PASS.

- [ ] **Step 6: Mutation-check the re-engagement asymmetry**

```bash
# Swap engage_watch for consider_auto_watch on the mentioned ids.
touch src/tasks/task_db_collab.cpp && cmake --build build -j$(nproc)
./build/tests/test_task_comments
```

Expected: **FAIL** on "a mention overturns an explicit unwatch", while "an ordinary comment
does not overturn someone else's unwatch" still passes — which is exactly the pair that pins
the asymmetry. Restore, `touch`, rebuild, PASS.

- [ ] **Step 7: Commit**

```bash
git add src/tasks/task_db.hpp src/tasks/task_db_collab.cpp tests/test_task_comments.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): resolve mentions when a comment is posted

Mentions resolve inside the comment's own transaction, so a comment and
its mention rows are one atomic fact, and the resolved ids are stored
rather than the text re-parsed later — a rename does not rewrite history.

post_comment takes the roster explicitly rather than offering a
roster-less overload: the alternative lets a caller silently post a
comment whose mentions never resolve.

The author and everyone mentioned get engage_watch, not
consider_auto_watch — both are deliberate re-engagement, so both overturn
a stored unwatch, while an ordinary comment leaves a third party's
opt-out standing. The two tests around that asymmetry are what keep a
future refactor from collapsing the pair into one call.

Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
```

---

### Task 8: Notifications, derived from the history

There is no notification table. Unread activity for member *U* is computed at query time:

    rows of task_event and task_comment
      on tasks where task_watch(U, task).is_watching
      whose occurred_at > task_read_mark(U, task).last_read_at
      excluding rows where actor_id = U

Two properties follow, and they are the reason for choosing derivation over a stored feed:
editing a task watched by thirty people writes **one** `task_event`, not thirty notification
rows, inside a transaction already holding the write lock; and the feed **cannot drift** from
the history it reports, because it is the same rows.

**Mentions need no special case.** A mention writes its watch row inside the comment's own
transaction (Task 7), so by the time this query runs the mentioned member is a watcher like
any other. The only mention-specific work here is labelling the row `"mentioned"` rather than
`"commented"`, which is cosmetic.

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db_collab.cpp`
- Create: `tests/test_task_notifications.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces:
  - `std::vector<notification_entry> task_db::unread_for(long long user_id, std::size_t limit)`
    — newest first; `limit == 0` means no limit
  - `std::size_t task_db::unread_count(long long user_id)`
  - `void task_db::mark_read(long long user_id, long long task_id)`
  - `void task_db::mark_all_read(long long user_id)`

- [ ] **Step 1: Write the failing tests**

Create `tests/test_task_notifications.cpp`:

```cpp
// test_task_notifications — the derived feed. Nothing here is stored, so
// every assertion is really about the query agreeing with the history.
#include <catch2/catch_test_macros.hpp>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

TEST_CASE("you are not notified about a task you do not watch", "[notifications]")
{
	temp_db        file{"tasks-notify-unwatched"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.post_comment(id, 7, "starting on this", {}) != 0);

	CHECK(db.unread_count(99) == 0);
	CHECK(db.unread_for(99, 0).empty());
}

TEST_CASE("a watcher is notified about someone else's comment", "[notifications]")
{
	temp_db        file{"tasks-notify-comment"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "bolt pattern looks off", {}) != 0);

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().task_id == id);
	CHECK(unread.front().task_title == "Chassis mount");
	CHECK(unread.front().actor_id == 7);
	CHECK(unread.front().kind == "commented");
}

TEST_CASE("you are never notified about your own actions", "[notifications]")
{
	temp_db        file{"tasks-notify-self"};
	tasks::task_db db{file.path()};

	// 7 creates it, so 7 watches it — and must still hear nothing about
	// their own comment.
	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.watch_for(7, id).watching());
	REQUIRE(db.post_comment(id, 7, "note to self", {}) != 0);

	CHECK(db.unread_count(7) == 0);
}

TEST_CASE("a mention is labelled as one", "[notifications]")
{
	temp_db        file{"tasks-notify-mention"};
	tasks::task_db db{file.path()};
	const std::vector<tasks::roster_entry> roster{{99, "Alice Nguyen"}};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	REQUIRE(db.post_comment(id, 7, "@Alice Nguyen can you check", roster) != 0);

	// The mention watched her (Task 7), so no set_watching is needed here —
	// that is the point of the sticky rule, and this asserts it end to end.
	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().kind == "mentioned");
}

TEST_CASE("task edits and moves are notified too", "[notifications]")
{
	temp_db        file{"tasks-notify-events"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);

	const auto loaded = db.find_task(id);
	tasks::update_fields fields;
	fields.title = "Chassis mount v2";
	REQUIRE(db.update_task(id, fields, loaded->version, 7).has_value());

	const auto after = db.find_task(id);
	REQUIRE(db.move_task(id, tasks::status::in_progress, 0, after->version, 7).has_value());

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 2);
	// Newest first.
	CHECK(unread[0].kind == "moved");
	CHECK(unread[1].kind == "edited");
}

TEST_CASE("marking a task read clears it and nothing else", "[notifications]")
{
	temp_db        file{"tasks-notify-mark"};
	tasks::task_db db{file.path()};

	const auto first  = db.create_task(minimal_task("Chassis mount"), 7);
	const auto second = db.create_task(minimal_task("Intake"), 7);
	db.set_watching(99, first, true);
	db.set_watching(99, second, true);
	REQUIRE(db.post_comment(first, 7, "one", {}) != 0);
	REQUIRE(db.post_comment(second, 7, "two", {}) != 0);
	REQUIRE(db.unread_count(99) == 2);

	db.mark_read(99, first);

	const auto unread = db.unread_for(99, 0);
	REQUIRE(unread.size() == 1);
	CHECK(unread.front().task_id == second);
}

TEST_CASE("activity after a read mark is unread again", "[notifications]")
{
	// The watermark is a point in time, not a flag. Without this, marking
	// read once would silence a task forever.
	temp_db        file{"tasks-notify-rewatermark"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	db.mark_read(99, id);
	REQUIRE(db.unread_count(99) == 0);

	// A WDateTime comparison at one-second resolution needs the second
	// comment to land in a later second than the mark.
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	REQUIRE(db.post_comment(id, 7, "two", {}) != 0);

	CHECK(db.unread_count(99) == 1);
}

TEST_CASE("mark_all_read clears every watched task", "[notifications]")
{
	temp_db        file{"tasks-notify-mark-all"};
	tasks::task_db db{file.path()};

	const auto first  = db.create_task(minimal_task("Chassis mount"), 7);
	const auto second = db.create_task(minimal_task("Intake"), 7);
	db.set_watching(99, first, true);
	db.set_watching(99, second, true);
	REQUIRE(db.post_comment(first, 7, "one", {}) != 0);
	REQUIRE(db.post_comment(second, 7, "two", {}) != 0);

	db.mark_all_read(99);
	CHECK(db.unread_count(99) == 0);
}

TEST_CASE("an explicit unwatch silences a task", "[notifications]")
{
	temp_db        file{"tasks-notify-unwatch"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	REQUIRE(db.post_comment(id, 7, "one", {}) != 0);
	REQUIRE(db.unread_count(99) == 1);

	db.set_watching(99, id, false);
	CHECK(db.unread_count(99) == 0);
}

TEST_CASE("the limit caps the list but not the count", "[notifications]")
{
	// The badge shows a total and a few rows; they must not disagree.
	temp_db        file{"tasks-notify-limit"};
	tasks::task_db db{file.path()};

	const auto id = db.create_task(minimal_task("Chassis mount"), 7);
	db.set_watching(99, id, true);
	for(int i = 0; i < 5; ++i)
	{
		REQUIRE(db.post_comment(id, 7, "comment " + std::to_string(i), {}) != 0);
	}

	CHECK(db.unread_count(99) == 5);
	CHECK(db.unread_for(99, 3).size() == 3);
	CHECK(db.unread_for(99, 0).size() == 5);
}
```

Add `#include <chrono>` and `#include <thread>` at the top.

- [ ] **Step 2: Run and watch it fail**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_notifications
```

Expected: compile failure on `unread_for`.

- [ ] **Step 3: Implement**

Append to `src/tasks/task_db_collab.cpp`:

```cpp
	std::vector<notification_entry> task_db::unread_for(long long user_id, std::size_t limit)
	{
		Wt::Dbo::Transaction t{m_dbo};

		// One query per watched task rather than a single union across the
		// whole board. Deliberate: the board is fifty people and hundreds of
		// tasks, and a per-task loop is legible enough to check by reading —
		// which matters more here than a query plan, because this is derived
		// data whose correctness argument is "it agrees with the history".
		auto watched = m_dbo.find<task_watch_record>()
		                 .where("user_id = ? and is_watching = ?")
		                 .bind(user_id)
		                 .bind(true)
		                 .resultList();

		std::vector<notification_entry> out;

		for(const auto& watch: watched)
		{
			const long long task_id = watch->task_id;

			auto task = m_dbo.find<task_record>().where("id = ?").bind(task_id).resultValue();
			if(!task)
			{
				continue; // a watch outliving its task notifies nobody
			}

			// A missing read mark means EVERYTHING on this task is unread.
			auto mark = m_dbo.find<task_read_mark_record>()
			              .where("user_id = ? and task_id = ?")
			              .bind(user_id)
			              .bind(task_id)
			              .resultValue();
			const bool          has_mark = mark.get() != nullptr;
			const Wt::WDateTime since    = has_mark ? mark->last_read_at : Wt::WDateTime{};

			auto events =
			  m_dbo.find<task_event_record>().where("task_id = ?").bind(task_id).resultList();
			for(const auto& event: events)
			{
				if(event->actor_id == user_id)
				{
					continue; // never your own actions
				}
				if(has_mark && event->occurred_at <= since)
				{
					continue;
				}
				out.push_back(notification_entry{task_id, task->title, event->actor_id,
				                                 event->event_type, event->occurred_at});
			}

			auto comments =
			  m_dbo.find<task_comment_record>().where("task_id = ?").bind(task_id).resultList();
			for(const auto& comment: comments)
			{
				if(comment->author_id == user_id)
				{
					continue;
				}
				if(has_mark && comment->created_at <= since)
				{
					continue;
				}
				// "mentioned" rather than "commented" when this comment named
				// them. Cosmetic — the watch row (written by post_comment)
				// is what actually got them here.
				auto mention = m_dbo.find<task_mention_record>()
				                 .where("comment_id = ? and user_id = ?")
				                 .bind(comment.id())
				                 .bind(user_id)
				                 .resultValue();
				out.push_back(notification_entry{task_id, task->title, comment->author_id,
				                                 mention ? "mentioned" : "commented",
				                                 comment->created_at});
			}
		}
		t.commit();

		std::sort(out.begin(), out.end(),
		          [](const notification_entry& a, const notification_entry& b) {
			          return a.occurred_at > b.occurred_at; // newest first
		          });

		if(limit != 0 && out.size() > limit)
		{
			out.resize(limit);
		}
		return out;
	}

	std::size_t task_db::unread_count(long long user_id)
	{
		// Deliberately the same computation, uncapped: a badge showing a
		// total and a dropdown showing a few rows must never disagree about
		// what is unread.
		return unread_for(user_id, 0).size();
	}

	void task_db::mark_read(long long user_id, long long task_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<task_read_mark_record>()
		             .where("user_id = ? and task_id = ?")
		             .bind(user_id)
		             .bind(task_id)
		             .resultValue();
		const auto now = Wt::WDateTime::currentDateTime();
		if(row)
		{
			row.modify()->last_read_at = now;
		}
		else
		{
			auto fresh          = std::make_unique<task_read_mark_record>();
			fresh->user_id      = user_id;
			fresh->task_id      = task_id;
			fresh->last_read_at = now;
			m_dbo.add(std::move(fresh));
		}
		t.commit();
	}

	void task_db::mark_all_read(long long user_id)
	{
		for(const auto task_id: watched_task_ids(user_id))
		{
			mark_read(user_id, task_id);
		}
	}
```

Add the private helper `std::vector<long long> task_db::watched_task_ids(long long user_id)`
returning every `task_watch` row with `is_watching` true, declared in `task_db.hpp`'s private
section.

- [ ] **Step 4: Run the tests**

```bash
cmake --build build -j$(nproc) && ./build/tests/test_task_notifications
```

Expected: PASS.

- [ ] **Step 5: Mutation-check the self-exclusion and the watermark**

```bash
# (a) Drop the `event->actor_id == user_id` guard.
```
Expected: **FAIL** on "you are never notified about your own actions".

```bash
# (b) Treat a missing mark as "nothing unread" (has_mark ? … : skip).
```
Expected: **FAIL** on "a watcher is notified about someone else's comment" — a member with no
mark would see nothing at all, which is the silent-empty-feed failure. Restore both, `touch`,
rebuild, PASS.

- [ ] **Step 6: Commit**

```bash
git add src/tasks/task_db.hpp src/tasks/task_db_collab.cpp tests/test_task_notifications.cpp tests/CMakeLists.txt
git commit -m "feat(tasks): the derived notification feed and its read watermark

No notification table. Unread activity is computed from task_event and
task_comment against a per-task watermark, so editing a task watched by
thirty people writes one event rather than thirty notification rows, and
the feed cannot drift from the history it reports — it is the same rows.

Mentions need no special case in the query: post_comment already wrote
the watch row inside the comment's transaction, so a mentioned member is
a watcher like any other by the time this runs. The 'mentioned' label is
cosmetic.

unread_count is the same computation as unread_for, uncapped, so a badge
total and a dropdown list can never disagree about what is unread.

A missing read mark means everything on that task is unread, not nothing
— the inverse is a silently empty feed for every member who has never
marked anything, which is the failure the mutation check pins.

Co-Authored-By: Claude Opus 5 <noreply@anthropic.com>"
```

---

### Task 9: The comment thread widget

**Files:**
- Create: `src/tasks/comment_thread.hpp`, `src/tasks/comment_thread.cpp`
- Modify: `src/tasks/task_editor.{hpp,cpp}` (mount it, and the Watch button)
- Create: `tests/test_comment_thread.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `task_db::comments_for`, `post_comment`, `edit_comment`, `delete_comment`,
  `watch_for`, `set_watching`, `auth::user_db::list_users_with_capability`,
  `content::markdown_to_html`.
- Produces: `class tasks::comment_thread : public Wt::WContainerWidget`, constructed
  `comment_thread(task_db&, long long task_id, const permissions&, auth::capability_set, long long viewer_id, auth::user_db&)`.

**Markup contract** (what the tests and axe assert):

```html
<section class="comment-thread" aria-labelledby="…">
  <h2 id="…">Comments</h2>
  <ul>
    <li>
      <p class="comment-byline">Alice Nguyen · 18 Aug 2026, 14:03</p>
      <div class="comment-body"><!-- markdown_to_html, XHTML format --></div>
      <p class="comment-mentions">Mentioned: Ben Okoro</p>
      <button>Edit</button> <button>Delete</button>
    </li>
  </ul>
  <form>… textarea … <button>Post comment</button></form>
</section>
```

Rules, each of which is a test:

- **`setTextFormat(Plain)` BEFORE `setText()`** on every byline, name and mention line. This
  shipped four times in this repository; a display name containing a script vector is real
  person-typed data, and the wrong order drops content from the **stored** text.
- **The body goes through `content::markdown_to_html`** and is handed to
  `Wt::TextFormat::XHTML`. `markdown_to_html` runs cmark **without** `CMARK_OPT_UNSAFE`, which
  is what suppresses raw inline HTML and `javascript:` hrefs. That property is load-bearing
  for member-authored text; `tests/test_markdown.cpp` already pins it.
- **The "Mentioned:" line renders only when `mentioned_ids` is non-empty**, and resolves ids to
  *current* display names, falling back to "a removed member" as `history_view` does. Its
  absence is the author's only signal that a typo'd mention resolved to nobody.
- **A soft-deleted comment renders as "Comment deleted"** with no body and no Edit/Delete —
  the row is still in the list, so the thread reads coherently.
- **Edit and Delete appear only for the author or a `manage_tasks` holder**, and authority is
  re-derived at write time, never trusted from render time.

- [ ] **Step 1: Write the failing widget tests**

Create `tests/test_comment_thread.cpp` using `Wt::Test::WTestEnvironment`, as
`tests/test_staff_section.cpp` does. Cover, one `TEST_CASE` each:

```cpp
TEST_CASE("a comment renders its author's display name as plain text", "[comment_thread]")
// Build the widget with a display name of "<script>alert(1)</script>Alice" and
// assert the STORED text still contains "<script>" — i.e. setTextFormat(Plain)
// ran before setText(). Mirror tests/test_members_section.cpp's existing pin.

TEST_CASE("a markdown link in a body renders as an anchor", "[comment_thread]")
TEST_CASE("raw HTML in a body does not render as markup", "[comment_thread]")
TEST_CASE("the Mentioned line lists resolved names", "[comment_thread]")
TEST_CASE("the Mentioned line is absent when nothing resolved", "[comment_thread]")
TEST_CASE("a mention of a removed account renders as 'a removed member'", "[comment_thread]")
TEST_CASE("a deleted comment keeps its place and loses its controls", "[comment_thread]")
TEST_CASE("a member sees Edit only on their own comment", "[comment_thread]")
TEST_CASE("a manage_tasks holder sees Edit on every comment", "[comment_thread]")
TEST_CASE("posting refreshes the thread and clears the form", "[comment_thread]")
```

- [ ] **Step 2: Run and watch them fail** — `./build/tests/test_comment_thread`

- [ ] **Step 3: Implement `comment_thread`**, following `src/tasks/task_editor.cpp`'s
  established shape: a `rebuild()` that tears down and repopulates a body container, so the
  widget renders identically on a fresh request and after any action. Resolve actor ids to
  names through the same long-lived `auth::user_db&` member `task_editor` holds — **never**
  capture the `render_context`, which is a stack local that dies when the render returns
  (`tasks_shell.cpp` records the use-after-return this caused in Part A).

- [ ] **Step 4: Add the Watch/Unwatch button to `task_editor`**

A single toggle whose label and `aria-pressed` follow `watch_for(viewer_id, task_id)`.
Pressing it calls `set_watching(viewer_id, task_id, !watching)` — the **explicit** path, which
stores the negative.

- [ ] **Step 5: Run the tests, then the suite** — `./build/tests/test_comment_thread && ctest --test-dir build`

- [ ] **Step 6: Mutation-check the text-format ordering**

Swap `setTextFormat`/`setText` on the byline, `touch`, rebuild. Expected: **FAIL** on the
plain-text test. Restore.

- [ ] **Step 7: Commit** — `feat(tasks): the comment thread, with its Mentioned line`

---

### Task 10: `/tasks/notifications`

**Files:**
- Create: `src/tasks/notifications_view.{hpp,cpp}`
- Modify: `src/tasks/tasks_routes.hpp` (a fourth screen), `src/tasks/tasks_shell.cpp` (route it)
- Modify: `tests/test_tasks_routing.cpp`, `tests/test_tasks_shell.cpp`

**Interfaces:**
- Produces: `class tasks::notifications_view : public Wt::WContainerWidget`, constructed
  `notifications_view(task_db&, long long viewer_id, auth::user_db&)`.

- [ ] **Step 1: Add the screen to `tasks_screens`**

```cpp
	inline constexpr std::array<screen_info, 4> tasks_screens{{
	  {screen::board, "/tasks", "Board", false},
	  {screen::timeline, "/tasks/timeline", "Timeline", false},
	  // requires_manage is false: every board user has notifications. The
	  // sub-nav link carries the unread count as real text, added by the
	  // shell, because a bare numeric badge says nothing to a screen reader.
	  {screen::notifications, "/tasks/notifications", "Notifications", false},
	  {screen::settings, "/tasks/settings", "Settings", true},
	}};
```

Add `notifications` to `enum class screen`. `tests/test_tasks_routing.cpp` already asserts
that named screens resolve before the numeric id and that a non-numeric unknown segment yields
0 — extend it with `/tasks/notifications`.

- [ ] **Step 2: Write the failing view tests** covering: newest first; the empty state renders
  a real sentence rather than an empty `<ul>`; "Mark all as read" empties the list; each row
  links to `/tasks/<id>` as a **real anchor** (working with JS off and middle-clickable, the
  same rule the board's cards follow); an actor id with no account renders "a removed member".

- [ ] **Step 3: Implement**, mirroring `src/tasks/timeline_view.cpp`'s structure. Rows are
  `<li>` in a `<ul>` inside a `<section>` with an `<h2>`.

- [ ] **Step 4: Route it in `tasks_shell.cpp`**, following the existing `screen::timeline`
  branch exactly. Gate: `use_task_board`, i.e. no extra check beyond the one
  `try_tasks_path` already applies.

- [ ] **Step 5: Run tests; Step 6: mutation-check the empty state; Step 7: commit.**

---

### Task 11: The header badge, without teaching `site_shell` about sessions

**Files:**
- Create: `src/tasks/notification_badge.{hpp,cpp}`
- Modify: `src/widgets/site_shell.{hpp,cpp}`, `src/northtown_app.cpp`
- Create: `tests/test_notification_badge.cpp`

**Interfaces:**
- Produces: `class tasks::notification_badge : public Wt::WContainerWidget`, constructed
  `notification_badge(task_db&, long long viewer_id, auth::user_db&)`.
- **Changes** `site_shell`'s constructor to
  `site_shell(std::vector<nav_item> items, std::unique_ptr<Wt::WWidget> header_extra = nullptr)`.

**Why the widget is injected rather than built by the shell.** `site_shell` renders every page
on this site, including public ones. Giving it a session and a `task_db` would put tasks
knowledge — and a tasks query — on the home page, the robot pages and the contact form.
`northtown_app` already knows the session; it decides whether to construct a badge at all, and
hands the shell an opaque widget or `nullptr`. A public page therefore renders exactly what it
renders today.

**The disclosure contract** (the part axe cannot check, so the tests must):

- A `<button>` with `aria-expanded="false"` and an accessible name carrying the **count as
  words** — `"Notifications, 3 unread"` — never a bare numeral.
- Pressing it renders the panel and sets `aria-expanded="true"`.
- **Escape closes it and returns focus to the button.** This is the same pattern as the
  board's move menu; reuse its implementation rather than writing a second one.
- With zero unread, the button still renders (a control that appears and disappears is worse
  than one that says "no unread notifications").

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("the badge names its count in words", "[badge]")
TEST_CASE("the panel is collapsed until pressed, and aria-expanded tracks it", "[badge]")
TEST_CASE("Escape closes the panel and restores focus to the button", "[badge]")
TEST_CASE("the panel lists at most five, newest first", "[badge]")
TEST_CASE("with nothing unread the button still renders and says so", "[badge]")
TEST_CASE("a viewer without use_task_board gets no badge at all", "[badge]")
```

That last one is asserted at `northtown_app`'s decision point, not inside the widget — the
widget is never constructed for such a viewer.

- [ ] **Step 2: Run and watch them fail.**

- [ ] **Step 3: Give `site_shell` an optional header widget**

```cpp
	// An already-built widget placed in the header, or nullptr.
	//
	// Deliberately opaque: site_shell renders every page on this site,
	// including public ones, and giving it a session and a task_db would put
	// a tasks query on the home page and the contact form. northtown_app
	// knows the session and decides whether to construct anything; the shell
	// only finds a place for it.
	explicit site_shell(std::vector<nav_item> items, std::unique_ptr<Wt::WWidget> header_extra = nullptr);
```

- [ ] **Step 4: Implement the badge**, reusing the move menu's disclosure helper.

- [ ] **Step 5: Construct it in `northtown_app`** only when the session is signed in **and**
  holds `use_task_board`.

- [ ] **Step 6: Run the suite** — `ctest --test-dir build`. `test_nav_model` and every page
  test construct `site_shell`; the defaulted parameter keeps them compiling unchanged.

- [ ] **Step 7: Mutation-check the focus restoration** — remove the focus call, `touch`,
  rebuild. Expected: **FAIL** on the Escape test. Restore.

- [ ] **Step 8: Commit** — `feat(tasks): the notification badge, injected into site_shell`

---

### Task 12: Task board preferences on `/members`

**Files:**
- Modify: `src/widgets/members_section.{hpp,cpp}`
- Modify: `tests/test_members_section.cpp`

There is **no generic preferences page** in this project; the `/members` account panel
(`build_account_panel()`) is where per-account state already lives, so the section goes there
rather than inventing a route.

**Interfaces:**
- `members_section` gains `tasks::task_db&` and `auth::capability_set` parameters. Take them
  **individually**, not as a `render_context` — that struct is a stack temporary owned by the
  page controller and is gone by the time any click handler runs, which the class comment
  already records.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("a board user sees the task preferences section", "[members]")
TEST_CASE("a parent account sees no task preferences section", "[members]")
TEST_CASE("both preferences default to checked", "[members]")
TEST_CASE("saving a preference persists it", "[members]")
TEST_CASE("the section has a heading and both boxes have labels", "[members]")
```

- [ ] **Step 2: Run, watch fail. Step 3:** add a `build_task_preferences()` called from
  `build_account_panel()`, gated on `auth::can(caps, auth::capability::use_task_board)`.
  Two `WCheckBox`es with real `<label>` elements and a Save button, following the account
  panel's existing heading level (`h2` — see its comment on why the gate section's own heading
  is empty).

- [ ] **Step 4–6:** run, mutation-check the capability gate (remove it and confirm the parent
  test fails), commit.

---

### Task 13: `attachment_guard` — the allow-list

**Files:**
- Create: `src/tasks/attachment_guard.{hpp,cpp}`
- Create: `tests/test_attachment_guard.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces:
```cpp
namespace tasks
{
	enum class attachment_error
	{
		none,
		empty,
		too_large,
		// Sniffed as an image but the bytes are malformed, or claims an
		// image extension and is not one.
		not_an_image,
		// Not an image, and the extension is not on the allow-list.
		disallowed_type,
		// The client filename has no usable stem or extension.
		bad_name,
	};

	struct accepted_attachment
	{
		std::string kind;         // "jpeg" | "png" | the allow-listed extension, no dot
		std::string bytes;        // images are re-emitted stripped; others pass through
		std::string display_name; // the client's filename, base name only
	};

	inline constexpr std::size_t max_attachment_bytes = media::max_upload_bytes; // 8 MB

	// The allow-list. A list precisely so that growing it is a deliberate
	// edit rather than an absence of one — the difference between hosting
	// files a shop needs and hosting arbitrary attacker-chosen bytes at a
	// URL reachable by every board member.
	bool is_allowed_extension(std::string_view filename);

	std::expected<accepted_attachment, attachment_error>
	accept_attachment(const std::string& client_filename, std::string_view bytes);
}
```

**The order of checks matters and is asserted:** size, then **sniff**, then extension. Sniff
comes before the extension check so that a real JPEG named `.step` is handled as the image it
is (stripped of metadata) rather than stored raw — an extension is attacker-chosen and the
magic bytes are not. `media::sniff` and `media::strip_image` are reused wholesale; this task
adds no new binary parsing.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("a JPEG is accepted and stripped of metadata", "[attachment]")
// Reuse tests/png_fixtures.hpp and the JPEG fixtures test_upload_guard.cpp
// already builds. Assert the returned bytes no longer contain the EXIF
// marker the fixture carries — a student photographing a part in the shop
// is uploading the school's GPS coordinates.

TEST_CASE("a PNG is accepted and stripped", "[attachment]")
TEST_CASE("a .step file is accepted by extension and passes through byte for byte", "[attachment]")
TEST_CASE("a .pdf, .stl, .f3d, .csv and .txt are each accepted", "[attachment]")
TEST_CASE("a .exe is refused as disallowed_type", "[attachment]")
TEST_CASE("a .html is refused as disallowed_type", "[attachment]")
// The one that matters most: markup served to a browser is the whole of
// stored XSS, and the CSP is the second line of defence, not the first.

TEST_CASE("a file named .png that is not a PNG is refused as not_an_image", "[attachment]")
// An extension is attacker-chosen. Refused rather than falling through to
// the allow-list, which would store it as an inert '.png' blob.

TEST_CASE("a real JPEG named .step is treated as an image", "[attachment]")
// Sniff before extension: the bytes are the truth, so it is stripped.

TEST_CASE("a file over 8 MB is refused as too_large", "[attachment]")
TEST_CASE("an empty upload is refused", "[attachment]")
TEST_CASE("a filename with path components keeps only its base name", "[attachment]")
// "../../etc/passwd" and "C:\\evil\\x.step" must not travel into display_name.

TEST_CASE("a filename with no extension is refused as bad_name", "[attachment]")
TEST_CASE("extension matching is case-insensitive", "[attachment]")
// A phone emits IMG_1234.JPG; CAD tools emit .STEP.
```

- [ ] **Step 2: Run and watch fail. Step 3: implement**, with the allow-list as a single
  `constexpr std::array<std::string_view, 6>` carrying `step`, `stl`, `f3d`, `pdf`, `csv`,
  `txt`, and a comment naming it as the security boundary it is.

- [ ] **Step 4: Run. Step 5: mutation-check** — remove the sniff and let extension alone
  decide; expected **FAIL** on "a file named .png that is not a PNG". Restore.

- [ ] **Step 6: Commit** — `feat(tasks): the attachment allow-list and its type guard`

---

### Task 14: `/attachment/`, the tenth claimed prefix

**Files:**
- Create: `src/tasks/attachment_resource.{hpp,cpp}`
- Modify: `src/paths.hpp`, `src/main.cpp`
- Modify: `tests/test_paths.cpp`, `tests/test_seed_loader.cpp`
- Create: `tests/test_attachment_resource.cpp`

**Why the prefix is `/attachment/` and not `/attachments/` or `/files/`:** the same reason
`paths.hpp` records at length for `/asset/`. Wt's httpd claims a mounted resource's prefix
**before** the request reaches the application, so a page seeded with a colliding slug is
unreachable by URL, silently, with no redirect. It must not collide with any of the 19 real
indexed URLs from the live site.

- [ ] **Step 1: Reserve the prefix**

In `src/paths.hpp`:

```cpp
	// Task attachments. Must not collide with any of the 19 real indexed
	// URLs from the live site — see media_prefix's comment for the full
	// mechanism: Wt's httpd answers under a mounted resource's prefix before
	// the request reaches the application, so a page with this slug would be
	// permanently unreachable with no redirect.
	inline constexpr std::string_view attachment_prefix = "/attachment/";
```

and extend `claimed_prefixes` to `std::array<std::string_view, 10>`, adding
`attachment_prefix` after `tasks_prefix`. **That is the whole reservation** —
`reserved_slugs()` derives the seed-time check from this list, so `seed_loader.cpp` starts
refusing a page slugged `attachment` with no further edit. Add an assertion to
`tests/test_paths.cpp` that `reserved_slugs()` contains `"attachment"`, and to
`tests/test_seed_loader.cpp` that a page with that slug is refused.

- [ ] **Step 2: Write the failing resource tests**

```cpp
TEST_CASE("a stored attachment is served with the hardened CSP", "[attachment_resource]")
// default-src 'none'; style-src 'unsafe-inline'; sandbox — identical to
// media_resource's, for the same reason: the store holds member-uploaded
// bytes and a document opened at a URL must be inert.

TEST_CASE("every response carries X-Content-Type-Options: nosniff", "[attachment_resource]")
TEST_CASE("a non-image is served Content-Disposition: attachment", "[attachment_resource]")
// So a .step downloads rather than attempting to render.

TEST_CASE("an image is served inline with its sniffed content type", "[attachment_resource]")
TEST_CASE("a path escaping the attachment directory is refused", "[attachment_resource]")
// "../manifest.json" must not resolve. media_resource::safe_resolve is the
// model; reuse its containment rule rather than writing a second one.

TEST_CASE("an unknown id is a 404, not a directory listing", "[attachment_resource]")
TEST_CASE("the headers are set on the refusal path too", "[attachment_resource]")
// tier-2's draft set them only on success; known-issues records it.
```

- [ ] **Step 3: Implement**, storing under `media/tasks/` — outside git like all of `media/` —
  with `stored_name` derived from the row id and never from the client.

- [ ] **Step 4: Mount it in `src/main.cpp`**, beside the existing
  `server.addResource(media_serving, std::string{paths::media_prefix});` at `:426`.

- [ ] **Step 5: Add the Caddyfile block.** In production Caddy answers first, so an
  application-only header vanishes at cutover — the same two-places rule
  `docs/known-issues.md` records for `/asset/img/*`. Add a `handle_path /attachment/*` block
  carrying an identical CSP, `nosniff`, and `Content-Disposition`, with a comment saying it
  must stay in step. **Mark it a cutover blocker.**

- [ ] **Step 6: Run tests, mutation-check the containment rule, commit.**

---

### Task 15: Attachments on the thread, and the `alt` rule

**Files:**
- Modify: `src/tasks/comment_thread.{hpp,cpp}`, `src/tasks/task_db_collab.cpp`
- Modify: `tests/test_comment_thread.cpp`

**The rule, exactly.** Alt text is **optional** for the uploader — unlike the media manifest,
whose startup gate refuses an empty one. A manifest image goes to the open web; a task
attachment is a working photo behind the members gate, and requiring a description of every
shop photograph would mostly be paid in empty-string evasions.

**This must never put an unlabelled image on a page.** An `<img>` with **no `alt` attribute
at all** is a direct `image-alt` failure and this project runs axe with zero exclusions. So:

```html
<figure class="attachment">
  <img src="/attachment/12" alt="">          <!-- or the uploader's text -->
  <figcaption>chassis-bracket-v3.jpg · 1.2 MB · Alice Nguyen</figcaption>
</figure>
```

- When the uploader supplies alt text, it becomes `alt`.
- When they do not, `alt=""` — the correct explicit marker for an image whose adjacent visible
  text already names it. It prevents a screen reader announcing the filename twice, and axe
  accepts it because it is a deliberate statement rather than an omission.
- **The `<figcaption>` is not optional**, ever. It is what carries the filename to everyone,
  and it is what makes `alt=""` honest rather than a loophole.

The consequence, recorded rather than glossed: a member who cannot see the photograph gets the
filename, uploader and date, and not the contents. Accepted knowingly for internal files, and
**not** a precedent for the public site.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("an image with no alt text renders alt=\"\", never a missing attribute", "[attachment][a11y]")
// Assert the attribute is PRESENT and empty. A test checking only that alt
// text is optional would pass against markup that omits the attribute —
// which is the axe failure this rule exists to avoid.

TEST_CASE("an image with alt text renders it", "[attachment][a11y]")
TEST_CASE("every attachment renders a figcaption naming the file", "[attachment][a11y]")
TEST_CASE("a non-image renders as a download link, not an img", "[attachment]")
TEST_CASE("the upload form does not require alt text to submit", "[attachment]")
TEST_CASE("a refused upload explains which rule it broke", "[attachment]")
```

- [ ] **Step 2–6:** run/fail, implement (`attachments_for`, `add_attachment`,
  `delete_attachment` in `task_db_collab.cpp`; the form and rendering in `comment_thread`),
  run, mutation-check by **removing the `alt` attribute entirely** and confirming the first
  test fails, commit.

---

### Task 16: Styles, e2e fixtures, axe, and the keyboard suite

**Files:**
- Modify: `resources/scss/` (a partial per new surface, following the existing file naming)
- Modify: `e2e/specs/tasks.spec.ts`, `e2e/global-setup.ts`

**The fixtures must be populated.** `docs/known-issues.md` records the tier-2 coverage hole
where renderers were scanned only in their empty state, closed by sub-project 3's Task 17. The
same trap is fully available here: an empty thread and a zero badge pass axe trivially and
prove nothing.

Fixtures need: a thread with several comments; **a soft-deleted comment**; a comment with a
**"Mentioned:" line**; a comment with a markdown link; **an image attachment with alt text and
one without**; a non-image attachment; a member with unread notifications and one with none;
and the badge in **both** collapsed and expanded states.

- [ ] **Step 1: Write the SCSS.** The compiled-CSS contrast gate in `ctest` applies to every
  text colour introduced here. Type colours remain borders, not backgrounds — the moment a
  colour sits *behind* text, the gate applies to it too.

- [ ] **Step 2: Extend the e2e fixtures** in `global-setup.ts` to create the rows above.

- [ ] **Step 3: Add the axe scan** over `/tasks/<id>` with a populated thread, and over
  `/tasks/notifications`, with **zero exclusions**.

- [ ] **Step 4: Write the keyboard tests** — the three things axe cannot see:

```ts
test('the notification badge opens, closes on Escape, and returns focus', …)
test('the badge announces its count as text, not a bare numeral', …)
test('posting a comment moves focus to the new comment, not the top of the page', …)
```

- [ ] **Step 5: Run** `cd e2e && npm test`. If the browser is missing, that is the **MCP**
  browser, not Playwright's — verify before concluding the gate cannot run.

- [ ] **Step 6: Commit.**

---

### Task 17: Documentation

**Files:** `README.md`, `docs/known-issues.md`, `CLAUDE.md`

- [ ] **Step 1: `README.md`** — a section on comments, watching, notifications and
  attachments, mirroring "Administering the site". Include: how watching is acquired and lost,
  that mentions use display names, and that `media/tasks/` is outside git like the rest of
  `media/`.

- [ ] **Step 2: `docs/known-issues.md` — correct the CSP paragraph.** It currently says
  "grep the tree; the only CSP in this codebase is that one, scoped to `/asset/`". **That is
  wrong.** The `Caddyfile` carries a site-wide `header` block with
  `default-src 'self'; img-src 'self' data:; style-src 'self' 'unsafe-inline'; script-src 'self' 'unsafe-inline'`,
  so external images in a task description **are** blocked in production and the spec's
  reasoning holds as written. Replace the paragraph with what is actually true: that block
  shares the `/asset/img/*` block's caveat — the `Caddyfile` is an unwired stub no test ever
  starts, so its `script-src 'unsafe-inline'` line, which Wt's inline bootstrap depends on,
  has never been executed anywhere. Mirroring the policy app-side would close that and give
  the e2e suite its first coverage of the production policy; it is deliberately left to its
  own branch.

- [ ] **Step 3: `docs/known-issues.md` — mark the two Part A defects CLOSED**, in the
  established `~~struck~~` **CLOSED by** style, naming Tasks 1 and 2.

- [ ] **Step 4: `docs/known-issues.md` — record what Part B still does not do:** attendance,
  outbound email, the archiving UI (still no way to create an archived task, so the axe
  fixtures still contain none), and **drag-and-drop — deferred, still wanted**, with its two
  conditions: the move menu stays canonical, and a drop must preserve the live region and
  focus restoration.

- [ ] **Step 5: `docs/known-issues.md` — the new operational notes:** that an explicit unwatch
  is sticky but a mention overturns it; that a typo'd mention fails silently except for the
  absent "Mentioned:" line; that attachment alt text is optional and what that costs; that
  `media/tasks/` is a second directory outside git; and that the **first migration** now
  exists, so `northtown.db` upgrades rather than being re-seeded.

- [ ] **Step 6: `CLAUDE.md`** — add `attachment` to the reserved-prefix list (now ten), note
  `media/tasks/`, and strengthen the `northtown.db` warning: it now holds the task board's
  comments, watch state, read marks and attachment rows as well, none of it reproducible from
  `content/*.json`.

- [ ] **Step 7: Commit.**

---

## Self-Review

Run against the spec after the plan is written; findings fixed inline.

**Spec coverage.** Every Part B amendment section maps to a task: drag-and-drop deferral →
Task 17 Step 4 (documented, not built); watching → Tasks 3, 5; notifications → Tasks 3, 8, 10,
11; comments as a separate concurrency axis → Task 4; mentions → Tasks 6, 7, 9; attachments →
Tasks 13, 14, 15; surfaces → Tasks 10, 11, 12; the two Part A defects → Tasks 1, 2; the CSP
correction → Task 17 Step 2; testing targets → distributed, with the axe-fixture population
requirement in Task 16.

**Gap found and closed:** the spec's data model requires the seven tables to reach an
*existing* database, which no spec section discusses because no domain in this project had
ever needed a migration. Task 3 exists for that, and its schema-equality test is the plan's
single highest-value assertion.

**Type consistency.** `task_db::post_comment` gains its `roster` parameter in Task 7 and Task
4's tests are updated in the same task — flagged there explicitly rather than left as a
surprise. `watch_state::kind` is `absent`/`on`/`explicitly_off` throughout. `notification_entry`
fields are used identically in Tasks 8, 10 and 11. `attachment_entry::kind` holds `"jpeg"`,
`"png"` or a bare extension in both Task 13 and Task 15.

**Ordering.** Tasks 1–2 precede everything, because every Part B surface writes through the
path they repair. Task 3 precedes all data work. Task 6 (pure parser) precedes Task 7 (its
only caller). Tasks 13–14 precede Task 15, which renders what they store.
