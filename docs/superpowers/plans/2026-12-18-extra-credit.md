# Extra Credit Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A coach marks an extra-credit window (one date, a start and an end) on one lettering schedule; every student
assigned to it on that date earns the time they were present in it outside the schedule's meetings, added to credited
time and never to scheduled time.

**Architecture:** Pure rules in `lettering.{hpp,cpp}` (`extra_credit`, `extra_results_for`, figures gaining
`extra_credited`) and `schedule_rules` (the "all inside meetings" check, the limit, the sentences); a new attendance v3
table `attendance_extra_credit` written by `schedule_db`; the at-risk rows and the cards read windows and fold them into
the figures; the Dates tab draws, adds, edits and removes windows like meetings.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest, Playwright + axe.

**Spec:** `docs/superpowers/specs/2026-12-18-extra-credit-design.md`

## Global Constraints

- Read `CLAUDE.md` first (hazards, shared utilities, testing). Never edit `CLAUDE.md` (the controller does).
- Build with `cmake --build build -j8`, never a bare `-j`. Never run two builds or ctests at once; never build during an
  e2e run.
- e2e: port 9120; one file is `cd e2e && npx playwright test specs/X.spec.ts --no-deps` (no `--project`);
  `a11y-states.spec.ts` runs WITHOUT `--no-deps` and its `-g` must include "provisions a coach, a task". Never
  `--repeat-each`.
- **Never write `until ! pgrep -f …` or `while pgrep -f …` waiter loops**; wait on a PID you started. Never `pkill -f`.
  Stop only processes you started.
- `git add` files by name only (never `.`, `-A`, `-N`); the untracked `.claude/` stays untracked. Never a bare
  `git stash`. Commits end with a blank line and `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>` (or the
  model you are).
- Format changed lines with clang-format 21 (`git clang-format`); `clang_format_check` must pass.
- American spelling in UI copy. Never "Lettered" or "letter" as a verdict in anything a person reads.
- A window is never a `meeting`: nothing that sums scheduled time (`results_for`, `figures::scheduled_so_far`,
  `still_to_come`, `plan_pattern`, a schedule's first/last dates) may see one.
- Credit only for a window that has ended (`end <= now`); a forgotten sign-out credits 0 and marks the row "Needs a
  sign-out"; an open visit credits up to the window's end once it has ended (exactly `credit_for`'s rule).
- Time inside any of the schedule's meetings that day is not extra; minutes shared by two windows on a day count once,
  to the earlier window by (start, id).
- A student earns a window only when their from date is on or before the window's date.
- Copy, verbatim:
  - tag and kind label: `Extra credit`
  - button: `Add extra credit…`; popup and page title: `Add extra credit`; edit title: `Edit extra credit`
  - refusal `window_bad_times`: `An extra-credit window must end after it starts, on the same day.`
  - refusal `all_in_meetings`: `This time is all inside meetings, so it adds no extra credit.`
  - refusal `too_many_windows`: `A schedule can have at most 1,000 extra-credit windows.`
  - refusal `window_gone`: `That extra-credit window no longer exists.`
  - row note when wholly covered now: `Inside a meeting: adds nothing`
  - Remove question: `Remove this extra-credit window?`, explanation `Students lose the credit it gave them.`, safe
    `Keep it`, action `Remove` (destructive)
  - card line: `Includes <hours> of extra credit.` (hours through the card's existing `format_hours`, e.g. `1 h 20 min`)
  - chart legend line: `Includes extra credit`
  - month summary count: `(8 meetings, 1 extra credit)`; plural `extra credits`; a month of windows alone:
    `(2 extra credits)`
  - facts line suffix: `, 1 extra-credit window` / `, N extra-credit windows`
- Limit: `extra_credit_max = 1000` per schedule, apart from the 1,000 meetings.

## Review Focus

1. A window wholly inside a meeting that was added **after** the window: the window stays, its row says "Inside a meeting:
   adds nothing", and it earns 0 (Task 1 test `window wholly inside a later meeting earns nothing`; Task 4 row note).
2. A student whose only time is in a window **before** the first meeting or **after** the last: the entries read must
   reach the window's day, or the credit silently vanishes (Task 3 tests on `risk_rows_for` and `cards_for`).
3. A schedule with windows but no meetings: standing stays No meetings, the card still lists the windows rather than
   "No meetings from … on." alone (Task 3).
4. Two tabs: one removes a window, the other presses its Edit → "That extra-credit window no longer exists.", page
   redrawn (Task 2 store refusal, Task 4 press).
5. A window across a clock change, or made zero seconds long by the spring gap → refused `window_bad_times` (Task 2).

---

### Task 1: The rules

**Files:**
- Modify: `src/attendance/lettering.hpp`, `src/attendance/lettering.cpp`
- Modify: `src/attendance/schedule_rules.hpp`, `src/attendance/schedule_rules.cpp`
- Test: `tests/test_lettering.cpp`, `tests/test_schedule_rules.cpp`

**Interfaces — Produces:**
- `struct extra_credit { long long id{0}; year_month_day day{}; std::chrono::minutes start{0}, end{0}; friend bool operator==(...) = default; };`
- `meeting_window window_of(const extra_credit& w, const time_zone* zone);` (the meeting rule)
- `struct extra_result { extra_credit w; meeting_window window; meeting_phase phase{meeting_phase::to_come}; std::chrono::seconds earned{0}; bool needs_sign_out{false}; bool inside_meetings{false}; };` (`earned` 0 unless ended; `needs_sign_out` only when ended; `inside_meetings`: nothing left after the meetings are taken out)
- `std::vector<extra_result> extra_results_for(const std::vector<extra_credit>& windows, const std::vector<meeting>& meetings, year_month_day from, const std::vector<entry_view>& entries, sys_seconds now, const time_zone* zone);` — windows dated before `from` left out; ordered by (day, start, id); derive_day once per date.
- `figures` gains `std::chrono::seconds extra_credited{0};` and `int extra_needs_sign_out{0};`
- `figures figures_of(const std::vector<meeting_result>& results, const std::vector<extra_result>& extras);` — the one-argument form stays and equals this with no extras; `credited` and `extra_credited` both gain each ended extra's `earned`.
- `std::vector<std::optional<int>> running_percent(const std::vector<meeting_result>& results, const std::vector<extra_result>& extras);` — an ended extra's `earned` joins the first meeting on or after its day that has ended, else the last ended meeting; the one-argument form stays.
- `schedule_rules.hpp`: `constexpr int extra_credit_max = 1000;`; `schedule_error` gains `window_bad_times`, `all_in_meetings`, `too_many_windows`, `window_gone` with the sentences in Global Constraints; `bool all_inside_meetings(const extra_credit& w, const std::vector<meeting>& meetings);` (wall minutes, meetings on `w.day` only).

**Algorithm for one window (extra_results_for):** take the window's instants; subtract every meeting's instants on that
day and every earlier window's (by start, id) instants on that day; for each remaining piece call `credit_for(piece,
day_record, now)` and sum `credited`, OR `needs_sign_out`; phase from the whole window (`window.end <= now` ended).

- [ ] **Step 1: Write the failing tests** in `tests/test_lettering.cpp` (zone `America/Chicago`, entries built as the
  file's existing helpers do). Each asserts exact seconds:
  - `extra credit outside every meeting credits the visit's overlap` — window 16:00–18:00, visit 16:30–17:45 → `earned == 75min`, `inside_meetings == false`.
  - `extra credit leaves out the time inside a meeting` — meeting 15:00–17:00, window 16:00–18:00, visit 15:00–18:00 → `earned == 60min`.
  - `window wholly inside a later meeting earns nothing` — meeting 15:00–19:00, window 16:00–18:00, visit 15:00–19:00 → `earned == 0s`, `inside_meetings == true`.
  - `overlapping windows count once` — windows A 16:00–18:00 (id 1), B 17:00–19:00 (id 2), visit 16:00–19:00 → A `earned == 120min`, B `earned == 60min`.
  - `a forgotten sign-out earns nothing and marks the window` — unpaired arrival 16:10 on an ended day → `earned == 0s`, `needs_sign_out == true`.
  - `an open visit earns up to the window's end only once it has ended` — arrival 16:00, no departure, `now` 17:00 then 18:30 for window 16:00–18:00 → `0s` then `120min`.
  - `a window before the from date is left out` — `from` the day after → empty result.
  - `a window across the autumn change is its real length` — 2026-11-01 00:30–02:30 local, visit covering it → `earned == 3h`.
  - `figures with extra credit can pass 100 percent and are Met` — one ended meeting 1h fully attended plus one window earning 1h, nothing to come, threshold 80 → `credited == 2h`, `scheduled_so_far == 1h`, `extra_credited == 1h`, `so_far_percent == 200`, `standing_of == met`.
  - `extra credit never raises scheduled time` — same, assert `scheduled_so_far` and `still_to_come` equal `figures_of(results)`'s.
  - `running percent takes extra credit at the next ended meeting` — meetings day 1 and day 3 (1h each, both attended 30 min), window day 2 earning 1h → `running == {50, 100}`.
  In `tests/test_schedule_rules.cpp`: `all_inside_meetings` true for 16:00–18:00 under 15:00–17:00 + 17:00–19:00, false
  under 15:00–17:00 alone, false with a meeting on another day; `schedule_refusal` for each new error equals its sentence.
- [ ] **Step 2:** `cmake --build build -j8 && ctest --test-dir build -R "lettering|schedule_rules"` → FAIL (not declared).
- [ ] **Step 3:** Implement the Produces above.
- [ ] **Step 4:** Same command → PASS; then full `ctest --test-dir build` → all pass.
- [ ] **Step 5:** Commit `feat(lettering): extra-credit windows in the rules`.

### Task 2: Storage

**Files:**
- Modify: `src/attendance/attendance_db.{hpp,cpp}` (map the table; `attendance_migrations()` gains version 3)
- Modify: `src/attendance/schedule_db.{hpp,cpp}`
- Test: `tests/test_schedule_db.cpp` (and the attendance migration test beside the v2 one; build a v2 database the way
  the v2 test builds a v1)

**Interfaces — Consumes:** Task 1's `extra_credit`, errors, `extra_credit_max`, `all_inside_meetings`.
**Produces (on `schedule_db`):**
- `std::vector<extra_credit> extra_credit_of(long long schedule_id);` by day, start, id
- `std::expected<long long, schedule_error> add_extra_credit(long long schedule_id, const extra_credit& w);` (`w.id` ignored)
- `std::expected<void, schedule_error> update_extra_credit(long long schedule_id, const extra_credit& w);`
- `std::expected<void, schedule_error> remove_extra_credit(long long schedule_id, long long window_id);`
- Table `attendance_extra_credit` (`id`, `version`, `schedule_id` integer not null, `day` text `YYYY-MM-DD`, `start_minute`
  integer, `end_minute` integer — store `day`, start and end exactly as `attendance_meeting` stores them), index
  `idx_attendance_extra_credit_schedule_day` on (schedule_id, day) made in the opener. Attendance domain at version 3; the
  migration creates the table under a `sqlite_master` guard.

Each write is one immediate transaction (as `add_meeting`): schedule gone → `not_found`; end ≤ start, or zero seconds in
the zone → `window_bad_times`; `all_inside_meetings` over meetings read under the lock → `all_in_meetings`; adding the
1,001st → `too_many_windows`; update/remove of a window not this schedule's → `window_gone`. `remove(schedule)` deletes its
windows in the same write. A refusal is rolled back.

- [ ] **Step 1: Failing tests:** add then `extra_credit_of` returns it; end before start → `window_bad_times`; spring-gap
  zero-length (2027-03-14 02:10–02:40) → `window_bad_times`; wholly inside two meetings → `all_in_meetings`; partly inside
  → accepted; 1,000 added then one more → `too_many_windows`; update and remove of another schedule's window →
  `window_gone`; `remove(schedule)` leaves `extra_credit_of` empty and no row in the table; a window dated before the first
  meeting and after the last is accepted and does not change `schedules()`' `first`/`last`; migration: a v2 file opens at
  version 3 with the table present and its meetings intact.
- [ ] **Step 2:** Build, `ctest --test-dir build -R "schedule_db|attendance"` → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Same → PASS; full ctest → pass.
- [ ] **Step 5:** Commit `feat(attendance): store extra-credit windows (attendance v3)`.

### Task 3: Figures everywhere, and the card

**Files:**
- Modify: `src/attendance/schedules_view.cpp` (`risk_rows_for`), `src/attendance/lettering_card.{hpp,cpp}`,
  `src/attendance/student_record_view.cpp`
- Test: `tests/test_schedules_view.cpp`, `tests/test_lettering_card.cpp`

**Interfaces — Consumes:** Tasks 1–2. **Produces:**
- `card_input` gains `std::vector<extra_result> extras;`
- `card_input::add_correct` becomes `std::function<void(Wt::WContainerWidget* cell, year_month_day day)>` (corrections
  are per day); `student_record_view`'s `build_card_correct` takes the day.
- `risk_rows_for` and `cards_for` read `extra_credit_of`, widen the entries read to cover the earliest and latest of
  meetings **and** windows (each day whole, `day_bounds`), and use the two-argument `figures_of`.

Card rules: figures and standing from `figures_of(results, extras)`. Under the figures, `Includes <hours> of extra
credit.` (`#<prefix>-extra`) when `extra_credited > 0`. Recent meetings and "Show all" list ended extras with
`earned > 0` or `needs_sign_out`, merged with meetings by (day, start), each row's kind cell `Extra credit`, its result
cell the hours earned (no percentage), "· Needs a sign-out" when marked; Correct… on such a row for a coach as on a
meeting. The chart's running line uses the two-argument `running_percent`, and its legend adds `Includes extra credit`
when any extra earned something. With no meetings but extras, the card keeps "No meetings from … on." and still lists the
extras in a table captioned `Extra credit, newest first`. "Show all N meetings" counts meetings only.

- [ ] **Step 1: Failing tests:** `risk_rows_for` with a window after the last meeting where the student attended only the
  window → `f.extra_credited == earned`; a student assigned after the window's date → `extra_credited == 0`; card renders
  `#…-extra` with `Includes 1 h 20 min of extra credit.`; the recent table has a row whose text contains `Extra credit` and
  `1 h 20 min` and no `%` in that row; a no-meetings schedule with one earned window shows "No meetings from" and the extra
  table; no `#…-extra` when nothing earned.
- [ ] **Step 2:** Build, `ctest --test-dir build -R "schedules_view|lettering_card|student_record"` → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Same → PASS; full ctest → pass.
- [ ] **Step 5:** Commit `feat(lettering): extra credit in the figures, the card and the at-risk table`.

### Task 4: The Dates tab and its routes

**Files:**
- Modify: `src/attendance/attendance_routes.{hpp,cpp}` (`schedule_route::page` gains `extra_new`, `extra`;
  `schedule_route::extra_id`), `src/attendance/schedules_view.cpp` (both switches),
  `src/attendance/schedule_page.{hpp,cpp}` (`mode::extra_new`, `mode::extra`), its SCSS partial if a tag style is needed
  (use an existing tag look; no new colour)
- Test: the routes test (`tests/test_attendance_routes.cpp` or wherever `meeting_path` is tested), `tests/test_schedule_section.cpp`

**Interfaces — Consumes:** Tasks 1–3. **Produces:** `std::string extra_new_path(long long id);`
(`/attendance/schedules/<id>/extra/new`), `std::string extra_path(long long id, long long extra_id);`
(`/attendance/schedules/<id>/extra/<eid>`); anything else under `/extra` the 404.

Behaviour:
- "Add extra credit…" (`#attendance-extra-new-open`) after "Add one meeting…", opening the schedule's existing popup
  refilled with Date, Starts, Ends and Save (`attendance-extra-form`, `track_dirty` + `follow_dirty` as the meeting form),
  or a link to `extra_new_path` without scripts.
- Each window a row in its month among the meetings, ordered by (day, start): id `attendance-extra-<eid>`, the date and
  times as meetings print them, an `Extra credit` tag, Edit (`#attendance-extra-<eid>-edit`, popup or `extra_path`) and
  Remove (`#attendance-extra-<eid>-remove`, the screen's `confirm_popup`, or `add_inline_confirmation` without scripts),
  and `Inside a meeting: adds nothing` when `all_inside_meetings` holds now.
- Month folds: a month with windows only is drawn; the summary count per Global Constraints; `month_drawn_open` unchanged.
- Facts line gains the windows suffix; first/last dates from meetings only.
- Every press re-checks (`may_write`), refusals said on their field or the summary, returns to Dates; a deleted window
  pressed → `window_gone` sentence and a redraw.

- [ ] **Step 1: Failing tests:** route parse/print round-trip for both paths, `/extra`, `/extra/x`, `/extra/new/1` → not
  found; a schedule page rendered in `mode::dates` with one window in a month with no meetings contains
  `#attendance-extra-<eid>`, the tag text, and a summary `(1 extra credit)`; with a meeting and a window, `(1 meeting, 1
  extra credit)`; a window wholly inside a meeting shows the note; the facts line has `, 1 extra-credit window`.
- [ ] **Step 2:** Build, run those tests → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Same → PASS; full ctest → pass.
- [ ] **Step 5:** Commit `feat(attendance): extra-credit windows on the Dates tab`.

### Task 5: End to end, accessibility and docs

**Files:**
- Modify: `e2e/specs/attendance-lettering.spec.ts`, `e2e/specs/a11y-states.spec.ts` (the lettering lane),
  `e2e/specs/no-sideways-scroll.spec.ts`, `README.md` (the attendance/lettering section), `docs/known-issues.md` if
  anything is left out deliberately

- [ ] **Step 1: e2e tests** (with scripts, and one `javaScriptEnabled: false` describe): a coach adds a window on the Dates
  tab via the popup, sees its row with `Extra credit`; edits its end; a student (seeded entries, as the file already does)
  with a visit inside the window shows `Includes … of extra credit.` on the coach's card and in the student's own fold;
  Remove asks `Remove this extra-credit window?` then the row is gone and the card line too; a window entirely inside a
  meeting is refused with the exact sentence; without scripts the same add / edit / remove through `/extra/new`,
  `/extra/<eid>` and the inline question.
- [ ] **Step 2: a11y states:** the extra-credit popup open; a Dates month holding a window; a card with an extra-credit row
  (`present[]` selectors visible). `/attendance/schedules/<id>/extra/new` and `/extra/<eid>` in the sideways-scroll routes.
- [ ] **Step 3:** Run `npx playwright test specs/attendance-lettering.spec.ts specs/no-sideways-scroll.spec.ts --no-deps`
  and `npx playwright test specs/a11y-states.spec.ts -g "provisions a coach, a task|<your new state names>"` → all pass.
- [ ] **Step 4:** README: one short paragraph on extra credit (what it counts, where it is added). Commit
  `test(e2e): extra credit; docs`.
