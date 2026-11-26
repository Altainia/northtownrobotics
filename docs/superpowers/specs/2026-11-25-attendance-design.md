# Attendance — design

Sub-project 13. This is the unbuilt half of sub-project 4 (team ops). It was deferred until the
badge device's real limits were known, and the partner has now described them. Everything below
is the partner's decision unless it is marked "my call".

## Intent

The team letters students in Robotics on a minimum number of hours, with the coach keeping some
discretion. Attendance also shows how consistent someone is, for future captain and leadership
picks, and which days of the week see fewer students.

A Raspberry Pi with a numpad (the **terminal**) sits by the door. A student types the number
assigned to them, once on arriving and again on leaving. The terminal's own software is a
separate, later project. This one defines the exchange the terminal must speak, and builds
everything on the site side of it.

District policy says no student stays past midnight. So a visit with no departure by midnight is
a **forgotten sign-out**: the arrival time is known, but the length of the visit is not.

## Goals

1. **Recording.** The terminal sends an entry: a number plus the time it was typed. The site
   records it against the student account that holds that number.
2. **Offline use.** The terminal answers students instantly from its own list of numbers and
   names. It queues entries while the site can't be reached and sends them later, **with no age
   limit** (a weekend outage must lose nothing).
3. **Keeping the terminal's list current.** Each reply to the terminal carries every change to
   that list since the terminal's last known change.
4. **Visits.** For each student and day, the site shows arrival and departure times, or a
   forgotten sign-out with unknown hours. A student can come and go more than once a day.
5. **Coach view.**
   - For a chosen date range (default: the current season): each student's total hours, days
     attended, and days with unknown hours.
   - Each student's day-by-day record.
   - A team view of students per day.
6. **Student view.** Each student sees their own record and totals, and nobody else's.
7. **Corrections.** Holders of a new per-person permission can add a missing entry or set one
   aside with a reason. Every correction is logged. Nothing the terminal sent is ever edited or
   deleted.
8. **Forgotten sign-out notice.** It goes in the student's bell, and clears when the student
   opens it or when the day is fixed.
9. **A standalone terminal protocol document** for the future Pi project. It is written for that
   project's builders and describes everything their side must do.

## Non-goals

- The terminal's hardware, operating system or software.
- A safety headcount or "who's in right now" view.
- Reports or exports for the school.
- Attendance for mentors or parents. Only student accounts get numbers.
- Deciding who letters. The site shows the numbers, and a coach decides.

## Anti-goals

- **A lost entry.** No outage, lost reply, duplicate send or late delivery may drop an entry or
  count one twice.
- **An edited history.** No correction may change or erase what the terminal recorded.
  Corrections sit on top of it, and the log shows who made them and why.
- **One student's attendance visible to another student.**
- **A stale list on the terminal that welcomes a removed number.** Removals reach the terminal
  like any other change.
- **Guessing a visit's length.** A forgotten sign-out adds no hours until a correction supplies a
  departure. It is never estimated.

## Approaches (chosen by the partner)

- **Storage: raw entries, with visits derived.** The site stores every entry as it arrived, plus
  corrections. Visits, hours and forgotten sign-outs are derived whenever they're shown.
  - Rejected: storing visits and updating them as entries arrive. Every late entry and every
    correction would rewrite stored visits, leaving two sources of truth.
- **The terminal's endpoint is a Wt resource in this app** (`/attendance/terminal`), like
  `attachment_resource`.
  - Rejected: a separate small service, which means a second deployment and a second database
    client for one endpoint.
- **Syncing the terminal's list: a numbered change log.** Every change to the list gets the next
  sequence number. The terminal names the last one it applied, and the site sends everything
  after it.
  - Rejected: the partner's first sketch of "mark as sent". A reply lost on the way back would
    lose those changes for good.
  - Rejected: comparing whole snapshots. That resends the full list every time and blurs the
    difference between a removal and a gap.

## Design

### 1. Who can do what

- **Seeing attendance.**
  - Coaches and admins see everyone's.
  - A student sees only their own.
  - Mentors and parents see none.
- **The new capability `edit_attendance`** is a **per-person grant**, not part of a role. It is
  stored on the account, independent of role, and added to the session's capability set when
  held.
  - With it, a person can make corrections and assign or change attendance numbers.
  - Only an admin can grant or remove it, on `/members`.
  - **It can only be granted to a coach or an admin** (*my call, from the builder check*). The
    partner described it as given to "some coaches". Coaches and admins already see attendance and
    manage accounts, so the grant adds editing and nothing else.
    - Changing an account's role to anything else removes the grant.
  - **Admins do not hold it implicitly** (*my call, from the builder check*). An admin grants it
    to themselves like anyone else.
    - The reason: `create_user` and `change_role` refuse to hand out a capability the actor lacks.
      Adding anything to `capabilities_for(admin)` that coach lacks would stop coaches creating or
      promoting admins.
    - So `capabilities_for` stays identical for coach and admin. The grant is added to the session
      on top of the role, and is not counted in the role ceiling those checks use.
- **Terminals.** Registering a terminal and revoking its key is admin-only. This is checked
  against the actor's role (`role::admin`), not a capability, for the same reason.
- **The capability set gains `view_attendance`** (coach, admin) and `edit_attendance`. A
  student's access to their own record is a rule about the record's owner, not a capability.

### 2. Data (a new `attendance` domain in `northtown.db`)

It is opened through `db::open_domain` like the other domains. Fresh tables come from
`createTables()`. Every later change is a migration.

- **`attendance_number`**: `user_id` (unique), `number` (unique, digits only, 1–8 digits; *my
  call*) and `assigned_at`.
  - Only accounts with the student role can hold one.
  - **When an account is removed** (*my call*), all of its attendance data goes: number, entries,
    voids, correction log rows and seen-notice rows. It is done through a `user_db` removal hook,
    as with contact read marks.
    - Removing an account is the takedown. These are minors' records, and every other domain purges
      a removed person's rows. "Nothing the terminal sent is ever deleted" applies while the
      account exists.
  - **When the role changes away from student**, only the number goes; the entries are kept.
    - `change_role` gains a hook list beside `add_removal_hook`.
    - The coach table lists anyone with entries in the range, by their current name, so a
      graduate who became a mentor still shows for past seasons.
- **`attendance_number_history`** (*my call, from the builder check*): `number`, `user_id`,
  `from`, `until` (null while current).
  - An entry is credited to whoever held the number **at `occurred_at`**, not whoever holds it now.
    A weekend of queued entries followed by a reassignment must not credit one student's visits to
    another.
  - An entry for a number that nobody held at that time is refused as `unknown_number`.
- **`attendance_entry`**: `id`, `user_id`, `occurred_at` (UTC, the time typed), `received_at`
  (UTC), `terminal_id`, `client_entry_id`, `source` (`terminal` / `correction`).
  - `client_entry_id` is the terminal's own unique id for the entry, a UUID. There is a unique
    index on (`terminal_id`, `client_entry_id`), so a resent entry is recorded once.
  - **The double-press rule** (*my call*): a terminal entry within 60 seconds of the same
    student's previous counting terminal entry is ignored as a double press.
    - It is **derived when the day is built, never stored** (*from the builder check*). A stored
      flag would go stale when a late entry lands between two others, or the earlier entry is set
      aside.
    - Voided entries and correction entries don't count as "previous".
- **`attendance_void`**: `entry_id`, `voided_by`, `voided_at`, `reason` (required). It sets an
  entry aside without deleting it.
- **`attendance_correction_log`**: every correction, recording who, when, what (entry added or
  voided), which day, and the reason. The admin history screen does not show it, because
  attendance is per-person data; it shows on the student's record for those who can edit.
- **`attendance_terminal`**: `id`, `name`, `key_hash` (SHA-256 of the key; the plaintext is shown
  once, at registration), `registered_at`, `revoked_at`, and `last_seen_at`.
- **`attendance_roster_change`**: `seq` (strictly increasing), `kind` (`upsert` / `remove`),
  `number`, `name`, `at`.
  - A row is written whenever the terminal's list changes:
    - a number is assigned, changed or removed;
    - a numbered student's display name or username changes. Nothing can rename an account today,
    so this is a rule for whoever adds renaming, enforced by putting the roster write inside any
    future `user_db` rename function. No rename feature is built here;
    - a numbered account is removed or loses the student role.
  - The writes go through a hook on `user_db` and the number functions. *My call:* the log is
    never pruned, at a team's scale.
- **`attendance_refused`**: entries the site would not record, kept so an admin can see them. It
  holds the raw number, `occurred_at`, terminal, reason and received time.

**Names sent to the terminal:** the account's display name if it has one, otherwise its username.

### 3. Deriving visits

- **Days.** A day is a calendar date in the **team's time zone**, set by a new
  `NORTHTOWN_TIMEZONE` setting (an IANA name, e.g. `America/Chicago`). It is required when
  attendance is used.
  - **The digest's zone** (*my call, from the builder check*): `NORTHTOWN_DIGEST_TZ` still wins if
    set, then `NORTHTOWN_TIMEZONE`, then its existing `America/Chicago` default. Existing
    deployments keep their behaviour, and a site that sets only `NORTHTOWN_TIMEZONE` gets one zone
    everywhere.
  - **The server image must install `tzdata`.** Today it doesn't, which also means the digest's
    time-zone handling already runs without zone data in Docker. This fixes both.
  - If the setting is missing or unknown, the attendance screens and the terminal endpoint refuse
    with a sentence naming the setting. They never fall back silently to UTC.
- **Building one student's day.** Take their entries for that day that are not voided, in
  `occurred_at` order, and drop double presses (§2). Pair them up: first with second, third with fourth, and
  so on, each pair being a visit (arrival, departure).
  - An unpaired last entry is a **forgotten sign-out** if that day's midnight has passed, and an
    **open visit** (still in the building) otherwise.
- **Hours** are the sum of paired visit lengths. A forgotten sign-out adds none, and shows as
  "unknown hours".
- **Days attended** counts the days with at least one entry that counts. A day with only a
  forgotten sign-out still counts.
- **The season** (*my call*) runs 1 August to 31 July, named "2026–27". Its start is set in one
  constant, and the screens take any date range.
- **Late entries** simply join their day, and the day is derived again. Nothing stored changes.

### 4. The terminal endpoint (`/attendance/terminal`)

- **Routing.** It is added to `paths::claimed_prefixes` as `attendance`. It must reach the app
  through Caddy's `reverse_proxy` and never be file-served; it is a cutover blocker like
  `/attachment/`. The Caddyfile's catch-all `reverse_proxy` already covers it, and no file-serving
  block may be added.
- **Request.** `POST` with JSON, and `Authorization: Bearer <terminal key>`.

  ```json
  { "roster_after": 57,
    "entries": [ { "id": "<uuid>", "number": "1234", "at": "2026-11-21T22:14:03Z" } ] }
  ```

  `entries` may be empty; the terminal still checks in to fetch changes.
- **Reply.** `200` with JSON:

  ```json
  { "results": [ { "id": "<uuid>", "status": "arrived" | "left" | "duplicate" | "refused",
                   "name": "Sam", "reason": "unknown_number" } ],
    "roster": { "full": false, "through": 63,
                "changes": [ { "seq": 58, "kind": "upsert", "number": "1234", "name": "Sam" },
                             { "seq": 59, "kind": "remove", "number": "88" } ] } }
  ```

  - `roster_after` omitted or 0 → `full: true`, and `changes` is the whole current list as
    upserts.
  - `roster_after` greater than the latest seq → `full: true`. This lets a terminal recover from
    a reset database.
  - `arrived` / `left` is the site's derivation, for the terminal to log. The terminal has already
    greeted the student from its own list.
- **Refusals** are per entry. They are stored in `attendance_refused` and do not fail the batch:
  - `unknown_number`;
  - `before_terminal_registered`;
  - `in_future`, meaning more than 5 minutes ahead of the server clock (*my call*);
  - `malformed`.
- **Errors.**
  - A bad or revoked key gets `401` with no body detail.
  - A malformed body gets `400`.
  - The time zone not being configured gets `503`.
  - The terminal retries everything but a `401` and a per-entry refusal.
- **Limits** (*my call*): at most 500 entries per request, and a body of at most 256 KB, so a
  long outage drains in a few requests. The terminal sends its oldest entries first.
- **Idempotent.** A resent entry gets `duplicate` and is not counted twice.
- **Updates `last_seen_at`**, shown on the terminals screen.

### 5. Screens

- **`/attendance`**, for a coach or admin:
  - A date-range picker, defaulting to the current season.
  - A table of students: name, total hours, days attended and days with unknown hours, sortable.
  - Each name links to that student's record.
  - A "Team by day" tab: each day in range and how many students came. A second table gives the
    average by weekday, Monday to Sunday, which shows the quiet days.
- **`/attendance/student/<id>`**, for a coach, an admin, or that student only:
  - Each day: its visits (arrival – departure and length), forgotten sign-outs, and any voided
    entries struck through with their reason.
  - Totals for the range.
  - For a holder of `edit_attendance`, two controls per day. "Add an entry" takes a time, which
    must fall within that day, and an optional reason. "Set aside" on any entry needs a reason.
  - The correction log for this student.
- **`/attendance/me`** redirects to the viewer's own record. It is linked from the member links
  for student accounts.
- **`/attendance/terminals`**, admin-only:
  - Register a terminal by name, after which its key is shown once.
  - Revoke a terminal.
  - Each terminal's last seen time.
  - The refused-entries list, newest first.
- **Numbers.** These are assigned on `/members`, beside each student account, by a holder of
  `edit_attendance`.
  - A number already taken is refused, naming the holder.
  - Changing or removing a number writes a roster change.
- **Times** show in the team's time zone throughout.

All of this goes through the `ui::` helpers, `status_region`, `ui::form_checkbox` (never a bare
`WCheckBox`), `add_table` with captions, and both palettes.

### 6. Forgotten sign-out notice

- **What it is.** A new group in the bell, **"Attendance"**, shown only to the student concerned.
  It holds one notice per forgotten sign-out day that is still unresolved and not yet seen: "You
  didn't sign out on <weekday day month>. Ask a coach to add your departure time."
  - Each links to `/attendance/me`, anchored to that day.
- **It is derived, not stored.** A notice exists while the day has a forgotten sign-out and no
  `attendance_notice_seen` row for (student, date).
- **It clears** when the student opens it or views that day on their record, which writes the
  seen row. It also clears when a correction resolves the day.
- **Wiring.** It is fed to `notification_badge` through a second injected source, alongside the
  contact group's. The contact group's type is specific, so this is a new group type, not a
  reuse. `src/tasks` must not include `src/attendance`. Students already hold `use_task_board`, so
  they already have the bell.

### 7. The terminal protocol document

`docs/attendance-terminal-protocol.md` is written for the future Pi project. It must stand on its
own, without this spec or the codebase. It covers:

- **Registration.** Who gets the key, how, and how a terminal stores it.
- **The endpoint, request and reply**, with every field and status, including the examples above.
- **The terminal's local list.** How to apply `full` and `changes`, how to store `through`, and how
  removals work.
- **What the terminal shows a student**, for a known number, an unknown number, and offline. The
  terminal decides "Welcome" or "Goodbye" from its own record of that student's entries today, in
  the team's local time.
- **The offline queue.** Each entry is stored with a UUID and the time typed. The queue is sent
  oldest first, in batches of at most 500, and an entry is removed only after a reply covering it
  (any status, including `refused`).
- **Retries.** Backoff on network failure and on 5xx. A `401` stops sending and shows a "terminal
  key rejected" state.
- **The clock.** Keep it synchronised (NTP). The site refuses times more than 5 minutes ahead,
  and times before the terminal was registered.
- **The midnight rule** and what "forgot to sign out" means for students.
- **A worked example**: an outage from Friday to Monday, from first entry to final reply.

The document is part of this sub-project's deliverable. It is reviewed against the implemented
endpoint, and an e2e or unit test drives the endpoint exactly as the document says.

### Accessibility and tests

- **a11y states**, each scanned in both palettes:
  - the coach table;
  - Team by day;
  - a student record with a forgotten sign-out and a voided entry;
  - the correction controls;
  - the terminals screen with a freshly shown key;
  - the bell with an Attendance notice.
- **Unit tests:**
  - **Derivation:** pairing; several visits in a day; a forgotten sign-out after midnight versus
    an open visit before it; a double press; a voided entry; a late entry joining an old day; and
    time-zone day boundaries across a DST change.
  - **Endpoint:** a bad key; a revoked key; idempotent resend; each refusal reason; the batch
    limit; the full roster on first contact, after a reset, and after a removal.
  - **Roster log:** every trigger writes exactly one change.
  - **Permissions:** a student can't see another student's record; a coach without
    `edit_attendance` sees no correction controls and is refused at the handler; only admins grant
    it.
  - **The notice:** it appears, clears on view, and clears when the day is corrected.
  - **Migrations:** the new domain on an existing database.
- **E2e tests:**
  - A test drives the endpoint with a registered key, following the protocol document.
  - Check in and out, then confirm the visit appears on the student's page and in the coach
    table.
  - A forgotten sign-out shows in the student's bell.
  - A correction clears it.

## Left to the builder

- Element ids and exact layout. Sorting is server-side through links, so it works without
  JavaScript.
- Whether derivation caches per request. It must not cache across requests until profiling says
  it should.
- How `edit_attendance` is stored on the account: a column on the user record through an `auth`
  migration, or a small grants table. Either way, the session's capability set includes it.
