# Attendance Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Attendance tracking. A numpad terminal posts entries to the site, which keeps the
terminal's list of numbers and names in sync. The site derives visits and hours, shows them to
coaches and to each student, lets permitted coaches correct them with a log, and puts a
forgotten-sign-out notice in the student's bell. A standalone protocol document is written for the
future Pi project.

**Architecture:**
- A new `attendance` domain in `northtown.db` stores raw entries, voids, numbers with their
  history, terminals and a numbered roster change log.
- Visits are derived per student per local day, never stored.
- The terminal talks to a Wt resource at `/attendance/terminal`.
- Screens live under `/attendance`.
- `edit_attendance` is a per-person grant added to the session on top of the role.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, `std::chrono` time zones, Catch2 + `Wt::Test`,
Playwright + axe.

**Spec:** `docs/superpowers/specs/2026-11-25-attendance-design.md`. Read it before each task;
it is the authority.

## Global Constraints

- **Branch.** Work on `feat/attendance`, made from `main` after this plan is committed.
- **Build.** Use `cmake --build build -j8`, never a bare `-j`. Never rebuild while an e2e server
  runs.
- **Never** use `pkill -f` / `pgrep -f` with a pattern that is in your own command line. Never
  touch `media/`, `northtown.db` or any Docker container. Never delete `northtown.db`.
- **Values:**
  - an attendance number is digits only, 1–8 digits;
  - the double-press window is 60 seconds;
  - an entry may be at most 5 minutes in the future;
  - at most 500 entries per request, and a body of at most 256 KB;
  - the season runs 1 August – 31 July, named like "2026–27".
- **Time zone.** `NORTHTOWN_TIMEZONE` is an IANA name. It is required for attendance, with no
  silent UTC fallback. The digest's zone is `NORTHTOWN_DIGEST_TZ`, then `NORTHTOWN_TIMEZONE`,
  then `America/Chicago`.
- **Exact copy:**
  - "Attendance" (the bell group and the page title)
  - "You didn't sign out on <weekday day month>. Ask a coach to add your departure time."
  - "forgot to sign out"
  - "unknown hours"
  - "Team by day"
  - "Add an entry"
  - "Set aside"
- **Terminal statuses:** `arrived`, `left`, `duplicate`, `refused`.
- **Refusal reasons:** `unknown_number`, `before_terminal_registered`, `in_future`, `malformed`.
- **HTTP:** `401` for a bad or revoked key, `400` for a malformed body, `503` when the time zone
  is unset.
- **Layering.** `src/tasks` never includes `src/attendance` or `src/contact`.
- **Shared helpers.** Every checkbox is a `ui::form_checkbox`. Text goes through the `ui::`
  helpers and status through `status_region`. Tables use `add_table` with a caption. Every new
  state gets an a11y-states entry, scanned in both palettes. Every claimed path prefix goes in
  `paths::claimed_prefixes`.
- **Migrations.** These go through `db::open_domain`. A new table gets a `sqlite_master` guard
  and a new column gets a `pragma_table_info` guard.
- **E2e hygiene.** Everything an e2e test creates is removed in a `finally`.
- **Mutation-check every new test.** `touch` a file after restoring it.

## Review Focus

1. **A weekend of queued entries arriving after a number was reassigned.** Each entry credits the
   student who held the number when it was typed. Task 2 and Task 4.
2. **The same batch resent after a lost reply.** Every entry comes back `duplicate`, and the
   counts are unchanged. Task 4.
3. **A day spanning the DST change.** The day boundaries and visit lengths use wall-clock local
   time correctly. Task 3.
4. **A coach without `edit_attendance` posting a correction directly**, for example from a stale
   page. It is refused at the handler, not just hidden. Task 5.
5. **A terminal whose clock reset to 1970, and one an hour fast.** Both are refused with the right
   reason, and both are listed on the terminals screen. Task 4.

---

### Task 1: Permissions groundwork

**Files:**
- Modify: `src/auth/capability.hpp`, `src/auth/role.hpp` (comment), `src/auth/user_db.{hpp,cpp}`
  (the grant storage, an auth migration, `change_role` hooks, and the session capabilities)
- Modify: `src/widgets/members_section.cpp` / `user_admin_widget.cpp` (the grant control,
  admin-only)
- Test: `tests/test_auth_role.cpp`, `tests/test_user_db.cpp`, the user-admin widget tests, and the
  e2e `members.spec.ts`

**Interfaces:**
- Produces:
  - `capability::view_attendance` and `capability::edit_attendance` (new bits).
    `capabilities_for(coach) == capabilities_for(admin)` still holds, and both include
    `view_attendance`.
  - `bool user_db::set_attendance_editor(long long actor_id, long long user_id, bool granted)`.
    It is refused unless the actor's role is `admin` and the target's role is coach or admin.
  - `bool user_db::is_attendance_editor(long long user_id)`.
  - The session's capability set includes `edit_attendance` when the account holds the grant.
  - `void user_db::add_role_change_hook(std::function<void(long long user_id, auth::role from,
    auth::role to, Wt::Dbo::Session&)>)`. It runs inside `change_role`'s transaction. A role
    change away from coach or admin clears the grant.

- [ ] **Step 1: Write the failing tests.**
  - "coach and admin capability sets stay identical, and both have view_attendance".
  - "a coach can still create an admin" (pins the ceiling rule).
  - "only an admin can grant edit_attendance, and only to a coach or admin".
  - "a granted account's session carries edit_attendance; a revoked one does not".
  - "changing a granted coach to mentor clears the grant and runs the role-change hooks".
  - "the auth migration adds the grant on an existing database". Use the guard that fits the
    storage you choose.
  - **E2e:** an admin grants a coach the permission on `/members`, and a coach sees no grant
    control.
  - **A11y state:** "members list with the attendance-editor control".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run all of `ctest`, then all of `cd e2e && npm test`.**
- [ ] **Step 5: Commit.** `feat(auth): edit_attendance, a per-person grant for coaches and admins`

### Task 2: The attendance domain, numbers and the roster log

**Files:**
- Create: `src/attendance/attendance_db.{hpp,cpp}` and `src/attendance/records.hpp` (the Dbo
  records)
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`, `src/northtown_app.cpp` (hooks),
  `src/widgets/user_admin_widget.cpp` (the number field for student rows), and CLAUDE.md (the
  migrations paragraph and the do-not-delete list)
- Test: `tests/test_attendance_db.cpp`, the user-admin widget tests, `e2e/specs/members.spec.ts`

**Interfaces:**
- Consumes: Task 1's grant and `add_role_change_hook`.
- Produces, in `attendance_db`:
  - The constructor is `attendance_db(const std::string& db_path)`, opening the `attendance`
    domain.
  - `std::optional<std::string> assign_number(long long user_id, const std::string& number)`
    returns an error sentence, or nullopt. It refuses a non-student, a malformed number, and a
    number already taken, naming the holder through an injected name lookup. It writes the
    history and a roster `upsert`.
  - `void remove_number(long long user_id)` closes the history and writes a roster `remove`.
  - `std::optional<long long> holder_at(const std::string& number, std::chrono::sys_seconds
    at)`, from the history.
  - `std::optional<std::string> number_of(long long user_id)`.
  - `roster_page roster_after(long long seq)`. `roster_page { bool full; long long through;
    std::vector<roster_change> changes; }`, with `roster_change { long long seq; kind
    (upsert|remove); std::string number; std::string name; }`. A seq of 0, or one beyond the
    latest, gives `full`, with the current list as upserts.
  - `static void purge_user(long long user_id, Wt::Dbo::Session&)` is the removal hook. It
    deletes the number, history, entries, voids, log rows and seen rows, and writes a roster
    `remove` when the user held a number.
  - `static void on_role_change(...)` removes the number when the role leaves student.
- The tables follow spec §2. The entry and void tables are created here, though used from Task 3.

- [ ] **Step 1: Write the failing tests.**
  - Number assignment:
    - "assign_number refuses a non-student, a 9-digit number, a non-digit and a taken number
      (naming the holder)";
    - "reassignment closes the old history row".
  - "holder_at returns who held a number at a time, across a reassignment" (Review Focus 1).
  - The roster log:
    - "every assignment, change and removal writes exactly one roster change, with strictly
      increasing seq";
    - "roster_after(0) and roster_after(latest+5) are full; roster_after(n) returns only the
      later changes, including removes".
  - "removing the account purges every attendance row and writes a roster remove".
  - "a role change away from student removes the number but keeps entries".
  - "the attendance domain opens fresh, and a reopen is a no-op".
  - **E2e:** a holder of `edit_attendance` assigns a number to a student on `/members`. Someone
    without it sees no number field.
  - **A11y state:** "members list with an attendance number field".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement.** Display names resolve through `auth::display_name_for`, with
  fallback to the username, so the roster holds the name the terminal shows.
- [ ] **Step 4: Run all of `ctest`, then all of `cd e2e && npm test`.**
- [ ] **Step 5: Commit.** `feat(attendance): numbers, their history, and the terminal roster log`

### Task 3: The team's time zone, and deriving visits

**Files:**
- Create: `src/attendance/team_clock.{hpp,cpp}` and `src/attendance/visits.{hpp,cpp}`
- Modify: `src/mail/config.cpp` (the digest zone fallback), `src/main.cpp` (read the setting),
  `Dockerfile` (install `tzdata` in the runtime stage; leave the `-j` alone), README's environment
  list
- Test: `tests/test_team_clock.cpp`, `tests/test_visits.cpp`, the mail config test

**Interfaces:**
- Produces:
  - `std::optional<const std::chrono::time_zone*> team_zone()`: nullopt when the setting is unset
    or unknown.
  - `std::chrono::year_month_day local_day(sys_seconds, const time_zone*)`.
  - `std::pair<sys_seconds, sys_seconds> day_bounds(year_month_day, const time_zone*)`.
  - `season_range current_season(sys_seconds now, const time_zone*)`, where `season_range { ymd
    first; ymd last; std::string name; }`.
  - In `visits.hpp`:
    - `struct entry_view { long long id; sys_seconds at; bool terminal; bool voided; };`
    - `struct visit { sys_seconds arrived; std::optional<sys_seconds> left; };`
    - `struct day_record { ymd day; std::vector<visit> visits; bool forgot_sign_out; bool open;
      std::chrono::seconds counted; };`
    - `day_record derive_day(ymd day, std::vector<entry_view> entries, sys_seconds now, const
      time_zone*)`: pure, with no database.
  - `struct totals { std::chrono::seconds hours; int days; int unknown_days; };` and
    `totals sum(const std::vector<day_record>&)`.
  - `attendance_db` gains `std::vector<entry_view> entries_for(long long user_id, sys_seconds from,
    sys_seconds to)` and `long long add_entry(...)`. The second is used by Tasks 4 and 5.

- [ ] **Step 1: Write the failing tests.**
  - `derive_day`:
    - two entries make one visit;
    - four entries make two visits;
    - three entries before midnight leave the visit `open`, with nothing counted for it;
    - three entries after midnight give `forgot_sign_out`, with nothing counted for it;
    - a second entry within 60 s is a double press and is ignored;
    - a voided middle entry re-pairs the rest;
    - a correction entry is never the "previous" entry for the double-press rule;
    - entries given out of order are sorted.
  - "a day across the spring-forward DST change in America/Chicago is 23 hours, and a visit across
    it is measured in real elapsed time" (Review Focus 3).
  - `current_season`: on 2026-11-25 the season is 2026-08-01 to 2027-07-31, named "2026–27"; on
    2026-07-31 it is "2025–26".
  - `team_zone`: unset gives nullopt, "Not/AZone" gives nullopt, "America/Chicago" gives a zone.
  - The digest zone: `NORTHTOWN_DIGEST_TZ` wins, then `NORTHTOWN_TIMEZONE`, then America/Chicago.
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement.** Build on `std::chrono::zoned_time` / `locate_zone`; the
  Ubuntu 24.04 build stage has them. Confirm the runtime stage now gets `tzdata` by reading the
  Dockerfile.
- [ ] **Step 4: Run all of `ctest`.**
- [ ] **Step 5: Commit.** `feat(attendance): the team's time zone and deriving visits`

### Task 4: The terminal endpoint, the terminals screen, and the protocol document

**Files:**
- Create: `src/attendance/terminal_resource.{hpp,cpp}`, `src/admin/terminals_view.{hpp,cpp}` (or
  `src/attendance/`), and `docs/attendance-terminal-protocol.md`
- Modify: `src/paths.hpp` (`attendance` in `claimed_prefixes`, which becomes 14 entries; update
  CLAUDE.md's count and list), `src/main.cpp` (mount the resource), and `attendance_db`
  (terminals, refusals, and recording with idempotence)
- Test: `tests/test_terminal_resource.cpp`, `tests/test_paths.cpp`,
  `e2e/specs/attendance-terminal.spec.ts`, and `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Tasks 2 and 3.
- Produces:
  - `attendance_db::register_terminal(name) -> {id, plaintext_key}`. The key is 32 random bytes,
    base64url-encoded, and only its SHA-256 hash is stored.
  - `attendance_db::revoke_terminal(id)` and `attendance_db::terminal_for_key(key) ->
    std::optional<terminal_entry>`.
  - `record_result attendance_db::record(terminal_id, client_entry_id, number, occurred_at,
    received_at)`. It resolves the student with `holder_at(number, occurred_at)` and returns
    `{status, name, reason}`. Idempotence comes from the unique index on (terminal_id,
    client_entry_id).
  - `arrived` / `left` comes from deriving the student's day after the entry is recorded: it is
    `arrived` when the entry starts a visit and `left` when it ends one. A double press counts as
    `duplicate`.
  - The request and reply JSON are exactly as in spec §4. The resource answers only `POST`.
  - The terminals screen is reached from the admin area and is admin-only by role. It lists
    terminals with their last-seen time, a register form (the key is shown once), revoke, and the
    refused entries.

- [ ] **Step 1: Write the failing tests.**
  - A bad key and a revoked key each get 401. A malformed body gets 400. An unset time zone gets
    503.
  - "the first contact gets a full roster; roster_after=n gets the later changes only".
  - "a resent batch returns duplicate for every entry and records nothing new" (Review Focus 2).
  - Refusals, each stored and listed:
    - an unknown number gives `unknown_number`;
    - 1970 gives `before_terminal_registered`;
    - now plus one hour gives `in_future` (Review Focus 5);
    - a missing uuid gives `malformed`.
  - "501 entries is a 400; 500 is accepted".
  - "an entry for a number reassigned since it was typed credits the earlier holder" (Review
    Focus 1).
  - "arrived then left for two entries; a third within 60 s is duplicate".
  - `test_paths`: `attendance` is claimed.
  - **E2e:** `attendance-terminal.spec.ts` drives the endpoint **exactly as the protocol document
    describes**. It covers registering through the screen, a check-in, a check-out and a resend,
    and cleans up in `finally`.
  - **A11y states:** "terminals screen with a freshly shown key" and "terminals screen with
    refused entries".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement**, then write `docs/attendance-terminal-protocol.md` per spec §7. It is
  written for the Pi project's builders, standalone, and needs no knowledge of this codebase. It
  includes the worked Friday–Monday outage example. Check every field and status against the
  code.
- [ ] **Step 4: Run all of `ctest`, then all of `cd e2e && npm test`.**
- [ ] **Step 5: Docs.** CLAUDE.md: `/attendance/` must reach the app through the reverse proxy,
  as a cutover blocker beside `/attachment/`; plus the `claimed_prefixes` count. Add an entry to
  `docs/known-issues.md`.
- [ ] **Step 6: Commit.** `feat(attendance): the terminal endpoint, terminals screen, and protocol
  document`

### Task 5: The attendance screens and corrections

**Files:**
- Create: `src/attendance/attendance_view.{hpp,cpp}` (the coach table and Team by day),
  `src/attendance/student_record_view.{hpp,cpp}`, and the correction functions in
  `attendance_db`
- Modify: `src/northtown_app.cpp` (route `/attendance`, `/attendance/student/<id>` and
  `/attendance/me`, ahead of page lookup; a signed-out or unauthorised visitor gets the ordinary
  404), and the member links (an "Attendance" link for students, coaches and admins)
- Test: `tests/test_attendance_view.cpp`, `tests/test_student_record_view.cpp`,
  `e2e/specs/attendance.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Tasks 1–4.
- Produces:
  - `long long attendance_db::add_correction(long long actor, long long user_id, sys_seconds at,
    std::string reason)`.
  - `bool attendance_db::void_entry(long long actor, long long entry_id, std::string reason)`.
    The reason must be non-blank.
  - Both write `attendance_correction_log`, and both re-check `edit_attendance` on a fresh actor
    read, refusing otherwise.
  - `std::vector<correction_log_entry> attendance_db::log_for(long long user_id)`.

- [ ] **Step 1: Write the failing tests.**
  - The coach table:
    - "it lists each student with entries in range: total hours, days and unknown days, sortable
      by each column through links";
    - "the default range is the current season".
  - "Team by day lists students per day and the average by weekday, Monday–Sunday".
  - "a student's record shows visits, forgot to sign out with unknown hours, and voided entries
    struck through with their reason".
  - Access to the record:
    - "a student can open their own record and gets 404 for another's";
    - "a mentor gets 404".
  - Correction controls:
    - "a coach without edit_attendance sees no correction controls";
    - "a correction POST from such a coach is refused, and nothing is written" (Review Focus 4).
  - "Add an entry outside the day is refused; Set aside without a reason is refused; both log".
  - "/attendance/me redirects to the viewer's own record".
  - **E2e:** post entries through the endpoint, then check:
    - the coach table shows the hours;
    - the student's own page shows the visit;
    - a holder of `edit_attendance` fills in a forgotten sign-out, and the hours appear.

    Clean up in `finally`.
  - **A11y states:**
    - "coach attendance table";
    - "Team by day";
    - "student record with a forgotten sign-out and a voided entry";
    - "correction controls".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement.** Times show in the team zone. With no time zone configured, each
  screen shows a sentence naming `NORTHTOWN_TIMEZONE`.
- [ ] **Step 4: Run all of `ctest`, then all of `cd e2e && npm test`.**
- [ ] **Step 5: Commit.** `feat(attendance): coach and student views, and logged corrections`

### Task 6: The forgotten-sign-out notice in the bell

**Files:**
- Create: `src/widgets/attendance_notice.hpp` (a neutral struct, as `contact_notice.hpp` is)
- Modify: `src/tasks/notification_badge.{hpp,cpp}` (a second injected group), `src/northtown_app.cpp`
  (the source), `attendance_db` (seen rows), and `student_record_view` (viewing a day marks it
  seen)
- Test: `tests/test_notification_badge.cpp`, `tests/test_attendance_db.cpp`,
  `e2e/specs/attendance.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 3's `derive_day` and Task 5's record view.
- Produces:
  - `struct attendance_notice { std::string date_iso; std::string sentence; std::string href; };`
  - `notification_badge` gains `std::function<std::vector<attendance_notice>()>
    attendance_source`, which defaults to empty.
  - `attendance_db::mark_notice_seen(user_id, ymd)` and `unseen_forgotten_days(user_id, now,
    zone)`.

- [ ] **Step 1: Write the failing tests.**
  - "a forgotten sign-out yesterday gives one Attendance notice with the exact sentence and a link
    to that day".
  - "viewing the day clears it; a correction supplying the departure clears it".
  - "an open visit today gives no notice".
  - "a coach's bell shows no Attendance group".
  - "the bell's count and spoken name include attendance notices": "Notifications: 1 attendance
    notice", or the exact wording you choose, matching the existing pattern. Include the
    combinations with task and contact counts.
  - **E2e:**
    - post an arrival dated yesterday;
    - the student's bell shows the notice;
    - opening it clears it;
    - clean up in `finally`.
  - **A11y state:** "bell with an Attendance notice".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run all of `ctest`, then all of `cd e2e && npm test`.**
- [ ] **Step 5: Docs.** CLAUDE.md gains a sub-project 13 status sentence and its spec in "Read
  before changing anything", and the README describes attendance. Keep lines to 100 columns or
  less.
- [ ] **Step 6: Commit.** `feat(attendance): a forgotten sign-out notice in the student's bell`
