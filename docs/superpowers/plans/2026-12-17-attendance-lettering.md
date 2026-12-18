# Attendance Schedules and Lettering Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Coaches keep lettering schedules (a name, a threshold, meetings and assigned students), and the site derives, on every read, each student's credit per meeting, their figures and standing, a per-schedule at-risk list, a progress card on the coach's view of a record, and the same card folded away on a student's own record.

**Architecture:** Three new tables in the `attendance` domain (its first migration, v2), read and written by a new `attendance::schedule_db` that shares the attendance connection (a `friend` of `attendance_db`), with the role-change and removal hooks deleting assignments in auth's own write. Nothing derived is stored: one pure, Wt-free unit (`src/attendance/lettering.{hpp,cpp}`) turns meetings, an assignment's from date and the student's entries (through `derive_day`) into per-meeting credit, figures and a standing, and a second pure unit (`schedule_rules`) holds names, limits, overlap, the pattern planner and every sentence. The screens (`schedules_view.cpp`, `schedule_page.cpp`) are routed by `attendance::parse_route` / `decide` under `/attendance/schedules`, built on the server with popups (scripts) or pages (none); one card widget (`lettering_card.cpp`, chart built like `day_chart.cpp`) is drawn on the record for coaches and inside a closed disclosure for the student.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest (Wt::Test), SCSS colour roles, Playwright e2e with axe.

**Spec:** `docs/superpowers/specs/2026-12-17-attendance-lettering-design.md` (binding), approved from the mockup `.superpowers/brainstorm/4045274-1797528765/content/student-progress.html` (its numbers are illustrative: where they disagree with the spec's rules, the rules win; the student's note is the spec's wording, not the mockup's).

**Branch:** `feat/attendance-lettering`, off `main`. Another agent works on `feat/task-checklists` in a sibling tree: never touch `tests/task_migration_fixture.hpp` or anything that branch adds.

## Global Constraints

- **Credit is derived on every read, never stored.** Credit for a meeting is the overlap of the student's `derive_day` visits on its date with its window; a forgotten sign-out credits nothing while that day's paired visits keep their overlap; an `open` visit (still in the building) credits up to the meeting's end once the meeting has ended; a meeting under way counts in neither "scheduled so far" nor "credited", only in "still to come".
- **Standing is decided in integers**, never doubles: with `S` scheduled so far, `C` credited, `R` still to come, `T = S + R` (seconds) and threshold `p` (whole percent): Met `100·C >= p·T`; Can't reach `100·(C + R) < p·T`; Close `p·T − 100·C > 90·R`; otherwise On track; final once `R == 0` and `S > 0`: Lettered `100·C >= p·T`, else Did not letter. Shown percentages: so far and best possible **rounded down**, needs of what's left **rounded up** (so a figure never reads as met when it is not).
- **Meetings** are a local date and a start and end wall time in minutes from midnight (0–1439), end after start; within one schedule two meetings on a date may not overlap (touching, end == start, is not an overlap). Windows are instants through `attendance::team_zone()`; while it is unset every new screen and the card show `attendance::add_no_zone` (Spec gaps, 1).
- **Only Students are assigned**, checked through the `person_lookup` **inside** the write's immediate transaction (as `add_correction` checks its grant). A removal or a role change away from Student deletes every assignment in auth's own transaction (`attendance_db::purge_user` / `on_role_change`); changing back restores nothing.
- Limits: a schedule name 1–80 characters (code points) after trimming, unique ignoring ASCII case; threshold a whole number 1–100 (a trailing `%` accepted); at most 1,000 meetings per schedule; a pattern's first to last date at most 366 days counting both ends.
- **Who:** every schedules screen and every press needs `view_attendance` (`attendance::may_view_team`), re-checked at the press through `ui::actor_check` (`const auto held = m_check(); if(!held) { return; }`, then `auth::can(*held, view_attendance)`, else the refusal "You can no longer manage schedules." and a redraw without controls); anyone else gets the ordinary 404 for every path under `/attendance/schedules`. "Correct…" on the card needs `edit_attendance` (`may_correct_record`). Nothing new for parents or mentors.
- **The student is never told unasked:** no percentage, standing or lettering word on the record's top, the bell, My account or a toast; their section is a `ui::add_disclosure` drawn **closed** on every render and never reported or remembered; it has no standing pill, no Close / Can't reach words and no Correct….
- Every write through `db::begin_immediate` on the attendance connection (`nullopt` → `failed`); a `Wt::Dbo::Exception` is logged, `rollback()`, `failed`; a refusal found after a write calls `rollback()`. Every write re-reads what it depends on under its lock (the schedule, the meeting, the overlap set, the assignment).
- Nothing mounted under `/attendance/schedules/` (the `/attendance` trap); `docs/attendance-terminal-protocol.md` is untouched.
- Every popup is the screen's one `ui::modal_dialog` (`attendance-schedule-dialog`, its own status region `attendance-schedule-dialog-summary`; the screen's is `attendance-schedule-summary`, or `attendance-schedules-summary` on the list) and its one `ui::confirm_popup` (`attendance-schedule-confirm`), built in the screen's constructor, refilled through a fresh `div`, never rebuilt; without JavaScript each form is a page of its own and each question `ui::add_inline_confirmation` with `ui::inline_focus::safe`, same ids and words. Buttons through `ui::add_button`; form rows through `ui::add_form_actions` (Cancel / Back first, the act last). Every on/off choice (a weekday, a student to assign) is `ui::add_switch` / `ui::form_switch`. No `<details>`, `<dialog>`, `<summary>` or `<del>` made in an Ajax update (disclosures through `ui::add_disclosure`; a rebuild draws into a new container). Focus after a rebuild through `ui::focus_in_place` / `ui::focus_heading_in_place`, never `setFocus`. Confirmations through `status_region::announce` (a toast); refusals through `report()`. No `Wt::JSlot`; no new script.
- Dates and times through `display::` with the member's `render_context::formats`: a meeting's line is `display::event_when` over a `display::event_span` (one day, a start and an end time), a length `attendance::format_hours`, a day `display::short_date` / `plain_date`; no hand-written weekday or month name.
- Tables through `ui::add_table` / `ui::add_scrolling_table` (each with a caption); links through `ui::page_link`; names through `attendance::person_name`.
- Colours are roles only (no raw colour outside `_variables.scss` / `_contrast.scss`); a new role on a fill gets its contrast pair in both palettes and `tests/js/test_contrast.mjs`'s `LIGHT_PAIRS`. Copy is American English.
- Build with `cmake --build build -j8`, never a bare `-j`. Never two builds or ctests at once, or a build during an e2e run.
- **Never** `pgrep -f` / `pkill -f`, and never an `until ! pgrep` / `while pgrep` waiter loop; wait on a PID or task id. Stop only processes you started.
- e2e: one file at a time, named with no `--project`, with `--no-deps` (`npx playwright test specs/attendance-lettering.spec.ts --no-deps -g "<the file's fixture test names>|<test>"`); for `a11y-states.spec.ts` no `--no-deps`, and `-g` must include its setup tests (`"@setup"`). Never `--repeat-each`. **Never run `npm test`**: the controller runs it.
- TDD: each test seen failing before the code that passes it. clang-format 21 on changed lines only (`git clang-format`; `scripts/format.sh FILE` for a file the branch adds); `ctest`'s `clang_format_check` must pass.
- Commit messages end with a blank line then `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. No push, no merge. **Never edit CLAUDE.md**: report suggested wording instead.

## Review Focus

1. **The credit edges**: a forgotten sign-out keeps the day's paired overlap and marks the meeting (2:50–4:00, then 4:30 never signed out, credits 3:00–4:00 of a 3–6 meeting: 1 h, "Needs a sign-out"); a forgotten arrival after the meeting ended leaves it alone; a student still in the building after the meeting ended is credited to its end; a meeting under way counts nothing, and a meeting whose end is exactly now has ended. Task 1 (`"lettering: …"` cases) and Task 11 e2e (`"the coach's card credits the paired visit and marks the forgotten sign-out"`).
2. **Boundaries decided in integers**: exactly at the threshold is Met / Lettered; needs of exactly 90% is On track, a minute more is Close; a percentage that would round up to the threshold is shown below it. Task 1 (`"lettering: standing at its exact boundaries"`, `"lettering: percentages round toward caution"`).
3. **An assignment can never outlive the Student role**: a role change or removal deletes assignments in auth's transaction, and an assign racing a role change either sees the change (refused) or is deleted by it, because the student check runs inside the assign's immediate transaction. Task 3 (`"schedules: a role change away from Student deletes every assignment, and changing back restores none"`, `"schedules: assign re-reads the role under its lock"`).
4. **Overlap and the pattern under concurrency**: two tabs adding the same meeting, or a pattern previewed before another tab added meetings: the write re-plans under its lock, refuses or skips, and the toast says what was actually added. Task 3 (`"schedules: a pattern re-plans under the lock and says what it skipped"`) and Task 7 (`"a pattern added after another tab's meeting skips it and says so"`).
5. **The student's view stays folded and quiet**: closed on every visit (after opening it and reloading), no `%` or standing word outside it, no pill, no Close / Can't reach, no Correct…, and no section at all without an assignment. Task 10 (widget) and Task 11 e2e (`"the student finds their progress only by opening Lettering requirements"`).
6. **Delete schedule is one write and asks first**, with the spec's exact words, in a popup and in place without scripts. Task 3 (`"schedules: remove takes its meetings and assignments in one write"`), Task 6, Task 11.

---

### Task 1: The lettering calculation (pure)

**Files:**
- Create: `src/attendance/lettering.hpp`, `src/attendance/lettering.cpp` (no Wt, no database), `tests/test_lettering.cpp`
- Modify: `tests/CMakeLists.txt` (target `test_lettering`: `test_lettering.cpp`, `src/attendance/lettering.cpp`, `src/attendance/visits.cpp`, `src/attendance/team_clock.cpp`; `Catch2::Catch2WithMain` only, as `test_visits`)

**Interfaces:**
- Consumes: `attendance::derive_day`, `day_record`, `visit`, `entry_view`, `day_bounds`, `local_day` (`visits.hpp`, `team_clock.hpp`).
- Produces (namespace `attendance`):
  ```cpp
  struct meeting
  {
  	long long            id{0};
  	year_month_day       day{};
  	std::chrono::minutes start{0}; // wall time from local midnight
  	std::chrono::minutes end{0};   // after start, same day
  	friend bool operator==(const meeting&, const meeting&) = default;
  };
  struct meeting_window { sys_seconds start{}; sys_seconds end{}; };
  // Each wall time through zone->to_sys(local, choose::earliest); a skipped time is the transition instant.
  meeting_window window_of(const meeting& m, const time_zone* zone);

  enum class meeting_phase { to_come, in_progress, ended }; // ended: end <= now; in_progress: start <= now < end
  struct meeting_credit { std::chrono::seconds credited{0}; bool needs_sign_out{false}; };
  // Pure overlap rule over one day's visits (the day the meeting is on).
  meeting_credit credit_for(const meeting_window& w, const day_record& day, sys_seconds now);

  struct meeting_result
  {
  	meeting              m;
  	meeting_window       window;
  	std::chrono::seconds length{0}; // window.end - window.start: real elapsed time
  	meeting_phase        phase{meeting_phase::to_come};
  	std::chrono::seconds credited{0};  // 0 unless ended
  	bool                 needs_sign_out{false}; // only when ended
  	bool absent() const;  // ended, credited 0, !needs_sign_out
  	int  share_percent() const; // floor(100 * credited / length); 0 unless ended
  };
  // Meetings on or after `from`, by (day, start); derive_day run once per date from `entries`.
  std::vector<meeting_result> results_for(const std::vector<meeting>& meetings, year_month_day from,
                                          const std::vector<entry_view>& entries, sys_seconds now,
                                          const time_zone* zone);

  struct figures
  {
  	std::chrono::seconds scheduled_so_far{0}, credited{0}, still_to_come{0};
  	int ended{0}, to_come{0}, needs_sign_out{0}; // to_come counts in-progress too
  	friend bool operator==(const figures&, const figures&) = default;
  };
  figures figures_of(const std::vector<meeting_result>& results);
  std::optional<int> so_far_percent(const figures& f);        // floor; nullopt while ended == 0
  std::optional<int> best_possible_percent(const figures& f); // floor; nullopt when no meetings
  std::optional<int> needs_percent(const figures& f, int threshold); // ceil, may be <= 0 or > 100; nullopt when still_to_come == 0

  enum class standing { no_meetings, cant_reach, close, on_track, met, lettered, did_not_letter };
  standing          standing_of(const figures& f, int threshold);
  std::string_view  standing_label(standing s); // "No meetings", "Can't reach", "Close", "On track", "Met", "Lettered", "Did not letter"
  std::string_view  standing_slug(standing s);  // "none", "cant-reach", "close", "on-track", "met", "lettered", "did-not-letter"
  // The coach's pill: the label, and for Close " — needs N% of what's left".
  std::string       standing_text(standing s, const figures& f, int threshold);
  // The at-risk column: "N%", "More than is left" (> 100), "Nothing more" (<= 0), "—" (nothing left).
  std::string       needs_text(const figures& f, int threshold);

  // Running percentage after each ended meeting: cumulative credited ÷ cumulative scheduled, floor; nullopt for a meeting not ended.
  std::vector<std::optional<int>> running_percent(const std::vector<meeting_result>& results);

  struct risk_row { long long user_id{0}; std::string name; figures f; standing s{standing::on_track}; };
  // Worst first: Can't reach and Did not letter, then Close by needs (highest first), then On track, then Met and
  // Lettered, then No meetings; ties by so far (lowest first, none yet last), then name.
  void sort_worst_first(std::vector<risk_row>& rows, int threshold);
  ```

- [ ] **Step 1: Write the failing tests** in `tests/test_lettering.cpp` (`[lettering]`), Chicago (`locate_zone("America/Chicago")`), a helper `at(day, h, m)` as `test_visits.cpp`'s, meetings on `2026y/November/25` 15:00–18:00 unless said, `now` the next morning unless said:
  - `"lettering: a visit across the whole meeting credits its length"` — 14:50–18:10 → `credited == 3h`, `share_percent() == 100`.
  - `"lettering: a forgotten sign-out keeps the paired overlap and marks the meeting"` — entries 14:50, 16:00, 16:30 (no fourth), day ended → `credited == 1h`, `needs_sign_out`, `!absent()`.
  - `"lettering: a forgotten arrival after the meeting ended does not touch it"` — 15:00, 17:00, 19:00 (unpaired) → `credited == 2h`, `!needs_sign_out`.
  - `"lettering: a forgotten arrival alone is no credit and needs a sign-out"` — 15:30 only → `credited == 0s`, `needs_sign_out`, `!absent()`.
  - `"lettering: still in the building after the meeting ended is credited to its end"` — 14:50 only, `now` = 19:00 that day (day `open`) → `credited == 3h`, `phase == ended`, `!needs_sign_out`.
  - `"lettering: a meeting under way counts nothing"` — 14:50 only, `now` 16:00 → `phase == in_progress`, `credited == 0s`; `figures_of` → `scheduled_so_far == 0s`, `still_to_come == 3h`, `to_come == 1`; with a paired 14:50–15:30 too, still `credited == 0s`.
  - `"lettering: a meeting whose end is now has ended"` — `now` = 18:00 exactly, 15:00–17:00 → `phase == ended`, `credited == 2h`.
  - `"lettering: two meetings on one date are credited separately"` — meetings 15:00–16:00 and 17:00–18:00, visit 14:00–20:00 → each `1h`.
  - `"lettering: set-aside entries and double presses count as on the record"` — 15:00, 15:00:30 (double press), 18:00, plus a voided 14:00 → `credited == 3h`.
  - `"lettering: an absent meeting is absent"` — no entries → `absent()`, `share_percent() == 0`.
  - `"lettering: only meetings on or after the from date"` — meetings Nov 24 and Nov 25, `from` Nov 25 → one result, Nov 25; `from` Nov 26 → empty, `standing_of(figures_of({}), 80) == standing::no_meetings`, `best_possible_percent` nullopt.
  - `"lettering: a meeting across the spring change is its real length"` — `2026y/March/8` 01:00–04:00 → `length == 2h`.
  - `"lettering: the figures of the approved mockup"` — figures `{96h, 71h, 54h}` → `so_far_percent == 73`, `best_possible_percent == 83`, `needs_percent(f, 80) == 91`, `standing_of == close`, `standing_text == "Close — needs 91% of what's left"`, `needs_text == "91%"`.
  - `"lettering: standing at its exact boundaries"` (Review Focus 2) — threshold 80: `{10h, 8h, 0s}` (ended ≥ 1) → `lettered`; `{10h, 7h59min, 0s}` → `did_not_letter`; `{10h, 9h36min, 2h}` (C = 0.8·12 h) → `met`; `{10h, 7h, 10h}` (needs exactly 90%) → `on_track`; `{10h, 6h59min, 10h}` → `close`; `{10h, 5h, 2h}` → `cant_reach`; `{0s, 0s, 9h}` → `on_track`, `so_far_percent` nullopt.
  - `"lettering: percentages round toward caution"` — `{1000min, 799min, 0s}`: `so_far_percent == 79` (never 80); `needs_percent({10h, 0s, 10h}, 80)` with total 20 h → `160` → `needs_text == "More than is left"`; met → `"Nothing more"`; final → `"—"`.
  - `"lettering: the running percentage follows each ended meeting"` — three meetings credited 3h, 0h, 3h of 3h each, a fourth to come → `{100, 50, 66, nullopt}`.
  - `"lettering: worst first"` — rows Met, On track, Close needing 95, Close needing 92, Can't reach, No meetings, and two On track with so far 70 and 60 → order Can't reach, Close 95, Close 92, On track 60, On track 70, Met, No meetings; equal rows by name.
- [ ] **Step 2: Add the target**; `cmake --build build -j8 --target test_lettering` — expect a compile failure (no header).
- [ ] **Step 3: Implement** `lettering.hpp/.cpp`. `cmake --build build -j8 && ctest --test-dir build -R lettering` — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/attendance/lettering.hpp src/attendance/lettering.cpp tests/test_lettering.cpp tests/CMakeLists.txt
  git commit -m "feat(attendance): the lettering calculation, credit per meeting, figures and standing

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 2: Schedule rules (pure): names, threshold, overlap, the pattern planner, sentences

**Files:**
- Create: `src/attendance/schedule_rules.hpp`, `src/attendance/schedule_rules.cpp` (no Wt), `tests/test_schedule_rules.cpp`
- Modify: `tests/CMakeLists.txt` (target `test_schedule_rules`: it, `schedule_rules.cpp`, `lettering.cpp`, `visits.cpp`, `team_clock.cpp`; Catch2 only)

**Interfaces:**
- Consumes: Task 1's `meeting`; `text::trim`, `text::decode_utf8`, `text::to_lower`.
- Produces (namespace `attendance`):
  ```cpp
  inline constexpr std::size_t schedule_name_max = 80, meetings_per_schedule_max = 1000;
  inline constexpr int         default_threshold = 80, max_pattern_days = 366;
  enum class schedule_error { not_found, blank_name, name_too_long, name_taken, bad_threshold, bad_times,
                              bad_date, overlaps, meeting_gone, too_many_meetings, no_days, dates_reversed,
                              pattern_too_long, nothing_to_add, not_a_student, not_assigned, failed };
  std::string schedule_refusal(schedule_error e);
  std::expected<std::string, schedule_error> schedule_name_from(std::string_view typed); // tabs/CR/LF → space, trimmed, runs of spaces one
  std::expected<int, schedule_error>         threshold_from(std::string_view typed);     // "80", " 80 ", "80%"
  std::string name_key(std::string_view name);                                          // ASCII lower-case: the uniqueness key
  bool overlaps(const meeting& a, const meeting& b);                                    // same day, a.start < b.end && b.start < a.end
  // The first meeting in `existing` (ignoring `except_id`) that `m` overlaps.
  std::optional<meeting> first_overlap(const meeting& m, const std::vector<meeting>& existing, long long except_id = 0);
  std::optional<schedule_error> meeting_refusal(const meeting& m); // bad_times when end <= start or outside 0..1439

  struct pattern
  {
  	std::set<std::chrono::weekday> days;
  	std::chrono::minutes start{0}, end{0};
  	year_month_day first{}, last{};
  };
  struct pattern_plan { std::vector<meeting> to_add; int skipped{0}; };
  // no_days, bad_times, dates_reversed, pattern_too_long (more than max_pattern_days counting both ends),
  // nothing_to_add (no date on the chosen days, or every one overlaps), too_many_meetings (existing + to_add > 1000).
  // A date whose meeting overlaps an existing one is skipped and counted.
  std::expected<pattern_plan, schedule_error> plan_pattern(const pattern& p, const std::vector<meeting>& existing);
  ```
  Sentences (verbatim): `not_found` "That schedule no longer exists."; `blank_name` "Enter a name for the schedule."; `name_too_long` "A schedule's name can be at most 80 characters."; `name_taken` "Another schedule already has that name."; `bad_threshold` "Enter a whole percentage from 1 to 100."; `bad_times` "A meeting must end after it starts, on the same day."; `bad_date` "Enter a date."; `overlaps` "This meeting overlaps another meeting on the same day."; `meeting_gone` "That meeting is no longer in the schedule."; `too_many_meetings` "A schedule can have at most 1,000 meetings."; `no_days` "Choose at least one day of the week."; `dates_reversed` "The last date must be on or after the first."; `pattern_too_long` "Choose a first and last date within a year of each other."; `nothing_to_add` "There is no meeting to add: no date in that range is on the days chosen, or each one overlaps a meeting already in the schedule."; `not_a_student` "Only students can be assigned."; `not_assigned` "That student is no longer assigned to this schedule."; `failed` "The schedule could not be saved. Try again in a moment."

- [ ] **Step 1: Write the failing tests** (`[schedule_rules]`):
  - `"schedule rules: names"` — `"  Build \t season "` → `"Build season"`; blank → `blank_name`; 80 `é` (two bytes each) accepted; 81 `a` → `name_too_long`; `name_key("Build SEASON") == "build season"`.
  - `"schedule rules: threshold"` — `"80"`, `" 80 "`, `"80%"` → 80; `"0"`, `"101"`, `"8.5"`, `""`, `"eighty"` → `bad_threshold`; `"100"` → 100; `"1"` → 1.
  - `"schedule rules: meetings may touch but not overlap"` — 15:00–18:00 vs 18:00–20:00 → no overlap; vs 17:59–19:00 → overlap; other day → none; `first_overlap(m, {m}, m.id)` → nullopt (editing itself).
  - `"schedule rules: a meeting ends after it starts"` — 18:00–15:00 and 15:00–15:00 → `bad_times`.
  - `"schedule rules: the spec's pattern"` — Mon, Wed, Sat, 15:00–18:00, `2027y/January/4` to `2027y/April/20`, no existing → `to_add.size() == 46` (count the dates in the test with a loop, not a literal, and assert it is 46), first `2027-01-04`, last `2027-04-19` (Mon), each 15:00–18:00, `skipped == 0`; then Tuesdays 18:00–20:00, May 4 to Dec 14 with the first plan as existing → 33 added, 0 skipped.
  - `"schedule rules: a pattern skips what overlaps and counts it"` — existing Wed Jan 6 16:00–17:00 → `skipped == 1`, Jan 6 absent from `to_add`.
  - `"schedule rules: pattern refusals"` — no days → `no_days`; last before first → `dates_reversed`; Jan 1 2027 to Jan 2 2028 (367 days) → `pattern_too_long`, Jan 1 to Jan 1 2028 (366) accepted; Sundays only, Mon 2027-01-04 to Sat 2027-01-09 → `nothing_to_add`; 990 existing + 11 → `too_many_meetings`.
  - `"schedule rules: every refusal has its sentence"` — one `CHECK` per `schedule_error` against the sentence above.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R schedule_rules` — FAIL. **Step 3: Implement**; run — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/attendance/schedule_rules.hpp src/attendance/schedule_rules.cpp tests/test_schedule_rules.cpp tests/CMakeLists.txt
  git commit -m "feat(attendance): schedule rules: names, threshold, overlap and the pattern planner

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 3: The tables, the attendance domain's first migration, `schedule_db` and the hooks

**Files:**
- Create: `src/attendance/schedule_db.hpp`, `src/attendance/schedule_db.cpp`, `tests/test_schedule_db.cpp`
- Modify: `src/attendance/records.hpp` (three records), `src/attendance/attendance_db.hpp` (`attendance_schema_version`, `friend class schedule_db;`), `src/attendance/attendance_db.cpp` (mapping, `attendance_migrations()`, indexes, `purge_user`, `on_role_change`), `tests/test_attendance_db.cpp`, `tests/CMakeLists.txt` (`test_schedule_db`; `schedule_db.cpp`, `schedule_rules.cpp` and `lettering.cpp` added beside `attendance_db.cpp` in `NTR_ADMIN_CORE_SRC` and in `test_attendance_db`)

**Interfaces:**
- Consumes: Tasks 1–2; `db::migrator::migration`, `db::open_domain`, `db::begin_immediate`, `db::forget_failed_write`; `person_lookup` / `people_from`; the `table_exists` pattern of `document_db.cpp`.
- Produces, in `records.hpp`:
  - `schedule_record { std::string name; std::string name_key; int threshold{80}; }` → `"attendance_schedule"` (`name`, `name_key`, `threshold`).
  - `meeting_record { long long schedule_id{0}; std::string day; int start_minute{0}; int end_minute{0}; }` → `"attendance_meeting"` (`day` "YYYY-MM-DD").
  - `assignment_record { long long schedule_id{0}; long long user_id{0}; std::string from_day; }` → `"attendance_schedule_student"`.
- `inline constexpr int attendance_schema_version = 2; // 2 added attendance_schedule, attendance_meeting and attendance_schedule_student`
- Migration (appended to a new `attendance_migrations()`, passed to `db::open_domain`): `.version = 2`, description `"lettering schedules: attendance_schedule, attendance_meeting and attendance_schedule_student"`, applying each `create table` only when `sqlite_master` lacks it, text identical to `createTables()`'s (`"id" integer primary key autoincrement, "version" integer not null`, then the fields: `text not null` / `integer not null` / `bigint not null`). Opener indexes: unique `idx_attendance_schedule_name_key ON attendance_schedule (name_key)`, `idx_attendance_meeting_schedule_day ON attendance_meeting (schedule_id, day)`, unique `idx_attendance_schedule_student_pair ON attendance_schedule_student (schedule_id, user_id)`, `idx_attendance_schedule_student_user ON attendance_schedule_student (user_id)`.
- Hooks: `purge_user` and `on_role_change` (from Student to anything else) add `delete from attendance_schedule_student where user_id = ?` on the session they are handed.
- Produces, in `schedule_db.hpp`:
  ```cpp
  struct schedule_entry { long long id{0}; std::string name; int threshold{80}; friend bool operator==(const schedule_entry&, const schedule_entry&) = default; };
  struct assignment { long long user_id{0}; year_month_day from{}; friend bool operator==(const assignment&, const assignment&) = default; };
  struct schedule_summary { schedule_entry schedule; std::optional<meeting> first, last; int students{0}; };
  struct pattern_added { int added{0}; int skipped{0}; };
  struct assign_refused { schedule_error error{schedule_error::failed}; long long user_id{0}; };
  class schedule_db
  {
  public:
  	schedule_db(attendance_db& store, person_lookup people);
  	std::vector<schedule_summary>   schedules();                       // by name_key
  	std::optional<schedule_entry>   find(long long id);
  	std::vector<meeting>            meetings_of(long long schedule_id); // by day, start, id
  	std::vector<assignment>         assignments_of(long long schedule_id); // by user id
  	std::vector<std::pair<schedule_entry, assignment>> assignments_for(long long user_id); // by name_key
  	std::expected<long long, schedule_error> create(std::string_view name, std::string_view threshold);
  	std::expected<void, schedule_error>      update(long long id, std::string_view name, std::string_view threshold);
  	std::expected<void, schedule_error>      remove(long long id);
  	std::expected<long long, schedule_error> add_meeting(long long schedule_id, const meeting& m);
  	std::expected<pattern_added, schedule_error> add_pattern(long long schedule_id, const pattern& p);
  	std::expected<void, schedule_error>      update_meeting(long long schedule_id, const meeting& m); // m.id names it
  	std::expected<void, schedule_error>      remove_meeting(long long schedule_id, long long meeting_id);
  	std::expected<int, assign_refused>       assign(long long schedule_id, const std::vector<long long>& users, year_month_day from);
  	std::expected<void, schedule_error>      change_from(long long schedule_id, long long user_id, year_month_day from);
  	std::expected<void, schedule_error>      unassign(long long schedule_id, long long user_id);
  private:
  	attendance_db& m_store; person_lookup m_people;
  };
  ```
  Each write: `begin_immediate`, then reads the schedule (`not_found`), validates through `schedule_rules`, re-reads under the lock what it compares (name keys → `name_taken`; the schedule's meetings → `overlaps`, `too_many_meetings`, `meeting_gone`; `plan_pattern` again for `add_pattern`), writes, commits. `assign`: every user through `m_people` inside the transaction, the first not a Student → `{not_a_student, id}` and nothing written (all or nothing); a user already assigned is skipped; answers how many new. `remove` deletes the assignments, the meetings and the schedule in one transaction.

- [ ] **Step 1: Write the failing tests.** In `tests/test_attendance_db.cpp`: the "opens fresh" case expects `attendance_schema_version` (twice), the three new tables in its table list, and the `idx_attendance_%` count `11`. New cases there (they create assignments through `schedule_db`):
  - `"removing the account deletes its schedule assignments"` — a student assigned to two schedules; `remove_user` → `assignments_of` empty for both; the schedules and meetings kept.
  - `"a role change away from Student deletes every assignment, and changing back restores none"` (Review Focus 3) — Student → Mentor → `assignments_for(id).empty()`; Mentor → Student → still empty.
  In `tests/test_schedule_db.cpp` (`[schedule_db]`, a `temp_db_file`, a `user_db` with students `sam`, `ana` and mentor `max`, `people_from(users)`):
  - `"schedules: a version 1 attendance database is migrated to 2, backed up first"` — as `test_document_db.cpp`'s `before-documents` migration case does (helpers copied into this file, not shared): a fresh file opened on its own thread; a copy with the three tables dropped and `schema_version` set to 1, holding one number and one entry; reopened → version 2, each new table's `pragma_table_info` equal to the fresh file's, the number and entry kept, one backup in `<dir>/backups/` whose name contains `"-before-attendance-v1-to-v2.db"`.
  - `"schedules: version 2 finds the tables already there and only stamps"`.
  - `"schedules: create, names and thresholds"` — `create("Build season", "80")` → id; `find` → `{id, "Build season", 80}`; `create("build SEASON", "80")` → `name_taken`; `"101"` → `bad_threshold`; `update(id, "Build", "75")` ok; `schedules()` ordered by name.
  - `"schedules: meetings are refused when they overlap, edited and removed"` — add 15:00–18:00 on 2027-01-04; 17:00–19:00 same day → `overlaps`; 18:00–19:00 ok; `update_meeting` moving the second to 16:00–17:00 → `overlaps`, to itself unchanged ok; `remove_meeting` a gone id → `meeting_gone`; `meetings_of` ordered by day and start.
  - `"schedules: a pattern re-plans under the lock and says what it skipped"` (Review Focus 4) — plan Mon/Wed Jan 4–Jan 13 (4 dates) read before another `add_meeting` on Wed Jan 6 15:30–16:30; `add_pattern` → `{3, 1}`; the 1,000 limit → `too_many_meetings` and nothing added.
  - `"schedules: assign is all or nothing and skips the already assigned"` — `assign(s, {sam, max}, d)` → `assign_refused{not_a_student, max}`, nothing assigned; `assign(s, {sam}, d)` → 1; `assign(s, {sam, ana}, d2)` → 1, `sam` keeps `d`.
  - `"schedules: assign re-reads the role under its lock"` (Review Focus 3) — the lookup a lambda reading `users`; `change_role(sam, mentor)` then `assign(s, {sam}, d)` → `not_a_student`.
  - `"schedules: change_from and unassign refuse what is gone"` — `change_from` ok; `unassign` twice → second `not_assigned`; `change_from` after → `not_assigned`.
  - `"schedules: remove takes its meetings and assignments in one write"` (Review Focus 6) — counts of `attendance_meeting` and `attendance_schedule_student` rows for it are 0, another schedule's untouched; `remove` again → `not_found`; entries untouched (`entries_for` count unchanged).
  - `"schedules: a write inside an open transaction answers failed and writes nothing"`.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "attendance_db|schedule_db"` — FAIL (compile errors first).
- [ ] **Step 3: Implement** the records, mapping, migration, indexes, hooks and `schedule_db`. Run Step 2's command — PASS; then `ctest --test-dir build -j8` — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/attendance/records.hpp src/attendance/attendance_db.hpp src/attendance/attendance_db.cpp src/attendance/schedule_db.hpp src/attendance/schedule_db.cpp tests/test_attendance_db.cpp tests/test_schedule_db.cpp tests/CMakeLists.txt
  git commit -m "feat(attendance): schedule tables (attendance v2), schedule_db, assignments cleared with the role

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 4: Routes, the Schedules tab and the dispatch

**Files:**
- Modify: `src/attendance/attendance_routes.hpp/.cpp` (`screen_kind::schedules`, `schedule_route`, path builders, `decide`), `src/attendance/attendance_frame.hpp/.cpp` (`tab::schedules`), `src/northtown_app.hpp/.cpp` (`try_attendance_path(path, carried)`; dispatch to Task 5's factory), `tests/test_attendance_view.cpp`, `tests/test_live_tick.cpp` (where `route_verdict_for` is tested)
- Test: the same

**Interfaces:**
- Consumes: `may_view_team`; `ui::in_session`; `admin::carried_notice`.
- Produces, in `attendance_routes.hpp`:
  ```cpp
  struct schedule_route
  {
  	enum class page { list, new_schedule, schedule, edit, meeting_new, pattern, meeting, assign, student };
  	page      what{page::list};
  	long long schedule_id{0}, meeting_id{0}, user_id{0};
  	bool operator==(const schedule_route&) const = default;
  };
  // route gains: std::optional<schedule_route> schedule;   screen_kind gains: schedules
  inline constexpr std::string_view schedules_root = "/attendance/schedules";
  std::string schedule_path(long long id);                      // /attendance/schedules/<id>
  std::string schedule_edit_path(long long id);                 // …/<id>/edit
  std::string meeting_new_path(long long id);                   // …/<id>/meetings/new
  std::string pattern_path(long long id);                       // …/<id>/meetings/pattern
  std::string meeting_path(long long id, long long meeting_id); // …/<id>/meetings/<mid>
  std::string assign_path(long long id);                        // …/<id>/students/assign
  std::string assigned_path(long long id, long long user_id);   // …/<id>/students/<uid>
  inline constexpr std::string_view new_schedule_path = "/attendance/schedules/new";
  ```
  `parse_route` accepts exactly those shapes (ids as the student id is parsed: positive, digits only, no leading zero); anything else under `/attendance/schedules` is `not_found`. `decide`: `schedules` → `render` for `may_view_team`, else `not_found`. The frame's third tab `attendance-tab-schedules` "Schedules" → `schedules_root`, after Team by day, drawn on the table, Team by day and every schedules screen.
- `northtown_app::try_attendance_path(const std::string& path, const std::optional<admin::carried_notice>& carried)` passes `carried` into the context (`carried_notice`, `carried_focus`, `carried_note`) as `try_admin_path` does, and renders `attendance::make_schedules_view(ctx, route)` for `screen_kind::schedules` (title "Schedules | Northtown Robotics"). Until Task 5 the factory returns nullptr (the 404).

- [ ] **Step 1: Write the failing tests** in `tests/test_attendance_view.cpp`:
  - `"schedule routes parse and print"` — for each builder, `parse_route(builder(…))` gives the matching `schedule_route` (`schedule_path(12)` → `{page::schedule, 12}`, `meeting_path(12, 7)` → `{page::meeting, 12, 7}`, `assigned_path(12, 9)` → `{page::student, 12, 0, 9}`, `"/attendance/schedules"` and `"/attendance/schedules/"` → `list`, `new_schedule_path` → `new_schedule`); `"/attendance/schedules/012"`, `"/attendance/schedules/0"`, `"/attendance/schedules/12/meetings"`, `"/attendance/schedules/12/students"`, `"/attendance/schedules/12/x"`, `"/attendance/schedules/12/meetings/7/x"` → `not_found`.
  - `"schedules are for view_attendance alone"` — `decide` renders for a coach and an admin, `not_found` for a student (their own id anywhere in the path included), a mentor, a parent and signed out.
  - `"the frame draws the Schedules tab, current on a schedules screen"` — HTML holds `id="attendance-tab-schedules"`, its href `/attendance/schedules`, `aria-current="page"` for `tab::schedules`.
  - In `tests/test_live_tick.cpp`: `route_verdict_for("/attendance/schedules/3", coach).opens` true, for a student false.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "attendance_view|live_tick"` — FAIL. **Step 3: Implement**; run — PASS; `ctest --test-dir build -j8` — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/attendance/attendance_routes.hpp src/attendance/attendance_routes.cpp src/attendance/attendance_frame.hpp src/attendance/attendance_frame.cpp src/northtown_app.hpp src/northtown_app.cpp tests/test_attendance_view.cpp tests/test_live_tick.cpp
  git commit -m "feat(attendance): /attendance/schedules routes, the Schedules tab and the dispatch

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 5: The schedules list and New schedule

**Files:**
- Create: `src/attendance/schedules_view.hpp`, `src/attendance/schedules_view.cpp` (the factory, the list screen and the shared schedule form), `resources/scss/_lettering.scss`, `tests/test_schedules_view.cpp`, `e2e/specs/attendance-lettering.spec.ts`
- Modify: `resources/scss/northtown.scss` (`@use 'lettering';` after `'attendance_graphs'`), `tests/CMakeLists.txt` (target `test_schedules_view`: `schedules_view.cpp`, `schedule_page.cpp` from Task 6 on, `lettering_card.cpp` from Task 9 on, `student_record_view.cpp`, `correct_day.cpp`, `year_calendar.cpp`, `day_chart.cpp`, `attendance_frame.cpp`, `${NTR_ADMIN_SCREEN_SRC}`; libraries as `test_student_record_view`), `e2e/playwright.config.ts` (`LETTERING_ADMIN_USERNAME = 'e2e-lettering-admin'`, `letteringAdminCredentials` with password `'e2e-lettering-passphrase'`, `letteringAdminClaimLinkFile`, its `--create-admin` line beside the attendance views admin's)

**Interfaces:**
- Consumes: Tasks 1–4; `attendance_frame`; `ui::modal_dialog`, `ui::confirm_popup`, `ui::make_actor_check`, `ui::add_scrolling_table`, `ui::add_form_actions`, `ui::add_button`, `ui::scripted_slot`, `ui::page_link`, `display::short_date`, `render_context::carry_notice` and `navigate` (or `setInternalPath` through the app, as the admin Add pages do).
- Produces, in `schedules_view.hpp` (namespace `attendance`):
  ```cpp
  // nullptr (the 404) without a store, for a route that is not schedules, or naming a schedule, meeting or assignment that is gone.
  std::unique_ptr<Wt::WWidget> make_schedules_view(const render_context& ctx, const route& r, now_fn now = {});
  // The name-and-threshold form, in the popup or on its page.
  struct schedule_form_fields { Wt::WLineEdit* name{nullptr}; Wt::WLineEdit* threshold{nullptr}; };
  schedule_form_fields add_schedule_form(Wt::WContainerWidget* parent, const std::string& name, int threshold);
  ```
- The list (`schedules_screen`, frame tab `schedules`, status id `attendance-schedules`): `h2#attendance-schedules-heading` "Schedules"; "+ New schedule" (`#attendance-schedule-new-open`, primary; with scripts opens `#attendance-schedule-dialog`, without a link to `/attendance/schedules/new`); a scrolling table, caption "Lettering schedules", columns Schedule (a `page_link` to `schedule_path`, `#attendance-schedule-link-<id>`), First meeting, Last meeting (`display::short_date` with the year, or "None yet"), Students, "Close or can't reach" (the count of assigned Students whose `standing_of` is `close` or `cant_reach`, read through `assignments_of`, `meetings_of`, `entries_for` and `results_for` per student); with none, `#attendance-schedules-empty` "There are no schedules yet. A schedule holds the meetings students are expected at and who is measured against them.".
- The form: `label[for=attendance-schedule-name]` "Name", `input#attendance-schedule-name`; `label[for=attendance-schedule-threshold]` "Share of scheduled time needed to letter (%)", `input#attendance-schedule-threshold[inputmode=numeric]` holding `80`; `ui::add_form_actions` Cancel (`#attendance-schedule-cancel`, a `data-dialog-action` close in the popup, a link back on the page) then "Create schedule" (`#attendance-schedule-create`, primary). A refusal goes on its field (`aria-invalid`, `<id>-error`) and the summary, keeping the typing. Created: the popup closes and the tab moves to `schedule_path(id)` with toast `Created “<name>”.` (without scripts the same through `carry_notice`, focus `attendance-schedule-heading`).
- Styles (`_lettering.scss`, roles only): nothing yet beyond what the table needs; later tasks add theirs.

- [ ] **Step 1: Write the failing widget tests** in `tests/test_schedules_view.cpp` (`[schedules_view]`; `WTestEnvironment`, Ajax on unless said; a coach session; Chicago zone set through `set_team_zone_name`; a fixed `now`):
  - `"the list names each schedule with its span, students and how many are at risk"` — two schedules, one with three meetings (two ended) and two assigned students, one far behind → its row holds `Jan 4, 2027`, `2`, `1`; the other `None yet`, `0`, `0`; caption `Lettering schedules`.
  - `"with none, the list says so"` — `id="attendance-schedules-empty"`.
  - `"New schedule creates it and goes to its page"` — open, type "Build season", Create → `schedules()` holds it with 80; the app's internal path is `schedule_path(id)`.
  - `"a taken name is refused on the field, keeping the typing"` — `"Another schedule already has that name."`, field `aria-invalid="true"`, value kept.
  - `"a press after view_attendance went is refused"` — the session demoted to Student before Create → `"You can no longer manage schedules."`, nothing written.
  - `"without scripts New schedule is its own page"` (`setAjax(false)`) — `make_schedules_view` for `new_schedule` draws the form; Create carries the toast.
  - `"the screen shows the no-zone sentence while the zone is unset"` — `id="attendance-no-zone"`, no table.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R schedules_view` — FAIL. **Step 3: Implement**; run — PASS; full ctest — PASS.
- [ ] **Step 4: Start the e2e spec** `e2e/specs/attendance-lettering.spec.ts`: a `fixture` describe (`mode: 'serial', retries: 0`) with `"lettering fixture: the admin claims its link and allows itself attendance editing"` (as `attendance.spec.ts`'s first steps, then `allowAttendanceEditing`), saving a signed-in state file; helpers `chicagoDay`, `daysBefore`, `newSchedule(page, name): Promise<string>` (through the popup, answering the id), `deleteScheduleIfPresent(page, name)`. Test `"a coach creates a schedule from the Schedules tab"` (from `/attendance/`, the tab, + New schedule, the page heading is the name, toast "Created “…”."; cleaned in `finally`). Run `cd e2e && npx playwright test specs/attendance-lettering.spec.ts --no-deps -g "lettering fixture|creates a schedule"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/attendance/schedules_view.hpp src/attendance/schedules_view.cpp resources/scss/_lettering.scss resources/scss/northtown.scss tests/test_schedules_view.cpp tests/CMakeLists.txt e2e/playwright.config.ts e2e/specs/attendance-lettering.spec.ts
  git commit -m "feat(attendance): the schedules list and New schedule

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 6: A schedule's page: name, threshold, Delete schedule…, and the at-risk table

**Files:**
- Create: `src/attendance/schedule_page.hpp`, `src/attendance/schedule_page.cpp`
- Modify: `src/attendance/schedules_view.cpp` (the factory builds `schedule_page` for `schedule` and `edit`), `resources/scss/_lettering.scss` (the standing pill), `resources/scss/_variables.scss` / `_contrast.scss` and `tests/js/test_contrast.mjs` only if a pill pair is missing, `tests/test_schedules_view.cpp`, `e2e/specs/attendance-lettering.spec.ts`

**Interfaces:**
- Consumes: Tasks 1–5; `ui::confirm_popup::ask`, `ui::confirmation`, `focus_after`; `ui::add_inline_confirmation`.
- Produces: `class schedule_page: public attendance_frame` (constructed by the factory; one `ui::modal_dialog attendance-schedule-dialog` and one `ui::confirm_popup attendance-schedule-confirm` in its constructor; `void reload();` redraws its body into a new container). Test seams: `void open_edit_for_test(); void delete_for_test(); void confirm_for_test(); std::string summary_text() const;`.
- Header: `h2#attendance-schedule-heading` (the name), `p#attendance-schedule-facts` "Needs 80% of scheduled time · Jan 4, 2027 to Dec 14, 2027 · 96 meetings" (or "No meetings yet"); a link "All schedules" (`#attendance-schedule-back`) to `schedules_root`; "Edit name and threshold…" (`#attendance-schedule-edit-open`, secondary; the Task 5 form, Save `#attendance-schedule-save`; page `schedule_edit_path`); "Delete schedule…" (`#attendance-schedule-delete-open`, destructive) asking `{question: "Delete <name>?", explanation: "Its meetings and assignments are removed. Attendance entries are not touched.", safe_label: "Cancel", action_label: "Delete schedule", action_kind: destructive, id: "attendance-schedule-delete"}`; deleted → back to `schedules_root` with toast `Deleted “<name>”.` (carried without scripts), focus `attendance-schedules-heading`.
- **At risk**: `section#attendance-at-risk` with `h3#attendance-at-risk-heading` "At risk", a scrolling table captioned "Every assigned student, the furthest behind first", columns Student (`page_link(record_path(uid))`), So far ("No meetings yet" when none), Best possible, Needs of what's left (`needs_text`), Standing (`span.lettering-standing.lettering-standing-<slug>` with `standing_text`); rows `#attendance-at-risk-<uid>` in `sort_worst_first` order; none assigned → `#attendance-at-risk-empty` "No students are assigned yet.".
- Pill colours: On track, Met and Lettered the `pill-live` pair; Close the warning pair; Can't reach and Did not letter the danger pair; No meetings `pill-off` (whichever of these `$contrast-pairs` already holds; a missing one added under the four-edit rule).

- [ ] **Step 1: Write the failing tests** (`[schedules_view]`):
  - `"the at-risk table puts the furthest behind first"` — four students (Can't reach, Close, On track, Met) assigned in another order → row ids in the HTML in the order Can't reach, Close, On track, Met; the Close row's text `Close — needs 91% of what's left`; a link `href` holding `/attendance/student/<id>`.
  - `"Edit changes the name and threshold, and the figures follow"` — threshold 80 → 60 turns a Close row On track.
  - `"Delete schedule asks first in the spec's words"` (Review Focus 6) — `confirm_popup` asking `attendance-schedule-delete`, explanation `Its meetings and assignments are removed. Attendance entries are not touched.`; Cancel keeps it; the action → `find(id)` nullopt, meetings and assignments gone, the internal path `/attendance/schedules`.
  - `"without scripts the delete question is in place, safe first"` — `id="attendance-schedule-delete-safe"` with `autofocus`, then `attendance-schedule-delete-action`.
  - `"a schedule deleted in another tab answers the next press"` — removed through the store, then Edit's Save → `"That schedule no longer exists."`.
  - `"an unknown schedule id is the 404"` — `make_schedules_view` returns nullptr.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R schedules_view` — FAIL. **Step 3: Implement**; run — PASS; full ctest (with `contrast_css`, `scss_no_raw_colour`) — PASS.
- [ ] **Step 4: e2e** `"Delete schedule asks, then removes it"` (popup, the explanation text, Cancel, then Delete schedule; the list no longer has it). Run `npx playwright test specs/attendance-lettering.spec.ts --no-deps -g "lettering fixture|Delete schedule asks"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/attendance/schedule_page.hpp src/attendance/schedule_page.cpp src/attendance/schedules_view.cpp resources/scss/_lettering.scss resources/scss/_variables.scss resources/scss/_contrast.scss tests/js/test_contrast.mjs tests/test_schedules_view.cpp e2e/specs/attendance-lettering.spec.ts
  git commit -m "feat(attendance): a schedule's page, its at-risk table and Delete schedule

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```
  (Leave out of `git add` any style file this task did not change.)

### Task 7: Meetings: by month, a pattern, one meeting, edit and remove

**Files:**
- Modify: `src/attendance/schedule_page.hpp/.cpp`, `src/attendance/schedules_view.cpp` (the `meeting_new`, `pattern` and `meeting` pages), `resources/scss/_lettering.scss`, `tests/test_schedules_view.cpp`, `e2e/specs/attendance-lettering.spec.ts`

**Interfaces:**
- Consumes: `plan_pattern`, `first_overlap`, `meeting_refusal`; `schedule_db::add_meeting`, `add_pattern`, `update_meeting`, `remove_meeting`; `attendance::parse_clock`, `parse_iso_day`; `display::event_when`, `display::month_name`, `format_hours`; `ui::add_switch`.
- Produces (seams): `void open_pattern_for_test(); void fill_pattern_for_test(std::set<std::chrono::weekday> days, std::string start, std::string end, std::string first, std::string last); void pattern_next_for_test(); void pattern_add_for_test(); void open_meeting_new_for_test(); void open_meeting_edit_for_test(long long mid); void fill_meeting_for_test(std::string date, std::string start, std::string end); void save_meeting_for_test(); void remove_meeting_for_test(long long mid);`.
- `section#attendance-meetings`, `h3` "Meetings", then "Add meetings from a pattern…" (`#attendance-pattern-open`, secondary) and "Add one meeting…" (`#attendance-meeting-new-open`, secondary); per month an `h4#attendance-meetings-<YYYY-MM>` ("January 2027", through `display::month_name`) and a table captioned "Meetings in January 2027", columns Meeting (`event_when`), Length (`format_hours`), and an actions cell: Edit (`#attendance-meeting-<mid>-edit`, small secondary, `set_button_label("Edit", "the meeting on <short date>")`) and Remove (`-remove`, small destructive, likewise) asking `{question: "Remove the meeting on <event_when>?", explanation: "Every assigned student's figures are worked out again without it. Attendance entries are not touched.", safe_label: "Cancel", action_label: "Remove meeting", action_kind: destructive, id: "attendance-meeting-remove"}`; none → `#attendance-meetings-empty` "There are no meetings yet.".
- The pattern form (popup or `pattern_path`): `fieldset#attendance-pattern-days` legend "Days" with seven switches `#attendance-pattern-day-<mon|tue|wed|thu|fri|sat|sun>` (labels through `display::weekday_name`, Monday first); `#attendance-pattern-start` / `-end` (`type=time`, "Starts at", "Ends at"), `#attendance-pattern-first` / `-last` (`type=date`, "First date", "Last date"); actions Cancel then "Next" (`#attendance-pattern-next`, primary). Next runs `plan_pattern` on a fresh `meetings_of`: a refusal on its field; else step 2 in the same form: `p#attendance-pattern-count` "This adds 46 meetings, from <short date> to <short date>." plus, when skipped, " 2 dates are skipped: they overlap meetings already in the schedule." (", 1 date is skipped: it overlaps …"), and actions Back (`#attendance-pattern-back`) then "Add 46 meetings" (`#attendance-pattern-add`, primary); the fields stay, read-only. Add calls `add_pattern` (which plans again): toast `Added 46 meetings.` or `Added 45 meetings. 1 was skipped: it overlaps a meeting already in the schedule.` (as many: "N were skipped: they overlap …"); the meetings section redrawn, focus on `#attendance-pattern-open`.
- One meeting (popup or `meeting_new_path`; edit: `meeting_path`): `#attendance-meeting-date` (`type=date`, "Date"), `#attendance-meeting-start`, `#attendance-meeting-end`; actions Cancel then "Add meeting" (`#attendance-meeting-add`) or "Save" (`#attendance-meeting-save`). An overlap is refused on Starts at with `schedule_refusal(overlaps)` plus " It runs <clock> – <clock>." naming the meeting `first_overlap` found. Toasts "Added the meeting." / "Saved." / "Removed the meeting."; after Remove the focus goes to the month's next row's Edit, else `#attendance-meetings` heading (`focus_after`).

- [ ] **Step 1: Write the failing tests** (`[schedules_view][meetings]`):
  - `"the spec's pattern adds 46 meetings after showing the count"` — Mon/Wed/Sat 15:00–18:00, 2027-01-04 to 2027-04-20; Next → `#attendance-pattern-count` text `This adds 46 meetings, from Jan 4, 2027 to Apr 19, 2027.` (month-first formats), nothing written yet; Add → 46 stored, toast `Added 46 meetings.`; a second pattern, Tuesdays 18:00–20:00, 2027-05-04 to 2027-12-14 → 33 more.
  - `"a pattern added after another tab's meeting skips it and says so"` (Review Focus 4) — Next shows 4; the store adds Wed Jan 6 15:30–16:30; Add → toast `Added 3 meetings. 1 was skipped: it overlaps a meeting already in the schedule.`.
  - `"pattern refusals land on their fields"` — no day → `"Choose at least one day of the week."` on `#attendance-pattern-days`; end before start on `#attendance-pattern-end`; 367 days on `#attendance-pattern-last`.
  - `"one meeting is refused when it overlaps, naming the other"` — `"This meeting overlaps another meeting on the same day. It runs 3:00 pm – 6:00 pm."`, `aria-invalid` on Starts at, typing kept.
  - `"meetings are listed by month with their length"` — `id="attendance-meetings-2027-01"`, `Mon, Jan 4 · 3:00 pm – 6:00 pm` (this year 2027 in the test's now), `3 h`.
  - `"edit and remove a meeting"` — Save moves it; Remove asks `attendance-meeting-remove`, the action removes it, toast "Removed the meeting.".
  - `"without scripts the pattern is a page in two steps"` (`setAjax(false)`) — `pattern` route: Next draws the count and `#attendance-pattern-add`; Add carries the toast to the schedule page.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R schedules_view` — FAIL. **Step 3: Implement**; run — PASS; full ctest — PASS.
- [ ] **Step 4: e2e** `"a pattern shows its count, then adds; one meeting overlapping is refused"` and `"without scripts a pattern is added in two steps"` (`markUnscripted`, `submitForm`, `posted` page). Run `npx playwright test specs/attendance-lettering.spec.ts --no-deps -g "lettering fixture|pattern shows its count|without scripts a pattern"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/attendance/schedule_page.hpp src/attendance/schedule_page.cpp src/attendance/schedules_view.cpp resources/scss/_lettering.scss tests/test_schedules_view.cpp e2e/specs/attendance-lettering.spec.ts
  git commit -m "feat(attendance): a schedule's meetings: by pattern, one at a time, edited and removed

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 8: Students: assign, change the from date, remove

**Files:**
- Modify: `src/attendance/schedule_page.hpp/.cpp`, `src/attendance/schedules_view.cpp` (the `assign` and `student` pages), `tests/test_schedules_view.cpp`, `e2e/specs/attendance-lettering.spec.ts`

**Interfaces:**
- Consumes: `schedule_db::assign`, `change_from`, `unassign`; `auth::user_db::list_users(auth::actor::user(viewer))` filtered to `role::student`; `today` as `local_day(now, zone)`.
- Produces (seams): `void open_assign_for_test(); void tick_student_for_test(long long uid, bool on); void set_from_for_test(const std::string& iso); void assign_for_test(); void open_change_for_test(long long uid); void save_change_for_test(); void remove_student_for_test(long long uid);`.
- `section#attendance-students`, `h3` "Students", "Assign students…" (`#attendance-assign-open`, secondary); a table captioned "Students measured against <name>", columns Student, From (`display::short_date` with the year), actions Change… (`#attendance-assigned-<uid>-change`, `set_button_label("Change…", "the from date for <name>")`) and Remove (`-remove`, destructive) asking `{question: "Remove <student> from <schedule>?", explanation: "They are no longer measured against this schedule. Their attendance entries are not touched.", safe_label: "Cancel", action_label: "Remove", action_kind: destructive, id: "attendance-assignment-remove"}`; none → `#attendance-students-empty` "No students are assigned yet.".
- Assign (popup or `assign_path`): `fieldset#attendance-assign-list` legend "Students not yet assigned", one switch per Student not assigned, ordered by name (`#attendance-assign-student-<uid>`); none left → `p#attendance-assign-none` "Every student is already assigned." and only Close; `#attendance-assign-from` (`type=date`, "Measured from", today); hint `#attendance-assign-from-hint` "Only meetings on or after this date count for the students ticked."; actions Cancel then "Assign" (`#attendance-assign-save`, primary). None ticked → "Choose at least one student." on the list. `not_a_student` → `"<name> is no longer a student. Nothing was assigned."`. Toast "Assigned 1 student." / "Assigned 3 students.".
- Change… (popup or `assigned_path`): `#attendance-assigned-from` (`type=date`, "Measured from"), Cancel then Save (`#attendance-assigned-save`); toast "Saved.".

- [ ] **Step 1: Write the failing tests** (`[schedules_view][students]`):
  - `"assign lists only Students not yet assigned, from today by default"` — users: students sam, ana (ana already assigned), mentor max → the popup holds `attendance-assign-student-<sam>` only; `#attendance-assign-from` value today's ISO day.
  - `"assigning ticked students with one from date"` — tick sam, from `2027-02-01`, Assign → `assignments_of` `{sam, 2027-02-01}`, toast `Assigned 1 student.`; the at-risk table now has sam's row.
  - `"a student who stopped being one is named and nothing is assigned"` — `change_role(sam, mentor)` after the popup opened → `"Sam is no longer a student. Nothing was assigned."`.
  - `"Change moves the from date and the figures follow"` — moving after the only ended meeting turns So far into `No meetings yet`.
  - `"Remove asks, then the student leaves the figures"` — `attendance-assignment-remove`; the row and the at-risk row gone.
  - `"without scripts assign is a page and Remove asks in place"` (`setAjax(false)`).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R schedules_view` — FAIL. **Step 3: Implement**; run — PASS; full ctest — PASS.
- [ ] **Step 4: e2e** `"a coach assigns a student from a date, changes it and removes them"` (the student made by the fixture admin, deleted in `finally`). Run `npx playwright test specs/attendance-lettering.spec.ts --no-deps -g "lettering fixture|assigns a student"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/attendance/schedule_page.hpp src/attendance/schedule_page.cpp src/attendance/schedules_view.cpp tests/test_schedules_view.cpp e2e/specs/attendance-lettering.spec.ts
  git commit -m "feat(attendance): assign students to a schedule, change their from date, remove them

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 9: The lettering card, and the coach's view of a record

**Files:**
- Create: `src/attendance/lettering_card.hpp`, `src/attendance/lettering_card.cpp` (the chart model and the card widget), `tests/test_lettering_card.cpp`
- Modify: `src/attendance/student_record_view.cpp` (cards after the correction log, for `may_view_team`), `resources/scss/_lettering.scss` (card, figures, chart), `resources/scss/_variables.scss`, `resources/scss/_contrast.scss`, `tests/js/test_contrast.mjs` (roles `lettering-running` and `lettering-threshold` and their `ui-*` pairs on the surface, both palettes), `tests/CMakeLists.txt` (`test_lettering_card`: `lettering_card.cpp`, `attendance_frame.cpp`, `${NTR_ADMIN_SCREEN_SRC}`, libraries as `test_day_chart`; `lettering_card.cpp` added to `test_student_record_view`, `test_schedules_view` and `test_correct_day`), `tests/test_student_record_view.cpp`

**Interfaces:**
- Consumes: Tasks 1–3; `ui::add_scroll_region`, `ui::add_tooltip_link`, `ui::add_disclosure`, `ui::add_scrolling_table`, `display::event_when`, `display::short_date`, `format_hours`; the record's `open_correction(day)` and `day_page_path`.
- Produces, in `lettering_card.hpp` (namespace `attendance`):
  ```cpp
  struct lettering_bar
  {
  	long long   meeting_id{0};
  	int         share{0};          // 0..100, height
  	bool        ended{false}, absent{false}, needs_sign_out{false}, to_come{false}; // to_come includes in progress
  	std::optional<int> running;    // running_percent
  	std::string label;             // "Mon, Jan 4 · 3:00 pm – 6:00 pm: 1 h of 3 h, 33%" / "…: needs a sign-out, 1 h counted" / "…: absent" / "…: still to come"
  };
  struct lettering_chart
  {
  	std::vector<lettering_bar> bars;
  	int threshold{80};
  	std::string running_path;     // SVG path data in a viewBox "0 0 <bars> 100": "M0.5 0 L1.5 50 …", empty with no ended meeting
  	std::string description;      // "Share of each of 32 meetings attended, Jan 4 to Mar 18, 2027. Needs 80%."
  };
  lettering_chart build_lettering_chart(const std::vector<meeting_result>& results, int threshold,
                                        const display::date_format& formats, std::chrono::year this_year);

  enum class card_viewer { coach, student };
  struct card_input
  {
  	schedule_entry               schedule;
  	assignment                   assigned;
  	std::vector<meeting_result>  results;
  	card_viewer                  viewer{card_viewer::coach};
  	display::date_format         formats{};
  	std::chrono::year            this_year{};
  	// Correct… for a day: nullptr draws none (a student, or no edit_attendance).
  	std::function<void(Wt::WContainerWidget* cell, const meeting_result&)> add_correct;
  };
  // A section#lettering-<schedule id>.lettering-card, heading level `h`.
  Wt::WContainerWidget* add_lettering_card(Wt::WContainerWidget* parent, const card_input& in, const char* heading_tag);
  // The student's cards, read for `user_id`: assignments_for, meetings_of, one entries_for over the meetings' span.
  std::vector<card_input> cards_for(schedule_db& schedules, attendance_db& store, long long user_id, card_viewer viewer,
                                    sys_seconds now, const time_zone* zone, const display::date_format& formats);
  ```
- The card: `h3#lettering-<sid>-heading` "Lettering: <name>" (coach) or "<name>" (student); `p#lettering-<sid>-headline`: "33% of scheduled time so far · needs 80% by Apr 19" (coach), "33% of scheduled time so far · 80% needed by Apr 19" (student), "No meetings yet · …" before the first ends, "Finished Apr 19: 82% of scheduled time · needed 80%" once final; coach only: `span#lettering-<sid>-standing.lettering-standing.lettering-standing-<slug>` (`standing_text`); `ul#lettering-<sid>-figures` of four `li` (label and value, ids `-scheduled`, `-credited`, `-to-come`, `-best`: "Scheduled so far", "Credited", "Still to come", "Best possible"); with no meeting in the window only `p#lettering-<sid>-none` "No meetings from <from date> on." (and no figures, chart or table).
- The chart (`div.lettering-chart` in a `ui::add_scroll_region` labelled by a visually hidden `h4#lettering-<sid>-chart-heading` "Time attended at each meeting", described by `#lettering-<sid>-chart-description`): one grid column per bar (`--share`, a bar per ended meeting; `.is-needs-sign-out` dashed in the warning edge role; `.is-absent` a stub; `.is-to-come` a faint outline), each bar a `span` with its label as a `.visually-hidden` name and an `aria-hidden` tooltip (`ui::add_tooltip_beside`), a dashed threshold line at `--threshold`, and the running line: an `aria-hidden` `<svg viewBox="0 0 N 100" preserveAspectRatio="none">` holding one `<path d="…">` (a `WText` in `TextFormat::XHTML`, never `UnsafeXHTML`; stroke, width and `vector-effect: non-scaling-stroke` from `_lettering.scss`). A legend in words: "Time attended at each meeting", "Running percentage", "Needs a sign-out (counts 0 until fixed)", "Still to come", "Needed: 80%".
- The table (the chart's text): "Recent meetings", a table captioned "Recent meetings, newest first", the five latest started meetings, columns Meeting (`event_when`), Scheduled (`format_hours(length)`), Credited ("1 h · 33%", "1 h · 33% · Needs a sign-out", "Absent · 0%", "In progress"), and for a coach with `add_correct` an actions cell "Correct…" (`#lettering-<sid>-correct-<mid>`, `set_button_label("Correct…", "<event_when>")`); then `ui::add_disclosure(card, "lettering-<sid>-all", "lettering-all", "Show all 32 meetings", false)` holding the same table over every meeting in the window, oldest first, captioned "Every meeting, oldest first" (to come: "Still to come").
- On the record (`record_screen::build`): after the correction log, when `may_view_team(m_session)` and the zone is set, one card per `cards_for(…, coach, …)` in schedule-name order; `add_correct` given only when `shows_controls()`: with scripts a button calling `open_correction(m.day)`, without a `page_link(day_page_path(m_student, m.day))` styled as a secondary button. A correction saved through the popup redraws the record (`build()`), cards included.

- [ ] **Step 1: Write the failing tests.** `tests/test_lettering_card.cpp` (`[lettering_card]`, `WTestEnvironment`):
  - `"the chart has a bar per meeting, with what each one was"` — results: 3 h of 3 h, 1 h + needs a sign-out, absent, in progress, to come → five bars; labels end `: 3 h of 3 h, 100%`, `: needs a sign-out, 1 h counted`, `: absent`, `: in progress`, `: still to come`; `running` `{100, 66, 44, nullopt, nullopt}`; `running_path == "M0.5 0 L1.5 34 L2.5 56"`; description `Share of each of 5 meetings attended, Nov 23 to Nov 27, 2026. Needs 80%.` (month-first).
  - `"the running line survives Wt's XHTML filter"` — the rendered HTML holds `preserveAspectRatio="none"`, `viewBox="0 0 5 100"` and `d="M0.5 0 L1.5 34 L2.5 56"`.
  - `"the coach's card: headline, pill, figures, recent meetings, Show all"` — the spec's example day (14:50, 16:00, 16:30 forgotten) as the second of two ended 3 h meetings (the first absent), a third to come (credited 1 h of 6 h, 3 h to come) → headline `16% of scheduled time so far · needs 80% by Nov 27`, pill `Can't reach`, figures `6 h`, `1 h`, `3 h`, `44%`; the recent table's row `1 h · 33% · Needs a sign-out`, `Absent · 0%`; `Show all 3 meetings`; `Correct…` present with an `add_correct`.
  - `"the student's card has no pill, no standing words and no Correct…"` — `card_viewer::student`: no `lettering-standing`, no `Can't reach`, `Close` or `On track` in the HTML, no `-correct-`, headline `… · 80% needed by Nov 27`.
  - `"an assignment from after the last meeting says so"` — `No meetings from Dec 1, 2026 on.`, no `lettering-chart`.
  In `tests/test_student_record_view.cpp`:
  - `"a coach's record shows a card per schedule, below what was there"` — two schedules assigned; `lettering-<a>` and `lettering-<b>` after `id="record-log"` (an editor) or `record-days` (a coach without the grant) in document order; a coach without `edit_attendance` sees no `-correct-`.
  - `"Correct… opens that day's correction"` — press `lettering-<sid>-correct-<mid>` → `correct-dialog` open titled `Correct <long date>`; without scripts the link's href is `/attendance/student/<id>/day/<date>`.
  - `"a coach's record without an assignment draws no card"`.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "lettering_card|student_record_view"` — FAIL. **Step 3: Implement** the card, the chart, the styles and roles, the record wiring; run — PASS; full ctest (with `contrast_css`, `scss_no_raw_colour`, `button_system`) — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/attendance/lettering_card.hpp src/attendance/lettering_card.cpp src/attendance/student_record_view.cpp resources/scss/_lettering.scss resources/scss/_variables.scss resources/scss/_contrast.scss tests/js/test_contrast.mjs tests/test_lettering_card.cpp tests/test_student_record_view.cpp tests/CMakeLists.txt
  git commit -m "feat(attendance): the lettering card, its chart and table, on the coach's view of a record

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 10: The student's folded "Lettering requirements"

**Files:**
- Modify: `src/attendance/student_record_view.cpp` (`own_record()`), `resources/scss/_lettering.scss`, `tests/test_student_record_view.cpp`

**Interfaces:**
- Consumes: Task 9's `cards_for(…, card_viewer::student, …)`, `add_lettering_card`; `ui::add_disclosure`.
- Produces: on the student's own record, after everything there today (the day list), when `cards_for` is not empty: `ui::add_disclosure(m_host, "lettering", "record-lettering", "Lettering requirements", false)` — **always `false`**, never from the route, a toggle or the session — holding one `add_lettering_card(…, "h3")` per schedule, then `p#lettering-note` "Time after a sign-in that was never signed out counts as 0 until a coach fixes it. Ask a coach if one is wrong.". With no assignment nothing is drawn. The record's top (`record-totals`, the calendar) is unchanged.

- [ ] **Step 1: Write the failing tests** (`[student_record_view][lettering]`, the student signed in as themselves):
  - `"a student's own record folds their progress under Lettering requirements"` (Review Focus 5) — the HTML holds `id="lettering"`, a `<details` without `open` whose summary is `Lettering requirements`, the note's exact sentence, the card inside; no `lettering-standing`, no `-correct-`; the text before `id="lettering"` holds no `%`.
  - `"it is closed on every render"` — built for the `/days` route and again after `mark_seen` → still no `open`.
  - `"a student with no assignment sees no section"` — no `id="lettering"`, no `Lettering requirements`.
  - `"a coach opening the same record sees the coach's card, not the fold"`.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R student_record_view` — FAIL. **Step 3: Implement**; run — PASS; full ctest — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/attendance/student_record_view.cpp resources/scss/_lettering.scss tests/test_student_record_view.cpp
  git commit -m "feat(attendance): a student's own progress, folded under Lettering requirements

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 11: End to end: the card, the student's fold, and the no-JavaScript paths

**Files:**
- Modify: `e2e/specs/attendance-lettering.spec.ts`

**Interfaces:**
- Consumes: the fixture admin (holding `edit_attendance`), `createAccount`, `accountId`, `claimAccount`, `signIn`, `deleteAccountIfPresent`; corrections through the day page (`addOnDayPage` as `a11y-states.spec.ts`'s, copied as a local helper); `markUnscripted`, `submitForm`, `clickSettled`, `gotoSettled`, `expectToast`.
- Produces: a helper `plantLettering(page, tag): Promise<{ scheduleId, studentId, studentClaim, days: { absent, forgotten, toCome } }>`: a Student `e2e-lettering-student-<tag>`; a schedule `E2E lettering <tag>` with meetings 15:00–18:00 on `daysBefore(today, 3)`, `daysBefore(today, 2)` and `daysBefore(today, -5)` (added one at a time); the student assigned from `daysBefore(today, 3)`; on `daysBefore(today, 2)` corrections at 14:50, 16:00 and 16:30. Removed in `finally` (the schedule, then the account).

- [ ] **Step 1: Write the tests:**
  - `"the coach's card credits the paired visit and marks the forgotten sign-out"` (Review Focus 1) — the admin opens `/attendance/student/<id>`: `#lettering-<sid>-scheduled` "6 h", `-credited` "1 h", `-to-come` "3 h", `-best` "44%", the pill "Can't reach"; the recent table's rows "1 h · 33% · Needs a sign-out" and "Absent · 0%"; pressing that row's Correct… opens `dialog#correct-dialog[open]`; adding a 17:30 sign-out there makes the row "2 h · 66%" (14:50–16:00 and 16:30–17:30 overlap 15:00–16:00 and 16:30–17:30) with no reload; the schedule's at-risk row says the same standing as the card.
  - `"the student finds their progress only by opening Lettering requirements"` (Review Focus 5) — the student claims and signs in, opens `/attendance/me`: `#lettering details` not `[open]`; the page's text outside `#lettering` has no "%" and none of "Can't reach", "Close", "On track", "lettering"; the bell holds no lettering row; opening the summary shows the card and the note's sentence, no `.lettering-standing`, no Correct…; after `page.reload()` it is closed again.
  - `"without scripts every schedule action is a post or a page"` (`markUnscripted` admin context) — New schedule page, a pattern in two steps, one meeting, Assign page, Change from page, Remove a meeting and a student asked in place (`#attendance-meeting-remove-safe[autofocus]`), Delete schedule in place; each landing on the schedule page with its toast.
  - `"a signed-out visitor, a student and a mentor get the 404 for every schedules path"` — each of `schedules_root`, `/attendance/schedules/new`, `/attendance/schedules/<id>`, `/edit`, `/meetings/new`, `/meetings/pattern`, `/meetings/<mid>`, `/students/assign`, `/students/<uid>` answers the site's 404 page for each.
- [ ] **Step 2: Run** `cd e2e && npx playwright test specs/attendance-lettering.spec.ts --no-deps -g "lettering fixture|credits the paired|only by opening|without scripts every schedule|get the 404"` — PASS (fix the app, not the test, on a failure).
- [ ] **Step 3: Commit**
  ```
  git add e2e/specs/attendance-lettering.spec.ts
  git commit -m "test(attendance): lettering end to end: the card, the student's fold, no-JavaScript paths

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 12: The accessibility states and the sideways-scroll routes

**Files:**
- Modify: `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts`

**Interfaces:**
- Consumes: the sweep's `PageState` registry, lane `'attendance'`, session `'admin'` (the fixture admin holds `edit_attendance`, so Correct… is drawn), `plantAttendanceRecord`-style helpers, `gotoSettled`, `clickSettled`, `markUnscripted`.
- Produces: a helper `letteringSchedule(page, scheme): Promise<{ id: string; student: string; meeting: string }>` making `A11y lettering (<scheme>)` (two ended meetings, one to come; one Student `e2e-a11y-let-<scheme>` assigned, with a forgotten sign-out on one meeting day) and an `undo` deleting the schedule and the student. States (all `lane: 'attendance'`; `session: 'admin'` unless said):
  - `'the schedules list'` — `['#attendance-tab-schedules[aria-current="page"]', 'table caption', '#attendance-schedule-new-open']`.
  - `'the New schedule popup'` — `['dialog#attendance-schedule-dialog[open]', 'label[for="attendance-schedule-name"]', '#attendance-schedule-threshold', '#attendance-schedule-create']`.
  - `'a schedule page'` — `['#attendance-schedule-heading', '#attendance-at-risk table caption', '.lettering-standing', '#attendance-meetings h4', '#attendance-students table caption']`.
  - `'the pattern popup, its count shown'` — `['fieldset#attendance-pattern-days', '[id^="attendance-pattern-day-"][role="switch"]', '#attendance-pattern-count', '#attendance-pattern-add']`.
  - `'a refused pattern'` — Next with no day: `['#attendance-schedule-dialog-summary[role="alert"]', '#attendance-pattern-days']`.
  - `'one meeting's popup, an overlap refused'` — `['#attendance-meeting-start[aria-invalid="true"]', '#attendance-meeting-add']`.
  - `'the Assign students popup'` — `['#attendance-assign-list', '[id^="attendance-assign-student-"][role="switch"]', '#attendance-assign-from[aria-describedby]']`.
  - `'the Change from date popup'` — `['#attendance-assigned-from', '#attendance-assigned-save']`.
  - `'Delete schedule's question'` — `['dialog#attendance-schedule-confirm[open]', '#attendance-schedule-delete-safe', '#attendance-schedule-delete-action']` (never answered).
  - `'a record with a lettering card'` — `['.lettering-card', '.lettering-chart', '[role="region"][aria-labelledby$="-chart-heading"]', '[id$="-standing"]', '[id*="-correct-"]', '[id^="lettering-"][id$="-all"] details']`.
  - `'a student's record, Lettering requirements opened'` — `session: 'signed out'`; reach claims and signs the student in, opens `/attendance/me` and its summary: `['#lettering details[open]', '#lettering-note', '.lettering-card']`.
  - `'a schedule page without scripts'` (`scripted: false`) — `['#attendance-pattern-open', '#attendance-schedule-delete-open']`; `'the pattern page after Next, without scripts'` (`scripted: false`, `posted: true`) — `['#attendance-pattern-count', '#attendance-pattern-add']`; `'Delete schedule asked in place, without scripts'` (`scripted: false`, `posted: true`) — `['#attendance-schedule-delete-safe[autofocus]', '#attendance-schedule-delete-action']`.
- `no-sideways-scroll.spec.ts`: its setup makes a schedule with meetings and assigns its student (the one it already makes), and the route list gains `'/attendance/schedules'`, `'/attendance/schedules/new'`, `` `/attendance/schedules/${scheduleId}` ``, `` `…/meetings/pattern` ``, `` `…/meetings/new` ``, `` `…/students/assign` `` and the record already listed (now holding a card with a chart).

- [ ] **Step 1: Add the states and routes**, then run `cd e2e && npx playwright test specs/a11y-states.spec.ts -g "@setup|schedule|lettering|pattern|Assign students|Change from"` — the scans run in both schemes; fix any violation in the widget (not the registry) and re-run until PASS.
- [ ] **Step 2: Run** `npx playwright test specs/no-sideways-scroll.spec.ts --no-deps` — PASS.
- [ ] **Step 3: Commit**
  ```
  git add e2e/specs/a11y-states.spec.ts e2e/specs/no-sideways-scroll.spec.ts
  git commit -m "test(a11y): schedules and lettering states, scripted and not, in both palettes

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 13: Documentation

**Files:**
- Modify: `README.md` (the attendance section: schedules and lettering in a paragraph; "attendance is at version 2" where versions are listed), `docs/known-issues.md` (an "Attendance schedules and lettering" entry: credit is read per view, one `entries_for` per assigned student per schedule on the list and the schedule page — fine at dozens of students and about a hundred meetings, the first thing to measure if a list grows slow; a forgotten sign-out counts 0 until corrected, by design; meeting times are wall times, so a meeting across a daylight-saving change is its real length; the schedules screens do not update in place on a tick; NVDA / VoiceOver check of the chart's hidden labels before release)

- [ ] **Step 1: Write the docs.** No test.
- [ ] **Step 2: Run** `ctest --test-dir build -j8` — PASS (nothing built changes; a sanity run).
- [ ] **Step 3: Commit**
  ```
  git add README.md docs/known-issues.md
  git commit -m "docs: attendance schedules and lettering

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```
- [ ] **Step 4: Report** to the controller the suggested CLAUDE.md wording (do not edit it): a paragraph "Attendance schedules and lettering (spec `2026-12-17-attendance-lettering-design.md`) is complete: `attendance_schedule`, `attendance_meeting` and `attendance_schedule_student` (attendance v2), `attendance::schedule_db` (a friend of `attendance_db`, sharing its connection), assignments deleted by `purge_user` and `on_role_change`, the pure `lettering.hpp` (credit per meeting from `derive_day`, figures, standing in integers, so far and best rounded down and needs rounded up) and `schedule_rules.hpp` (names, overlap, `plan_pattern`, the sentences), `/attendance/schedules[/new | /<id>[/edit | /meetings/new | /meetings/pattern | /meetings/<mid> | /students/assign | /students/<uid>]]` for `view_attendance`, the Schedules tab, the coach's card on a record (`lettering_card.hpp`) and the student's `#lettering` disclosure, drawn closed on every visit"; in the database paragraph, `attendance` joins the domains "at version 2" with its migration's guards and indexes; in Shared utilities, `lettering.hpp` as the one reading of a student's standing ("a second calculation is the copy that disagrees with the card").

---

## Spec gaps (rulings)

1. **Zone unset.** The spec says "UTC when unset", but `derive_day` needs a zone and every attendance screen refuses without one (`team_clock.hpp`: "never UTC"); the schedules screens and the card show `add_no_zone` instead, so the lettering figures never disagree with the record they sit on. (For the controller to confirm with the coaches.)
2. **Rounding.** So far and best possible are rounded down and needs of what's left rounded up, and standing is decided on exact integers, so a student at 79.6% never reads "80%" and a boundary never flips on rounding.
3. **A meeting's length** is the real time between its two instants, as a visit's is, so a meeting across a daylight-saving change is one hour shorter or longer and a student there throughout still has 100%.
4. **Ended / in progress.** A meeting has ended when `end <= now` and is in progress when `start <= now < end`, the same half-open rule `derive_day` uses for its days.
5. **"Needs a sign-out"** marks a meeting only when the unpaired arrival is before the meeting's end, which is the spec's "a forgotten arrival that begins after a meeting has ended does not touch that meeting" read for every case.
6. **No meetings in a student's window** (assigned from after the last meeting) is its own standing, "No meetings", sorted last, and the card says "No meetings from <date> on." with no figures, because every figure would be a division by zero.
7. **Names** are unique ignoring ASCII case and 1–80 characters, so two schedules can never read alike in the list; the threshold is a whole percent 1–100.
8. **Limits**: 1,000 meetings per schedule and a pattern spanning at most 366 days, because a pattern is a few clicks from thousands of rows and the team's year is about a hundred meetings.
9. **The pattern is two steps with and without JavaScript** (Next shows the count, Add adds), one code path; the count is planned again under the write lock, and the toast says what was actually added and skipped.
10. **Remove a meeting and Remove a student ask first**, as every destructive control's question does, because each changes every figure shown for the schedule.
11. **Assign is all or nothing on a non-student** (naming them) and skips anyone already assigned (their from date kept), so a stale popup never half-assigns or silently moves a from date.
12. **Recent meetings** are the five latest that have started, newest first; "Show all N meetings" is a closed `ui::add_disclosure` holding every meeting in the window oldest first (the chart's order), which is the chart's full text.
13. **Correct…** appears only on meetings that have started (a correction of a future day is refused anyway), with scripts opening the record's existing `#correct-dialog` for that day, without a link to its day page.
14. **The at-risk sort among equals** is so far lowest first (no figure yet last), then name; Did not letter ranks with Can't reach and Lettered with Met.
15. **Cards on a record ignore the record's range** (a schedule has its own span), and are listed by schedule name.
16. **The schedules screens do not update in place**; they keep the 60 s tick's route check only, since the spec asks for no live view and coaches edit them alone.
17. **The running percentage** is an SVG `<path>` drawn on the server through Wt's XHTML filter (as the QR and the board's icons are), styled by roles in CSS, so the chart stays server-built and works without scripts.
18. **Student ids** come from the existing `person_name`, and a student whose role changes leaves every schedule at once (the hook), so no list ever shows a non-student.
19. **The new tab** "Schedules" sits after Team by day in the attendance frame and is drawn wherever those tabs are, because the spec links schedules "beside the coach table and Team by day".
20. **Form ids** are `attendance-schedule-*`, `attendance-meeting-*`, `attendance-pattern-*`, `attendance-assign*` (the spec's "attendance-* spelling"); the card's are `lettering-<schedule id>-*`, beside the record's own `record-*`.

## Self-review notes (for the reviewer)

- Spec coverage: schedules, threshold, meetings (Tasks 2–3, 7), patterns that only add and count first (2, 7), credit as overlap through `derive_day` with the forgotten, open and in-progress rules (1), figures and standing (1), the at-risk list (6), Delete schedule with the spec's words (3, 6), assignment with a from date and its removal on role change or account removal (3, 8), the coach's card with chart, table, Correct… and Show all (9), the student's closed fold with its note and nothing else (10), no-JavaScript paths (5–8, 11), the migration with guards and the migrator's backup (3), nothing mounted under `/attendance/schedules/` (4), axe states and sideways scroll (12). Non-goals honoured: no mail, bell, toast or My account change about standing; no edit history; no export; no excused absences; nothing for parents.
- The figures in the tests are worked by hand from the rules (the mockup's 74% / 93% are illustrative; the same inputs give 73% / 91% under Spec gaps 2).
- Not touched: `docs/attendance-terminal-protocol.md`, `tests/task_migration_fixture.hpp` (the checklists branch's), any `tasks` file.
