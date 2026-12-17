# Task Checklists Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A task gets zero or more named checklists of one-line items that anyone who may edit the task ticks, adds to, edits, reorders and deletes, each action written at once, seen by other tabs within 5 s, and counted on the board card.

**Architecture:** Two new tables in the `tasks` domain (v3 migration), one row per checklist and per item, so every tick, edit and move is a small write of its own row under an immediate transaction that raises `tasks::board_revision_now()` after its commit and never the task's `version`. A pure rules header holds the limits, the text normalisation and every sentence; one widget, `tasks::checklist_panel`, draws the checklists inside the task editor (page and quick look), re-derives `edit_details` at every press, and redraws only the checklists a tick finds changed, keeping typing. Part 2 (copy) gets `task_db::copy_checklists_locked`, Part 3 (search) gets `task_db::checklist_text()`.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest (Wt::Test), plain JS in `resources/js/`, SCSS colour roles, Playwright e2e with axe.

**Spec:** `docs/superpowers/specs/2026-12-17-checklists-copy-search-design.md`, Part 1 only (read the whole spec; Parts 2 and 3 are later plans). The action-button rule is `docs/superpowers/specs/2026-12-17-forms-polish-design.md` §1, through `ui::add_form_actions` / `ui::form_actions_start` (`src/widgets/form_actions.hpp`, merged to main before this plan runs).

## Global Constraints

- A checklist **name** is 1–80 characters (code points) after trimming; an **item** is one line of plain text, 1–200 characters after trimming, never Markdown.
- At most **20 checklists per task** and **200 items per checklist**, refused with a sentence; a multi-line paste is all or nothing.
- Writing (tick, add, edit, delete, move, rename, uncheck all, delete checklist) needs `edit_details` from `tasks::permissions_for(*m_check(), m_db.settings())`, **re-derived at every press**; refused with "You are no longer permitted to edit this task's details." and a read-only redraw. Reading needs only what viewing the task needs.
- An **archived task's checklists are read-only** (drawn, no controls; the data layer refuses `archived`). A **review task** (`task_entry::review`) has **no checklists**: no "+ Add checklist", and the data layer refuses `review_locked`.
- Each write is per row, under `db::begin_immediate`; a refusal found after a write calls `rollback()`. An item edited or deleted since it was drawn, or a tick on an item that is gone, is refused with **"This checklist changed since it was shown."** and that checklist redrawn, keeping typed text. Ticking an already-ticked item is a no-op success.
- Checklist writes **never raise the task's `version`** and never make the task form dirty (the panel is `data-dirty-ignore`). Every successful checklist write calls `raise_board_revision()` **after** its commit.
- `/tasks/<id>` (and `/tasks/<id>/comment/<n>/<change>`) ticks every **5 s** (`ui::live_period_fast_ms`); the task page registers as a `ui::live_screen`; the board's quick look redraws changed checklists through `quick_look::live_check`. The timeline's quick look gets no ticks. The quick look's "This task was changed since you opened it" stays about the task's version only.
- Adding, renaming and deleting a checklist are task history events (Activity); they notify nobody (see Spec gaps). Ticks and item edits are not history and notify nobody.
- An item's box is a `ui::form_checkbox` (drawn as a box, not a switch), allowed by `tests/js/test_switch_system.mjs` with a reason. Without JavaScript, "Save ticks" applies **only the boxes whose posted state differs from what was drawn**.
- Every button through `ui::add_button` / `ui::add_icon_button`; form rows through `ui::add_form_actions` (Cancel first, the act last). Every question through `ui::confirm_popup` (scripts) or `ui::add_inline_confirmation` (none). No `<dialog>`, `<details>` or `<summary>` is created by this work; every redraw draws into a **new** container (Wt cannot create a `button` element in an Ajax update except inside a new container's innerHTML). Focus after a rebuild through `ui::focus_in_place` / `ui::focus_in_place_if_lost`, never `setFocus`. No `Wt::JSlot`; client behaviour from a required script, its report through a `JSignal` bridge defined in the constructor and again in `enableAjax()`.
- Dates through `ui::short_when(at, formats, zone)`; a removed account's tick reads `auth::removed_member_name` (via `auth::display_name_for`).
- Copy is American English. No raw colours outside `_variables.scss` / `_contrast.scss`.
- Build with `cmake --build build -j8`, never a bare `-j`. Never two builds or ctests at once, or a build during an e2e run.
- **Never** `pgrep -f` / `pkill -f`, and never an `until ! pgrep` / `while pgrep` waiter loop; wait on a PID or task id. Stop only processes you started.
- e2e: one file at a time, named with no `--project`, with `--no-deps` (`npx playwright test specs/task-checklists.spec.ts --no-deps -g "<the file's fixture test names>|<test>"`); for `a11y-states.spec.ts` no `--no-deps`, and `-g` must include its setup test ("provisions a coach, a task"). Never `--repeat-each`. **Never run `npm test`**: the controller runs it.
- TDD: each test seen failing before the code that passes it. clang-format 21 on changed lines only (`git clang-format`; `scripts/format.sh FILE` for a file the branch adds); `ctest`'s `clang_format_check` must pass.
- Commit messages end with a blank line then `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. No push, no merge. **Never edit CLAUDE.md**: report suggested wording instead.

## Review Focus

1. **Two tabs ticking the same checklist at once** (one ticking item 1 while the other ticks item 2, and both a no-JS Save ticks): neither tick is lost. Task 2 (`"checklists: two writers ticking different items both keep their ticks"`, two `task_db`s on two threads) and Task 9 e2e (`"two browsers ticking at once each see both ticks"`).
2. **An item deleted (or edited) by another tab while this tab's Edit field is open**: Save is refused with the stale sentence, the typed text stays in a field, the checklist is redrawn without the deleted row. Task 2 (`stale` from `edit_item`) and Task 3 (`"an edit saved after another tab deleted the item is refused and keeps the typing"`).
3. **A 200-character item with no spaces on a 390 px phone**: no sideways scroll on the page or the quick look. Task 3 e2e (`"a long unbroken item wraps on a phone"`).
4. **A paste of many lines that would pass 200 items** (or holds one line over 200 characters): nothing is added, the sentence names the room left (or the line), the pasted text stays in the field. Task 2 (`add_items` all-or-nothing) and Task 3 (`"a paste past the limit adds nothing and keeps the text"`).
5. **A no-JS Save ticks racing another person's tick**: only the boxes this person changed are written; an item ticked elsewhere since the page was drawn stays ticked, and one unticked elsewhere stays unticked. Task 2 (`apply_ticks`) and Task 5 (`"Save ticks writes only the boxes changed from what was drawn"`).

---

### Task 1: The checklist data, the v3 migration and the rules

**Files:**
- Create: `src/tasks/checklist_rules.hpp`, `src/tasks/checklist_rules.cpp` (pure: no Wt, no database), `src/tasks/task_db_checklists.cpp` (this task: the reads)
- Modify: `src/tasks/task.hpp` (records, entries), `src/tasks/task_db.hpp` (`tasks_schema_version = 3`, reads), `src/tasks/task_db.cpp` (migration, `mapClass`, opener indexes), `tests/CMakeLists.txt` (`NTR_TASK_DB_SRC` gains `task_db_checklists.cpp` and `checklist_rules.cpp`; new targets `test_checklist_rules`, `test_task_checklists`)
- Test: `tests/test_checklist_rules.cpp` (new), `tests/test_task_checklists.cpp` (new), `tests/test_task_schema.cpp`, `tests/test_task_review.cpp`

**Interfaces:**
- Consumes: `db::migrator::migration`, `db::open_domain`, `text::trim`, `text::decode_utf8`, the `table_exists` helper in `task_db.cpp`.
- Produces, in `task.hpp`:
  - `struct task_checklist_record { long long task_id{0}; std::string name; int sort_order{0}; }` mapped as `"task_checklist"` (fields `task_id`, `name`, `sort_order`).
  - `struct task_checklist_item_record { long long checklist_id{0}; long long task_id{0}; std::string text; int sort_order{0}; bool is_checked{false}; long long checked_by{0}; Wt::WDateTime checked_at; }` mapped as `"task_checklist_item"` (fields in that order; `task_id` denormalised so the board's totals are one query).
  - `struct checklist_item_entry { long long id{0}; long long checklist_id{0}; std::string text; bool checked{false}; long long checked_by{0}; Wt::WDateTime checked_at; friend bool operator==(const checklist_item_entry&, const checklist_item_entry&) = default; };`
  - `struct checklist_entry { long long id{0}; long long task_id{0}; std::string name; std::vector<checklist_item_entry> items; int done() const; friend bool operator==(const checklist_entry&, const checklist_entry&) = default; };`
  - `struct checklist_total { int done{0}; int total{0}; friend bool operator==(const checklist_total&, const checklist_total&) = default; };`
- Produces, in `checklist_rules.hpp` (namespace `tasks`):
  - `inline constexpr std::size_t checklist_name_max = 80, checklist_item_max = 200, checklists_per_task_max = 20, items_per_checklist_max = 200;`
  - `enum class checklist_error { not_found, stale, archived, review_locked, blank_name, name_too_long, blank_item, item_too_long, too_many_checklists, too_many_items, nested_transaction, failed };`
  - `inline constexpr std::string_view checklist_stale_sentence = "This checklist changed since it was shown.";`
  - `std::string checklist_refusal(checklist_error e, std::size_t room = 0);` — verbatim: `not_found` "That task no longer exists."; `stale` the stale sentence; `archived` "This task is archived, so its checklists are read-only."; `review_locked` "A review task has no checklists."; `blank_name` "Enter a name for the checklist."; `name_too_long` "A checklist's name can be at most 80 characters."; `blank_item` "Enter the item's text."; `item_too_long` "An item can be at most 200 characters."; `too_many_checklists` "A task can have at most 20 checklists."; `too_many_items` "A checklist can have at most 200 items; this one has room for N more." (`room` > 0, "1 more" for 1) or "A checklist can have at most 200 items; this one is full." (`room` 0); `nested_transaction` and `failed` "The checklist could not be saved. Try again in a moment."
  - `std::expected<std::string, checklist_error> checklist_name_from(std::string_view typed);` and `std::expected<std::string, checklist_error> checklist_item_from(std::string_view typed);` — every tab, CR and LF becomes a space, then trimmed (`text::trim`); blank → `blank_name` / `blank_item`; over the maximum in code points (each `text::decode_utf8` unit counts one) → `name_too_long` / `item_too_long`.
  - `std::vector<std::string> pasted_items(std::string_view typed);` — one entry per line (split on LF, CR LF or CR) whose trimmed text is not blank, each trimmed, in order.
  - `std::string checklist_count_text(int done, int total);` → `"3 of 8"`.
  - `std::string checklist_card_mark(const checklist_total& t);` → `"☑ 3/8"` (U+2611, a space), `""` when `t.total == 0`; `std::string checklist_card_label(const checklist_total& t);` → `"Checklist: 3 of 8 done"`.
- Produces, in `task_db` (reads, each its own transaction, ordered by `sort_order, id`):
  - `std::vector<checklist_entry> checklists_for(long long task_id);`
  - `std::map<long long, checklist_total> checklist_totals();` — task id → done/total over all its checklists, only tasks with at least one item, archived tasks left out (one query).
  - `std::map<long long, std::string> checklist_text();` — **Part 3's seam**: for every task, archived included, its checklist names and item texts, one per line, in drawing order; tasks with no checklist absent.
- Migration: `tasks` v2 → v3, appended to `task_migrations()` (`.version = 3`, description "task_checklist and task_checklist_item: a task's checklists"), `add_checklist_tables` creating each table only when `table_exists` says it is absent, with `create table` text identical to what `createTables()` writes (`"id" integer primary key autoincrement, "version" integer not null`, then `task_id`/`checklist_id`/`checked_by` `bigint not null`, `name`/`text` `text not null`, `sort_order` `integer not null`, `is_checked` `boolean not null`, `checked_at` `text`). Opener indexes, in the index-creating transaction of `open_tasks`: `CREATE INDEX IF NOT EXISTS idx_task_checklist_task ON task_checklist (task_id)`, `idx_task_checklist_item_checklist ON task_checklist_item (checklist_id)`, `idx_task_checklist_item_task ON task_checklist_item (task_id)`.

- [ ] **Step 1: Write the failing rules tests** in `tests/test_checklist_rules.cpp` (`[checklist_rules]`):
  ```cpp
  CHECK(tasks::checklist_name_from("  Shopping \t").value() == "Shopping");
  CHECK(tasks::checklist_name_from("   ").error() == tasks::checklist_error::blank_name);
  CHECK(tasks::checklist_name_from(std::string(80, 'a')).has_value());
  CHECK(tasks::checklist_name_from(std::string(81, 'a')).error() == tasks::checklist_error::name_too_long);
  // 80 two-byte letters are 80 characters, not 160
  std::string e80; for(int i = 0; i < 80; ++i) e80 += "\xC3\xA9";
  CHECK(tasks::checklist_name_from(e80).has_value());
  CHECK(tasks::checklist_item_from("Zip ties\r\n(100)").value() == "Zip ties  (100)");
  CHECK(tasks::checklist_item_from(std::string(200, 'x')).has_value());
  CHECK(tasks::checklist_item_from(std::string(201, 'x')).error() == tasks::checklist_error::item_too_long);
  CHECK(tasks::pasted_items("Zip ties\r\n\n  AA batteries \r2\" omni wheels\n   \n") ==
        std::vector<std::string>{"Zip ties", "AA batteries", "2\" omni wheels"});
  CHECK(tasks::checklist_count_text(3, 8) == "3 of 8");
  CHECK(tasks::checklist_card_mark({3, 8}) == "\xE2\x98\x91 3/8");
  CHECK(tasks::checklist_card_mark({0, 0}).empty());
  CHECK(tasks::checklist_card_label({3, 8}) == "Checklist: 3 of 8 done");
  CHECK(tasks::checklist_refusal(tasks::checklist_error::too_many_items, 3) ==
        "A checklist can have at most 200 items; this one has room for 3 more.");
  CHECK(tasks::checklist_refusal(tasks::checklist_error::too_many_items, 0) ==
        "A checklist can have at most 200 items; this one is full.");
  CHECK(tasks::checklist_refusal(tasks::checklist_error::stale) == "This checklist changed since it was shown.");
  ```
  plus one CHECK per remaining `checklist_error` value against its sentence above.
- [ ] **Step 2: Add the target** (`add_executable(test_checklist_rules test_checklist_rules.cpp ${CMAKE_SOURCE_DIR}/src/tasks/checklist_rules.cpp)`, Catch2 only), `cmake --build build -j8 --target test_checklist_rules` — expect a compile failure (no header).
- [ ] **Step 3: Implement** `checklist_rules.hpp/.cpp`; `cmake --build build -j8 && ctest --test-dir build -R checklist_rules` — PASS.
- [ ] **Step 4: Write the failing schema and read tests.** In `tests/test_task_schema.cpp`: add `"task_checklist", "task_checklist_item"` to the table list; a new case `"a fresh tasks database has the checklist columns"` checking `columns_of(path, "task_checklist_item")` contains `"checklist_id bigint 1"`, `"task_id bigint 1"`, `"text text 1"`, `"sort_order integer 1"`, `"is_checked boolean 1"`, `"checked_by bigint 1"`, `"checked_at text 0"`, and `task_checklist` `"name text 1"`; add the three index names to the index case. In `tests/test_task_review.cpp`'s migration case: drop `task_checklist` and `task_checklist_item` too when making the version 1 file, expect `tasks_version(old) == tasks::tasks_schema_version`, `REQUIRE(tasks::tasks_schema_version == 3)`, and the backup name `"-before-tasks-v1-to-v3.db"`. Move that file's `make_dir`, `raw_int`, `raw_exec`, `tasks_version`, `columns` and `open_on_own_thread` into a new `tests/task_migration_fixture.hpp` (anonymous namespace, `[[maybe_unused]]`), included by both files. In `tests/test_task_checklists.cpp` (`[task_checklists]`):
  - `"checklists: a version 2 tasks database is migrated to 3, backed up first"` — a fresh file opened on its own thread; then a copy made version 2 by `drop table task_checklist`, `drop table task_checklist_item`, `update schema_version set version = 2 where domain = 'tasks'` and one task inserted; opened by `task_db`: version 3, both tables with `columns()` equal to the fresh file's, the task kept, one backup whose name contains `"-before-tasks-v2-to-v3.db"` at version 2.
  - `"checklists: version 3 finds the tables already there and only stamps"` (as test_task_review's twin).
  - `"checklists: reads are empty for a task with none"` — `checklists_for(id).empty()`, `checklist_totals().empty()`, `checklist_text().empty()`.
  - The read contents are tested in Task 2, once there are writes.
- [ ] **Step 5: Run** `cmake --build build -j8 && ctest --test-dir build -R "task_schema|task_review|task_checklists"` — expect FAIL.
- [ ] **Step 6: Implement** the records, entries, mapping, migration, indexes, `tasks_schema_version = 3` (its comment: "3 added task_checklist and task_checklist_item") and the three reads in `task_db_checklists.cpp`. Run Step 5's command — PASS. Then the full `ctest --test-dir build -j8` — PASS.
- [ ] **Step 7: Commit**
  ```
  git add src/tasks/checklist_rules.hpp src/tasks/checklist_rules.cpp src/tasks/task_db_checklists.cpp src/tasks/task.hpp src/tasks/task_db.hpp src/tasks/task_db.cpp tests/CMakeLists.txt tests/test_checklist_rules.cpp tests/test_task_checklists.cpp tests/test_task_schema.cpp tests/test_task_review.cpp tests/task_migration_fixture.hpp
  git commit -m "feat(tasks): checklist tables (tasks v3), their reads and rules

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 2: Checklist writes, their history events and the copy seam

**Files:**
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db_checklists.cpp`, `src/tasks/task_db.cpp` (`record_event_locked` skips notifying for the checklist events), `src/tasks/activity_feed.cpp` (`describe_event` wording)
- Test: `tests/test_task_checklists.cpp`, `tests/test_activity_feed.cpp`

**Interfaces:**
- Consumes: Task 1's records and rules; `list_order::place_in_list` (`src/list_placement.hpp`); `record_event_locked`, `record_changes_locked`, `raise_board_revision`, `review_of_locked`.
- Produces, in `task_db` (public; each opens `db::begin_immediate` and answers `nested_transaction` without it; reads the task first: no row `not_found`, `is_archived` `archived`, a `task_review` link `review_locked`; a vanished checklist or item `stale`; a `Wt::Dbo::Exception` logged, `rollback()`, `failed`; `raise_board_revision()` after every commit that wrote):
  - `std::expected<long long, checklist_error> add_checklist(long long task_id, const std::string& name, long long actor_id);` — validated by `checklist_name_from`; `too_many_checklists` at 20; placed last; event `"checklist_added"` with change `{"checklist", "", name}`. Answers the new id.
  - `std::expected<void, checklist_error> rename_checklist(long long checklist_id, const std::string& drawn_name, const std::string& name, long long actor_id);` — `stale` when the stored name is not `drawn_name`; the same name after `checklist_name_from` writes nothing and answers success; event `"checklist_renamed"` with `{"checklist", old, new}`.
  - `std::expected<int, checklist_error> delete_checklist(long long checklist_id, long long actor_id);` — its items and it in one transaction; event `"checklist_deleted"` with `{"checklist", name, ""}` and `{"items", std::to_string(count), ""}`; answers the count.
  - `std::expected<void, checklist_error> move_checklist(long long checklist_id, std::size_t index, const std::vector<long long>& drawn);` — `list_order::place_in_list(current, drawn, checklist_id, index)`; nullopt → `stale`; rewrites `sort_order` 0…N-1 only where it changed; no event.
  - `std::expected<std::vector<long long>, checklist_error> add_items(long long checklist_id, const std::vector<std::string>& lines);` — every line through `checklist_item_from` first (the first refusal answers, nothing written); `too_many_items` when `existing + lines.size() > 200` (the caller reads the room from `checklists_for`); appended in order; answers the new ids. An empty `lines` answers `blank_item`.
  - `std::expected<void, checklist_error> edit_item(long long item_id, const std::string& drawn_text, const std::string& text);` — `stale` when the stored text is not `drawn_text`; ticks untouched.
  - `std::expected<void, checklist_error> delete_item(long long item_id, const std::string& drawn_text);` — `stale` likewise.
  - `std::expected<void, checklist_error> move_item(long long item_id, std::size_t index, const std::vector<long long>& drawn);` — within its own checklist, `place_in_list` as `move_checklist`.
  - `std::expected<void, checklist_error> set_ticked(long long item_id, bool ticked, long long actor_id);` — already in that state: success, no write, no raise; ticking sets `checked_by = actor_id`, `checked_at = now`; unticking sets `checked_by = 0` and an invalid `checked_at`.
  - `struct tick_change { long long item_id{0}; bool ticked{false}; };` and `struct tick_batch { int applied{0}; int gone{0}; };` (namespace scope) and `std::expected<tick_batch, checklist_error> apply_ticks(long long checklist_id, const std::vector<tick_change>& changes, long long actor_id);` — one transaction; each change as `set_ticked` would do it; an item no longer in this checklist counted in `gone`, the rest applied.
  - `std::expected<int, checklist_error> uncheck_all(long long checklist_id);` — clears every item ticked at the press; answers how many.
  - **Part 2's seam:** `std::expected<void, checklist_error> copy_checklists(long long source_task_id, long long target_task_id);` over the private `void copy_checklists_locked(long long source_task_id, long long target_task_id);` (the caller holds the transaction; checklists and items in order, every item unticked, `checked_by` 0; no events; the source untouched). The public form refuses `not_found` for either task and `archived` / `review_locked` for the **target** only (an archived source is copyable), and raises the revision.
- `record_event_locked` notifies nobody for `"created"`, `"checklist_added"`, `"checklist_renamed"`, `"checklist_deleted"` (a `constexpr bool notifies_watchers(std::string_view event_type)` beside it in `task_db.cpp`).
- `describe_event` (`activity_feed.cpp`): `"checklist_added"` → `"added the checklist Shopping"`; `"checklist_renamed"` → `"renamed the checklist Shopping to Spares"`; `"checklist_deleted"` → `"deleted the checklist Shopping (8 items)"`, `"(1 item)"`, and with 0 items `"deleted the checklist Shopping"`.

- [ ] **Step 1: Write the failing db tests** in `tests/test_task_checklists.cpp`, on a fixture `checklist_fixture { temp_db db; tasks::task_db store; long long task; }` (actor 7):
  - `"checklists: added in order, named, with an added event that notifies nobody"` — two `add_checklist`; `checklists_for` names `{"Shopping","Tools"}`; `events_for(task)` ends with two `"checklist_added"` carrying `{"checklist","","Shopping"}`; a watcher (`set_watching(8, task, true)`) has `unread_count(8) == 0`; `find_task(task)->version` unchanged; `board_revision()` raised.
  - `"checklists: name rules and the limit of 20"` — `"  "` → `blank_name`; 81 chars → `name_too_long`; the 21st → `too_many_checklists`, `checklists_for(task).size() == 20`.
  - `"checklists: rename refuses a stale name and writes nothing for the same name"` — `rename_checklist(id, "Old", "New", 7)` after another rename → `stale`; same name → success, no new event.
  - `"checklists: delete takes its items and records the count"` — 3 items, `delete_checklist` → `3`; `checklists_for` empty; event changes `{"checklist","Shopping",""}`, `{"items","3",""}`; a second delete → `stale`.
  - `"checklists: items are added in order, a paste all or nothing"` — `add_items(cl, {"Zip ties","AA batteries"})` → 2 ids, texts in order; `add_items(cl, {"ok", std::string(201,'x')})` → `item_too_long`, still 2 items; with 199 items, `add_items(cl, {"a","b"})` → `too_many_items`, still 199; `{}` → `blank_item`.
  - `"checklists: an item edited or deleted since it was drawn is refused"` — `edit_item(item, "Zip ties", "Zip ties (100)")` ok; again with drawn `"Zip ties"` → `stale`; `delete_item(item, "Zip ties")` → `stale`; `delete_item(item, "Zip ties (100)")` ok; `set_ticked(item, true, 7)` → `stale`; `edit_item` on it → `stale`.
  - `"checklists: a tick remembers who and when, an untick forgets, a repeat is no write"` — `set_ticked(i, true, 7)` → `checked`, `checked_by == 7`, `checked_at.isValid()`; the revision read after, `set_ticked(i, true, 9)` → success, `checked_by` still 7, revision unchanged; untick → `checked_by == 0`, `!checked_at.isValid()`; no `events_for` row; `version` unchanged.
  - `"checklists: items and checklists move by their neighbours as drawn"` — items `a,b,c`; `move_item(c, 0, {a,b,c})` → `c,a,b`; with `d` added since, `move_item(a, 0, {c,a,b})` still ok; with `b` deleted since, `move_item(a, 2, {c,a,b})` → `stale`; `move_checklist` likewise.
  - `"checklists: apply_ticks writes only the changes it is given"` (Review Focus 5) — items `a,b,c`; elsewhere `set_ticked(b, true, 9)`; `apply_ticks(cl, {{a,true}}, 7)` → `{1,0}`, `b` still ticked by 9; with `c` deleted, `apply_ticks(cl, {{c,true},{a,false}}, 7)` → `{1,1}`.
  - `"checklists: uncheck all clears every tick, made since included"` — two ticked → `2`, all unticked.
  - `"checklists: two writers ticking different items both keep their ticks"` (Review Focus 1) — two `std::thread`s, each with its own `tasks::task_db` on the file, ticking `a` and `b` 25 times each (alternating true/false, ending true): both ticked; every call answered success.
  - `"checklists: an archived task and a review task refuse every write"` — archived: `add_checklist`, `add_items`, `set_ticked`, `uncheck_all`, `rename_checklist`, `delete_checklist` → `archived`, reads still answer; a `submit_review` task: `add_checklist` → `review_locked`; a missing task → `not_found`.
  - `"checklists: totals and text for the board and for search"` — `checklist_totals().at(task) == checklist_total{1, 3}`; an archived task's totals absent but its `checklist_text()` present, `"Shopping\nZip ties\nAA batteries\n…"` (names then items, one per line); a task with an empty checklist has no total.
  - `"checklists: copy brings every checklist unticked, in order, and leaves the source"` — source with 2 checklists, ticked items; `copy_checklists(source, target)` → target's names and texts equal the source's, every `checked == false`; the source's ticks and version unchanged; an archived source copies; an archived target → `archived`.
  In `tests/test_activity_feed.cpp`: three `describe_event` cases with the strings above (8 items, 1 item, 0 items, and the rename).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "task_checklists|activity_feed"` — expect FAIL (compile errors first).
- [ ] **Step 3: Implement** the writes in `task_db_checklists.cpp`, the private `copy_checklists_locked` declaration beside `create_task_locked`, `notifies_watchers`, and the wording. Run Step 2's command — PASS; then `ctest --test-dir build -j8` — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/tasks/task_db.hpp src/tasks/task_db.cpp src/tasks/task_db_checklists.cpp src/tasks/activity_feed.cpp tests/test_task_checklists.cpp tests/test_activity_feed.cpp
  git commit -m "feat(tasks): checklist writes, per row, with history and the copy seam

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 3: The checklist panel on the task page: items (scripts)

**Files:**
- Create: `src/tasks/checklist_panel.hpp`, `src/tasks/checklist_panel.cpp`, `resources/scss/_checklists.scss`, `resources/js/checklist.js` (this task: Enter adds, Enter saves and Escape cancels an edit), `tests/widget_find.hpp`, `tests/test_checklist_panel.cpp`, `e2e/specs/task-checklists.spec.ts`
- Modify: `src/tasks/task_editor.hpp/.cpp` (the panel under the description; `has_unsaved_work`), `src/widgets/site_shell.cpp` (require `checklist.js` after `document_headings_drag.js`), `resources/scss/northtown.scss` (`@use 'checklists';` after `'tasks'`), `tests/js/test_switch_system.mjs` (`MAY_NAME` gains `src/tasks/checklist_panel.cpp`, with the comment "a checklist item is a box drawn as a box (spec 2026-12-17, Part 1), not an on/off setting"), `tests/admin_test_fixture.hpp` (its `find_by_id` and `click` move to `tests/widget_find.hpp`, which it includes), `tests/CMakeLists.txt` (`NTR_TASK_EDITOR_SRC` gains `checklist_panel.cpp`; target `test_checklist_panel` with `test_task_editor`'s sources and libraries), `e2e/playwright.config.ts` (`CHECKLISTS_ADMIN_USERNAME = 'e2e-checklists-admin'`, `checklistsAdminCredentials` with password `'e2e-checklists-passphrase'`, `checklistsAdminClaimLinkFile`, `checklistsCoachCredentials = { username: 'e2e-checklists-coach', password: 'northtown-fixture-checklists' }`, `checklistsCoachStateFile`, and its `--create-admin` line in the webServer command beside the quick look's)
- Test: `tests/test_checklist_panel.cpp`, `e2e/specs/task-checklists.spec.ts`

**Interfaces:**
- Consumes: Tasks 1–2; `tasks::permissions_for`; `ui::actor_check`; `status_region`; `ui::form_checkbox`; `ui::add_button`, `ui::set_button_label`, `ui::add_icon_button` (`icon::chevron_up`, `icon::chevron_down`); `ui::add_form_actions`; `ui::focus_in_place`; `ui::short_when`; `auth::display_name_for`; `ui::toast` through `status_region::announce`.
- Produces, in `checklist_panel.hpp` (namespace `tasks`):
  ```cpp
  struct checklist_panel_deps
  {
  	auth::user_db&                users;
  	ui::actor_check               check;
  	long long                     viewer_id{0};
  	display::date_format          formats{};
  	const std::chrono::time_zone* zone{nullptr};
  	int                           heading_level{2}; // the "Checklists" section's; each checklist one below
  	bool                          in_popup{false};  // the quick look: no drag (Task 6)
  	ui::confirm_popup*            confirm{nullptr}; // the screen's (Task 4)
  	std::function<void()>         history_changed;  // a checklist added, renamed or deleted (Task 4)
  };
  class checklist_panel: public Wt::WContainerWidget
  {
  public:
  	checklist_panel(task_db& db, long long task_id, permissions viewer_permissions, checklist_panel_deps deps);
  	bool          has_draft() const; // an add field not blank, an open edit or rename differing from what it opened with
  	Wt::Signal<>& settled();         // after every press that wrote or was refused, never after a sign-out
  	// test seams: press what a person presses, by item or checklist id
  	void        type_new_item_for_test(long long checklist_id, const std::string& text);
  	void        add_item_for_test(long long checklist_id);
  	void        tick_for_test(long long item_id, bool ticked);
  	void        open_edit_for_test(long long item_id);
  	void        type_edit_for_test(long long item_id, const std::string& text);
  	void        save_edit_for_test(long long item_id);
  	void        delete_item_for_test(long long item_id);
  	void        move_item_for_test(long long item_id, int step); // -1 Move up, +1 Move down
  	std::string summary_text() const;
  	std::string new_item_text_for_test(long long checklist_id) const;
  };
  ```
- Root `section#task-checklists[data-dirty-ignore]` (`aria-labelledby="task-checklists-heading"`), heading `h<heading_level>#task-checklists-heading` "Checklists", summary `#task-checklists-summary` (its `status_region`). Drawn when the task has a checklist, or the viewer may add one; never for a review task.
- Per checklist (block `div#checklist-<cid>.checklist`): `h<level+1>#checklist-<cid>-heading` holding the name, then `span#checklist-<cid>-count.checklist-count` "3 of 8"; `ul#checklist-<cid>-items.checklist-items[data-checklist-list][data-checklist-id][data-checklist-build]` (`list_order::list_stamp` of the drawn item ids); per item `li#checklist-item-<iid>[data-checklist-item]`: the box `#checklist-item-<iid>-box` (`ui::form_checkbox`, `data-dialog-ignore`, `aria-describedby="checklist-item-<iid>-by"`), its `<label for>` text `.checklist-item-text`, `span#checklist-item-<iid>-by.checklist-item-by` ("Sam · Dec 4" through `short_when`, empty while unticked; always present so a tick only sets its text), and, when editable, Edit (`#checklist-item-<iid>-edit`, small secondary, `set_button_label("Edit", "<text>")`), Delete (`-delete`, small destructive, `set_button_label("Delete", "<text>")`, no question), Move up / Move down (`-up`, `-down`, `add_icon_button` "Move <text> up" / "down", tooltip "Move up" / "Move down", left out at the first / last place). Then the add row: `label[for=checklist-<cid>-new]` "Add an item" with a visually hidden " to <name>", `textarea#checklist-<cid>-new[rows=1][data-checklist-add]`, and `ui::add_form_actions` holding "Add" (`#checklist-<cid>-add`, secondary, `set_button_label("Add", "item to <name>")`).
- Editing an item replaces its row's words and buttons with `input#checklist-item-<iid>-field[data-checklist-edit]` (labelled "Edit <text>"), and a `form_actions` row Cancel (`-cancel`) then Save (`-save`, primary). Every redraw of a row, a block or the list is a new container.
- `checklist.js`: Enter (no Shift) in `[data-checklist-add]` prevents the newline and clicks its block's Add; Enter in `[data-checklist-edit]` clicks its row's Save; Escape there clicks Cancel (and is stopped so a popup holding it stays open). Delegated from the document; no JSlot.
- Every press: `const auto held = m_check(); if(!held) { return; }`, then `permissions_for(*held, m_db.settings()).edit_details`, else `report("You are no longer permitted to edit this task's details.")` and redraw read-only. A refusal from the store is `report(checklist_refusal(...))`; `stale` also redraws that checklist (typing kept: the add field's text, an open edit's field, re-opened over the redrawn row when its item survives). A paste (more than one non-blank line) with a bad line says `"Line 3: An item can be at most 200 characters."`; a `too_many_items` reads the room from the fresh checklist.
- After a write: Add → field emptied, focus kept in it (`ui::focus_in_place({"checklist-<cid>-new"})`), toast "Added." / "Added N items."; tick → the count and the "by" text set in place, nothing redrawn, no toast; Save edit → row redrawn, focus on its Edit, toast "Saved."; Delete → row removed, focus on the next item's box, else the previous's, else the add field, toast `Deleted “<text>”.`; Move → the list redrawn, focus on the same move button, or the other one at an end, toast `Moved “<text>” to position N of M.`
- `task_editor`: in `build_main` after `build_description`, `m_checklists = main->addNew<checklist_panel>(m_db, m_task_id, m_permissions, {...})` with `heading_level` 2 on the page and 3 in the popup, `editable` decided inside the panel from `m_permissions.edit_details`, the task's archived flag and review link; `m_checklists->settled()` forwards to `m_settled`; `has_unsaved_work()` ORs `m_checklists->has_draft()`; `rebuild()` resets `m_checklists = nullptr`.
- Styles (`_checklists.scss`, roles only): the count and "by" text muted; `.checklist-item-text { overflow-wrap: anywhere; min-width: 0; }` and the row a grid that wraps its buttons under the text below 48rem; the box at least 24 px.

- [ ] **Step 1: Move `find_by_id` and `click` to `tests/widget_find.hpp`** (unchanged bodies), include it from `admin_test_fixture.hpp`; `cmake --build build -j8 && ctest --test-dir build -j8` — PASS (no behaviour change).
- [ ] **Step 2: Write the failing widget tests** in `tests/test_checklist_panel.cpp` (`[checklist_panel]`; `WTestEnvironment` with Ajax on; a task with checklist "Shopping" seeded through `task_db`; the panel built inside a `task_editor` for the coach where the case is about the editor, alone otherwise):
  - `"the panel draws each checklist with its count and items"` — with items `a` (ticked by account 1) and `b`, the rendered HTML holds `id="task-checklists-heading"`, `>Checklists<`, `id="checklist-<cid>-heading"`, `1 of 2`, `id="checklist-item-<iid>-box"`, `aria-describedby="checklist-item-<iid>-by"`, the ticker's name and date in `-by`; a removed account's tick reads `auth::removed_member_name`.
  - `"ticking writes at once, sets the count in place and leaves the task form clean"` — `tick_for_test(i, true)` → `checklists_for` ticked by the viewer; the count reads `2 of 2`; `find_task(task)->version` unchanged; the editor's `has_unsaved_work()` false; no toast.
  - `"Enter's Add adds the item and keeps the field for the next"` — `type_new_item_for_test(cl, "Spare bolts")`, `add_item_for_test(cl)` → item stored last; `new_item_text_for_test(cl).empty()`; toast "Added.".
  - `"a paste adds one item per line"` — `"a\n\nb\r\nc"` → 3 items, toast "Added 3 items.".
  - `"a paste past the limit adds nothing and keeps the text"` (Review Focus 4) — 199 items, paste `"x\ny"` → `summary_text() == "A checklist can have at most 200 items; this one has room for 1 more."`, 199 items, the field still `"x\ny"`; a paste `"ok\n" + std::string(201,'x')` → `"Line 2: An item can be at most 200 characters."`.
  - `"an edit saves in place"` and `"an edit saved after another tab deleted the item is refused and keeps the typing"` (Review Focus 2) — `open_edit_for_test`, `type_edit_for_test(i, "Zip ties (100)")`, `delete_item` through the store, `save_edit_for_test(i)` → `summary_text() == "This checklist changed since it was shown."`, the row gone, the typed text still in a field (`has_draft()` true).
  - `"delete needs no question and moves the focus to the next item"`; `"Move up and Move down reorder within the checklist"` (the first row has no Move up, the last no Move down).
  - `"a press after edit_details was taken away is refused and redraws read-only"` — student caps, then `update_settings` turning `allow_member_edit_details` off; `tick_for_test` → `summary_text() == "You are no longer permitted to edit this task's details."`, nothing written, no box enabled, no Add.
  - `"an archived task's checklists are drawn read-only"` and `"a review task draws no checklists"` (no `task-checklists` id at all).
  - `"typing in the add field is unsaved work for the quick look"` — `has_draft()` true; the editor's `has_unsaved_work()` true.
- [ ] **Step 3: Run** `cmake --build build -j8 && ctest --test-dir build -R "checklist_panel|switch_system"` — expect FAIL.
- [ ] **Step 4: Implement** the panel, the editor wiring, `checklist.js`, the styles, `site_shell`'s require, the `MAY_NAME` entry. Run Step 3's command — PASS; `ctest --test-dir build -j8` — PASS.
- [ ] **Step 5: Start the e2e spec** `e2e/specs/task-checklists.spec.ts`: a `fixture` describe (`mode: 'serial', retries: 0`) with `"checklists fixture: the admin claims its link"` and `"checklists fixture: makes the checklists coach"` (as `task-quick-look.spec.ts`'s fixture, saving `checklistsCoachStateFile`), and a helper `checklistTask(page, title): Promise<string>` that creates a task through the New task popup and answers its `/tasks/<id>`. A checklist can only be made through the page once Task 4 lands, so this task's browser tests are written in Task 4's Step 4. Run `cd e2e && npx playwright test specs/task-checklists.spec.ts --no-deps -g "checklists fixture"` — PASS.
- [ ] **Step 6: Commit**
  ```
  git add src/tasks/checklist_panel.hpp src/tasks/checklist_panel.cpp src/tasks/task_editor.hpp src/tasks/task_editor.cpp src/widgets/site_shell.cpp resources/js/checklist.js resources/scss/_checklists.scss resources/scss/northtown.scss tests/js/test_switch_system.mjs tests/widget_find.hpp tests/admin_test_fixture.hpp tests/test_checklist_panel.cpp tests/CMakeLists.txt e2e/playwright.config.ts e2e/specs/task-checklists.spec.ts
  git commit -m "feat(tasks): checklist items on the task page: tick, add, paste, edit, delete, move

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 4: Checklists themselves: Add checklist, the "⋯" menu, and Activity

**Files:**
- Modify: `src/tasks/checklist_panel.hpp/.cpp`, `src/tasks/task_editor.cpp` (`history_changed` → `refresh_activity()`; `confirm` → `m_confirm`), `resources/scss/_checklists.scss`
- Test: `tests/test_checklist_panel.cpp`, `e2e/specs/task-checklists.spec.ts`

**Interfaces:**
- Consumes: Task 3's panel; `ui::confirm_popup::ask`, `ui::confirmation`, `focus_after`; `ui::outside_press` (window key `"ntChecklistMoreOutside"`, one per panel: one menu open at a time); `ui::scripted_slot`.
- Produces (seams): `void open_add_checklist_for_test(); void type_checklist_name_for_test(const std::string& name); void add_checklist_for_test(); void open_menu_for_test(long long checklist_id); void rename_for_test(long long checklist_id, const std::string& name); void move_checklist_for_test(long long checklist_id, int step); void uncheck_all_for_test(long long checklist_id); void delete_checklist_for_test(long long checklist_id);` (the last two press the menu item, then the popup's action).
- "+ Add checklist" (`#checklist-add-open`, secondary, after the last checklist): reveals in place `label[for=checklist-add-name]` "Checklist name", `input#checklist-add-name` and `ui::add_form_actions` Cancel (`#checklist-add-cancel`) then "Add checklist" (`#checklist-add-confirm`, primary); Enter in the name field adds (`checklist.js`, `[data-checklist-name]`). After it: the new block drawn, focus in its add-item field, toast `Added the checklist “<name>”.`, `history_changed()`.
- The checklist's "⋯" (`#checklist-<cid>-more`, `add_icon_button(icon::ellipsis, "Actions for <name>", "Actions")`, `aria-expanded`, `aria-controls`) opens `#checklist-<cid>-menu` with `add_menu_item`s: Rename… (`-rename`), Move up / Move down (`-move-up`, `-move-down`, only where they move), "Uncheck all…" (`-uncheck-all`, only with a ticked item), "Delete checklist…" (`-delete`). Closed by the button again, an outside press, Escape (`checklist.js`) or any item.
- Rename… replaces the heading with `input#checklist-<cid>-name` (labelled "Name of <name>") and a `form_actions` row Cancel (`-rename-cancel`) then Save (`-rename-save`, primary); a `stale` refusal keeps the typing.
- "Uncheck all…" asks `{question: "Uncheck every item in <name>?", explanation: "Every item ticked now is unticked, including any ticked since you opened this page.", safe_label: "Cancel", action_label: "Uncheck all", action_kind: destructive, id: "checklist-uncheck"}`; then toast "Unchecked N items." / "Unchecked 1 item.".
- "Delete checklist…" asks `{question: "Delete the checklist <name>?", explanation: "It holds 8 items. They are deleted with it." | "It holds 1 item. It is deleted with it." | "It holds no items.", safe_label: "Cancel", action_label: "Delete checklist", action_kind: destructive, id: "checklist-delete"}`; then the block goes, toast `Deleted the checklist “<name>”.`, focus `m_confirm->focus_after(m_status, <the panel heading>)`, `history_changed()`.
- Without `deps.confirm` (a test, Task 5's no-JS path) both questions are `ui::add_inline_confirmation` in the block with the same ids.

- [ ] **Step 1: Write the failing tests** (`[checklist_panel]`):
  - `"Add checklist asks for a name and adds it last, with an Activity item"` — editor built with a `ui::confirm_popup`; `open_add_checklist_for_test(); type_checklist_name_for_test("Spares"); add_checklist_for_test();` → `checklists_for` last is "Spares"; the editor's activity HTML holds `added the checklist Spares`; focus target id `checklist-<new>-new`.
  - `"a blank or too long name is refused on the field and keeps the typing"` — `"Enter a name for the checklist."`; 81 chars → `"A checklist's name can be at most 80 characters."`.
  - `"the 21st checklist is refused"` — `"A task can have at most 20 checklists."`.
  - `"rename, and a stale rename keeps the typing"`; `"checklists move among themselves"`.
  - `"Uncheck all asks first, then clears every tick"` — the popup is asking `"checklist-uncheck"` with the explanation above; its action → 0 ticked, toast "Unchecked 2 items.".
  - `"Delete checklist asks naming its item count"` — explanation `"It holds 3 items. They are deleted with it."`; Cancel leaves it; the action deletes it and Activity holds `deleted the checklist Shopping (3 items)`.
  - `"a review task offers no Add checklist"` (no `checklist-add-open`).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R checklist_panel` — FAIL. **Step 3: Implement**; run — PASS; `ctest --test-dir build -j8` — PASS.
- [ ] **Step 4: Write the e2e tests** in `task-checklists.spec.ts` (each `gotoSettled` the task page first; coach from `checklistsCoachStateFile`; unique titles `CL <what> <uuid8>`): `"a coach adds a checklist and items, Enter keeping the field"` (type, press Enter, the item appears, `#checklist-<cid>-new` focused and empty, Activity says "added the checklist Packing"); `"pasting three lines adds three items"` (`page.locator(field).fill("a\nb\nc")` then Add); `"ticking shows who and when, and the page has no unsaved changes"` (`#task-unsaved` says "No unsaved changes."); `"an item is edited with Enter and deleted without a question"`; `"Delete checklist asks, naming the items"`; `"Uncheck all asks, then clears"`; `"a long unbroken item wraps on a phone"` (Review Focus 3: at 390×844, a 200-character `x` item; `document.documentElement.scrollWidth <= clientWidth`, and the same in the quick look); `"the quick look shows the checklists, editable"` (open from the board, tick there, `#board-dialog #checklist-item-<iid>-box` checked, closing asks nothing).
- [ ] **Step 5: Run** `cd e2e && npx playwright test specs/task-checklists.spec.ts --no-deps -g "checklists fixture|adds a checklist|pasting three|ticking shows|edited with Enter|Delete checklist asks|Uncheck all asks|long unbroken|quick look shows"` — PASS.
- [ ] **Step 6: Commit**
  ```
  git add src/tasks/checklist_panel.hpp src/tasks/checklist_panel.cpp src/tasks/task_editor.cpp resources/js/checklist.js resources/scss/_checklists.scss tests/test_checklist_panel.cpp e2e/specs/task-checklists.spec.ts
  git commit -m "feat(tasks): add, rename, move, uncheck and delete checklists, in Activity

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 5: Checklists without JavaScript

**Files:**
- Modify: `src/tasks/checklist_panel.hpp/.cpp`, `resources/scss/_checklists.scss`
- Test: `tests/test_checklist_panel.cpp`, `e2e/specs/task-checklists.spec.ts`

**Interfaces:**
- Consumes: `ui::scripted_slot` (the scripted half: the "⋯" menu and the box's `changed()`; the plain half: the buttons below), `ui::add_inline_confirmation` with `ui::inline_focus::safe`, `form_checkbox`'s plain-mode un-tick.
- Produces (seam): `void save_ticks_for_test(long long checklist_id); void set_box_for_test(long long item_id, bool ticked);` (sets the box's state without its `changed()`, as a plain post does).
- Without JavaScript: under each checklist's items, a `form_actions` row with "Save ticks" (`#checklist-<cid>-save-ticks`, primary, `set_button_label("Save ticks", "in <name>")`); the box's `changed()` does nothing when `!environment().ajax()`. The panel keeps, per checklist, `std::map<long long, bool> m_drawn_ticks` (each item's state when the block was last drawn); Save ticks sends `apply_ticks(cid, {only items whose box differs from m_drawn_ticks}, viewer)`, redraws the checklist, says "Saved." (nothing changed: "Nothing to save.", nothing written); `gone > 0` adds the stale sentence in the summary.
- The "⋯" menu is replaced by a row of plain buttons in the block's header (`-rename`, `-move-up`, `-move-down`, `-uncheck-all`, `-delete`, same ids and words); Uncheck all… and Delete checklist… draw `add_inline_confirmation` in the block with `inline_focus::safe`; Rename… and Edit draw their forms in place on the post. "+ Add checklist": the name form is drawn open, no reveal button. The add field's Enter is a newline; Add adds one item per line.

- [ ] **Step 1: Write the failing tests** (`env.setAjax(false)`):
  - `"Save ticks writes only the boxes changed from what was drawn"` (Review Focus 5) — items `a` (unticked), `b` (unticked), `c` (ticked) drawn; elsewhere `set_ticked(b, true, 9)` and `set_ticked(c, false, 9)`; `set_box_for_test(a, true)` (b and c posted as drawn: b unticked, c ticked); `save_ticks_for_test(cl)` → `a` ticked by the viewer, `b` still ticked by 9, `c` still unticked; the redrawn boxes show all three as stored.
  - `"Save ticks after an item was deleted elsewhere says so and saves the rest"`.
  - `"no menu without scripts: the actions are buttons and the questions in place"` — HTML has no `checklist-<cid>-more`; `checklist-<cid>-delete` pressed → `checklist-delete-safe` and `checklist-delete-action` in the block; the action deletes.
  - `"without scripts a box change alone writes nothing"` — `tick_for_test(a, true)` → not stored.
- [ ] **Step 2: Run** `ctest --test-dir build -R checklist_panel` (after `cmake --build build -j8`) — FAIL. **Step 3: Implement**; run — PASS; full ctest — PASS.
- [ ] **Step 4: Write the e2e test** `"without scripts every action is a post, and Save ticks keeps another's tick"` (`markUnscripted` context for the coach, a scripted second context of the same coach): the unscripted page adds a checklist and two items by posts; the scripted page ticks item 2; the unscripted page (not reloaded) ticks item 1 and presses Save ticks; reloaded, both are ticked. Run `npx playwright test specs/task-checklists.spec.ts --no-deps -g "checklists fixture|without scripts every action"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/tasks/checklist_panel.hpp src/tasks/checklist_panel.cpp resources/scss/_checklists.scss tests/test_checklist_panel.cpp e2e/specs/task-checklists.spec.ts
  git commit -m "feat(tasks): checklists without JavaScript: posts, in-place questions, Save ticks by difference

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 6: Dragging an item within its checklist

**Files:**
- Modify: `resources/js/checklist.js` (a `drag_gesture.js` configuration), `src/tasks/checklist_panel.hpp/.cpp` (grip, bridge), `resources/scss/_checklists.scss` (`.checklist-drop-bar`, `.checklist-drag-copy`, drawn as the documents' are)
- Test: `tests/test_checklist_panel.cpp`, `e2e/specs/task-checklists.spec.ts`

**Interfaces:**
- Consumes: `window.ntrDragGesture.register` (`keyboard: true`), `window.ntrDocumentsDrag` geometry (`slotAt`, `barAt`), `list_order::list_stamp` / `parse_list_stamp`, `task_db::move_item`, `icon::grip_vertical`.
- Produces: `class checklist_drop_bridge: public Wt::WContainerWidget { public: checklist_drop_bridge(); Wt::JSignal<std::string, std::string, int, std::string>& dropped(); protected: void enableAjax() override; }` (signal name `"checklistDrop"`, defining `window.ntrChecklistDrop(checklistId, itemId, index, build)` in its constructor and in `enableAjax()`, as `sponsors_drop_bridge`); the panel's `void drop_for_test(const std::string& checklist_id, const std::string& item_id, int index, const std::string& build);`.
- A grip (`#checklist-item-<iid>-grip`, `[data-checklist-grip]`, `add_icon_button(icon::grip_vertical, "Move <text>", "Drag to move")`) first in each editable row, only with scripts, only with 2 or more items, and **never in the quick look** (`deps.in_popup`: `drag_gesture.js` lifts nothing inside an open `<dialog>`; Move up / Move down serve there).
- The kind: `name: 'checklist'`; `ready()` is `typeof window.ntrChecklistDrop === 'function'` **and no tick in flight** (`!(window.ntrLive && window.ntrLive.inFlight())`: a tick redraws these lists, CLAUDE.md's rule for such a list); `find` from a grip to its `li[data-checklist-item]` and `ul[data-checklist-list]`; one list, so an item never leaves its checklist; `label` the item's `.checklist-item-text`; `listLabel` "the checklist <heading text>"; `describe` reads `data-checklist-id`, `data-checklist-item-id` and `data-checklist-build`.
- On the drop: unknown ids or an unparsable build are ignored without a word; else the press re-checks as every press, `move_item(item, index, *parse_list_stamp(build))`; `stale` → `list_order::stale_list_sentence` ("This list changed since it was shown. Nothing was moved."), the list redrawn and the grip refocused (`ui::focus_in_place`); success → the list redrawn, the grip refocused, the move toast; a drop back in place writes and says nothing.

- [ ] **Step 1: Write the failing tests**: `"a drop moves the item and refocuses its grip"` (`drop_for_test(std::to_string(cl), std::to_string(c), 0, stamp_of({a,b,c}))` → `c,a,b`); `"a drop whose neighbours changed is refused and puts the list back"` (`b` deleted first → summary `"This list changed since it was shown. Nothing was moved."`, order unchanged); `"a drop naming another checklist's item is ignored"`; `"no grip in the quick look or with one item"`.
- [ ] **Step 2: Run** (`cmake --build build -j8 && ctest --test-dir build -R checklist_panel`) — FAIL. **Step 3: Implement**; run — PASS; full ctest (including `js_drag_gesture`) — PASS.
- [ ] **Step 4: Write the e2e test** `"an item is dragged within its checklist, by mouse and by keyboard"` (mouse: press on the grip, move 20 px past the next row, release; keyboard: focus the grip, Space, ArrowDown, Enter; both reordered after a reload). Run `npx playwright test specs/task-checklists.spec.ts --no-deps -g "checklists fixture|dragged within"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add resources/js/checklist.js resources/scss/_checklists.scss src/tasks/checklist_panel.hpp src/tasks/checklist_panel.cpp tests/test_checklist_panel.cpp e2e/specs/task-checklists.spec.ts
  git commit -m "feat(tasks): drag a checklist item within its checklist

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 7: The board card's count

**Files:**
- Modify: `src/tasks/board_view.hpp/.cpp` (`card_face`, `read_board`, `build_card`, `fingerprint_of`), `resources/scss/_tasks.scss` (`.card-checklist`)
- Test: `tests/test_board_view.cpp`

**Interfaces:**
- Consumes: `task_db::checklist_totals()`, `checklist_card_mark`, `checklist_card_label`.
- Produces: `board_view::card_face` gains `checklist_total checklist{};`; `read_board` reads `m_db.checklist_totals()` once per load (beside `live_blockers()`); `fingerprint_of` appends `std::to_string(face.checklist.done)` and `std::to_string(face.checklist.total)`; `build_card` draws, in `card-meta` after the holding-up badge and only when `total > 0`, `span.card-checklist[role="img"][aria-label="Checklist: 3 of 8 done"]` holding `☑ 3/8`.

- [ ] **Step 1: Write the failing tests**: `"a card with checklist items shows the count, named"` (HTML holds `class="card-checklist"`, `role="img"`, `aria-label="Checklist: 1 of 2 done"`, `☑ 1/2`; a task with no items has no `card-checklist`); `"live: a tick elsewhere redraws the card's count, tinted"` (using `live_board`: `set_ticked` through `b.db`, `b.tick()` → the card's `.card-checklist` now `2/2`, `hasStyleClass("board-card-updated")`, other cards the same widgets).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R board_view` — FAIL. **Step 3: Implement**; run — PASS; full ctest — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/tasks/board_view.hpp src/tasks/board_view.cpp resources/scss/_tasks.scss tests/test_board_view.cpp
  git commit -m "feat(tasks): the board card counts its checklist items

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 8: Live checklists on the task page and in the board's quick look

**Files:**
- Modify: `src/widgets/live_period.hpp` (task page paths fast), `src/tasks/task_editor.hpp/.cpp` (`ui::live_screen`), `src/tasks/tasks_shell.cpp` (`ctx.show_live(editor)` in `task_page`), `src/tasks/checklist_panel.hpp/.cpp` (`live_update`), `src/tasks/quick_look.hpp/.cpp` (`live_check(facts)`), `src/tasks/board_view.cpp` (passes `current_live_facts()`), `docs/known-issues.md` ("Dynamic updates": the task page's 5 s tick reads its checklists each tick; a checklist row in edit mode or a rename is never redrawn under the typing; no drag in the quick look)
- Test: `tests/test_live_tick.cpp`, `tests/test_checklist_panel.cpp`, `tests/test_quick_look.cpp`, `e2e/specs/task-checklists.spec.ts`

**Interfaces:**
- Consumes: `ui::live_screen`, `ui::live_facts`, `ui::focus_in_place_if_lost`, `tasks::task_id_from_path`, `tasks::task_comment_route_from`.
- Produces:
  - `ui::live_period_ms` answers `live_period_fast_ms` also when `tasks::task_id_from_path(path) != 0` or `tasks::task_comment_route_from(path).has_value()` (its comment updated; `/tasks/<id>/archive` stays slow).
  - `class task_editor: public Wt::WContainerWidget, public ui::live_screen` with `void live_update() override;` (→ `live_checklists(current_live_facts())`) and `void live_checklists(const ui::live_facts& facts);` (nothing when there is no panel).
  - `void checklist_panel::live_update(const ui::live_facts& facts);` — reads `checklists_for(task)` and the task's archived flag; compares each checklist with what it drew (name, item ids in order, each item's text, tick, ticker and time); redraws, each into a new container, only the checklists that differ (a new one appended, a gone one removed, an order change moving the blocks), and within a redrawn checklist only the rows that differ; **never** the add row, a row in edit mode, or an open rename (their typing stays in the same widgets; a later Save of an item gone since is refused as Task 3 says); an item ticked elsewhere updates its box, count and "by" text in place. Archived since: redrawn read-only. Focus: `ui::focus_in_place_if_lost({facts.focused_id, "checklist-<cid>-heading" of its block, "task-checklists-heading"})` only when a redrawn element held it. Nothing redrawn, nothing written to the page. Never a toast.
  - `void quick_look::live_check(const ui::live_facts& facts = {});` — after its own version and archive checks, `m_editor->live_checklists(facts)` while the dialog is open and the task not archived; the changed note still compares only `task->version`.

- [ ] **Step 1: Write the failing tests**:
  - `tests/test_live_tick.cpp`: move `"/tasks/12"` from the once-a-minute case into a new `"a task page ticks every five seconds"` with `CHECK(ui::live_period_ms("/tasks/12", true) == 5000); CHECK(ui::live_period_ms("/tasks/12/comment/1/section-3", true) == 5000); CHECK(ui::live_period_ms("/tasks/12/archive", true) == 60000);`.
  - `tests/test_checklist_panel.cpp` (`[checklist_panel][live]`, an editor on the page): `"live: a tick elsewhere is drawn in place and the task form stays clean"` (`set_ticked` through the store; `editor.set_live_facts({}); editor.live_update();` → the box checked, `2 of 2`, the other checklist's block the same widget); `"live: typing in the add field and an open edit survive a redraw"` (type into `checklist-<cid>-new` and open an edit on item `a`; elsewhere add an item and tick `b`; tick → the new item drawn, `new_item_text_for_test(cl)` unchanged, item `a`'s field still holds the typing); `"live: a checklist added and one deleted elsewhere appear and go"`; `"live: nothing changed redraws nothing"` (every block the same widget); `"live: archived elsewhere, the checklists turn read-only"`.
  - `tests/test_quick_look.cpp`: `"live: a checklist ticked elsewhere is drawn in the open quick look, with no changed note"` (`host.look->live_check()` → the box checked, `notes_drawn_for_test() == 0`).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "live_tick|checklist_panel|quick_look"` — FAIL. **Step 3: Implement**, update `docs/known-issues.md`; run — PASS; full ctest — PASS.
- [ ] **Step 4: Write the e2e tests**: `"two browsers ticking at once each see both ticks"` (Review Focus 1: two contexts of the coach on the same task page, each ticks its own item in the same second (`Promise.all`); each page shows both ticked within 10 s, no reload); `"a tick elsewhere reaches an open quick look within seconds, typing kept"` (page A's quick look with text typed in the add field; page B ticks; A shows it within 10 s, the add field still holds its text and keeps the focus). Pages that must stay stale while another writes call `holdLiveTicks`; none here need `hurryLiveTicks` (5 s is the period). Run `npx playwright test specs/task-checklists.spec.ts --no-deps -g "checklists fixture|ticking at once|reaches an open quick look"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/widgets/live_period.hpp src/tasks/task_editor.hpp src/tasks/task_editor.cpp src/tasks/tasks_shell.cpp src/tasks/checklist_panel.hpp src/tasks/checklist_panel.cpp src/tasks/quick_look.hpp src/tasks/quick_look.cpp src/tasks/board_view.cpp docs/known-issues.md tests/test_live_tick.cpp tests/test_checklist_panel.cpp tests/test_quick_look.cpp e2e/specs/task-checklists.spec.ts
  git commit -m "feat(tasks): checklists update live on the task page (5 s) and in the board's quick look

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 9: The accessibility states

**Files:**
- Modify: `e2e/specs/a11y-states.spec.ts`
- Test: the same

**Interfaces:**
- Consumes: the sweep's `PageState` registry, lane `'tasks'`, `gotoSettled`, `clickSettled`, `markUnscripted` states (`scripted: false`, `posted: true` where reached by a post).
- Produces: a helper `checklistTaskPath(page: Page, scheme: Scheme): Promise<string>` making (once per scheme, reusing it when present) the task `A11y checklists (<scheme>)` with the checklist "Packing" holding a ticked item, an unticked item and a 200-character one, through the page's own controls; and these states, all `session: 'coach'`, `lane: 'tasks'`:
  - `'a task page with checklists'` — `present: ['#task-checklists[aria-labelledby="task-checklists-heading"]', '[id^="checklist-item-"][id$="-box"][aria-describedby]', 'label[for$="-box"]', '.checklist-count', '[id$="-new"][data-checklist-add]', 'label[for$="-new"]', '[id$="-grip"]']`.
  - `'a checklist's ⋯ menu open'` — `['[id$="-more"][aria-expanded="true"]', '[id^="checklist-"][id$="-menu"]']`.
  - `'a checklist item being edited'` — `['[data-checklist-edit]', '[id$="-save"]', '[id$="-cancel"]']`.
  - `'Add checklist's name form open'` — `['label[for="checklist-add-name"]', '#checklist-add-name', '#checklist-add-confirm']`.
  - `'Delete checklist's question'` — `['#task-confirm[open]', '#checklist-delete-safe', '#checklist-delete-action']` (nothing deleted: the sweep's reload closes it).
  - `'a refused checklist add'` — an empty Add: `['#task-checklists-summary[role="alert"]']`.
  - `'the quick look with checklists'` — `['#board-dialog #task-checklists', '#board-dialog [id$="-box"]']`.
  - `'checklists without scripts'` (`scripted: false`) — `['[id$="-save-ticks"]', '[id^="checklist-"][id$="-rename"]']`; and `'a checklist's delete question without scripts'` (`scripted: false`, `posted: true`) — `['#checklist-delete-safe[autofocus]', '#checklist-delete-action']`.
  - A `cleanup`/`undo` is not needed: the task is per scheme and every state reached leaves it as made (a refused add writes nothing; the question is never answered).

- [ ] **Step 1: Add the states**, then run `cd e2e && npx playwright test specs/a11y-states.spec.ts -g "provisions a coach, a task|checklist"` — expect the scans to run in both schemes; fix any violation in the widget (not the registry) and re-run until PASS.
- [ ] **Step 2: Run** `npx playwright test specs/no-sideways-scroll.spec.ts --no-deps` — PASS (the task page is already in its list; the checklist task's long item is on a task page it does not visit, so Task 4's own phone test is the check).
- [ ] **Step 3: Commit**
  ```
  git add e2e/specs/a11y-states.spec.ts
  git commit -m "test(a11y): checklist states, scripted and not, in both palettes

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

---

## Self-review notes (for the reviewer)

- Spec coverage: storage and limits (Tasks 1–2), who (Tasks 3, 5: re-derived `edit_details`, archived, review), each action (3, 4, 5, 6), saving without version or dirty form (2, 3), live (7, 8), card (7), Activity (2, 4), removed account (3), Elsewhere (nothing: no `--export-content`, no digest change). Parts 2 and 3: `copy_checklists` / `copy_checklists_locked` and `checklist_text()` (Task 2, Task 1).
- Suggested CLAUDE.md wording (do not edit it): a paragraph "Checklists (spec `2026-12-17-checklists-copy-search-design.md`, Part 1) are complete: `task_checklist` / `task_checklist_item` (tasks v3), per-row writes that raise the board revision and never the task's version, `tasks::checklist_panel` in the task editor, `/tasks/<id>` ticking every 5 s, `checklist.js`'s drag (not in the quick look), the card's ☑ count, and `copy_checklists_locked` / `checklist_text()` for copy and search"; `tasks` "at version 3"; `MAY_NAME`'s new entry under `form_switch`'s paragraph; `live_period_ms`'s 5 s list.
