# Dynamic Site Updates Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Open tabs catch up by themselves: the bell, mail icon and Documents link within a minute on every page; the task board and `/admin/accounts` show other people's changes in place within about five seconds.

**Architecture:** A required script (`resources/js/live_updates.js`) calls the app's `ntrLiveTick` `JSignal` on a period the page names (5 s on the board and Accounts, 60 s elsewhere), only while visible and never stacking. `northtown_app` re-checks the sign-in and access like a navigation, then asks the header icons and the current screen (an interface, `ui::live_screen`) to compare cheap change counters with what they drew and redraw only the difference, never moving the focus, closing a popup or touching typing.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest, Playwright e2e with axe.

**Spec:** `docs/superpowers/specs/2026-12-15-dynamic-updates-design.md` (the authority; read it whole).

**Starts from:** `main` after the document highlights branch is merged (it keeps highlights' Documents link and bell row current). Branch `feat/dynamic-updates`.

## Global Constraints

- Build with `cmake --build build -j8` only; never two builds/ctests at once, or a build during an e2e run.
- **Never** `pgrep -f` / `pkill -f`, nor an `until ! pgrep` / `while pgrep` waiter loop; wait on a PID or task id; stop only what you started.
- e2e on port 9120, one file at a time, no `--project`, `--no-deps` (except `a11y-states`/`admin`, whose `-g` must include "provisions a coach, a task" / "provisions a coach and a mentor"); never `--repeat-each`; no full `npm test` (the controller runs it).
- TDD; clang-format 21 on changed lines; commits end with a blank line then `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`; no push, merge or CLAUDE.md edits (report wording).
- No `Wt::JSlot`; a script calls a `JSignal` defined in the constructor and again in `enableAjax()` (CLAUDE.md hazard). No `<details>`/`<summary>`/`<dialog>` created in an Ajax update.
- A tick is an event: `db::settle_this_thread` already runs in `notify`; the tick re-checks the sign-in first and returns at once on "signed out" (retired tab), and acts as a navigation to the same path when the viewer's capabilities changed.
- **Never** move the focus (except the focused card/row following itself via `ui::focus_in_place`, or to its column heading/table caption when removed), scroll, close a popup/panel/menu, or discard typing.
- No animation or transition for the update tint; tint classes `.board-card-updated` / `.account-row-updated` from a new colour role (four edits each), removed after about 2 s without depending on a later tick.
- Periods: `5000` ms on the board (every `/tasks` board path, filters included) and `/admin/accounts` (every path under it that draws the list), `60000` ms elsewhere signed in, none signed out or without scripts. Test-only override `NORTHTOWN_E2E_LIVE_PERIOD_MS` (honoured only alongside the other e2e settings, said on stderr when set, never in production), documented beside `NORTHTOWN_E2E_GOOGLE_BASE` in README and CLAUDE.md wording.
- Copy, verbatim: quick look note `This task was changed since you opened it. Reload it to see the change.` with button `Reload`; archived `This task was archived since you opened it.` with `Close`; Manage `This account was deleted.` with `Close`; focused-card sentences `<title> moved to <column>.` / `<title> was archived.`.

## Review Focus

1. **A tick arriving while a press of the same tab is in flight** (Wt serialises events, but the script must not send ticks that queue behind a slow press): the script skips while any of the tab's own requests is pending. Pinned in Task 1 (JS unit test of the skip rule).
2. **A tab left hidden for an hour, then shown**: one tick at once, not a burst. Pinned in Task 1.
3. **A filtered board (`/tasks/mine`) where someone else unassigns the viewer**: the card leaves the view like an archive, focus rule included. Pinned in Task 3.
4. **The viewer demoted while on `/admin/accounts`**: the next tick draws the ordinary 404 and the member area without Admin, never another row. Pinned in Task 1 (dispatcher) and Task 5 (e2e).
5. **A card whose only change is something the card does not draw** (a description edit): no redraw, no tint. Pinned in Task 3 (pure diff).

---

### Task 1: The tick

**Files:**
- Create: `resources/js/live_updates.js`, `src/widgets/live_screen.hpp`, `tests/js/test_live_updates.mjs` (+ ctest `js_live_updates`)
- Modify: `src/northtown_app.hpp/.cpp` (the `JSignal`, the period attribute on `<html>`, the dispatcher), `src/widgets/site_shell.cpp` (require the script after `dialog.js`), `src/main.cpp` or the env reader for the override, `CMakeLists.txt`
- Test: `tests/test_live_tick.cpp` (Wt::Test where the app can be built; else the dispatcher's decision as a pure function)

**Interfaces:**
- Produces: `namespace ui { class live_screen { public: virtual ~live_screen() = default; virtual void live_update() = 0; }; }` — a screen that wants ticks implements it; the app keeps a non-owning pointer to the current one (cleared when the screen goes).
- Produces: `northtown_app::live_tick()` (the signal's handler): re-check the actor (`ui::actor_check` semantics; signed out → `end_sign_in` path, return); capabilities changed since the screen was drawn → `handle_path(current internal path)` as a navigation and return; else refresh the header icons (Task 2's `live_refresh()` on each) and call the current `live_screen::live_update()`.
- Produces: `int live_period_ms(std::string_view internal_path, bool signed_in)` (pure, header `src/widgets/live_period.hpp`): 5000 / 60000 / 0 per the constraint, the override applied by the caller.
- Script API (`window.ntrLive`, pure parts exported for the test): `shouldTick({visible, inFlight, pending, dragging, due})`, `nextDelay(period, hiddenFor)`.

- [ ] **Step 1: Failing tests** — `live_period_ms("/tasks", true) == 5000`, `("/tasks/mine/type/3", true) == 5000`, `("/admin/accounts/find/sam", true) == 5000`, `("/documents", true) == 60000`, `("/tasks/12", true) == 60000`, `("/", false) == 0`; JS: no tick while hidden, in flight, a Wt request pending or a drag active (`html.board-drag-active`, or `drag_gesture`'s active flag); one tick when shown after being hidden past its due time (Review Focus 2); the dispatcher sends a demoted viewer through `handle_path` (Review Focus 4).
- [ ] **Step 2: Run, see them fail. Step 3: Implement.** The script reads the period from `<html data-live-period>` each time it schedules (a navigation updates the attribute through `doJavaScript` on the app); a period of 0 or a missing attribute stops it.
- [ ] **Step 4: Run** the new ctest cases and `ctest -R js_live_updates`, full ctest — PASS.
- [ ] **Step 5: Commit** `feat(live): a tick from each visible tab, paced by the page, checked like a navigation`.

### Task 2: The bell, mail icon and Documents link catch up

**Files:**
- Modify: `src/widgets/header_panel.hpp/.cpp`, `src/tasks/notification_badge.cpp`, `src/contact/mail_badge.cpp`, `src/northtown_app.cpp` (the Documents link state)
- Test: the badges' existing test files, `tests/test_header_panel.cpp`

**Interfaces:**
- Consumes: Task 1's dispatcher.
- Produces: `void header_panel::live_refresh()` — asks `count()`/`name_for()` (and the host's fingerprint, below) and, only when they differ from what was drawn, updates the numeral and the accessible name; **never collapses an open panel or moves the focus**; the rows are redrawn when the panel is next opened (or at once when it is closed). `header_panel_config` gains `std::function<std::string()> fingerprint` (the bell: unread count + newest notification id + attendance dates + documents unseen count; the mail icon: in-use + new count + newest message id). The Documents link's class and name are recomputed each tick from `highlights_for(...).counted`.

- [ ] **Step 1: Failing tests** — with the panel open, `live_refresh()` after a new notification changes the name to include it and leaves the panel open and its rows unchanged; with it closed, the next open shows the new row; an unchanged fingerprint does nothing (no DOM change); the mail icon hides when `contact_in_use` turns false with its panel closed, and with the focus inside it follows `focus_after_mail_hides`.
- [ ] **Step 2–4:** fail, implement, pass; full ctest.
- [ ] **Step 5: Commit** `feat(live): the bell, the mail icon and the Documents link catch up within a minute`.

### Task 3: The board in place

**Files:**
- Create: `src/tasks/board_diff.hpp/.cpp` (pure), `tests/test_board_diff.cpp`
- Modify: `src/tasks/task_db.hpp/.cpp` (the board revision), `src/tasks/board_view.hpp/.cpp` (implements `ui::live_screen`), `resources/scss/_board.scss` and the colour role files
- Test: `tests/test_board_diff.cpp`, `tests/test_task_db.cpp` (revision), `tests/test_board_view.cpp`

**Interfaces:**
- Produces: `std::int64_t task_db::board_revision();` — the builder chooses stored or derived, but a test per write kind (create, each card-visible field edit, move, archive, unarchive, assignee add/remove, blocker add/remove, type rename/recolor/delete) shows it changes, and a comment, watch, description edit or notification does not.
- Produces: `struct drawn_card { long long id; status column; int position; std::string fingerprint; /* the card's drawn fields */ };` and `struct board_changes { std::vector<long long> added, removed, moved, changed; };` with `board_changes diff_board(const std::vector<drawn_card>& before, const std::vector<drawn_card>& after);`
- `board_view::live_update()`: revision unchanged → nothing; waits (no change, re-tried next tick) while a drag is in progress, a move menu is open, or the New task popup is dirty; otherwise reload with the board's own filter, `diff_board`, apply per card (remove, insert at position, redraw in place), column counts, tint, the focus rule and the two sentences, and record the new drawn state.

- [ ] **Step 1: Failing pure tests** — moved (column change), reordered within a column (moved), added, removed (archived and filtered out: Review Focus 3), changed fingerprint, a description-only change giving no change (Review Focus 5); revision tests per write kind.
- [ ] **Step 2–3:** fail, implement the diff and the revision.
- [ ] **Step 4: Failing widget tests** (Wt::Test) — a second writer moves a card; `live_update()` moves it, tints it, keeps the focus on a focused card's same control in its new place and says `<title> moved to <column>.`; an archived focused card sends focus to its column heading with `<title> was archived.`; with a move menu open nothing changes until it closes.
- [ ] **Step 5:** implement; run the board tests, full ctest — PASS.
- [ ] **Step 6: Commit** `feat(live): the task board shows other people's changes in place`.

### Task 4: The quick look's note

**Files:**
- Modify: `src/tasks/quick_look.hpp/.cpp`, `src/tasks/task_editor.*` only for the version it drew
- Test: `tests/test_quick_look.cpp`

**Interfaces:**
- Produces: `void quick_look::live_check();` called by `board_view::live_update()` (and the timeline's host only if it already shares the code path: no timeline ticks). Shows the note once (`#quick-look-changed`, polite) with `#quick-look-reload` (`Reload`, asking "Discard what you've entered?" first through the existing unsaved-work rule) or, for an archived task, `#quick-look-archived` with `Close`.

- [ ] **Step 1–5:** failing tests (task changed → note once, typing untouched; archived → archived note; reload with unsaved work asks first), implement, pass, full ctest, commit `feat(live): an open quick look says when its task changed`.

### Task 5: Accounts in place, and Manage

**Files:**
- Create: `src/admin/accounts_diff.hpp/.cpp` (pure), `tests/test_accounts_diff.cpp`
- Modify: `src/auth/user_db.hpp/.cpp` (the accounts revision), `src/admin/accounts_view.*` (implements `ui::live_screen`), `src/admin/account_manage.*` (rebuild untouched parts)
- Test: those, `tests/test_account_manage.cpp`

**Interfaces:**
- Produces: `std::int64_t auth::user_db::accounts_revision();` (a test per write kind the list or Manage shows: create, delete, role, claim with password, claim with Google, link/unlink Google, remove password, display name, attendance number, each per-person grant; a sign-in or a token refresh does not change it).
- Produces: `struct drawn_account_row { long long id; std::string fingerprint; };` and `diff_accounts(before, after)` returning added/removed/changed ids (order by the list's own sort).
- `accounts_view::live_update()`: redraw only changed rows, keeping search, chips and scroll; tint; focus rule (removed row → the table's caption); then `account_manage::live_update()` when Manage is open on a changed account: rebuild every part that holds no typing (facts, switches, Change role's value, attendance number presence and value, claim-link offer), leave parts holding typing, keep focus by id else the popup heading; a deleted account → `This account was deleted.` with `Close`.

- [ ] **Step 1–6:** failing pure and revision tests, implement, failing Manage tests (a claim turns Not set up into Password in the open popup; a role change to Parent removes the drafting switch; typing in the attendance number survives a tick), implement, full ctest, commit `feat(live): Accounts and an open Manage show other people's changes in place`.

### Task 6: Two-context end-to-end, accessibility, docs

**Files:**
- Create: `e2e/specs/live-updates.spec.ts`
- Modify: `e2e/playwright.config.ts` (`NORTHTOWN_E2E_LIVE_PERIOD_MS` for the shared server, e.g. 2000/5000, only if the spec needs it shorter), `e2e/specs/a11y-states.spec.ts` (the board's lane and the accounts lane), `docs/future-work.md` (remove the entry), `docs/known-issues.md` ("An idle tab learns at its next click" rewritten), `README.md` (the override)

- [ ] **Step 1: Spec** (two contexts, own coaches, `/tasks/mine` and a stamped account search, per CLAUDE.md's shared-board rule): a card moved/added/archived by A appears on B within the period; B's focus on a moved card follows it; B mid-drag is not disturbed; B's quick look gets the note and keeps typed text; a claim shows on B's Accounts and in B's open Manage; B's bell and mail icon catch up; a hidden page does not tick (count requests); A demotes B (a second coach) and B's Accounts tab becomes the 404 at the next tick; B signed out elsewhere is retired at a tick.
- [ ] **Step 2: Run** `npx playwright test specs/live-updates.spec.ts --no-deps` and the board, accounts and notifications specs; fix until green. Check that no existing spec now flakes from ticks on the shared server (run `tasks.spec.ts`, `accounts.spec.ts`, `board-drag.spec.ts`, `notifications.spec.ts`).
- [ ] **Step 3: a11y states:** the tinted card, the quick look note, the tinted account row, Manage's deleted note.
- [ ] **Step 4: Docs** as listed; full ctest; commit `test(live): two-context checks, accessibility states, and the docs`.
- [ ] **Step 5: Report** with CLAUDE.md wording (a new "Dynamic updates" paragraph: the tick, `live_screen`, the counters, the waits, the override; the e2e note on ticks and the shared server).
