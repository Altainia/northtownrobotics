# Dates and times on the rest of the site — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every remaining human-readable date and time goes through `src/display/date_format.hpp` in the reader's Dates and times setting, in the team's zone, and the task digest uses its recipient's saved setting.

**Architecture:** Screens receive `render_context::formats` (already a live reference owned by `northtown_app`) and the zone `attendance::team_zone().value_or(nullptr)`, as the task page does. A small Wt adapter header turns a stored UTC `Wt::WDateTime` into `display::` text. The two digest composers take a `display::date_format`; the task digest's source reads each recipient's saved setting.

**Tech Stack:** C++23, Wt 4.15, doctest (`tests/`), Playwright (`e2e/`).

**Spec:** `docs/superpowers/specs/2026-11-28-dates-rest-of-site-design.md`

## Global Constraints

- Machine-readable values do not change: `<time datetime>` attributes, date `<input>` values (`yyyy-MM-dd`), `task_db`'s stored strings, `team_clock`'s ISO day, `manifest_writer`'s backup names, `event_editor`'s `format_datetime` (it mirrors its input field).
- No hand-written month or weekday name, and no `%A`/`%B`/`%b`, in any screen or mail body.
- `src/display/` stays pure: no Wt, no database.
- Stored `WDateTime`s (`received_at`, `created_at`, `occurred_at`) are UTC; convert to the team zone. `content::event::starts_at` is a wall time as the editor typed it: **no** zone conversion.
- An email's default format is `display::date_format{}` (month first, 12-hour). The contact digest always uses it.
- Build with `cmake --build build -j8` (never bare `-j`).
- After restoring a file during a mutation check, `touch` it before rebuilding.

## Review Focus

1. A UTC instant late in the evening (e.g. 2026-11-20 01:30Z) must show as Nov 19 in America/Chicago on History, the inbox and the bell — tests in Tasks 2 and 3 pin it.
2. No team zone configured (`team_zone()` empty) must fall back to UTC, never crash — Task 1's adapter test.
3. An invalid `WDateTime` must render as empty text, never "1970" — Task 1's adapter test.
4. A member who changes their setting must see the bell's contact times in the new format on the next redraw without signing out — the badge holds the reference, Task 3's test.
5. A task-digest recipient who never chose a setting (order `browser`, no header) must get month first, 12-hour — Task 5's test.
6. A timeline window crossing New Year must name both years in its caption — Task 1's test.

---

### Task 1: The Wt adapter, the short weekday, and the timeline

**Files:**
- Create: `src/widgets/date_text.hpp`, `src/widgets/date_text.cpp`
- Modify: `src/display/date_format.hpp`, `src/display/date_format.cpp` (add `short_weekday_name`)
- Modify: `src/tasks/activity_feed.cpp` (`activity_time` forwards to the adapter), `src/admin/dashboard_view.cpp` (`change_time` forwards to it)
- Modify: `src/tasks/timeline_view.hpp`, `src/tasks/timeline_view.cpp`, `src/tasks/tasks_shell.cpp:233`
- Modify: `CMakeLists.txt` (new source)
- Test: `tests/test_date_format.cpp`, new `tests/test_date_text.cpp`, `tests/test_timeline_view.cpp`

**Interfaces:**
- Produces:
  - `std::string display::short_weekday_name(std::chrono::weekday day)` — "Mon"…"Sun".
  - `std::string ui::short_when(const Wt::WDateTime& at_utc, const display::date_format& f, const std::chrono::time_zone* zone)` — `display::short_date_time(at, f, zone, display::current_year(zone))`; `""` when `!at_utc.isValid()`.
  - `std::string ui::full_when(const Wt::WDateTime& at_utc, const display::date_format& f, const std::chrono::time_zone* zone)` — `display::date_time` of the zone-local day and time; `""` when invalid. `zone == nullptr` is UTC in both.
  - `timeline_view(task_db& db, Wt::WDate window_start, int window_days, const display::date_format& formats)`.

- [ ] **Step 1: Write the failing tests**

`test_date_format.cpp`: `TEST_CASE("short_weekday_name is three letters")` — `Monday` → `"Mon"`, `Sunday` → `"Sun"`.

`test_date_text.cpp`:
- `"short_when converts to the zone"`: `WDateTime(WDate(2026,11,20), WTime(1,30))`, `date_format{}`, `locate_zone("America/Chicago")` → contains `"Nov 19"` and `"7:30 pm"`.
- `"short_when day first, 24 hour"`: same instant, `{date_order::day_first, true}` → contains `"19 Nov"` and `"19:30"`.
- `"short_when with no zone is UTC"`: zone `nullptr` → contains `"Nov 20"` and `"1:30 am"`.
- `"an invalid time is empty"`: `short_when(Wt::WDateTime{}, …) == ""`, same for `full_when`.
- `"full_when names the whole date"`: Chicago instant above → `"November 19, 2026, 7:30 pm"`.

`test_timeline_view.cpp` (existing WTestEnvironment pattern), constructed with `{date_order::day_first, false}`:
- window 2026-11-30, 14 days → caption `"Timeline, 30 November to 13 December 2026"`; first day header `"Mon 30"`.
- window 2026-12-28, 14 days → caption contains `"2026"` and `"2027"`.

- [ ] **Step 2: Run, expect failure**

Run: `cmake --build build -j8 && ctest --test-dir build -R 'date_format|date_text|timeline' --output-on-failure`
Expected: build failure (`short_weekday_name`, `ui::short_when`, the new constructor undefined).

- [ ] **Step 3: Implement**

`short_weekday_name` beside `weekday_name`. `date_text.cpp`: `sys_seconds{seconds{at.toTime_t()}}` (as `dashboard_view.cpp:82` does), and for `full_when` the zone's `local_days`/time-of-day split into `year_month_day` and `seconds`. `activity_time` keeps its signature and calls through (its `this_year` argument stays). `dashboard_view`'s `change_time` becomes a call to `ui::short_when`. Timeline caption: `"Timeline, " + display::date_range(first, last, m_formats)`; header: `display::short_weekday_name(wd) + " " + std::to_string(day)`. `tasks_shell.cpp:233` passes `ctx.formats`.

- [ ] **Step 4: Run, expect pass**

Same command. Expected: all pass. Then delete the `date_range` call, rebuild, confirm the caption test fails; restore, `touch`, rebuild.

- [ ] **Step 5: Commit** — `feat(display): ui::short_when, short weekdays, and the timeline in the reader's format`

---

### Task 2: Admin screens — History, the inbox, attachment review, the worklists

**Files:**
- Modify: `src/admin/history_view.cpp:344`, `src/admin/inbox_view.cpp:121,230`, `src/admin/attachment_review.cpp:419`
- Modify: `src/admin/media_worklist.hpp:163`, `src/admin/media_worklist.cpp:262-270`, its callers `src/admin/dashboard_view.cpp:674`, `src/admin/media_review.cpp:245`
- Test: `tests/test_history_view.cpp`, `tests/test_inbox_view.cpp`, `tests/test_attachment_review.cpp`, `tests/test_media_worklist.cpp`

**Interfaces:**
- Consumes: `ui::short_when`, `ui::full_when` (Task 1).
- Produces: `std::string admin::format_modified(std::filesystem::file_time_type modified, const display::date_format& f, const std::chrono::time_zone* zone)` — `"date unknown"` for the epoch value, unchanged; otherwise `display::short_date_time` (no " UTC" suffix).

Each screen reads `ctx.formats` and `attendance::team_zone().value_or(nullptr)`.

| Site | Call |
|---|---|
| History "When" | `short_when` |
| Inbox list "Received" | `short_when` |
| Inbox detail "Received" | `full_when` |
| Attachment caption's last part | `short_when` |
| `format_modified` | `short_date_time` |

- [ ] **Step 1: Write the failing tests**

In each test, build the `render_context` with `formats = {date_order::day_first, true}` and seed a row at `2026-11-20 01:30` UTC; set the team zone to `America/Chicago` with `attendance::set_team_zone_name` and restore it after.
- History: `.revision-when` text contains `"19 Nov"` and `"19:30"`, and does not contain `"2026-11-20"`.
- Inbox list: the Received cell contains `"19 Nov"`; detail `#inbox-received`'s cell is `"19 November 2026, 19:30"`.
- Attachment review: the figcaption ends with `"19 Nov, 19:30"` (same year as `current_year`; seed a current-year date or assert by `contains`).
- `format_modified`: a `file_time_type` at that instant → contains `"19 Nov"`, does not end with `"UTC"`; default value → `"date unknown"`.

- [ ] **Step 2: Run, expect failure**

Run: `cmake --build build -j8 && ctest --test-dir build -R 'history_view|inbox_view|attachment_review|media_worklist' --output-on-failure`
Expected: assertions fail on the old `yyyy-MM-dd HH:mm` text.

- [ ] **Step 3: Implement** the table above. `dashboard_view` and `media_review` pass the formats and zone they already hold (or `ctx.formats` / `team_zone()`).

- [ ] **Step 4: Run, expect pass.** Mutation check one site (revert History's line, confirm its test fails, restore, `touch`).

- [ ] **Step 5: Commit** — `feat(admin): History, the inbox, attachment review and worklists in the reader's format and zone`

---

### Task 3: The bell's contact messages and the notifications page

**Files:**
- Modify: `src/tasks/notification_badge.hpp:77-81`, `src/tasks/notification_badge.cpp:262`, `src/northtown_app.cpp:536`
- Modify: `src/tasks/notifications_view.hpp:57`, `src/tasks/notifications_view.cpp:220`, `src/tasks/tasks_shell.cpp:248`
- Test: `tests/test_notification_badge.cpp`, `tests/test_notifications_view.cpp`

**Interfaces:**
- Consumes: `ui::short_when` (Task 1).
- Produces:
  - `notification_badge(task_db&, long long viewer_id, auth::user_db&, const display::date_format& formats, contact_source contacts = {}, attendance_source attendance = {})` — holds the reference; `northtown_app` passes `m_formats`.
  - `notifications_view(task_db&, long long viewer_id, auth::user_db&, const display::date_format& formats, std::function<void()> on_read = {})`; `tasks_shell` passes `ctx.formats`.

Zone: `attendance::team_zone().value_or(nullptr)` at render time.

- [ ] **Step 1: Write the failing tests**
- Badge: a contact notice at `2026-11-20 01:30` UTC, Chicago zone, a `display::date_format` variable `f = {day_first, true}` passed in → `.notification-contact-time` contains `"19 Nov"`, `"19:30"`. Then set `f = {month_first, false}`, call `refresh()` → contains `"Nov 19"`, `"7:30 pm"` (Review Focus 4). The `datetime` attribute is still `"2026-11-20T01:30:00Z"`.
- Notifications page: an entry with that `occurred_at`, day first 24-hour → `.notification-detail` ends with `"19 Nov, 19:30"`.

- [ ] **Step 2: Run, expect failure** — `ctest --test-dir build -R 'notification' --output-on-failure` after the build; expect a compile failure on the new parameter.

- [ ] **Step 3: Implement.** Update every other construction of either widget the build turns up (tests included).

- [ ] **Step 4: Run, expect pass**, plus `cd e2e && npx playwright test tasks.spec.ts -g 'contact'` — `tasks.spec.ts:2965` reads `.notification-contact-time`; update its expectation if it pins the old format.

- [ ] **Step 5: Commit** — `feat(tasks): the bell's contact times and the notifications page in the reader's format and zone`

---

### Task 4: The public schedule

**Files:**
- Modify: `src/widgets/schedule_section.hpp`, `src/widgets/schedule_section.cpp:29`, `src/widgets/section_renderers.cpp:205`
- Test: `tests/test_schedule_section.cpp`

**Interfaces:**
- Produces: `make_schedule_section(const section_entry&, content_db&, const display::date_format& formats)` (keep the existing first two parameter types as they are today); `section_renderers` passes `ctx.formats`.

- [ ] **Step 1: Write the failing test** — an event at wall time `2026-12-05 18:00`, formats `{day_first, false}` → `.event-date` text `"Saturday 5 December 2026"`; `datetime` attribute `"2026-12-05"`. A second at `2026-12-05 23:30` still shows 5 December (no zone shift).
- [ ] **Step 2: Run, expect failure** — `ctest --test-dir build -R schedule --output-on-failure`.
- [ ] **Step 3: Implement** — `display::long_date` of `{year{d.year()}, month{d.month()}, day{d.day()}}` from `starts_at.date()`; no zone.
- [ ] **Step 4: Run, expect pass.**
- [ ] **Step 5: Commit** — `feat(schedule): event dates in the reader's order`

---

### Task 5: The mail digests

**Files:**
- Modify: `src/auth/user_db.hpp`, `src/auth/user_db.cpp` (public read of the setting)
- Modify: `src/mail/task_digest.hpp:53-58,98`, `src/mail/task_digest.cpp:40`, `src/tasks/digest_source.cpp:154`, `src/mail/mail_service.cpp:298`
- Modify: `src/mail/contact_digest.hpp:35`, `src/mail/contact_digest.cpp:54`, `src/mail/mail_service.cpp:190`
- Test: `tests/test_task_digest.cpp`, `tests/test_task_digest_source.cpp`, `tests/test_contact_digest.cpp`, `tests/test_auth_db*.cpp` (whichever covers `set_display_prefs`)

**Interfaces:**
- Produces:
  - `auth::display_prefs user_db::display_prefs_of(long long user_id)` — the saved setting, or `display_prefs{}` for a missing user; through the existing `display_prefs_locked` in its own transaction.
  - `mail::task_digest_recipient` gains `display::date_format formats{};`
  - `compose_task_digest(items, to, site_url, display_zone, const display::date_format& formats)` — each item's time is `display::clock` of its zone-local time of day.
  - `compose_contact_digest(since, to, site_url, display_zone, const display::date_format& formats = {})` — each item is `display::short_date_time` in the zone; `mail_service` passes nothing (the default).
- `digest_source` fills `r.formats = display::resolve(prefs.order, prefs.clock_24h, "")` — an empty header resolves `browser` to month first.

- [ ] **Step 1: Write the failing tests**
- `user_db`: after `set_display_prefs(id, {day_first, true})`, `display_prefs_of(id)` equals it; `display_prefs_of(999999)` is `display_prefs{}`.
- `compose_task_digest`: an item at `2026-11-20 01:30` UTC, zone `"America/Chicago"`, `{day_first, true}` → body line starts with `"19:30  "`; with `date_format{}` → `"7:30 pm  "`.
- `digest_recipients`: a member with `{year_first, true}` saved → `r.formats == {year_first, true}`; a member who never saved → `{month_first, false}` (Review Focus 5).
- `compose_contact_digest`: default formats, same instant → line `"  - <name>, Nov 19, 7:30 pm"` (assert by contains when the year differs from now).

- [ ] **Step 2: Run, expect failure** — `ctest --test-dir build -R 'digest|auth' --output-on-failure` after the build.
- [ ] **Step 3: Implement.** `mail_service.cpp:298` passes `r.formats`. Convert with `std::chrono::locate_zone(display_zone)` (catch `std::runtime_error` → UTC, as `to_local` already behaves — read it and match).
- [ ] **Step 4: Run, expect pass.** Run `ctest --test-dir build -R mail` too (`test_mail_service.cpp` fakes build recipients).
- [ ] **Step 5: Commit** — `feat(mail): digests in the reader's format; the task digest uses its recipient's setting`

---

### Task 6: Docs and the full suite

**Files:**
- Modify: `docs/future-work.md` (delete the "Dates and times on the rest of the site" entry), `CLAUDE.md` (the `date_format.hpp` paragraph: replace "the mail digests, the public schedule, the timeline, notifications and the other admin screens still print their own" with the new list of users, and name `ui::short_when` / `full_when` in `widgets/date_text.hpp` as the adapter for a stored `WDateTime`).

- [ ] **Step 1:** Edit both files.
- [ ] **Step 2:** `grep -rn 'toString("' src | grep -v 'datetime\|yyyy-MM-dd"\|yyyy-MM-ddT'` — expected: only `event_editor.cpp`'s `format_datetime` and `task_db.cpp`'s stored strings remain.
- [ ] **Step 3:** `cmake --build build -j8 && ctest --test-dir build` — all pass.
- [ ] **Step 4:** `cd e2e && npm test` — all pass in both projects, including the a11y sweeps and `no-sideways-scroll.spec.ts` (a longer "19 November 2026, 7:30 pm" in the inbox detail must not overflow at 390px).
- [ ] **Step 5: Commit** — `docs: dates and times reach the rest of the site`
