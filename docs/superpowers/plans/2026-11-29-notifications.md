# Notifications, One at a Time — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the per-task read watermark with one stored notification per recipient, each read or unread on its own, cleared by viewing its task, with past notifications kept, a remembered "Show read notifications" toggle, and new "assigned you" / "removed you" kinds.

**Architecture:** A `task_notification` table written inside the same transaction as the activity it describes (events through `record_event_locked`, comments through `post_comment_locked`, assignments in `create_task`/`update_task`, the purge by raw SQL). Every read path — the bell, the sub-nav count, `/tasks/notifications`, the task digest — reads those rows. The watermark (`task_read_mark`) is backfilled into unread rows and dropped.

**Tech Stack:** C++23, Wt 4.15 + Wt::Dbo (SQLite), Catch2, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-11-29-notifications-design.md`

**One deviation from the spec, deliberate:** the spec puts everything in `tasks` version 5. This plan
splits it — **version 5** creates `task_notification` and adds `task_user_prefs.show_read_notifications`
(Task 1), **version 6** backfills from `task_read_mark` and drops it (Task 2) — so each task leaves a
working build. On a fresh run both apply in order; the backfill inserts with "insert or ignore" against
the unique index, so rows Task 1's build already wrote are never doubled.

## Global Constraints

- Build with `cmake --build build -j8` — never a bare `-j` (it has OOM'd the machine).
- Unit tests: `ctest --test-dir build`. e2e: `cd e2e && npm test`.
- Every `tasks` migration idempotent; a new table guarded on `sqlite_master`, a new column on
  `pragma_table_info`. Indexes go in `task_db`'s constructor, never in a migration.
- Never notify anyone of their own action.
- Bell count, bell preview, sub-nav "(N unread)" and the list never disagree about what is unread.
- Text through `ui::set_plain_text` (format before text); checkboxes through `ui::form_checkbox`;
  links through `ui::page_link`; colours only through `v.role(...)` with contrast pairs in both palettes.
- No colour-only state: an unread row says "Unread:" in visually hidden text.
- Every page works without JavaScript.
- American spelling in UI copy.
- Copy, exactly: "assigned you to this task", "removed you from this task", "removed an attachment
  from this task", "Show read notifications", "Mark read", "Mark unread", "Mark all as read",
  "Show older notifications", "You have no unread notifications.", "You have no notifications."
- Page size: 50 rows.
- After restoring a mutated source in a test-the-test check, `touch` it before rebuilding.

## Review Focus

1. **A forged id.** A no-JS post or crafted signal naming another member's notification id must change nothing and say nothing about it — Task 2's `mark_notification_read refuses another member's row`.
2. **A stale list.** A row marked read in another tab, then "Mark read" pressed here: no error, the list rebuilds to the truth — Task 3's `marking an already-read row is a no-op that rebuilds`.
3. **A removed actor.** A notification caused by a since-deleted account still renders, as "a removed member" — Task 2's `a deleted actor's notifications survive and the recipient's go`.
4. **Self-assignment and self-removal.** Assigning or removing yourself notifies nobody, and an edit that assigns *you* and edits gives everyone else one `edited` — Task 1's tests.
5. **A rolled-back write.** A stale-version `update_task` or a refused archived-task comment leaves no notification rows — Task 1's `a refused edit writes no notifications`.

---

### Task 1: The table, and every write path filling it

**Files:**
- Modify: `src/tasks/task.hpp` (new `task_notification_record`; `task_user_prefs_record` and `user_prefs_entry` gain `show_read_notifications`)
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp` (mapping, migration 5, indexes, `record_event_locked`, `create_task`, `update_task`, `purge_assignments_on`)
- Modify: `src/tasks/task_db_collab.cpp` (`post_comment_locked`, `prefs_for`, `set_prefs`)
- Test: `tests/test_task_notification_rows.cpp` (new; add to `tests/CMakeLists.txt` beside `test_task_notifications`), `tests/test_task_migration.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct task_notification_record {  // table "task_notification"
      long long user_id{0}, task_id{0}, actor_id{0};
      std::string kind;              // "commented" | "mentioned" | "assigned" | "unassigned" | a task_event type
      long long event_id{0}, comment_id{0};
      Wt::WDateTime created_at;      // the source's own time
      Wt::WDateTime read_at;         // invalid (NULL) = unread
  };
  struct user_prefs_entry { ...; bool show_read_notifications{false}; };
  // task_db, private:
  long long record_event_locked(long long task_id, long long actor_id, const std::string& event_type,
                                const std::vector<long long>& not_notified = {});
  void notify_locked(long long task_id, long long actor_id, const std::string& kind,
                     long long event_id, long long comment_id, Wt::WDateTime at,
                     const std::vector<long long>& recipients);   // skips actor_id; insert-or-ignore
  std::vector<long long> watchers_locked(long long task_id);       // is_watching = true
  // test-only read, public, until Task 2 replaces it:
  std::vector<notification_entry> stored_notifications_for(long long user_id);  // newest first, all
  ```
  `notification_entry` gains `long long id{0}` and `bool read{false}` (filled by `stored_notifications_for`; `unread_for` keeps leaving them 0/false until Task 2).

- [ ] **Step 1: Write the failing tests** in `tests/test_task_notification_rows.cpp`, using `temp_db` / `minimal_task` from `tasks_test_fixture.hpp`:
  - `a watcher gets one row per event and the actor none` — user 99 watches; 7 edits (title change) and moves the task; `stored_notifications_for(99)` kinds are `{"moved","edited"}`, `stored_notifications_for(7)` empty.
  - `a mentioned member gets mentioned and never commented as well` — 99 watches and is mentioned in 7's comment: exactly one row for 99, kind `mentioned`; a non-watching mentioned member 55 also gets exactly one `mentioned`.
  - `creating a task with assignees notifies each assignee and nobody else` — created by 7 with assignees {7, 99}: 99 has one row `assigned`, actor 7; 7 has none; no `created` row exists for anyone.
  - `an edit that assigns someone gives them assigned and every other watcher edited` — 50 watches; 7 edits the title and adds 99: 99 has only `assigned`; 50 has only `edited`; both rows' `event_id` equal.
  - `an edit that removes someone gives them unassigned whether or not they watch` — 99 assigned, then `set_watching(99, id, false)`; 7 removes 99: 99 has one `unassigned`; `watch_for(99,id)` still unwatched.
  - `assigning or removing yourself notifies nobody` — 7 adds 7, then removes 7: no rows anywhere.
  - `a refused edit writes no notifications` — a stale `expected_version` `update_task`, and a comment on an archived task: row count unchanged.
  - `blocking, archiving and attachment removal notify watchers` — kinds `blocker_added`, `blocked`, `archived`, `attachment_removed` reach watcher 99.
  - `the purge notifies the remaining watchers and deletes the departed member's rows` — via `purge_assignments_on(session, departed)` on a raw `Wt::Dbo::Session` over the same file (as the existing purge tests do): watcher 99 gets `assignee_purged` with actor 0 and a non-zero `event_id`; departed member's rows count is 0.
  - In `tests/test_task_migration.cpp`: rename "the tasks domain is at version 4" / "a fresh database is stamped at tasks version 4" / "a version-1 database upgrades all the way to 4" to version 5; add `the task_notification table and show_read_notifications exist on fresh and upgraded databases`. The existing fresh-vs-migrated schema-equality tests must keep passing unmodified.

- [ ] **Step 2: Run and confirm they fail**
  Run: `cmake --build build -j8 && ctest --test-dir build -R "notification_rows|migration" --output-on-failure`
  Expected: build failure (`stored_notifications_for` undefined) or FAIL.

- [ ] **Step 3: Implement.**
  - Map `task_notification_record` in the constructor's `open_domain` map. **Not** in `part_b_creation_sql`. Add `notification_creation_sql()` generated the way `blocker_creation_sql()` is.
  - Migration 5, "Notifications: one row per recipient": table guarded on `sqlite_master`; `alter table "task_user_prefs" add column "show_read_notifications" boolean not null default 0` guarded on `pragma_table_info`.
  - Constructor index block: `CREATE UNIQUE INDEX IF NOT EXISTS idx_task_notification_source ON task_notification (user_id, event_id, comment_id, kind)` and `CREATE INDEX IF NOT EXISTS idx_task_notification_user_task ON task_notification (user_id, task_id)`.
  - `notify_locked`: per recipient ≠ actor, "insert or ignore" by raw SQL through `m_dbo.execute` (Dbo has no upsert), `read_at` NULL; `created_at` written in the same format Dbo reads back (check `purge_assignments_on`'s comment and round-trip it in a test).
  - `record_event_locked`: after the flush, `notify_locked(task_id, actor_id, event_type, id, 0, occurred_at, watchers − not_notified)`. Skip `created` (nobody watches yet; say so in a comment).
  - `create_task`: after the assignee rows, `notify_locked(id, actor, "assigned", created_event_id, 0, now, assignee_ids)`.
  - `update_task`: compute `added` (already exists as `newly_assigned`) and `removed` from `before.assignee_ids` **before** recording the event; pass `added ∪ removed` as `not_notified`; then `notify_locked(..., "assigned", event_id, ..., added)` and `"unassigned"` for `removed`.
  - `post_comment_locked`: `notify_locked(task, author, "mentioned", 0, posted.id, created_at, mentioned)` then `notify_locked(task, author, "commented", 0, posted.id, created_at, watchers − mentioned)`.
  - `purge_assignments_on`: after each raw `insert into task_event`, `select last_insert_rowid()`, then `insert or ignore into task_notification (...) select user_id, ?, 0, 'assignee_purged', ?, 0, ?, NULL from task_watch where task_id = ? and is_watching = 1 and user_id != ?`; finally `delete from task_notification where user_id = ?` (departed). Include `version` in the column list as the `task_event` insert does.
  - `prefs_for` / `set_prefs` carry `show_read_notifications`.

- [ ] **Step 4: Run and confirm they pass,** plus the whole suite (old `unread_for` still drives every screen):
  Run: `cmake --build build -j8 && ctest --test-dir build --output-on-failure`
  Expected: all PASS.

- [ ] **Step 5: Test the tests.** Delete the `notify_locked` call in `update_task` for `unassigned`; confirm `an edit that removes someone…` fails; restore, `touch src/tasks/task_db.cpp`, rebuild, confirm pass.

- [ ] **Step 6: Commit** — `feat(tasks): one stored notification per recipient, written with its activity`

---

### Task 2: Reading the rows; the watermark retired

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db.cpp`, `src/tasks/task_db_collab.cpp`, `src/tasks/task.hpp`
- Modify: callers of `mark_read(user, task)` (`src/tasks/notifications_view.cpp` — switch it to `mark_task_viewed` for now so it builds; Task 3 replaces the buttons)
- Test: `tests/test_task_notifications.cpp` (rewrite against rows), `tests/test_task_migration.cpp`, `tests/test_task_watch.cpp` (drop watermark-seeding assertions)
- Docs: `docs/known-issues.md` "Notifications" — the assignment blackout, backlog flood and one-second blind spot become "— FIXED" lines; the `unread_for` scale note goes. `CLAUDE.md`: the `tasks` migrations paragraph says version 6, with one sentence each for 5 and 6.

**Interfaces:**
- Consumes: Task 1's table, `notify_locked`, `stored_notifications_for`.
- Produces (public on `task_db`):
  ```cpp
  std::vector<notification_entry> unread_for(long long user_id, std::size_t limit);   // unchanged signature
  std::size_t unread_count(long long user_id);                                          // same where-clause builder
  std::vector<notification_entry> notifications_for(long long user_id, bool include_read,
                                                    long long before_id, std::size_t limit); // before_id 0 = newest
  bool mark_notification_read(long long user_id, long long notification_id);   // false: not found / not theirs
  bool mark_notification_unread(long long user_id, long long notification_id);
  std::size_t mark_task_viewed(long long user_id, long long task_id);          // rows changed
  void mark_all_read(long long user_id);
  ```
  Removed: `mark_read(user, task)`, `stored_notifications_for` (tests move to `notifications_for(u, true, 0, 0)`), `task_read_mark_record`, `engage_watch`'s `seed_at`, the seeding in `set_watching_seeded`.
  Every list is newest first **by row id**, joined to `task` for `task_title`, rows whose task is gone skipped, archived tasks included.

- [ ] **Step 1: Write the failing tests.** Rewrite `tests/test_task_notifications.cpp`: delete `a missing read mark means everything on the task is unread`, `marking a task read clears it and nothing else`, `activity after a read mark is unread again`; keep the digest-candidate tests unchanged. Add:
  - `marking one notification read leaves its sibling unread` — two rows on one task for 99; `mark_notification_read(99, first.id)`; `unread_for(99,0)` has exactly the other.
  - `mark unread restores one row` — then `mark_notification_unread`; both unread again.
  - `mark_notification_read refuses another member's row` — returns false; 99's row still unread.
  - `viewing a task marks only that task's rows and only that viewer's` — rows on tasks A and B for 99 and on A for 50; `mark_task_viewed(99, A) == count`; 99's B row and 50's A row still unread.
  - `a row marked unread by hand is cleared by the next view` (partner's decision).
  - `unwatching leaves delivered rows unread` (partner's decision).
  - `a re-watch after an unwatch brings no backlog` — 99 unwatches, three edits, 99 mentioned: unread is exactly the one `mentioned`.
  - `a comment in the same second as an explicit watch is not swallowed` — watch then comment with no sleep: one unread row.
  - `read rows are kept and listed with include_read` — after `mark_all_read`, `notifications_for(99,false,0,0)` empty, `notifications_for(99,true,0,0)` has every row with `read == true`.
  - `paging returns rows older than before_id, newest first` — 120 rows; `notifications_for(99,true,0,50)` then `(…, last.id, 50)` then `(…, 20 rows)`; ids strictly decreasing, no overlap.
  - `unread_count agrees with unread_for` — after a mix of marks.
  - `a deleted actor's notifications survive and the recipient's go` — rows caused by a purged user remain for 99 (`actor_id` intact); the purged user's own rows are 0.
  - Migration tests: `version 6 backfills exactly the old unread set` — build a version-4 database by hand (the existing helper that creates a version-1/2 file; stamp 4 and populate `task_read_mark`, events, comments, a mention, a flipped watch with no mark), open with `task_db`: unread rows equal what the old algorithm reported for marked watches, nothing for the unmarked flip, `mentioned` where named; `task_read_mark` gone; reopening changes nothing; the schema-equality tests still pass; domain at version 6.

- [ ] **Step 2: Run and confirm they fail**
  Run: `cmake --build build -j8 && ctest --test-dir build -R "task_notifications|task_migration|task_watch" --output-on-failure`
  Expected: build failure on the new names.

- [ ] **Step 3: Implement.**
  - The queries above over `task_notification` (`read_at is null` for unread). One private function builds the `where` clause both `unread_for` and `unread_count` use.
  - `mark_*` under `check_then_write`; `read_at = now` only where currently null (and vice versa), matched on both `id` **and** `user_id`.
  - Migration 6, "Notifications: the watermark retired": if `task_read_mark` exists (`sqlite_master`), read it, the watches, events, comments and mentions **by raw SQL**, parse times into `Wt::WDateTime` in C++ (the purge's text format and Dbo's both), compare there — never as SQL text — and "insert or ignore" rows sorted by (time, source id) with `created_at` = the source's time; then `drop table task_read_mark`. A watch with no mark row backfills nothing. Idempotent: guarded on the table existing.
  - Remove `task_read_mark_record` from the record header, from the constructor's map, from `part_b_creation_sql` (so version 2's generated SQL no longer makes it), and `idx_task_read_mark_user_task` from the index block; update that block's error message.
  - Rewrite `unread_for`'s header comment and `notification_entry`'s ("Derived at query time…" is no longer true).

- [ ] **Step 4: Run the whole suite**
  Run: `cmake --build build -j8 && ctest --test-dir build --output-on-failure`
  Expected: all PASS, including `test_task_digest_source` and `test_notification_badge` unchanged.

- [ ] **Step 5: Test the tests.** Make `mark_notification_read` ignore `user_id`; confirm the forged-id test fails; restore, `touch`, rebuild.

- [ ] **Step 6: Commit** — `feat(tasks): notifications read one at a time; the per-task watermark retired`

---

### Task 3: The list — per-row marks, read styling, the toggle, paging

**Files:**
- Modify: `src/tasks/notifications_view.hpp`, `src/tasks/notifications_view.cpp`
- Modify: `src/tasks/tasks_routes.hpp` (+ its `.cpp` if it has one), `src/tasks/tasks_shell.cpp` (route `/tasks/notifications/before/<id>`)
- Modify: `src/tasks/digest_source.cpp` (`digest_verb` gains `assigned` → "assigned you to", `unassigned` → "removed you from", matching its existing phrasing style)
- Modify: `resources/scss/_tasks.scss` (+ `_variables.scss` / `_contrast.scss` / `tests/js/test_contrast.mjs` only if a new colour is introduced)
- Test: `tests/test_notifications_view.cpp`, `tests/test_tasks_routing.cpp`, `tests/test_task_digest_source.cpp`

**Interfaces:**
- Consumes: Task 2's `notifications_for`, `mark_notification_read/unread`, `mark_all_read`, `prefs_for`/`set_prefs`.
- Produces:
  ```cpp
  notifications_view(task_db&, long long viewer_id, auth::user_db&, const display::date_format&,
                     ui::actor_check, std::function<void()> on_read = {}, long long before_id = 0);
  // tasks_routes:
  std::string notifications_before_path(long long id);              // "/tasks/notifications/before/<id>"
  std::optional<long long> notifications_before_from(const std::string& path);  // nullopt unless exact form, id > 0
  ```
  Element ids tests and e2e rely on: `notifications-heading`, `notifications-empty`, `notifications-mark-all`, `notifications-show-read` (the checkbox), `notifications-show-read-save` (no-JS Save), `notifications-older` (the button or link), `notification-<id>` (each `li`, with class `notification-unread` or `notification-read`), `notification-mark-<id>` (its button).

- [ ] **Step 1: Write the failing tests** in `tests/test_notifications_view.cpp` (`Wt::Test::WTestEnvironment`, as it already does):
  - `each row has its own mark button named for its row` — two rows on one task: two buttons, `aria-label`s "Mark read: <name> edited <title>" and "Mark read: <name> moved <title>"; no per-task button.
  - `marking one row leaves its sibling` — click the first; the second's `li` still has `notification-unread`; status announces "Marked read."
  - `read rows are hidden by default and shown with the toggle` — after a mark, row absent; set `show_read_notifications` true via `set_prefs`, rebuild: row present with `notification-read` and a "Mark unread" button.
  - `the toggle is saved for the member` — tick `notifications-show-read`; `prefs_for(viewer).show_read_notifications == true`, other prefs unchanged.
  - `an unread row says so in text` — the row's text contains "Unread:" (visually hidden span).
  - `empty states` — nothing unread, toggle off: "You have no unread notifications."; no rows at all, toggle on: "You have no notifications."
  - `fifty rows then Show older` — 60 rows: 50 `li`s and `notifications-older`; activate it: 60; then mark one: still 60 loaded rows (59 + the toggle rule).
  - `marking an already-read row is a no-op that rebuilds` — mark a row through the db behind the view, then click its button: no throw, row gone, nothing announced as failed.
  - `the new kinds have sentences` — `assigned`, `unassigned`, `attachment_removed` render "assigned you to this task", "removed you from this task", "removed an attachment from this task".
  - `before_id starts the page below that id` — constructed with `before_id`: first row's id < before_id.
  - In `tests/test_tasks_routing.cpp`: `notifications_before_from` accepts `/tasks/notifications/before/42` → 42; refuses `/before/0`, `/before/-1`, `/before/x`, `/before/42/`, `/before/`.
  - In `tests/test_task_digest_source.cpp`: an `assigned` row reaches the digest with the new verb.

- [ ] **Step 2: Run and confirm they fail**
  Run: `cmake --build build -j8 && ctest --test-dir build -R "notifications_view|tasks_routing|digest_source" --output-on-failure`

- [ ] **Step 3: Implement.**
  - Rows still grouped under their task via `group_by_task` (task heading a `ui::page_link`), within the rows loaded.
  - Row button "Mark read" / "Mark unread", `aria-label` "<verb>: <sentence without the full stop>" with the task title in place of "this task" (e.g. "Mark read: Ana Ortiz edited Fix the intake roller"). Focus after a press: the same row's new button if the row is still shown, else the next row's button, else the previous row's, else the heading (`ui::focus_in_place` if the pressed element is rebuilt).
  - Toggle: `ui::form_checkbox` "Show read notifications"; with Ajax, `changed()` saves via `set_prefs` and rebuilds, announcing "Saved."; without, a `notifications-show-read-save` button posts it (the My account card pattern in `src/widgets/members_section.cpp`).
  - Paging: keep `m_loaded` (starts 50); "Show older notifications" with Ajax raises it by 50 and rebuilds; without, it is a `ui::page_link(notifications_before_path(last_id))`. A rebuild after a mark reloads `m_loaded` rows, not 50.
  - Styling: `.notification-unread` gets a dot (a `::before` or a decorative `ui::add_icon`-free span, `aria-hidden`) and `font-weight` stronger; `.notification-read` uses the existing muted text role. Prefer existing roles; any new colour is the four edits CLAUDE.md lists.
  - Every press starts `const auto held = m_check(); if(!held) { return; }`.
  - Route `/tasks/notifications/before/<id>` in `render_tasks_screen` beside the notifications branch (the sub-nav marks Notifications current); anything malformed falls through to the ordinary 404.

- [ ] **Step 4: Run the whole suite** — `cmake --build build -j8 && ctest --test-dir build --output-on-failure`; all PASS including `scss_no_raw_colour` and `contrast_css`.

- [ ] **Step 5: Test the tests.** Make the mark button call `mark_task_viewed` instead; confirm `marking one row leaves its sibling` fails; restore, `touch`, rebuild.

- [ ] **Step 6: Commit** — `feat(tasks): each notification marked on its own, read ones shown on request, older ones paged`

---

### Task 4: Viewing a task marks it read; every count follows

**Files:**
- Modify: `src/tasks/tasks_shell.hpp`, `src/tasks/tasks_shell.cpp` (`set_unread`, the task-page branch, wrapped `on_read`)
- Modify: `src/tasks/board_view.hpp`, `src/tasks/board_view.cpp` (`board_options::on_viewed`, called in `open_quick_look`)
- Modify (only if needed — see Step 3): `src/northtown_app.cpp`
- Test: `tests/test_tasks_shell.cpp`, `tests/test_board_view*.cpp` or the existing quick-look unit test file (`grep -l open_quick_look tests/`)

**Interfaces:**
- Consumes: Task 2's `mark_task_viewed`, `unread_count`.
- Produces:
  ```cpp
  void tasks_shell::set_unread(std::size_t count);   // rewrites the sub-nav's Notifications label and accessible name
  struct board_options { ...; std::function<void()> on_viewed; };  // after the quick look marks its task viewed
  ```

- [ ] **Step 1: Write the failing tests**
  - `rendering a task page marks the viewer's rows on it read and the sub-nav counts after` — two unread rows on task A, one on B; `render_tasks_screen("/tasks/<A>", ctx)`: `unread_count == 1`, and the shell's Notifications link reads "(1 unread)".
  - `a notifications-page mark updates the sub-nav` — render `/tasks/notifications`, click a row's Mark read: the shell label drops by one.
  - `opening the quick look marks that task read and calls on_viewed` — `open_quick_look(A)`: A's rows read, `on_viewed` called once; a second open of the same task with nothing unread still calls it (cheap, keeps counts honest).
  - `the quick look on an archived or vanished task marks nothing`.

- [ ] **Step 2: Run and confirm they fail**
  Run: `cmake --build build -j8 && ctest --test-dir build -R "tasks_shell|board" --output-on-failure`

- [ ] **Step 3: Implement.**
  - `render_tasks_screen`: in the task-id branch, after `find_task` succeeds and before the shell is built, `ctx.tasks_store.mark_task_viewed(ctx.session.user_id, task_id)`; move the `unread` computation so the task branch uses the post-mark count (compute it lazily, or recompute in that branch). The no-JS task page is the same branch.
  - The bell: check where `northtown_app::handle_path` refreshes the badge relative to the screen render. If it refreshes **after** rendering the screen, nothing to do; if before, call `ctx.refresh_notifications()` after the mark. A test or a comment states which.
  - `notifications_view`'s `on_read` and `board_options::on_viewed`: wrap `ctx.refresh_notifications` so both refresh the bell and `shell->set_unread(store.unread_count(viewer))` (the shell owns the body, so the raw pointer outlives the callback).
  - `open_quick_look`: after the archived/vanished check and the actor check, `m_db.mark_task_viewed(viewer, task_id)` then `m_options.on_viewed()` if set. Not in a retired editor's path.

- [ ] **Step 4: Run the whole suite** — all PASS.

- [ ] **Step 5: Test the tests.** Remove the `mark_task_viewed` call from the task-id branch; confirm the first test fails; restore, `touch`, rebuild.

- [ ] **Step 6: Commit** — `feat(tasks): opening a task marks its notifications read, and the sub-nav count follows`

---

### Task 5: End to end, accessibility, and the docs

**Files:**
- Create: `e2e/specs/notifications.spec.ts`
- Modify: `e2e/specs/a11y-states.spec.ts` (two states), `e2e/specs/no-sideways-scroll.spec.ts` (the `/tasks/notifications/before/<id>` route if it lists signed-in routes by path), `e2e/specs/tasks.spec.ts` (its notification-chain assertions, if they press the old per-task "Mark read" — `grep -n "notification-mark-read" e2e/specs`)
- Modify: `docs/future-work.md` (remove the Notifications line), `docs/known-issues.md` (a short "Notifications, one at a time" section: what a row is, that read rows are kept forever, that the backfill skipped unmarked flipped watches), `CLAUDE.md` (one paragraph in the completed list, like its neighbours)

- [ ] **Step 1: Write the e2e spec** (`e2e/specs/notifications.spec.ts`), using the existing sign-in / task-creation helpers that `tasks.spec.ts` uses:
  - `Student A acknowledges the assignment and leaves the edit` — an admin assigns student A to a task and edits it; A's bell shows 2; on `/tasks/notifications`, A presses `notification-mark-<assigned>`: bell 1, the edit row still `.notification-unread`, sub-nav "(1 unread)"; A opens the task: bell 0.
  - `the toggle persists across a reload and a new sign-in` — tick "Show read notifications", reload: ticked and read rows shown; sign out and in: still ticked.
  - `Mark unread brings a row back` — with the toggle on.
  - `the quick look marks its task read` — open from the board; close; bell dropped.
  - `without JavaScript` (`javaScriptEnabled: false`, and after a `page.goto`): Save the toggle, Mark read, Mark unread, follow "Show older notifications" (seed 55 rows), and opening the task page marks read.
  - Remove the 1100 ms sleeps this spec would otherwise copy — rows no longer depend on second resolution.

- [ ] **Step 2: a11y states.** Add to `states` in `e2e/specs/a11y-states.spec.ts`: `/tasks/notifications, Show read on with read and unread rows` (`present: ['.notification-read', '.notification-unread']`) and `/tasks/notifications, after Show older notifications` (`present: ['#notification-<the 51st id>']` or the 51st `li`). Both are scanned in both palettes by the sweep.

- [ ] **Step 3: Run e2e**
  Run: `cd e2e && npm test`
  Expected: all PASS (both projects), zero axe violations.

- [ ] **Step 4: Docs.** Edit the three files above; `CLAUDE.md`'s migration paragraph was already updated in Task 2.

- [ ] **Step 5: Commit** — `test(e2e): notifications one at a time; docs`

---

## Self-review notes

- Spec coverage: goals 1–5 → Tasks 2–4 / 3 / 2–3 / 3 / 1. Bell unread-only → unchanged `unread_for` (Task 2). Digest → Tasks 2–3. Purge → Tasks 1–2. Retired items → Task 2. Partner's two decisions → Task 2 tests. Sub-nav anti-goal → Task 4.
- Migration split into 5 and 6 is the one deviation, stated at the top.
