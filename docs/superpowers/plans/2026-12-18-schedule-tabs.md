# Schedule tabs, Met and Not met, and the lettering follow-ups — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Rename the lettering standings (no "Lettered", "Not met"), give Met its own pill, split a schedule's page into Students and Dates tabs with folding sections and a today marker, put the bell's attendance and documents notices on `/notifications`, and close the lettering leftovers.

**Architecture:** Pure rules first (`lettering.hpp`, `schedule_rules.hpp`), then the screens (`schedule_page.cpp`, `schedules_view.cpp`, `notifications_view.cpp`), then the browser (`tooltip.js`, `section_drag.js`'s `FOLDS`, SCSS). No schema change.

**Tech Stack:** C++23, Wt 4.15, Catch2/ctest, Playwright + axe, SCSS colour roles and contrast pairs.

**Spec:** `docs/superpowers/specs/2026-12-18-schedule-tabs-design.md`

## Global Constraints

- Standings, in these words and slugs: No meetings (`none`), Can't reach (`cant-reach`), Close (`close`), On track (`on-track`), Met (`met`), Not met (`not-met`). "Lettered" and "Did not letter" appear nowhere a person reads, nor in a slug or class.
- Count order in the at-risk summary: Close, Can't reach, Not met, On track, Met, No meetings; a count of 0 is left out.
- Met: a solid green pill, white words, a `✓` in an `aria-hidden` span. On track keeps `pill-live-tint` / `pill-live`.
- Routes: Students is `/attendance/schedules/<id>`, Dates is `/attendance/schedules/<id>/dates`; every existing sub-route unchanged.
- Fold ids: `#attendance-at-risk-fold`, `#attendance-meetings-<yyyy>-<mm>-fold`.
- Threshold field: `type="number"`, `min="1"`, `max="100"`, `step="1"`; label "Attendance required (% of scheduled time)".
- DST sentence: "No meetings to add: every date falls in the hour the clocks skip."
- "Today" and "current month" are in `attendance::team_zone()`; with no zone every schedules screen shows `add_no_zone`.
- Never `<details>` built in an Ajax update: a redraw builds into a new container (`ui::add_disclosure`).
- Every new control and state that appears only after a click goes in `e2e/specs/a11y-states.spec.ts`; every new signed-in route in `e2e/specs/no-sideways-scroll.spec.ts`.
- `cmake --build build -j8` only. Never two builds or ctests at once; never build during an e2e run. Never `pkill -f`, never `until ! pgrep -f` / `while pgrep -f` waiter loops: wait on a PID you hold.
- Add files by name; never `git add .`, `-A` or `-N`; the untracked `.claude/` stays untracked. No `git stash`. Do not edit `CLAUDE.md`.
- Commits end with a blank line and `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>` (Sonnet agents: `Claude Sonnet 5.5`).
- clang-format 21: format only lines you change (`git clang-format`).
- American spelling in copy.

## Review Focus

1. **A fold the person toggled, then a press that redraws** (remove a meeting in a closed month, assign a student while At risk is closed): the fold keeps what the person chose, never the default — Task 6's test.
2. **Today near a year's end** (Dec 26 → January opens; Dec 25 → it stays closed) — Task 2's `month_drawn_open` test.
3. **A schedule with no meetings, or whose months do not include today**: the Dates tab draws its empty state and no "Today — no meeting" row — Task 6's test.
4. **`/notifications` for a student with a forgotten sign-out and no task rows**: the Attendance group shows and the empty sentence does not; "Mark all as read" leaves it — Task 4's test.
5. **Team zone unset on `/dates`**: the no-zone notice, never figures or a today row in UTC — Task 5's test.

---

### Task 1: Met and Not met, and Met's pill

**Files:**
- Modify: `src/attendance/lettering.{hpp,cpp}`, `src/attendance/schedules_view.cpp` (Behind), `src/attendance/lettering_card.cpp` (pill), `resources/scss/_lettering.scss`, `resources/scss/_variables.scss`, `resources/scss/_contrast.scss` (as the pair procedure needs), `tests/js/test_contrast.mjs`
- Test: `tests/test_lettering.cpp`, `tests/test_lettering_card.cpp`, `tests/test_schedules_view.cpp`

**Interfaces:**
- Produces: `enum class standing { no_meetings, cant_reach, close, on_track, met, not_met }` (`lettered` and `did_not_letter` removed); `standing_label(standing::not_met) == "Not met"`, `standing_slug(standing::not_met) == "not-met"`; after the schedule's end, credit ≥ threshold is `standing::met`, below it `standing::not_met`.

- [ ] **Step 1: Failing tests.** In `test_lettering.cpp` change every expectation of `lettered` to `met` and `did_not_letter` to `not_met`; add `CHECK(standing_label(standing::not_met) == "Not met")`, `CHECK(standing_slug(standing::not_met) == "not-met")`, `CHECK(standing_slug(standing::met) == "met")`, and a case "an ended schedule at the threshold is Met": all meetings ended, credit exactly 80% of 80 → `standing::met`. In `test_lettering_card.cpp` assert a Met pill's markup holds `lettering-standing-met`, the visible text "Met" and a `✓` inside an element with `aria-hidden="true"`; that no card or table text contains "Lettered" or "letter". In `test_schedules_view.cpp` "Behind counts Close, Can't reach and Not met": a list row with one of each plus one On track and one Met says Behind 3.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "lettering|schedules_view"` — Expected: compile errors / FAIL on the new names.
- [ ] **Step 3: Implement.** Remove the two enumerators; `standing_of` returns `met` / `not_met` after the end. `add_standing_pill` adds the `aria-hidden` `✓` span for Met only. SCSS: `.lettering-standing-met` gets new roles `standing-met-surface` (solid green) and `standing-met-text` (white-ish) in both `$roles-light` / `$roles-dark`, a `$pair-standing-met` in both palettes with its `$contrast-pairs` entries, and the light name in `LIGHT_PAIRS`; `.lettering-standing-not-met` takes the old `-did-not-letter` rule; delete `-lettered` and `-did-not-letter`.
- [ ] **Step 4: Run** `ctest --test-dir build` (whole suite, contrast gate included) — Expected: all pass.
- [ ] **Step 5: Commit** `feat(attendance): Met and Not met; Lettered gone; Met's own pill`.

### Task 2: The schedule forms (threshold, DST sentence, Save follows the form) and the pure rules the tabs need

**Files:**
- Modify: `src/attendance/schedule_rules.{hpp,cpp}`, `src/attendance/lettering.{hpp,cpp}`, `src/attendance/schedules_view.cpp:47` (threshold), `src/attendance/schedule_page.cpp` (pattern refusal at `no_time_text` ~152; the four forms)
- Test: `tests/test_schedule_rules.cpp`, `tests/test_lettering.cpp`, `tests/test_schedules_view.cpp`, `tests/test_schedule_section.cpp` (or whichever file holds `schedule_page` tests)

**Interfaces:**
- Produces:
  - `std::string nothing_to_add_sentence(int overlapping, int in_clock_gap)` (schedule_rules): both 0 → the existing `nothing_to_add` sentence; overlapping 0, gap > 0 → "No meetings to add: every date falls in the hour the clocks skip."; both > 0 → "No meetings to add: N date(s) overlap a meeting already in the schedule and M fall(s) in the hour the clocks skip." (singular "1 date overlaps", "1 falls").
  - `bool month_drawn_open(std::chrono::year_month month, std::chrono::year_month_day today)` (schedule_rules): true for today's month, and for the next month when `today + 6 days` is in it; else false.
  - `std::vector<std::pair<standing, int>> standing_counts(const std::vector<standing>&)` (lettering): the Global Constraints order, zeros left out. `bool at_risk_drawn_open(const std::vector<std::pair<standing,int>>&)`: true iff any `close`.

- [ ] **Step 1: Failing tests.**
  - `month_drawn_open`: today 2026-12-18 → Dec true, Jan false, Nov false; today 2026-12-25 → Jan false; today 2026-12-26 → Jan true, Feb false; today 2027-02-23 (non-leap, +6 = Mar 1) → Mar true.
  - `nothing_to_add_sentence(0, 3)` equals the DST sentence exactly; `(2, 1)` equals "No meetings to add: 2 dates overlap a meeting already in the schedule and 1 falls in the hour the clocks skip."; `(0, 0)` equals the old sentence.
  - `standing_counts({on_track, close, met, close, cant_reach})` == `{{close,2},{cant_reach,1},{on_track,1},{met,1}}`; `at_risk_drawn_open` of it true, of `{{on_track,3},{cant_reach,1}}` false.
  - Screen tests: the New schedule form's threshold input has `type="number"`, `min="1"`, `max="100"`, `step="1"` and label "Attendance required (% of scheduled time)"; each of New schedule, Edit name and threshold, a meeting's edit and Change… has `data-dirty-form` and its Save `data-dirty-for` (what `ui::track_dirty` / `ui::follow_dirty` write); a pattern over a spring-forward week whose every date lands in the gap (zone America/Chicago, 02:00–02:30 on 2027-03-14 only) reports the DST sentence.
- [ ] **Step 2: Run** the four test binaries — Expected: FAIL.
- [ ] **Step 3: Implement.** Threshold: keep the `WLineEdit` and the same server rule; set the attributes. Forms: `ui::track_dirty(form, "<form id>")` and `ui::follow_dirty(save, "<form id>")` from `src/widgets/dirty_form.hpp`, `mark_saved` after a save that stays on the form. Pattern refusal uses `nothing_to_add_sentence(plan.skipped, plan.no_time)` whenever the plan adds nothing.
- [ ] **Step 4: Run** `ctest --test-dir build` — Expected: all pass.
- [ ] **Step 5: Commit** `feat(attendance): threshold as a number, the clock-gap sentence, Save follows each schedule form`.

### Task 3: Chart tooltips over their bars, and the document form's choice in one row

**Files:**
- Modify: `resources/js/tooltip.js` (`PLACED`, ~line 119), `resources/scss/_lettering.scss:292`, `resources/scss/_attendance_graphs.scss:311`, the documents form's stylesheet (`#documents-source`)
- Test: `tests/js/test_tooltip_place.mjs`, `e2e/specs/attendance-lettering.spec.ts`, `e2e/specs/documents-admin.spec.ts`

**Interfaces:** none produced.

- [ ] **Step 1: Failing tests.**
  - `test_tooltip_place.mjs`: the exported placed-selector (expose it as `window.ntrTooltip.PLACED` if not already) matches an element with class `tooltip-link`.
  - e2e (lettering chart and Team by day): hover a middle bar; the tooltip's horizontal center is within 4px of the bar's center (`boundingBox`).
  - e2e (documents): in the Add document popup at 390 and 1280 wide, the "A file" and "A link" radios' `boundingBox().y` are equal.
- [ ] **Step 2: Run** `node tests/js/test_tooltip_place.mjs` and the two specs (`npx playwright test specs/<file> --no-deps`) — Expected: FAIL.
- [ ] **Step 3: Implement.** Add `.tooltip-link` to `PLACED` (and `SHOWN` if it is not there); scope the two left-pinning rules to `html:not([data-scripted])` so the no-script placement stands. `#documents-source`'s options: a flex row, `flex-wrap: nowrap`, gap.
- [ ] **Step 4: Run** the same — Expected: PASS; `ctest --test-dir build -R "js_|scss|contrast"` passes.
- [ ] **Step 5: Commit** `fix(attendance): a chart bar's tooltip over its bar; documents: file or link in one row`.

### Task 4: `/notifications` holds the Attendance and Documents notices

**Files:**
- Modify: `src/tasks/notifications_view.{hpp,cpp}`, `src/tasks/tasks_shell.cpp:435`, `src/widgets/render_context.hpp`, `src/northtown_app.cpp` (~1110–1141, and `make_render_context`)
- Test: `tests/test_notifications_view.cpp`, `e2e/specs/notifications.spec.ts`

**Interfaces:**
- Consumes: `tasks::notification_badge::attendance_source` (`std::function<std::vector<attendance_notice>()>`), `documents_source` (`std::function<std::size_t()>`), `document_notice_sentence(count)`.
- Produces: `render_context` members `std::function<std::vector<attendance_notice>()> attendance_notices;` and `std::function<std::size_t()> unseen_documents;`, filled from the same functions the bell's sources call (extract them in `northtown_app` once; never two copies). `notifications_view`'s constructor takes them as two trailing defaulted parameters.

- [ ] **Step 1: Failing tests.** `test_notifications_view.cpp`: with an attendance source returning one notice (date 2026-12-17) and no task rows, the view has `h2#notifications-attendance-heading` "Attendance", a link `#notifications-attendance-2026-12-17` with the notice's sentence and href, no empty sentence; with a documents source returning 2, `h2#notifications-documents-heading` "Documents" and `#notifications-documents-row` saying `document_notice_sentence(2)` linking `/documents`, after Attendance and before any task group; with both empty, neither heading. Pressing "Mark all as read" leaves the Attendance row drawn. e2e: a student (students hold `use_task_board`) with a forgotten sign-out opens `/notifications` and sees the Attendance row linking to the day; after a coach corrects that day it is gone.
- [ ] **Step 2: Run** — Expected: FAIL.
- [ ] **Step 3: Implement.** Draw the two groups at the top of the list body on every rebuild; they are not rows (no Mark read, not counted by "Mark all as read" or "Show read notifications"). The empty state shows only when tasks, attendance and documents are all empty.
- [ ] **Step 4: Run** `ctest --test-dir build` and `npx playwright test specs/notifications.spec.ts --no-deps` — Expected: PASS.
- [ ] **Step 5: Commit** `feat(notifications): the Attendance and Documents notices on /notifications`.

### Task 5: A schedule's two tabs

**Files:**
- Modify: `src/attendance/attendance_routes.{hpp,cpp}`, `src/attendance/attendance_frame.{hpp,cpp}` (extract the tab helper), `src/attendance/schedules_view.cpp` (both switches, ~357 and ~410), `src/attendance/schedule_page.{hpp,cpp}`
- Test: `tests/test_attendance_view.cpp` (routes), the `schedule_page` test file

**Interfaces:**
- Produces:
  - `schedule_route::page::dates`; `std::string schedule_dates_path(long long id)` → `/attendance/schedules/<id>/dates`; `parse` of `/<id>/dates` → `{page::dates, id}`; `/<id>/dates/x` → nullopt.
  - `schedule_page::mode::dates`.
  - `void add_view_tabs(Wt::WContainerWidget* parent, std::string_view aria_label, const std::vector<view_tab>& tabs)` with `struct view_tab { std::string id, label, path; bool current; };` in `attendance_frame.hpp`, which the frame's own tab bar now calls (one copy).
  - Tab ids `#attendance-schedule-tab-students`, `#attendance-schedule-tab-dates`; nav label "Schedule views".
  - The Students tab: At risk then Students. The Dates tab: Meetings.

- [ ] **Step 1: Failing tests.** Route round-trip for `/dates`. Screen: mode `page` draws `#attendance-at-risk` and `#attendance-students`, not `#attendance-meetings`, and the Students tab has `aria-current="page"`; mode `dates` the reverse. After a meeting add, edit, remove or pattern add, the press navigates to `schedule_dates_path(id)`; after assign, Change… or Remove of a student, to `schedule_path(id)`; Edit name and threshold opened on the Dates tab saves back to `/dates`, opened on Students (or as the no-JS page) to `schedule_path`. With the team zone unset, `/dates` shows the no-zone notice.
- [ ] **Step 2: Run** — Expected: FAIL.
- [ ] **Step 3: Implement.** The heading, facts, Edit and Delete schedule… stay above the tab bar; the tab bar is `add_view_tabs`; the `go_to` sites (~501, 1052, 1217, 1655, 1741 and the removes) pick the tab path.
- [ ] **Step 4: Run** `ctest --test-dir build` — Expected: all pass.
- [ ] **Step 5: Commit** `feat(attendance): a schedule's Students and Dates tabs`.

### Task 6: Folds, counts and today

**Files:**
- Modify: `src/attendance/schedule_page.{hpp,cpp}` (`draw_at_risk`, `draw_meetings`, `draw_month`), `resources/js/section_drag.js` (`FOLDS`, ~line 122), `resources/scss/_lettering.scss` (or the schedules stylesheet)
- Test: the `schedule_page` test file, `tests/js/test_section_drag.mjs`

**Interfaces:**
- Consumes: `standing_counts`, `at_risk_drawn_open`, `month_drawn_open` (Task 2); `add_standing_pill`'s classes (Task 1).
- Produces: `window.ntrScheduleFoldToggle(id, open)` defined by the page's `JSignal<std::string, bool>` (in the constructor and again on the Ajax upgrade, as `documents_admin.cpp:1045–1063` does for `ntrHeadingToggle`, with `ntrToggleFlush`); `FOLDS` routes ids `attendance-at-risk-fold` and `attendance-meetings-*-fold` to it.

- [ ] **Step 1: Failing tests.**
  - At risk with one Close: `details#attendance-at-risk-fold` has `open`; its summary holds `h3` "At risk" and pills "1 Close", "2 On track" in that order, each with its standing's class; no "0 …". With none Close: no `open`. With no students: the "No students are assigned yet." paragraph and no `#attendance-at-risk-fold`. The students table and Assign come after it, outside any `<details>`.
  - Months with today 2026-12-18 (inject the clock the page already uses for `today()`): `#attendance-meetings-2026-11-fold` closed, `-2026-12-fold` open, `-2027-01-fold` closed; summary "December 2026 (8 meetings)" (the `h4` plus count).
  - Today: a meeting on 2026-12-18 has class `attendance-meeting-today` and a visible "Today" tag before its date; with none that day, `#attendance-meetings-today` "Today — no meeting" sits between the 17th's and the 21st's rows; with no December drawn, no such row.
  - Fold memory: the bridge reports `attendance-meetings-2026-11-fold` open and `attendance-at-risk-fold` closed; after a meeting remove redraws, November is open and At risk closed.
  - `test_section_drag.mjs`: a toggle on `#attendance-meetings-2026-11-fold` reaches `ntrScheduleFoldToggle` with `('attendance-meetings-2026-11-fold', true)`.
- [ ] **Step 2: Run** — Expected: FAIL.
- [ ] **Step 3: Implement.** `std::map<std::string, bool> m_folds` for the screen's life; drawn state = remembered, else the default rule. The tab body is built in a new container on every redraw. The today tint uses the `timeline-today` role; add a contrast pair only if text on the tint is not already paired.
- [ ] **Step 4: Run** `ctest --test-dir build` — Expected: all pass.
- [ ] **Step 5: Commit** `feat(attendance): At risk and each month fold, counts in the summary, today marked`.

### Task 7: e2e, the gates and the docs

**Files:**
- Modify: `e2e/specs/attendance-lettering.spec.ts`, `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts`, `e2e/schedules.ts` if helpers are needed, `README.md`, `docs/known-issues.md`

- [ ] **Step 1: Write the e2e.** Tabs: a click on Dates keeps the scroll and sets `aria-current`; Back returns to Students. Folds: At risk closed when nobody is Close, open with a Close student; opening a past month, then removing a meeting in it, leaves it open. Today's row or tag is visible. A Met pill is visible and shows "✓ Met" with "✓" hidden from the accessibility tree. The threshold is a spinbutton labelled "Attendance required (% of scheduled time)". Each schedule form's Save is disabled until a change and again after undoing it.
- [ ] **Step 2: a11y states**: the Dates tab (months as drawn), At risk open with counts, a past month opened, `/notifications` with the Attendance and Documents groups, in the lane of the existing lettering states. Sideways routes: `/attendance/schedules/<id>/dates` at 390 and 1280.
- [ ] **Step 3: Run** `npx playwright test specs/attendance-lettering.spec.ts specs/notifications.spec.ts specs/no-sideways-scroll.spec.ts --no-deps` and `npx playwright test specs/a11y-states.spec.ts -g "provisions a coach, a task|lettering|schedule|notifications"` — Expected: PASS.
- [ ] **Step 4: Docs.** README's Attendance bullet: the tabs and the standings words. `docs/known-issues.md`'s "Attendance schedules and lettering": fold state is per page view and never stored; Met can be reached before the schedule ends.
- [ ] **Step 5: Commit** `test(e2e): schedule tabs, folds, Met, notifications groups; docs`.
