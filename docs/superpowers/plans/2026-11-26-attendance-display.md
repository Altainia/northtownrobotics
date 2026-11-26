# Attendance Display Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Dates in the reader's order, a 12/24-hour clock setting, "school year" and "sign-ins and sign-outs" wording, a calendar on each student's record, a chart on Team by day, sorting that keeps its place, and corrections made in a per-day popup.

**Architecture:** A pure formatter (`src/display/`) owns every date and time string; the account stores two preferences (auth migration 4); `northtown_app` resolves them with the browser's language into one `display::date_format` that `render_context` and the bell read. The record, Team by day and the correction popup are rebuilt on the existing attendance store and `derive_day`, with server-built graphs and a no-JS day page.

**Tech Stack:** C++23, Wt 4.15 (Dbo/SQLite), Catch2, Playwright + axe-core, Sass.

**Spec:** `docs/superpowers/specs/2026-11-26-attendance-display-design.md` (read it whole first; it carries the approved mockups' decisions and the exact strings).

## Global Constraints

- Build only with `cmake --build build -j8`; never a bare `-j`. Never rebuild while an e2e server runs.
- Long date, by order: `Thursday, November 19, 2026` / `Thursday 19 November 2026` / `Thursday, 2026 November 19`.
- Date without weekday: `November 19, 2026` / `19 November 2026` / `2026 November 19`.
- Bell date (no year): `Wednesday, November 25` / `Wednesday 25 November` / `Wednesday, November 25`.
- Date with time: `November 16, 2026, 9:00 pm` (the no-weekday form, `, `, the time).
- Time: `5:57 pm` / `17:57`; `12:00 am` midnight, `12:00 pm` noon; lowercase `am`/`pm`, no leading zero on the 12-hour hour.
- Signed-out visitors and unset preferences: browser order, 12-hour clock. No `Accept-Language`: month first.
- "season" never appears in text a person reads; it is "school year" ("the 2026–27 school year", "Show this school year").
- The date range rules (1 August–31 July) and everything stored about attendance are unchanged.
- Every new control that appears only after a click, toggle or setting gets an entry in `e2e/specs/a11y-states.spec.ts`; every scan runs in both palettes.
- Every new colour is a role in both palettes with its contrast pairs (CLAUDE.md's four-edit rule); `scss_no_raw_colour` must stay green.
- Text through `ui::set_plain_text` and the `ui::add_*` helpers; checkboxes through `ui::form_checkbox`; tables through `ui::add_table` (with a caption); tooltips through the icon/tooltip pattern (no `title` attribute); popups through `ui::modal_dialog`.
- Every screen works without JavaScript.
- Each new unit test is seen to fail against the code it covers before it is trusted; `touch` a restored file before rebuilding.

## Review Focus

1. A browser sending `en-GB,en;q=0.9`, `de-DE`, `ja`, `EN-us`, `*` or garbage: the order comes from the first tag, case-insensitive, and garbage is day first — not a crash or an empty string. (Task 1.)
2. A member who saves Day first/24-hour sees it at once on the screen they are on and in the bell, without signing out. (Task 2.)
3. A record or Team by day range of a single day, of a whole school year, and spanning two school years renders at 390 px wide without horizontal page scroll. (Tasks 5, 6.)
4. A correction save that is refused (grant removed meanwhile, empty set-aside reason, a time in the future) reports inside the popup and leaves the popup open with what was typed. (Task 7.)
5. A sort click with JavaScript on a table scrolled halfway keeps `window.scrollY` within 2 px and the URL updates; reloading that URL gives the same order. (Task 4.)

---

### Task 1: The date and time formatter

**Files:**
- Create: `src/display/date_format.hpp`, `src/display/date_format.cpp`
- Test: `tests/test_date_format.cpp` (register in `tests/CMakeLists.txt` like `test_password_rules`)

**Interfaces:**
- Produces (namespace `display`):
  - `enum class date_order { month_first, day_first, year_first };`
  - `enum class order_setting { browser, month_first, day_first, year_first };`
  - `std::string_view to_slug(order_setting)` → `"browser" | "month" | "day" | "year"`; `order_setting order_setting_from(std::string_view)` (unknown → `browser`).
  - `date_order date_order_for(std::string_view accept_language)` — first tag of the header, case-insensitive, table from the spec; empty/unparseable → `month_first` when the header is empty, `day_first` when it is present but unrecognised.
  - `struct date_format { date_order order{date_order::month_first}; bool clock_24h{false}; };`
  - `date_format resolve(order_setting setting, bool clock_24h, std::string_view accept_language);`
  - `std::string long_date(std::chrono::year_month_day, const date_format&);`
  - `std::string plain_date(std::chrono::year_month_day, const date_format&);` (no weekday)
  - `std::string bell_date(std::chrono::year_month_day, const date_format&);` (no year)
  - `std::string clock(std::chrono::seconds since_midnight, const date_format&);`
  - `std::string date_time(std::chrono::year_month_day, std::chrono::seconds since_midnight, const date_format&);`

- [ ] **Step 1: Write the failing tests**, one `TEST_CASE` per function, with these assertions (plus a row per table entry in `date_order_for`):

```cpp
const auto day = std::chrono::year{2026}/11/19;
CHECK(display::long_date(day, {display::date_order::month_first}) == "Thursday, November 19, 2026");
CHECK(display::long_date(day, {display::date_order::day_first}) == "Thursday 19 November 2026");
CHECK(display::long_date(day, {display::date_order::year_first}) == "Thursday, 2026 November 19");
CHECK(display::plain_date(day, {display::date_order::day_first}) == "19 November 2026");
CHECK(display::bell_date(std::chrono::year{2026}/11/25, {display::date_order::year_first}) == "Wednesday, November 25");
CHECK(display::clock(17h + 57min, {}) == "5:57 pm");
CHECK(display::clock(17h + 57min, {.clock_24h = true}) == "17:57");
CHECK(display::clock(0s, {}) == "12:00 am");
CHECK(display::clock(12h, {}) == "12:00 pm");
CHECK(display::clock(9h + 5min, {.clock_24h = true}) == "09:05");
CHECK(display::date_time(std::chrono::year{2026}/11/16, 21h, {}) == "November 16, 2026, 9:00 pm");
CHECK(display::date_order_for("en-US,en;q=0.9") == display::date_order::month_first);
CHECK(display::date_order_for("EN-gb") == display::date_order::day_first);
CHECK(display::date_order_for("ja") == display::date_order::year_first);
CHECK(display::date_order_for("") == display::date_order::month_first);
CHECK(display::date_order_for("*") == display::date_order::day_first);
CHECK(display::date_order_for(";;garbage") == display::date_order::day_first);
CHECK(display::resolve(display::order_setting::day_first, false, "en-US").order == display::date_order::day_first);
CHECK(display::resolve(display::order_setting::browser, true, "en-GB").order == display::date_order::day_first);
CHECK(display::order_setting_from("nonsense") == display::order_setting::browser);
```

- [ ] **Step 2: Run** `cmake --build build -j8 --target test_date_format && ./build/tests/test_date_format` — expect FAIL (stubs returning `{}`).
- [ ] **Step 3: Implement** in `src/display/date_format.cpp` with `std::format` (`{:%A}`, `{:%B}`) on `std::chrono::sys_days`; ASCII lowercase via `text::to_lower`. No Wt.
- [ ] **Step 4: Run** the test — expect PASS.
- [ ] **Step 5: Commit** `feat(display): one formatter for dates and times, in the reader's order`.

### Task 2: The Dates and times setting

**Files:**
- Modify: `src/auth/auth_migrations.cpp` (version 4), `src/auth/user.hpp` (two fields), `src/auth/session_data.hpp`, `src/auth/user_db.{hpp,cpp}`, `src/widgets/render_context.hpp`, `src/northtown_app.{hpp,cpp}` (the owner of `render_context`), `src/widgets/members_section.cpp`, `src/tasks/notification_badge.*` (reads the format)
- Test: `tests/test_user_db.cpp`, `tests/test_members_section.cpp`, `e2e/specs/members.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 1's `display::order_setting`, `display::date_format`, `display::resolve`.
- Produces:
  - `auth_user.clock_24h` (integer, default 0) and `auth_user.date_order` (text, default `'browser'`), version 4 `"auth_user gains date and time display preferences"`, each column guarded on `pragma_table_info`.
  - `struct auth::display_prefs { display::order_setting order{display::order_setting::browser}; bool clock_24h{false}; };` in `session_data` as `prefs`, filled by `fill_session_locked`.
  - `bool auth::user_db::set_display_prefs(long long user_id, const display_prefs&)` — a write under `write_transaction`.
  - `render_context` gains `const display::date_format& formats;` — owned by `northtown_app`, recomputed from `session.prefs` and the browser's `Accept-Language` (`environment().headerValue("Accept-Language")`, read once at session start) on sign-in, sign-out and save. Signed out: `resolve(browser, false, header)`.
  - A save calls the existing `refresh_notifications` and re-renders the current route.

- [ ] **Step 1: Failing tests:** `test_user_db` "display preferences default to browser and 12-hour, and round-trip" (set Day first + 24-hour, re-authenticate, `out.prefs` matches); "migration 4 adds the columns to a version-3 database" (build a v3 db as `test_user_db`'s existing migration tests do; after open, both columns exist and the row reads defaults). `test_members_section`: the section renders for a signed-in member with `#prefs-clock` and `#prefs-date-order` `<select>`s and their current values; not for a signed-out visitor.
- [ ] **Step 2: Run** them — expect FAIL.
- [ ] **Step 3: Implement** the migration, the record fields, `fill_session_locked`, `set_display_prefs`, the app's resolution, and the `/members` section ("Dates and times": "Clock" with "12-hour (5:57 pm)" / "24-hour (17:57)"; "Date order" with "Match my browser" / "Month first (November 19, 2026)" / "Day first (19 November 2026)" / "Year first (2026 November 19)"; a Save that announces "Saved."), built like the task notification preferences there and working without JavaScript.
- [ ] **Step 4: Run** ctest — expect PASS. Add the e2e: a member saves Day first + 24-hour and, without navigating away, the bell's attendance notice (seed a forgotten sign-out with the existing fixture helpers) reads `Wednesday 25 November`-style; with `javaScriptEnabled: false` the save works too. Add the a11y state "the Dates and times section after a save".
- [ ] **Step 5: Commit** `feat(auth): a Dates and times setting on /members`.

### Task 3: Attendance uses the formatter, and the words change

**Files:**
- Modify: `src/attendance/attendance_routes.{hpp,cpp}` (`long_day`, `short_day`, `resolve_range`'s label), `src/attendance/attendance_frame.{hpp,cpp}` (`clock_time`), `src/attendance/student_record_view.{hpp,cpp}` (`forgotten_sign_out_sentence`, the "Entries" list), `src/attendance/attendance_view.cpp`, `src/admin/terminals_view.cpp` (its times), `src/widgets/attendance_notice.hpp`, `docs/attendance-terminal-protocol.md` (only if it says "season" to a reader)
- Test: the existing attendance unit tests and `e2e/specs/attendance*.spec.ts`, updated

**Interfaces:**
- Consumes: Task 1's functions; Task 2's `render_context::formats` (the bell gets the format passed in).
- Produces: `long_day(year_month_day, const display::date_format&)`, `short_day(…, const display::date_format&)` (now `display::plain_date`), `clock_time(sys_seconds, const time_zone*, const display::date_format&)`, `forgotten_sign_out_sentence(year_month_day, const display::date_format&)` → `"You didn't sign out on Wednesday, November 25. Ask a coach to add your departure time."`; `struct labelled_entry { long long id; sys_seconds at; enum kind { signed_in, signed_out, pressed_again, set_aside } kind; bool correction; std::string added_by; std::string reason; }` and `std::vector<labelled_entry> label_entries(year_month_day, const std::vector<entry_view>&, const time_zone*, …)` in `visits.hpp` (from `counting_entries`; `added_by` joined from the correction log by `entry_id`) for Tasks 5 and 7.

- [ ] **Step 1: Update the tests first** to the new strings: range sentence `the 2026–27 school year, August 1, 2026 to July 31, 2027` (month first) and `Show this school year`; day headings in the long form; times in 12-hour; the list heading "Sign-ins and sign-outs" with lines `Signed in 5:57 pm, door terminal` / `Signed out 7:59 pm, door terminal` / `Pressed again 5:57 pm (not counted)` / `Signed out 8:25 pm, added by Coach Rivera`; field labels "Date" and "Time" with no format words. The corrections log's "When" cells use `display::date_time` (`November 16, 2026, 9:00 pm`); its "Day" cells the long form. Add `label_entries` tests: a double press within 60 s labelled `pressed_again`; a voided entry `set_aside` with its reason; a correction carrying `added_by`.
- [ ] **Step 2: Run** — expect FAIL.
- [ ] **Step 3: Implement**; afterwards `grep -rn '%A\|%B' src/attendance src/widgets/attendance_notice.hpp` finds nothing, and `grep -rni season` finds only identifiers and comments.
- [ ] **Step 4: Run** ctest and the attendance e2e specs — expect PASS.
- [ ] **Step 5: Commit** `feat(attendance): dates in the reader's order, a 12-hour clock, "school year", "sign-ins and sign-outs"`.

### Task 4: Sorting keeps its place

**Files:**
- Modify: `src/attendance/attendance_view.cpp` (the coach table and its header links), `src/attendance/attendance_routes.cpp` (`table_path` gains the fragment)
- Test: `tests/test_attendance_routes.cpp` (or the existing routes test), `e2e/specs/attendance.spec.ts`

**Interfaces:**
- Produces: the table's id `students-table`; `table_path(range, sort)` unchanged in shape, the header links' `href` = it + `#students-table`.

- [ ] **Step 1: Failing tests:** unit — a sort header link's href ends `#students-table`. e2e (JS on) — seed enough students that the table overflows, scroll so the table header is mid-screen, click "Total hours", expect `scrollY` within 2 px of before, the URL to end `/sort/hours` (or the existing slug), and the first row to be the most hours; reload the URL and see the same first row. e2e (JS off) — clicking a sort link lands with the table at the top of the viewport (`#students-table` in view).
- [ ] **Step 2: Run** — expect FAIL.
- [ ] **Step 3: Implement:** with Ajax, the header controls re-sort the rows in place and call `Wt::WApplication::instance()->setInternalPath(table_path(...), false)`; without Ajax, plain links with the fragment.
- [ ] **Step 4: Run** — expect PASS.
- [ ] **Step 5: Commit** `fix(attendance): sorting the coach table keeps the reader's place`.

### Task 5: The student record leads with a calendar

**Files:**
- Create: `src/attendance/year_calendar.{hpp,cpp}` (the model and the widget)
- Modify: `src/attendance/student_record_view.cpp`, `src/attendance/attendance_routes.{hpp,cpp}` (the `/days` form), `src/attendance/student_record_view.cpp`'s `bell_notices` (link), `resources/scss/_variables.scss`, `resources/scss/_contrast.scss` (if pairs live there), a new `resources/scss/_attendance_graphs.scss`, `tests/js/test_contrast.mjs`
- Test: `tests/test_year_calendar.cpp`, `tests/test_attendance_routes.cpp`, `e2e/specs/attendance.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `derive_days`, `sum`, Task 1's `long_date`, Task 3's `day_anchor`.
- Produces:
  - `enum class square { outside, none, under_1h, h1_2, h2_3, h3_plus, forgot, here_now, future };`
  - `struct calendar_day { year_month_day day; square state; std::string label; bool link; };`
  - `struct calendar_year { std::string name; std::vector<std::array<calendar_day, 7>> weeks; std::vector<std::pair<std::size_t, std::string>> month_starts; };`
  - `std::vector<calendar_year> build_calendar(year_month_day first, year_month_day last, const std::vector<day_record>& days, year_month_day today, const display::date_format&);` — one entry per school year the range touches.
  - Route: `record_days_path(student_id, range)` → `/attendance/student/<id>/days` (and `/attendance/me/days`); the route struct gains `bool days_open`.

- [ ] **Step 1: Failing tests:** `build_calendar` — weeks start Monday; a 0-min counted day is `under_1h`; 1 h 59 min is `h1_2`; 3 h is `h3_plus`; a forgotten sign-out is `forgot`; today with an open visit is `here_now`; a day of only set-aside entries is `none` with `link == true`; a day after `today` is `future`; days before `first` are `outside`; 1 Aug 2026–31 Aug 2027 gives two `calendar_year`s named `2026–27` and `2027–28`; labels read `Thursday, November 19, 2026: 2 h 2 min`. Routes — `/attendance/student/7/days` parses with `days_open`; the bell's link is `record_days_path(...) + "#day-2026-11-25"`. e2e — the record shows the three figures, the calendar, a closed "Show each day (N)"; following a calendar square lands on that day with the list open; at 390 px wide `document.documentElement.scrollWidth <= 390`.
- [ ] **Step 2: Run** — expect FAIL.
- [ ] **Step 3: Implement** the model, then the widget (HTML elements in a CSS grid, inside an `overflow-x: auto` box; squares in the day list are links built with the tooltip pattern; one described `role="img"` wrapper sentence `Calendar of <range>: N days attended, M with unknown hours.`), the page order from the spec, the disclosure (`<details>`; `open` when `days_open`), the totals as three figures, the corrections log collapsed, and the colour roles: `cal-none`, `cal-step-1`…`cal-step-4`, `cal-forgot-ink`, `cal-forgot-tint`, `cal-future-border`, `cal-square-border` — each in both palettes, each square meeting 3:1 against `page-bg` by fill or by `cal-square-border` (`ui` pairs), steps distinguishable by lightness.
- [ ] **Step 4: Run** ctest (contrast gate included) and the e2e — expect PASS. Add a11y states: "a student's record with Show each day open" and "the record of a student with a forgotten sign-out and an open visit today".
- [ ] **Step 5: Commit** `feat(attendance): a calendar leads each student's record`.

### Task 6: Team by day gets a chart

**Files:**
- Create: `src/attendance/day_chart.{hpp,cpp}`
- Modify: `src/attendance/attendance_view.cpp` (the by-day screen), the SCSS files and contrast list from Task 5
- Test: `tests/test_day_chart.cpp`, `e2e/specs/attendance.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Produces: `struct chart_bar { year_month_day day; int students; bool weekend; std::string label; std::string anchor; };` and `struct day_chart { std::vector<chart_bar> bars; int axis_max; std::vector<std::pair<std::size_t, std::string>> month_starts; std::string description; };` — `day_chart build_day_chart(const std::vector<std::pair<year_month_day, int>>& counts, const display::date_format&);` (`axis_max` = the largest count rounded up to a multiple of 3, at least 3).

- [ ] **Step 1: Failing tests:** days with 0 students produce no bar; `axis_max` for a max of 10 is 12, for 0 bars is 3; a Saturday bar is `weekend`; labels `Saturday, November 21, 2026: 10 students` and `…: 1 student`; description `Students at each of 50 days, August 3 to November 25, 2026. Fewest 4, most 11.` e2e — the chart renders, a bar link lands on its row with the table open (`/attendance/by-day/days#…` form, mirroring Task 5), and the page has no horizontal scroll at 390 px.
- [ ] **Step 2: Run** — expect FAIL.
- [ ] **Step 3: Implement** the model, the widget (bars as links with the tooltip pattern, gridlines, month labels, legend "weeknight practice" / "Saturday or Sunday", in its own scrolling box), the table collapsed under "Show the table (N days)", and roles `chart-bar`, `chart-bar-weekend`, `chart-grid`, `chart-axis` with their pairs.
- [ ] **Step 4: Run** — expect PASS. Add the a11y state "Team by day with the table open".
- [ ] **Step 5: Commit** `feat(attendance): a chart leads Team by day`.

### Task 7: Corrections in a per-day popup, and a day page without JavaScript

**Files:**
- Create: `src/attendance/correct_day.{hpp,cpp}` (the shared form body, used by the popup and the page)
- Modify: `src/attendance/student_record_view.cpp` (remove the inline forms; "Correct this day" and "Add a missing day"), `src/attendance/attendance_routes.{hpp,cpp}` (`/attendance/student/<id>/day/<YYYY-MM-DD>` and `/attendance/student/<id>/day`), `src/northtown_app.cpp` if routing lives there
- Test: `tests/test_correct_day.cpp` (with `Wt::Test::WTestEnvironment`), `tests/test_attendance_routes.cpp`, `e2e/specs/attendance.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 3's `label_entries`, `derive_day`, `attendance_db::add_correction` / `void_entry`, `ui::modal_dialog`, `status_region`.
- Produces: `std::string day_page_path(long long student_id, std::optional<year_month_day> day);` and `std::string preview_sentence(const day_record& before, const day_record& after, const display::date_format&, const time_zone*);` — e.g. `After saving: 5:57 pm to 8:25 pm, 2 h 28 min.`, and when `after` gains an open visit or forgotten sign-out that `before` lacked, a second sentence `This leaves the day with a sign-in that never signs out.`

- [ ] **Step 1: Failing tests:** `preview_sentence` for adding a missing sign-out, for adding a stray sign-in (the warning), and for setting aside a sign-out (`After this: signed in 5:57 pm, never signed out: unknown hours.`). Widget: the popup body lists one row per `labelled_entry` with "Set aside…" on each not-set-aside row; opening one row's reason field closes any other; an empty reason reports "Give a reason for setting this aside." inside the popup and keeps it open; the add form has a `type="time"` field labelled "Time". Routes: both day routes parse; a viewer without the grant gets the ordinary 404. e2e (JS on): open the popup on a day, set aside an entry with a reason, see the day, totals and calendar update and "Set aside." announced; add a missing sign-out and see the preview before saving. e2e (JS off): the same two actions on the day page. "Add a missing day" on a date with entries loads that day.
- [ ] **Step 2: Run** — expect FAIL.
- [ ] **Step 3: Implement.** One `correct_day` body builds both the popup content and the page; the popup uses `ui::modal_dialog` (title `Correct <long date>`, `return_focus_to` the day's button after the list is rebuilt); the preview recomputes with `derive_day` on the day's entries plus the candidate on the time field's change (Ajax only); the page has no live preview.
- [ ] **Step 4: Run** — expect PASS. Add a11y states: the popup open; a "Set aside…" row open; the add preview showing its warning; the "Add a missing day" popup; the no-JS day page.
- [ ] **Step 5: Commit** `feat(attendance): correct a day in one popup, or on its own page without JavaScript`.

### Task 8: Documentation and the whole-suite run

**Files:**
- Modify: `CLAUDE.md` (sub-project 13's paragraph: the formatter as a shared utility to reach for — add it to "Shared utilities" — and `/days`, `/day/<date>` routes), `docs/known-issues.md` (what the formatter does not cover yet: tasks, admin, mail, schedule; the locale table is ours and partial), `README.md` if it describes attendance screens

- [ ] **Step 1:** Write the docs.
- [ ] **Step 2:** Run `ctest --test-dir build` and `cd e2e && npm test`; both green (a known shared-server flake may be rerun once, and is named in the report if it was).
- [ ] **Step 3: Commit** `docs: attendance display`.
