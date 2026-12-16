# Document Highlights Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A coach or admin highlights a team document (Indefinitely, For a span, Until a date); readers see a Highlighted section, a dot on what is unseen, a steady glow on the Documents link, and a bell row (parents get the bell too).

**Architecture:** The `documents` domain gains two columns on `document`, a per-role table recording when a highlight reached each role, and a per-person "last opened /documents" table (v2 migration). Everything a reader sees is derived at read time by one pure function over those rows, so expiry, stopping and role changes need no cleanup. The bell takes a third source, like the attendance notice.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest, Playwright e2e with axe, SCSS colour roles.

**Spec:** `docs/superpowers/specs/2026-12-15-document-highlights-design.md` (read it whole; it is the authority).

## Global Constraints

- Build with `cmake --build build -j8`, never a bare `-j`. Never run two builds or ctests at once, or a build during an e2e run.
- **Never** `pgrep -f` / `pkill -f`, and never an `until ! pgrep` / `while pgrep` waiter loop; wait on a PID or a task id. Stop only processes you started.
- e2e on port 9120; one file at a time: name it with no `--project`, add `--no-deps` (except `a11y-states.spec.ts` and `admin.spec.ts`, whose `-g` must include "provisions a coach, a task" / "provisions a coach and a mentor"). Never `--repeat-each`. Do not run the full `npm test`; the controller does.
- TDD: each test is seen failing before the code that passes it. clang-format 21 on changed lines (`git clang-format`); `ctest`'s `clang_format_check` must pass.
- Commit messages end with a blank line, then `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. No push, no merge, no CLAUDE.md edits (report suggested wording instead).
- American spelling in all copy. No raw colours outside `_variables.scss` / `_contrast.scss` (four edits per new colour, CLAUDE.md).
- Every button through `ui::add_button`; every checkbox a `ui::form_switch`/`form_checkbox`; radios are `Wt::WRadioButton` in a `Wt::WButtonGroup` (not a checkbox, so `test_switch_system` is untouched).
- `<details>`, `<summary>` and `<dialog>` are never created in an Ajax update (CLAUDE.md hazard): popups built in constructors, disclosures through `ui::add_disclosure`, a redrawn list in a new container.
- A press re-checks the sign-in and `administer_site` first (`admin::refresh_actor`, return at once on nullopt).
- **Highlighted now** = `highlighted_at` set and (`highlight_until` unset or now < `highlight_until`).
- **Counted** for a viewer = highlighted now and the viewer's **own role bit** is in the document's roles (never `administer_site`). **Listed** = highlighted now and `documents::may_open`. **Unseen** = counted, the viewer's role has a `document_highlight_role` row whose `since` > the viewer's `seen_at` (or no `seen_at`), and whose `by_user_id` ≠ the viewer.
- Copy, verbatim: popup heading `Highlight “<title>”`; choices `Indefinitely`, `For`, `Until`; units `days`, `weeks`; hint `through the end of that day`; buttons `Cancel`, `Highlight`, `Stop highlighting`; toasts `Highlighted “<title>”.` / `Stopped highlighting “<title>”.`; refusals `Choose today or a later date.`, `Enter a date.`, `Enter a whole number from 1 to 365.` (days) / `Enter a whole number from 1 to 52.` (weeks), `That document no longer exists.`; row pill `Highlighted`; button labels `Highlight…` / `Highlighted…`; section heading `Highlighted` with suffix ` (1 document)` / ` (N documents)`; dot words `Highlighted since your last visit`; link name `Documents, N highlighted`; bell row `Documents: N highlighted since your last visit` (N ≥ 1, same wording for 1); bell name part `1 document highlighted since your last visit` / `N documents highlighted since your last visit`.

## Review Focus

1. **No team time zone set** (`attendance::team_zone()` nullopt): For/Until end at the end of the day in UTC, never a crash or a refusal. Pinned in Task 1.
2. **A day with a DST change** in the team zone: "Until 2027-03-14" in America/Chicago ends at that day's local midnight (23 h day), not 24 h after its start. Pinned in Task 1.
3. **The document deleted (or its highlight stopped by another coach) while the popup is open**: Highlight says "That document no longer exists." / saves a fresh highlight, never throws. Pinned in Task 3.
4. **A viewer whose role changes** (student → parent): counts, dot and link follow at the next refresh with no stored cleanup. Pinned in Task 1 (pure) .
5. **A no-JavaScript post with Until chosen and the For fields also filled** (all fields show without scripts): only the chosen radio's fields are read; the others are ignored even if invalid. Pinned in Task 3.

---

### Task 1: The highlight model (data, migration, pure rules)

**Files:**
- Create: `src/documents/highlight.hpp`, `src/documents/highlight.cpp` (pure: no database, no widgets)
- Modify: `src/documents/document.hpp` (fields), `src/documents/document_db.hpp/.cpp` (columns, tables, migration v2, writes, reads), `src/documents/document_store.cpp` only if removal needs it, `src/northtown_app.cpp` or `main.cpp` where other `add_removal_hook`s are registered, `CMakeLists.txt`
- Test: `tests/test_document_highlight.cpp` (new), `tests/test_document_db.cpp`

**Interfaces:**
- Produces, in `document.hpp`: `document_entry` gains `Wt::WDateTime highlighted_at;` and `Wt::WDateTime highlight_until;` (invalid = unset). New `struct highlight_role_entry { long long document_id{0}; auth::role role{}; Wt::WDateTime since; long long by_user_id{0}; };`
- Produces, in `highlight.hpp` (namespace `documents`):
  - `enum class span_unit { days, weeks };`
  - `struct highlight_choice { enum class kind { indefinitely, for_span, until } how{kind::indefinitely}; int count{0}; span_unit unit{span_unit::days}; std::string until_date; /* "YYYY-MM-DD" as typed */ };`
  - `enum class highlight_refusal { bad_count, bad_date, past_date };` and `std::string_view highlight_refusal_sentence(highlight_refusal r, span_unit unit);` (the verbatim sentences above).
  - `std::expected<std::optional<std::chrono::sys_seconds>, highlight_refusal> highlight_end(const highlight_choice& c, std::chrono::sys_seconds now, const std::chrono::time_zone* zone);` — nullopt end = Indefinitely; For N days = the end (next local midnight) of the day N days after today in `zone`; weeks = 7N days; Until D = the end of local day D; D before today = `past_date`; null `zone` = UTC.
  - `bool highlighted_now(const document_entry& d, const Wt::WDateTime& now);`
  - `struct highlight_view { std::vector<document_entry> listed; /* most recent highlighted_at first, then title */ std::size_t counted{0}; std::set<long long> unseen; };`
  - `highlight_view highlights_for(const auth::session_data& viewer, const std::vector<document_entry>& docs, const std::vector<highlight_role_entry>& roles, const std::optional<Wt::WDateTime>& seen_at, const Wt::WDateTime& now);`
- Produces, in `document_db` (all writes under `write_under_lock`, answering `busy`/`failed` like the others):
  - `std::expected<void, document_error> set_highlight(long long id, std::optional<Wt::WDateTime> until, long long actor, const Wt::WDateTime& now);` — becoming highlighted (not highlighted now) sets `highlighted_at = now` and replaces role rows with one per ticked role (`since = now`, `by_user_id = actor`); already highlighted now changes only `highlight_until`. `not_found` for no row.
  - `std::expected<void, document_error> stop_highlight(long long id);` — both columns null, role rows deleted.
  - `update_document(long long id, const document_fields& f, long long actor, const Wt::WDateTime& now)` — the existing write plus, only when the document is highlighted now: a row for each newly ticked role (`since = now`, `by_user_id = actor`), the rows of unticked roles deleted. Update the existing callers.
  - `std::vector<highlight_role_entry> highlight_roles();`
  - `std::optional<Wt::WDateTime> seen_at(long long user_id);` and `bool mark_seen(long long user_id, const Wt::WDateTime& now);` (false on failure, logged; never throws).
  - `remove_row` also deletes the document's role rows; an auth removal hook deletes the person's `document_seen` row.
- Migration: `documents` v1 → v2, one `db::sql_migration` set: `ALTER TABLE document ADD COLUMN highlighted_at` / `highlight_until` each under a `pragma_table_info` guard; `CREATE TABLE document_highlight_role (...)` and `document_seen (user_id INTEGER NOT NULL, seen_at TEXT NOT NULL)` under `sqlite_master` guards; unique indexes `idx_document_highlight_role_doc_role` and `idx_document_seen_user` made in the opener. Use the column types `createTables()` gives a `Wt::WDateTime` field so a fresh database and a migrated one read alike (check by mapping both and comparing `PRAGMA table_info`).

- [ ] **Step 1: Write the failing pure tests** in `tests/test_document_highlight.cpp`: `highlight_end` for Indefinitely (nullopt), For 2 days / 1 week, Until today (accepted, ends tonight local), Until yesterday (`past_date`), `"2027-02-30"` and `""` (`bad_date`), For 0 / 366 days and 53 weeks (`bad_count`), null zone (UTC), and Until `2027-03-14` in America/Chicago ending at `2027-03-15T05:00:00Z`; `highlighted_now` (unset, future end, past end, indefinite); `highlights_for` for: a parent counting a Parent-ticked document, a coach listing a Students-only highlight with `counted == 0` and no unseen, a coach counting a Coach-ticked one, an unseen row by `seen_at` before `since`, seen after, never seen, the viewer's own `by_user_id` never unseen, a role added later (its own `since`) unseen while another role's isn't, the same viewer as student then as parent (Review Focus 4), and `listed` order.
- [ ] **Step 2: Run** `ctest --test-dir build -R document_highlight` (after adding the test to CMake) — expect build failure / FAIL.
- [ ] **Step 3: Implement** `highlight.hpp/.cpp` and the `document.hpp` fields.
- [ ] **Step 4: Write the failing db tests** in `tests/test_document_db.cpp`: becoming highlighted writes one role row per ticked role; a second `set_highlight` while highlighted keeps `highlighted_at` and rows, changes the end; after the end passes, `set_highlight` starts afresh; `stop_highlight` clears; `update_document` adding/removing roles while highlighted (rows added/removed, others' `since` kept) and while not highlighted (no rows); `remove_row` deletes rows; `mark_seen`/`seen_at` round trip and overwrite; a v1 database file with a heading and a document, opened by this build: columns and tables present, the document intact, a backup file written (keep the file in its own `test_support::unique_temp_path` directory).
- [ ] **Step 5: Run, see them fail; implement the db changes; run** `ctest --test-dir build -R "document_db|document_highlight"` — PASS.
- [ ] **Step 6: Full ctest** `ctest --test-dir build -j8` — all pass.
- [ ] **Step 7: Commit** `feat(documents): highlights in the data: v2 columns, per-role reach, last-seen, and the read rules`.

### Task 2: The bell for every role, with a document notice

**Files:**
- Create: `src/widgets/document_notice.hpp` (`struct document_notice { std::size_t count{0}; };` — the sentence and href are fixed)
- Modify: `src/tasks/notification_badge.hpp/.cpp`, `src/northtown_app.cpp` (the badge's construction and `session_wants_notification_badge` use)
- Test: `tests/test_notification_badge.cpp` (or the existing bell test file), e2e later in Task 5

**Interfaces:**
- Consumes: Task 1's `highlights_for`, `document_db::{documents, highlight_roles, seen_at}`.
- Produces: `bool session_wants_notification_badge(bool signed_in, auth::capability_set)` answers `signed_in`. `notification_badge(task_db&, long long viewer_id, auth::user_db&, ui::actor_check, attendance_source = {}, documents_source = {}, bool task_board = true)` where `using documents_source = std::function<std::size_t()>` (the unseen count). With `task_board == false` the badge never calls `task_db` and draws no "View all notifications". `std::string notification_badge_name(std::size_t task_unread, std::size_t attendance = 0, std::size_t documents = 0)` with the verbatim part above. The panel's document row: id `notification-documents`, text `Documents: N highlighted since your last visit`, a `ui::page_link` to `/documents`, before the task rows.

- [ ] **Step 1: Failing tests:** `notification_badge_name(0,0,1) == "Notifications: 1 document highlighted since your last visit"`, `(3,0,2) == "Notifications: 3 unread, 2 documents highlighted since your last visit"`, `(0,0,0) == "No unread notifications"`; `session_wants_notification_badge(true, 0) == true`, `(false, …) == false`; a badge built with `task_board = false` and a source answering 2 shows `#notification-documents` with the sentence and no `#notifications-view-all`, and never touches its `task_db` (give it a database whose task tables are absent, or a db that would throw).
- [ ] **Step 2: Run, see them fail.** **Step 3: Implement.** In `northtown_app`, build the documents source from the session (re-checks the session is still this member, as the attendance source does) and pass `task_board = auth::can(caps, use_task_board)`. Keep the member-area focus rules working for a parent's bell (`member_area_focus` tests).
- [ ] **Step 4: Run** the badge and member-area tests, then full ctest — PASS.
- [ ] **Step 5: Commit** `feat(bell): every signed-in role has the bell, with documents highlighted since the last visit`.

### Task 3: Highlighting on the Documents tab

**Files:**
- Create: `src/admin/document_highlight_form.hpp/.cpp` (the form, shared by popup and page)
- Modify: `src/admin/documents_admin.cpp` (row button, pill, popup in the constructor), `src/admin/admin_shell.cpp` or the dispatcher holding `/admin/documents/<id>` (exact compare for `/admin/documents/<id>/highlight`), `resources/scss/_admin.scss` (radio parts shown per choice with `html[data-scripted] :has(:checked)`), `src/paths.hpp` only if paths live there
- Test: `tests/test_document_highlight_form.cpp` (Wt::Test), `e2e/specs/documents-admin.spec.ts`

**Interfaces:**
- Consumes: Task 1's `highlight_choice`, `highlight_end`, `highlight_refusal_sentence`, `document_db::{set_highlight, stop_highlight, find}`, `highlighted_now`.
- Produces: ids `#documents-highlight-dialog`, form `#documents-highlight-form`, radios `#documents-highlight-indefinitely`, `-for`, `-until`, fields `#documents-highlight-count`, `#documents-highlight-unit` (select: days, weeks), `#documents-highlight-date` (`type="date"`), buttons `#documents-highlight-cancel`, `#documents-highlight-save`, `#documents-highlight-stop`; per row `#documents-highlight-<id>` (label `Highlight…`/`Highlighted…`) and pill `#documents-highlighted-<id>`. Page `/admin/documents/<id>/highlight` (anything deeper the 404).

- [ ] **Step 1: Failing unit tests:** the form for a document not highlighted opens on Indefinitely with no Stop; for one highlighted until a date it opens on Until with that local date and shows Stop; a save with Until chosen reads only the date (For fields holding `abc` ignored — Review Focus 5); each refusal sentence lands on its field with `aria-invalid="true"` and keeps the typing.
- [ ] **Step 2: Failing e2e** in `documents-admin.spec.ts` (a document of its own, ticked Parent only, removed at the end): highlight Indefinitely → pill and `Highlighted…`; reopen → Until a date → saved; Stop highlighting → pill gone; Until yesterday refused on the field; without JavaScript, `/admin/documents/<id>/highlight` saves and returns to the list with the toast; a document deleted (via `removeSeededDocument`) while the popup is open → "That document no longer exists." (Review Focus 3).
- [ ] **Step 3: Implement**; the zone is `attendance::team_zone().value_or(nullptr)`; the actor's id is the session's; every press re-checks first; the list redraws in a new container.
- [ ] **Step 4: Run** the unit tests, `npx playwright test specs/documents-admin.spec.ts --no-deps`, full ctest — PASS.
- [ ] **Step 5: Commit** `feat(documents): coaches highlight a document indefinitely, for a span or until a date`.

### Task 4: The reader's page and the Documents link

**Files:**
- Modify: `src/documents/documents_view.cpp/.hpp` (section, dots, mark seen), `src/northtown_app.cpp` (the `#member-documents` link state and name; refresh after marking seen), `resources/scss/_variables.scss`, `_contrast.scss`, `tests/js/test_contrast.mjs` (`LIGHT_PAIRS`), the documents and member-area stylesheets
- Test: `tests/test_documents_view.cpp`, e2e in Task 5

**Interfaces:**
- Consumes: Task 1's `highlights_for`, `document_db::{seen_at, mark_seen}`; Task 2's badge refresh (`render_context::refresh_notifications`).
- Produces: `#documents-highlighted` (a `ui::add_disclosure`, open, class `documents-highlighted`), its `h2#documents-highlighted-heading` "Highlighted" with `#documents-highlighted-count` (" (N documents)" via `ui::disclosure_suffix`), a decorative star; each listed item as the page draws documents plus "Under <heading>"; the dot `.document-unseen-dot` (with `ui::add_tooltip_beside` words "Highlighted since your last visit", visually hidden for screen readers) before the title, in the section and under the heading. `#member-documents` gets class `member-link-highlighted` and the accessible name "Documents, N highlighted" while `counted > 0`. New colour roles `highlight-surface`, `highlight-glow` with pairs for text on `highlight-surface` (4.5:1) and the dot (brand on surface, a `ui` pair) in both palettes; the glow is a steady `box-shadow`, no `animation`/`transition` on it; under `forced-colors` an outline instead.

- [ ] **Step 1: Failing unit tests:** a parent with one unseen Parent highlight: section first and open, count " (1 document)", the dot before the title in both places, and after the render `seen_at` is written; a second render shows no dot; a coach with a Students-only highlight: listed, no dot; nobody counted: no section; the link helper answers class and name for counted 0 / 2.
- [ ] **Step 2: Run, fail. Step 3: Implement** (read `seen_at` before drawing, write it after; a failed write is logged and the page still renders; then `refresh_notifications`). Add the roles with their four edits each.
- [ ] **Step 4: Run** the view tests, `ctest -R "contrast|scss|documents"`, full ctest — PASS.
- [ ] **Step 5: Commit** `feat(documents): a Highlighted section, dots for what is unseen, and a steady glow on the Documents link`.

### Task 5: End-to-end, accessibility and the shared-server rules

**Files:**
- Create: `e2e/specs/document-highlights.spec.ts`
- Modify: `e2e/document-fixtures.ts` (seed a highlight: `highlighted_at`, `highlight_until`, role rows; remove them with the document), `e2e/specs/a11y-states.spec.ts` (states in the documents lane), `e2e/specs/no-sideways-scroll.spec.ts` (the highlight page), any spec that names `#member-documents` exactly for a parent

**Interfaces:**
- Consumes: everything above. Accounts of its own: a coach, two parents, a mentor (claimed through `e2e/claim-flow.ts`).

- [ ] **Step 1: Write the spec** (documents ticked Parent only, its own parents): the coach highlights through the UI; parent A sees the glow (`member-link-highlighted`, name "Documents, 1 highlighted"), the bell number and `#notification-documents`, no `#notifications-view-all`; opens `/documents`: section open, the dot; the bell row is gone and the dot gone after reload, the glow stays; the coach's own bell has no document row; the coach ticks Mentor on the highlighted document → the mentor gets the bell row, parent A does not again; a document ticked Students only is never counted for the parents; Stop highlighting → glow gone at the next navigation. Remove every fixture in `afterAll`.
- [ ] **Step 2: Run it** (`npx playwright test specs/document-highlights.spec.ts --no-deps`) and fix until it passes; run `documents.spec.ts`, `documents-admin.spec.ts`, `members.spec.ts` too.
- [ ] **Step 3: a11y states** (scanned in both palettes via the registry): the highlight popup, its no-JS page, `/documents` with the section and a dot, a parent's bell open with the document row, a student's bell with it, the glowing link. Run `npx playwright test specs/a11y-states.spec.ts -g "provisions a coach, a task|highlight"`.
- [ ] **Step 4: Commit** `test(documents): highlights end to end, their accessibility states, and the shared-server rules`.

### Task 6: Hand-over

- [ ] Full `ctest --test-dir build -j8` passes. Write the report: commits, tests run, anything left, and **CLAUDE.md wording** for: the `/documents` paragraph (the section, dots, seen marking), the Documents tab (Highlight…), the bell for every role and `documents_source`, the `documents` domain at v2 (the hazard paragraph's version list and the "Do not delete northtown.db" list: highlights and last-seen times), the new colour roles, and the e2e rule "highlight fixtures are Parent-only, read by their own parents".
