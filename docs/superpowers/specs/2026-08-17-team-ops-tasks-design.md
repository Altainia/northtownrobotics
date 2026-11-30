# Team Ops: Task Tracking — Design

**Date:** 2026-08-17
**Status:** Approved. Part B amended 2026-08-18 — see **Part B amendment**.
**Sub-project:** 4 of 4 (task tracking half)

## Context

Sub-project 1 recreated the public site. Sub-project 2 added accounts, roles and
capabilities. Sub-project 3 made the team self-sufficient over the site's content. None of
them gave a student anything to do once signed in: `/members` renders an account panel and
nothing else, and every capability defined so far belongs to a coach or an admin.

This sub-project is the first feature students use. It is a kanban board and a build-season
timeline, ported from the `altinf` project's `src/org/` module.

### Sub-project 4 is two subsystems; this spec covers one

The original design (`2026-07-30-public-site-recreation-design.md`) describes sub-project 4
as attendance logging driven by a physical badge-in device *and* kanban/timeline task
tracking. Those share almost nothing — one needs an API-token credential type and a hardware
contract, the other is in-app UI over a local database. They are separated here.

**Attendance is deferred and unspecced.** It stays deferred until the badge device's real
constraints are known; designing an HTTP contract against imagined hardware is how you get a
contract the hardware cannot satisfy. Sub-project 2's deferral of API tokens
(`2026-08-01-accounts-and-roles-design.md`) stands unchanged and now has no claimant.

### What the earlier specs parked here

- **Content behind the members gate.** Sub-project 2 named "attendance and task tracking" as
  sub-project 4's. The task-tracking half is delivered here.
- **The `coach`/`admin` divergence.** `role.hpp` predicts sub-project 4 as where the two
  roles stop being capability-identical. It predicts that for *attendance administration*,
  which is deferred — so they remain identical after this sub-project too. See **Authority**.

### What this sub-project is not

- **Attendance, badge-in, or any HTTP API.** Above.
- **Outbound email.** Nothing on this site sends mail; sub-project 2 deferred it
  indefinitely. Notifications are in-app only.
- **Multi-tenancy or teams.** altinf scopes everything to an `org_id` and a `team_id`.
  Northtown is one team with one board. See **The board is not partitioned**.
- **Editorial content.** Tasks are operational data. `--export-content` does not learn about
  them, and `content/*.json` gains nothing.

## Goals

- A working kanban board and build-season timeline for a single team, reachable by every
  student and mentor with an account.
- WCAG 2.0 AA conformance held to the same standard as every prior sub-project: axe-core with
  zero exclusions, plus keyboard behaviour that axe cannot see and Playwright must assert.
- No custom JavaScript. Every screen is a server-rendered Wt widget. The drag-and-drop
  enhancement remains wanted, but is deferred out of Part B; see **Part B amendment**.
- Configurable member authority, so a coach can tighten the board mid-season without a
  rebuild.
- An audit trail sufficient to answer "who moved this to done, and when".
- No write silently discards another. A contended edit or move is refused and explained, never
  merged behind someone's back.

## The A/B split

Sub-project 3 split into Part A and Part B and that held up, because Part B was genuinely
droppable. The same test is applied here.

**Part A — the board works.** Schema and `task_db`; the capability and toggle model with its
settings screen, task-type CRUD and settings audit; the board with its move menu; the task
editor; per-field task history; the timeline.

**Part B — the collaboration layer.** Task comments; watching and in-app notifications;
task attachments. Drag-and-drop is deferred out of Part B rather than built in it, and Part B
additionally closes two Part A write-path defects. Both changes are set out under **Part B
amendment**, which supersedes this paragraph wherever the two disagree.

Part A run alone is a board a team can use for a season. Every Part B item can be cut without
Part A ceasing to work — that is the property that makes the split real rather than
cosmetic.

## Authority

altinf uses two capability systems: a site-wide `permission`, and a separate `team_cap`
derived from whether you are a team member or a team lead, with per-team settings toggles
subtracting from member capabilities. With one board and no team table, the middle layer has
nothing to key on and collapses.

Three layers become two.

### Two new capabilities

`auth::capability` gains two bits:

| Capability | Held by |
|---|---|
| `use_task_board` | `student`, `mentor`, `coach`, `admin` |
| `manage_tasks` | `coach`, `admin` |

`parent` holds neither, and gets the site's 404 at `/tasks`.

This remains a one-line edit to `capabilities_for()` per role, which is what `capability.hpp`
promises: "adding a capability in sub-project 3 or 4 means editing `capabilities_for()` and
nothing else."

`use_task_board` covers seeing the board and acting on cards subject to the toggles.
`manage_tasks` covers creating, editing, deleting and archiving tasks, editing task types,
and changing the settings. A holder of `manage_tasks` is never governed by the toggles.

### `coach` and `admin` are still identical

`role.hpp` says the two roles "stay distinct because they describe different jobs [...] and
because sub-project 4 is the likely place they diverge — attendance administration is a
coach's concern, deployment and site configuration an admin's."

Attendance is deferred, so the predicted divergence does not happen here. Both roles receive
both new capabilities. The distinction remains descriptive, not enforced, and no test asserts
otherwise. This is recorded rather than glossed, for the same reason sub-project 3 recorded
it: a reader who finds the prediction in `role.hpp` and then finds identical sets in the code
should find the explanation here rather than assume an oversight.

### Five toggles, one row

`team_settings_record` ports verbatim minus `org_id` and `team_id`:

- `allow_member_move_columns`
- `allow_self_assign_unassigned`
- `allow_self_assign_assigned`
- `allow_abandon`
- `allow_member_edit_details`

One row, enforced single by construction. Changes append to `task_settings_event`, keyed by
actor id and never by name — matching `auth_event` and `revision_entry`, so a removed account
leaves a legible history without leaving a person's name in the database.

### `tasks::permissions`

One pure function, `permissions_for(capability_set, settings)`, answering may-move,
may-self-assign, may-reassign, may-edit-details and may-archive. Toggles only ever subtract,
and only from someone lacking `manage_tasks`.

It is a pure function so that the authority rules can be pinned by a table-driven unit test
across every capability set times every toggle combination. The alternative — `if(settings.
allow_…)` scattered through four widgets — is a rule you audit by reading rather than one you
assert.

**Permissions are re-derived at write time, never trusted from render time.** A board
rendered before a coach tightened the toggles must not be able to act under the old rules.
This is the same discipline `user_db::create_user` documents for actor authority, applied to
the settings.

## Design

### The board is not partitioned

altinf gives every task a `team_id` inside an `org_id`. Northtown has one FRC program and no
currently active FTC team, so there is one board. Both columns are dropped, along with
`team_record`, `team_member_record`, and the entire per-team settings mechanism that existed
to let different teams have different rules.

Sub-team ("mechanical", "programming", "outreach") is expressed as a **task type**, which
already exists in the model, already has a colour, and already filters.

### Routing and the tasks shell

`paths.hpp` gains `tasks_path = "/tasks"` and `tasks_prefix = "/tasks/"`, and a ninth entry
in `claimed_prefixes`. That is the whole reservation: `reserved_slugs()` derives the seed-time
check from that list, so `seed_loader.cpp` starts refusing a page slugged `tasks` with no
further edit. This is exactly the property `paths.hpp` was refactored to have after the list
drifted out of sync twice.

`northtown_app::try_tasks_path` mirrors `try_admin_path`:

- Someone without `use_task_board` gets the site's **404** — not a 403, not a sign-in prompt.
  Both of those disclose that the surface exists.
- It returns `true` rather than falling through, so a page slugged `tasks` can never answer
  instead.

Four routes:

| Path | Screen | Gate |
|---|---|---|
| `/tasks` | Board | `use_task_board` |
| `/tasks/timeline` | Timeline | `use_task_board` |
| `/tasks/settings` | Toggles, task types, audit | `manage_tasks` |
| `/tasks/<id>` | Task editor | `use_task_board` |

Named screens resolve before the numeric id. There is no ambiguity — ids are numeric and
screen names are not — and a non-numeric unknown segment becomes the site's 404.

`tasks_shell` mirrors `admin_shell` and carries the sub-nav, filtering Settings on capability
the way `admin_routes.hpp`'s `implemented` flag filters unbuilt screens. A nav link to
something that 404s is worse than no link.

### Module layout

    src/tasks/
      task.hpp                  Dbo records and entry structs
      task_db.{hpp,cpp}         the only class touching the tasks tables
      permissions.{hpp,cpp}     permissions_for(), the pure authority function
      tasks_routes.hpp          screen enum and paths, mirroring admin_routes.hpp
      tasks_shell.{hpp,cpp}
      board_view.{hpp,cpp}
      timeline_view.{hpp,cpp}
      task_editor.{hpp,cpp}
      settings_view.{hpp,cpp}

Part B adds, per **Part B amendment**:

      mentions.{hpp,cpp}            the pure @display-name parser
      comment_thread.{hpp,cpp}      the thread, its form, and the "Mentioned:" line
      notifications_view.{hpp,cpp}  /tasks/notifications
      notification_badge.{hpp,cpp}  the header disclosure
      attachment_resource.{hpp,cpp} /attachment/, mirroring media_resource
      task_db_collab.cpp            Part B's tables, on task_db's own session

`mentions` is split out for the same reason `permissions` was: a pure function over a roster
and a body can be pinned by a table-driven test across every ambiguous case, where a parser
living inside the comment widget could only be tested through it.

**`task_db_collab.cpp` is a second translation unit, not a second class.** `task_db.cpp` is
already the largest file in `src/tasks/` and Part B's seven tables would roughly double it, so
the file splits — but the class does not. A separate `collab_db` would mean a **second
`Wt::Dbo::Session`, and therefore a second connection to the one SQLite file**, which is
precisely the deadlock `task_db::purge_assignments_for_user` documents at length: a second
connection cannot promote its SHARED lock to RESERVED while the first holds one, and SQLite
refuses immediately rather than waiting out the busy timeout. Splitting the file keeps every
tasks write on one connection, which is the invariant that hazard note exists to protect.

### Data model

Fourteen tables in a new `tasks` migrator domain, with its own row in `schema_version` so it
versions independently of `auth`, `content` and `media`.

**Part A (seven):** `task`, `task_type`, `task_assignee`, `task_event`, `task_field_change`,
`task_settings`, `task_settings_event`.

**Part B (seven):** `task_comment`, `task_comment_event`, `task_read_mark`, `task_attachment`,
`task_watch`, `task_mention`, `task_user_prefs`. The last three are additions this spec did
not originally carry — **Part B amendment** says what each is for and why deriving the same
information without them does not work.

Four deliberate departures from altinf's records:

**`assigned_to` is dropped.** `kanban_task_record` carries both a denormalised `assigned_to`
string and a `task_assignee` join table — two sources for one fact, and an invitation for
them to disagree. Only the join table ports.

**Timestamps are `Wt::WDateTime`.** altinf stores `occurred_at` as `std::string`. Every dated
column in this project — `user_record::created_at`, `revision_entry`, `auth_event_entry` — is
a `WDateTime`. Consistency with the host wins over fidelity to the source.

**Type colour is never the only signal.** altinf's card sets `borderLeftColor` from the task
type and never renders the type's *name*, which makes colour the sole carrier of meaning — a
WCAG 1.4.1 failure, and one axe cannot detect, because axe has no way to know the colour means
something. Cards here render the type name as text and treat the colour as decorative
reinforcement.

The compiled-CSS contrast gate does not apply to these colours: they are borders, not text.
The moment a type colour is used *behind* text, it does.

**A removed account loses its assignments but keeps its history.** `remove_user` deletes the
user row, its sessions and its claim tokens in one transaction, while `auth_event` and
`revision_entry` survive holding ids only. Tasks split on the same seam:

- `task_assignee` rows are **purged**. An assignment is current state, and current state must
  not point at someone who is gone.
- `task_event.actor_id` **survives** and renders as "a removed member".

This requires editing `remove_user` — a sub-project 2 function — to purge in the same
transaction. That is a cross-sub-project change and is named as one here rather than
smuggled in during implementation.

### Correctness commitments

Three, each one a lesson this repository has already paid for.

**Mutation by identity, never by index.** The board is a snapshot, and a second coach's open
tab makes any rendered position stale. This is exactly what `f73591a` fixed in `people_editor`
and what `5ff4958` and `d780feb` then had to finish. Every move and edit takes a task id.

**`sort_order` is advisory, ties broken by id.** The target column is renumbered inside the
transaction that performs the move, so two simultaneous moves into one column cannot produce
an order that depends on read timing.

**Actor authority is re-read from the database at write time.** Never taken from the caller's
`session_data`. `user_db::create_user` documents the reason in full: a Wt session derives its
capability set once at construction and never refreshes it, so a demoted or deleted coach's
open tab still believes it may act.

### Transactions

Read-then-write guards take `BEGIN IMMEDIATE` through `db::immediate_sqlite3`, as
`change_role` and `remove_user` do. The move operation is one such guard: it reads the target
column's ordering, then writes.

### The board

Four columns — `todo`, `in_progress`, `review`, `done`. Each is a `<section>` with an `h2`
naming it and its count; cards are `<li>` in a `<ul>`.

Columns stack on narrow screens through CSS alone. altinf renders a JS segmented-tab control
to show one column at a time on mobile; that is JavaScript solving a problem a media query
already solves.

Each card carries the title as a **real link** to `/tasks/<id>` — working with JS off and
middle-clickable, where altinf's click-handler `<div>` is neither — plus the type name as
text, assignees, and dates.

**Moving is a Move button that opens a menu of target-column buttons.** The disclosure
pattern: always present at every viewport, Escape closes and returns focus. Two tab stops per
card.

Deliberately *not* a select-on-change. Changing a control's value must not by itself move the
card (WCAG 3.2.2 On Input).

Two requirements altinf never had to meet:

- **A `WAria` live region** announcing "*Chassis mount* moved to In progress". Without it a
  move is silent to a screen-reader user.
- **Explicit focus restoration after re-render.** Wt rebuilds the board on every move; unless
  the widget puts focus back on the moved card's Move button *in its new column*, a keyboard
  user is thrown to the top of the document on every single move. This is the most likely bug
  in the sub-project, and axe will not catch it.

### Descriptions are CommonMark

Rendered by the existing `content::markdown_to_html` and handed to `Wt::TextFormat::XHTML`.

This gives links — to a GrabCAD model, a Drive document, a photo — with no new code and no
new attack surface. `markdown_to_html` runs cmark **without** `CMARK_OPT_UNSAFE`, which is
what actually suppresses raw inline HTML and dangerous link schemes on cmark 0.30.2, so a
`javascript:` href is already dead.

**That safety property is now load-bearing for untrusted input.** Until now
`markdown_to_html` has only ever rendered editorial copy written by holders of
`administer_site`. Pointing member input at it changes what the function is protecting
against. It therefore gains a regression test asserting that raw HTML and dangerous schemes
stay suppressed, so that a future change adding `CMARK_OPT_UNSAFE` for some editorial
convenience fails loudly rather than silently opening an XSS path in a field students type
into.

Links are rendered without `target="_blank"`, so they open in the same tab and `noopener` is
moot.

### Images, and why external ones do not work

The site sends `default-src 'self'; img-src 'self' data:`. An `![…](https://…)` pointing at
an external host is **blocked by the browser**, silently, rendering as a broken image.

Making external images work would mean widening `img-src` site-wide, weakening the policy on
every page including the admin CMS in order to serve one field. That is not done.

Same-origin images already work: `/asset/<id>` satisfies `img-src 'self'`, so anything in the
media library inlines today with no changes.

For everything else, Part A's answer is a link, and Part B's answer is attachments.

### Task attachments (Part B)

A `task_attachment` table; files stored under `media/tasks/`, outside git like all of
`media/`; served from `/attachment/` — a tenth `claimed_prefixes` entry, reserving that slug
at seed time the same way `/asset/` does — through a resource carrying `media_resource`'s
hardened `default-src 'none'; style-src 'unsafe-inline'; sandbox` CSP and
`X-Content-Type-Options: nosniff`.

The prefix is `/attachment/` and not `/attachments/` or `/files/` for the reason
`paths.hpp` records at length about `/asset/`: it must not collide with any of the 19 real
indexed URLs from the live site, because Wt's httpd claims a mounted resource's prefix before
the request reaches the application, making a page at that path silently unreachable.

- Images have every camera detail stripped, reusing `upload_guard`. A student photographing a
  part in the shop is uploading the school's GPS coordinates; this is the same reason the
  existing upload path strips metadata.
- Alt text is **optional** here, deliberately unlike the manifest's gate — see **Attachment
  alt text is optional** under **Part B amendment** for the rule and the reasoning.
- Non-image types are served `Content-Disposition: attachment`, so a `.step` file downloads
  rather than attempting to render.
- Orphan cleanup and takedown follow the media subsystem's existing story.

### The timeline

A real `<table>`, not an SVG. `<caption>` naming the window, `<th scope="row">` for task
titles, `scope="col"` for dates, bars positioned by CSS custom properties on the cell.

Screen readers get a genuine data table, sighted users get the timeline, axe passes with no
special pleading, and nothing needs JavaScript. altinf draws an SVG with no `role`, no
`<title>` and no `<desc>`, plus an HTML agenda list it renders only on mobile — two
representations of the same data, one of them inaccessible and one of them usually hidden.

Range controls (previous, today, next, window size) are ordinary buttons and a select,
resolved server-side.

One behavioural change from altinf: it silently omits tasks missing dates, so its timeline
quietly disagrees with its board about how much work exists. Here that is a counted note —
"3 tasks have no dates and are not shown."

### Settings

`/tasks/settings`, gated on `manage_tasks` at both the nav and the route:

- The five toggles as checkboxes, with a save button.
- **Task type CRUD** — name and colour. Seeded with a small default set on the first `tasks`
  migration and editable thereafter.
- The settings change log.

### Accessibility

The gate is unchanged from every prior sub-project: axe-core with zero exclusions, WCAG 2.0
AA, plus the compiled-CSS contrast gate in `ctest`.

Three things here are outside what axe can check, and are therefore Playwright's job:

1. Keyboard operability of the move menu, and focus restoration after the board re-renders.
2. The live-region announcement of a completed move.
3. Task type conveyed as text and not by colour alone (WCAG 1.4.1).

### Concurrency: optimistic, not last-write-wins

**A write that silently discards someone else's is the one failure mode this design refuses
to ship.** It is rare on a team this size, and that is exactly what makes it dangerous: nobody
is watching for it, so the loser of the race finds out days later or never.

Every write to a task is therefore conditional on the version the writer was looking at.

**The mechanism already exists.** `Wt::Dbo::dbo_traits<C>::versionField()` defaults to
`"version"`, so every table `createTables()` builds in this project already carries a version
column, and `Wt::Dbo::ptr<C>::version()` exposes it. No new column, no hand-rolled counter.
Nothing in `src/` catches `Wt::Dbo::StaleObjectException` today; this sub-project is the first
that needs to.

Dbo's built-in versioning guards a `ptr` held across a session's object lifetime. That is not
our situation: the editor loads a task in one request and saves it in another, with a fresh
read in between, so the check has to be explicit.

- The editor carries the loaded `version()` through the form round-trip.
- `task_db::update_task(id, fields, expected_version, actor_id)` runs inside a `BEGIN
  IMMEDIATE` transaction: read the row, compare its version to `expected_version`, refuse if
  they differ, otherwise `modify()` — which bumps the version itself. Read-compare-write is
  atomic because the transaction holds the write lock from the start.
- It returns `std::expected<…, task_error>` with a `stale` code, matching `user_db`'s
  established `std::expected` + error-enum style rather than inventing a second convention.

**Moves are version-checked too**, on the same reasoning: a move's entire content is which
column the card is in, so a stale board silently reverting someone else's move loses exactly
as much as a clobbered description does. The cost is one refused move on a genuinely contended
card — versions only differ for cards that actually changed, so a board left open all evening
refuses nothing except where a refusal is the correct answer.

Recovery differs by surface, because the stakes differ:

- **Editor conflict:** refuse the save, keep everything the person typed, and show which
  fields changed and when beneath the form. They choose: overwrite deliberately, or reload and
  reapply. Nothing they wrote is discarded on their behalf.
- **Move conflict:** refuse, re-render the board, and announce the *actual* current state
  through the live region — "Chassis mount is now in Done." A move carries nothing that needs
  preserving, so showing the truth and letting them retry is the whole recovery.

### Error handling

- **The `sort_order` renumber** happens inside the move's transaction, so the resulting order
  never depends on read timing.
- **Settings tightened while a member's board is open.** Their move is refused server-side,
  because permissions are re-derived at write time.
- **A member removed while their assignment is open.** The assignment is already purged; the
  editor renders the task without it rather than failing.

## Part B amendment (2026-08-18)

Part A is merged. This section was written before Part B's plan, because the original spec
gave comments and notifications one line each — enough to agree they belonged in Part B, not
enough to plan from. Where it disagrees with anything above, this section wins.

### Drag-and-drop is deferred out of Part B, and stays wanted

The original milestone 13 leaves this sub-project's scope. It is **not** abandoned: dragging a
card is the interaction people expect from a kanban board, and the door stays open.

What it does not get is a slot in Part B. Nothing else in Part B depends on it, so it is the
one item here that can move without disturbing anything else — and it is also the only one
that would put JavaScript into a sub-project whose first Goal is that every screen is
server-rendered. Wt's native `setDraggable`/`dropEvent` is the intended vehicle when it does
land, precisely because it is Wt's own JS rather than ours.

Two conditions travel with it, and hold whenever it is built:

- **The move menu stays canonical.** Drag-and-drop is an enhancement layered over a control
  that already works, never a replacement for it. A pointer-only path to moving a card would
  be unreachable by keyboard, which is the shape the Decisions table rejected from the start.
- **The live region and focus restoration must survive it.** Part A's hardest-won behaviour is
  that a move announces itself and puts focus back on the moved card's Move button in its new
  column. A drop that bypasses that path silently regresses the one thing axe cannot see.

Built since: see `2026-11-30-board-drag-design.md`.

Recorded here so that whoever picks it up inherits the constraints rather than rediscovering
them.

### Watching is explicit, and unwatch is a stored negative

Relevance is a `task_watch` row, not a set derived from assignments and comment authorship.
Derivation was the first design considered and it fails on one requirement: a member must be
able to stop hearing about a task without resigning from it. There is nothing to write down
in a derived model, so an unwatch has nowhere to live.

`task_watch` is keyed `(user_id, task_id)` and carries **`is_watching` as a boolean column,
not merely by row presence**. That distinction is load-bearing:

| State | Row | Meaning |
|---|---|---|
| Never engaged | absent | Auto-watch rules may create one |
| Watching | present, `true` | Notified |
| Explicitly unwatched | present, `false` | **Not** re-watched by ordinary activity |

If an unwatch simply deleted the row, the next auto-watch trigger would silently re-subscribe
the person who just opted out, and they would have no way to make it stop short of asking a
coach. Storing the negative is what makes the opt-out survive.

**Sticky, with one deliberate exception.** A stored `false` survives assignment, editing and
other people's comments. It is overwritten back to `true` by exactly two acts: the member
commenting on the task themselves, and someone **mentioning** them. Both are deliberate
re-engagement — a mention that could not reach an unwatched member would be a control that
silently does nothing, which is the failure mode the "Mentioned:" line below exists to
prevent.

**Auto-watch is per-member configurable.** `task_user_prefs` is keyed by `user_id` and
carries `watch_on_assign` and `watch_on_create`, **both defaulting to true**, materialised on
first write like `task_settings`. Being assigned to a task or creating one starts a watch only
if the corresponding flag is set. Un-assignment never auto-unwatches: caring how a task lands
outlives being the person doing it.

### Notifications are derived, never materialised

There is no notification table. Unread activity for member *U* is:

    rows of task_event and task_comment
      on tasks where task_watch(U, task).is_watching
      whose occurred_at > task_read_mark(U, task).last_read_at
      excluding rows where actor_id = U

`task_read_mark` is the watermark, keyed `(user_id, task_id)`; a missing row means everything
is unread. Marking one task read upserts its row; "mark all as read" upserts a row per
watched task carrying unread activity.

Two properties follow, and both are the reason for choosing derivation:

- **No fan-out write.** Editing a task watched by thirty people writes one `task_event`, not
  thirty notification rows, inside a transaction already holding the write lock.
- **The feed cannot drift from the history it reports.** A materialised notification is a
  second copy of a fact `task_event` already holds, and two copies of one fact is the
  departure this spec already refused once, when it dropped altinf's denormalised
  `assigned_to` in favour of the join table alone.

**Mentions need no special case in that query.** A mention writes its watch row inside the
comment's own transaction — creating one, or flipping a stored `false` back to `true` — so by
the time the query runs, the mentioned member is a watcher like any other. The sticky-unwatch
exception above is what makes this true rather than a coincidence.

### Comments are a separate concurrency axis from tasks

**Posting a comment does not touch `task_record` and does not bump its version.** Stated
explicitly because the alternative is a defect that would be found the hard way: if comments
dirtied the task row, every comment would invalidate every open editor, and members would
have saves refused as `stale` over work they did nothing to. The whole point of the version
guard is that it fires only on genuine contention; making it fire on conversation would train
people to click through the conflict panel, which is worse than not having it.

Comment *edits* are version-checked against the comment's own Dbo version, with the same
`stale` refusal and the same "keep what they typed" recovery the task editor uses. The rule is
unchanged — no write silently discards another — it simply applies per row.

- **Who may edit.** The author, or a holder of `manage_tasks`.
- **Deletion is soft.** `task_comment.is_deleted` is set and the body cleared; the row stays
  so a thread that refers to it still reads coherently, and so the audit is not a record of
  something that no longer exists.
- **`task_comment_event`** records posted, edited and deleted, keyed by `actor_id` and never
  by name, carrying `old_body`/`new_body` — because "who changed what they said" is the
  question an edit audit exists to answer.

### Mentions parse `@display name`, and say who they reached

The roster is `auth::user_db::list_users_with_capability(actor_id, use_task_board)`, which
already returns id and display name only and is already gated on the actor. Nothing here
widens it, so `52a7dc0`'s decision to withhold usernames from board users stands: **the
mention syntax deliberately does not use usernames**, because a `@username` affordance would
require handing every student the site's complete login-name roster.

Resolution runs at write time, inside the comment's transaction:

- **Longest match wins**, case-insensitively, against display names at each `@`.
- **A display name shared by two accounts mentions both.** Picking one silently would be a
  coin flip that reaches the wrong person.
- **Self-mentions are dropped** before any row is written.
- **Resolved ids are stored in `task_mention`**, so a later rename does not rewrite history
  and the notification query never re-parses text.
- **Parsing reads the raw body**, so an `@name` inside a code fence still mentions. A false
  positive costs one unwanted notification; a missed mention costs the thing mentions exist
  for.
- **A parent account can never be mentioned**, having no `use_task_board` and so never
  appearing in the roster.

**Every posted comment renders a "Mentioned: …" line** beneath it, built from the stored ids
and resolved to *current* display names at render time — "a removed member" for departed
accounts, exactly as `history_view` does. This is not decoration. It is the only feedback that
a mention resolved at all: `@Alice Ngyuen` matches nobody, writes no row, and would otherwise
fail in complete silence, leaving the author believing they had asked someone a question. The
line is what makes text-parsed mentions acceptable rather than a guess with no receipt.

Two hazards are recorded rather than defended against, both bounded by the fact that display
names are set by a `manage_users` holder and not self-chosen:

- A display name that is a superstring of another ("Alex Smithers" over "Alex Smith") wins
  longest-match wherever both would apply.
- A display name containing an `@` or leading punctuation may match in places its owner did
  not intend.

### Attachments: images sniffed, everything else allow-listed

Amends **Task attachments (Part B)** above, which left "non-image types" undefined.

- **Images** are sniffed by magic bytes and stripped of metadata through the existing
  `upload_guard`. Alt text is optional — see the next subsection, which amends that
  section's requirement.
- **Non-images** are accepted only against a **named extension allow-list** — `.step`,
  `.stl`, `.f3d`, `.pdf`, `.csv`, `.txt` — within the same 8 MB cap. Anything else is refused
  with the rule named, the way `upload_guard`'s existing refusals are.
- Every non-image is served `Content-Disposition: attachment` under the hardened
  `default-src 'none'; sandbox` CSP and `X-Content-Type-Options: nosniff`, so nothing renders
  in-browser regardless of what it claims to be.

The allow-list is the difference between hosting files a shop needs and hosting arbitrary
attacker-chosen bytes at a URL reachable by every board member. It is expected to grow; it is
a list precisely so that growing it is a deliberate edit rather than an absence of one.

### Attachment alt text is optional

The attachments section above required alt text, "matching the manifest's accessibility gate".
That requirement is lifted for task attachments only. The manifest's gate is unchanged: an
asset published to the **public** site with empty alt text is still refused at startup.

The line between them is the audience. A manifest image goes to the open web, where the
audience is unknown and includes people the team will never meet. A task attachment is a
working photograph behind the members gate, uploaded mid-build by someone photographing the
part in front of them, and the information in it is usually genuinely visual. Requiring a
written description of every shop photo is a toll on the upload path that would mostly be paid
in empty-string-shaped evasions, which buys nothing.

**This does not put an unlabelled image on a page, and it must not.** An `<img>` with no `alt`
attribute at all is a direct `image-alt` failure under axe-core, and this project's gate runs
axe with zero exclusions — so "no alt text" cannot mean "no attribute". The rendering rule:

- An attached image renders inside a `<figure>`, with its **display filename as a visible
  `<figcaption>`** — which sighted and non-sighted readers both get, and which is information
  the thread should show anyway.
- When the uploader supplies alt text, it becomes the `alt` attribute.
- When they do not, the image renders **`alt=""`**. That is the correct, explicit marker for
  an image whose adjacent visible text already names it, not a loophole: it prevents a screen
  reader announcing the filename twice, and axe accepts it because it is a deliberate
  statement rather than an omission.

The consequence is stated plainly rather than glossed: a member who cannot see the photograph
gets the filename, the uploader and the date, and not the contents. That is an accepted
tradeoff for internal working files, made knowingly. It is **not** a precedent for the public
site, and a future change that reads this as "alt text is optional in this project" would be
reading it wrong.

### Surfaces

- **`/tasks/notifications`** — a fourth screen in `tasks_screens`, gated on `use_task_board`
  like the board, carrying the full list, per-task mark-read and mark-all-as-read.
- **A header badge on every page, for signed-in board members.** `site_shell` gains **no**
  session and no tasks knowledge: it accepts an already-built widget, and `northtown_app`
  decides from the session whether to construct one. A public page therefore renders exactly
  what it renders today. The dropdown is a server-rendered disclosure — `aria-expanded`,
  Escape closes, focus returns — the same pattern as the board's move menu, not a Wt popup.
- **Per-member preferences** become a section of the `/members` account panel, gated on
  `use_task_board`. There is no generic settings page in this project and this amendment does
  not invent one: the account panel is already where per-account state lives.
- **Watch/unwatch, comments and attachments** live on the task editor.

### Two Part A defects close first

Both are recorded in `docs/known-issues.md` under "The task board", both were explicitly
deferred to Part B, and both sit in the write path everything above builds on — so they are
closed before any new surface is added to it, not after.

- **The assignment purge bypasses the version guard.** `purge_assignments_on` deletes
  `task_assignee` rows without touching `task_record`, so an editor open across a removal
  still holds a matching version and its next save re-inserts an orphaned assignment for a
  deleted account. The purge must bump each affected task's version and write a `task_event`,
  inside the transaction that removes the account.
- **A no-op save still bumps the version.** `update_task` calls `modify()` unconditionally, so
  saving an unchanged form advances the version and refuses someone else's next save with a
  conflict panel that has nothing to list. The fix is at the source: compute the change set
  first and write nothing at all — no `modify()`, no version bump, no event — when nothing
  differs.

### One correction to the record

`docs/known-issues.md` states that a task description's external images load because "the
only CSP in this codebase is that one, scoped to `/asset/`". **That is wrong**, and the
paragraph is corrected as part of this part's documentation. The `Caddyfile` carries a
site-wide `header` block with `default-src 'self'; img-src 'self' data:; style-src 'self'
'unsafe-inline'; script-src 'self' 'unsafe-inline'`, so **Images, and why external ones do not
work** above is accurate for production as written and needs no change.

What is true, and is what the corrected paragraph should say, is that this block shares the
`/asset/img/*` block's caveat: the `Caddyfile` is an unwired stub that no test in this project
ever starts, so its `script-src 'self' 'unsafe-inline'` line — which Wt's inline bootstrap
depends on — has never been executed anywhere. Mirroring the policy app-side, as
`media_resource` already mirrors the `/asset/` one, would close that gap and give the e2e
suite its first coverage of the production policy. It is deliberately **not** done here: it
is a site-wide response-header change with its own failure mode, unrelated to task tracking,
and it belongs to its own branch rather than smuggled into this one.

### What Part B still does not deliver

- **Attendance**, unchanged and unspecced.
- **Outbound email**, unchanged. Every notification here is in-app, which is why the header
  badge matters: it is the only place a member finds out.
- **An archiving UI.** `set_archived` and `permissions::archive_tasks` remain data-layer-only,
  as Part A left them, and the axe fixtures still contain no archived task because there is
  still no way to make one.
- **Drag-and-drop**, deferred above with its conditions attached, and still wanted.

## Testing

`CLAUDE.md` records that several rounds of this project shipped tests that passed against
broken code. Every test here is mutation-checked: delete the code it covers, confirm it fails,
and **`touch` the source before rebuilding** — restoring a file with an older mtime makes
`make` skip the rebuild, which produces false "KILLED" and false "survived" readings alike.

Unit tests use `Wt::Test::WTestEnvironment` where a widget needs an application context, as
`tests/test_staff_section.cpp` does.

Specific targets:

- **`permissions_for()` table-driven** across capability sets times all five toggles.
- **Move by identity with a deliberately stale index** — the `f73591a` bug class, pinned
  rather than re-learned.
- **Actor authority re-read at write time**: a coach demoted mid-session whose open tab still
  attempts to act.
- **`remove_user` purges `task_assignee` and leaves `task_event`.** Both halves asserted;
  either alone passes for the wrong reason.
- **`markdown_to_html` suppresses raw HTML and dangerous schemes** — the regression test that
  keeps the description field safe.
- **A stale save is refused, and a fresh one succeeds.** Both halves: a test that only asserts
  the refusal passes just as well against an implementation that refuses *everything*, which
  is the exact class of false-passing test `CLAUDE.md` warns this project has shipped before.
- **A stale move is refused and the board reports the true current column** — not merely that
  the move failed.
- **The refused save preserves what the person typed.** The whole point of refusing rather
  than clobbering is that nothing is lost; a conflict path that drops the user's input on the
  floor has reimplemented the bug at a different address.
- **`version` actually increments on move as well as on edit.** If a move did not bump it, an
  editor open across that move would save over it and every other test here would still pass.
- **Keyboard move and focus restoration**, in Playwright: tab to a card's Move button, move
  it, assert focus lands on that card's Move button in its new column and that the live region
  announced.

### Part B targets

Added by the amendment, on the same mutation-checked terms as everything above.

- **Sticky unwatch.** A stored `false` survives assignment and other people's comments, and is
  flipped back only by a mention or the member's own comment. Both halves: a test that only
  asserts the survival passes against an implementation that never re-watches anybody.
- **A comment does not bump the task's version, and a task edit still does.** Again both
  halves — asserting only the first passes against an implementation whose version column
  never moves at all, which would silently disable the entire concurrency guard.
- **Mention resolution**: longest match, a display name shared by two accounts mentioning
  both, a self-mention dropped, and an unmatched `@name` writing no row *and* rendering no
  "Mentioned:" line.
- **The purge bumps versions and writes an event.** Both halves; either alone passes for the
  wrong reason, which is the same trap the Part A purge test already documents.
- **A no-op save writes nothing** — no version bump, no event — **and a real save still
  writes.** The second half is what stops the fix from being "refuse everything".
- **Attachment refusal by rule**: an extension off the allow-list, an image failing the magic
  byte sniff, and an oversize file each refused with their own rule named. An image with **no**
  alt text is accepted, and renders `alt=""` inside a `<figure>` whose `<figcaption>` carries
  the filename — asserted in the widget test and covered by axe, since an omitted attribute
  here would fail `image-alt` and an omitted caption would leave the image unnamed for
  everyone.
- **axe over a populated comment thread**, with attachments, a "Mentioned:" line, a
  soft-deleted comment, and the header badge both collapsed and expanded — the empty-state
  trap `docs/known-issues.md` records is exactly as available here as it was in tier 2.
- **Keyboard operability of the header disclosure**, in Playwright: open, Escape, and focus
  returned to the badge button.

### The axe fixtures must be populated

`docs/known-issues.md` records the tier-2 coverage hole where renderers were scanned only in
their empty state, closed by sub-project 3's Task 17. The same trap is available here: an
empty board passes axe trivially and proves nothing.

Fixtures need tasks in all four columns, with and without assignees, with and without dates,
archived and not, and at least one with a markdown description containing a link.

## Documentation deliverables

- `README.md` — a section on the board, mirroring "Administering the site".
- `docs/known-issues.md` — the deferrals this spec makes (attendance, external images), the
  fact that a contended move or save is refused rather than merged, and the operational notes
  below.
- `CLAUDE.md` — the `/tasks` prefix, and a strengthened `northtown.db` warning.

**`northtown.db` now holds the team's entire task history** alongside the contact submissions.
The existing "do not delete `northtown.db` to re-seed" warning becomes materially more
expensive to ignore, and should say so.

## Milestones

**Part A**

1. Schema, `task_db`, the `tasks` migrator domain, and version-checked writes returning
   `std::expected<…, task_error>`.
2. `permissions_for()`, the two capabilities, the settings row and its audit.
3. `/tasks` routing, `tasks_shell`, `claimed_prefixes`.
4. The board with its move menu, live region, focus restoration, and the stale-move refusal.
5. The task editor, with CommonMark descriptions, the per-field history panel, and the
   conflict recovery UI.
6. The timeline.
7. The settings screen with task-type CRUD.
8. `remove_user` purge, and its cross-sub-project test.
9. axe fixtures, populated; the Playwright keyboard suite.

**Part B** — revised by **Part B amendment**; drag-and-drop is deferred out of this part and
the two deferred Part A defects lead, because everything after them writes through the same
path.

10. The purge's version bump and event; the no-op save that writes nothing.
11. Comments, their audit, and the soft delete.
12. `task_watch`, `task_user_prefs`, and the auto-watch rules with their sticky unwatch.
13. Mentions: parsing, `task_mention`, and the "Mentioned:" line.
14. Notifications: the derived query, `task_read_mark`, `/tasks/notifications`, and the
    injected header badge.
15. Task attachments, `/attachment/`, and the extension allow-list.
16. axe fixtures for the new surfaces; the Playwright disclosure suite; documentation,
    including the `known-issues` CSP correction.

## Open Questions

None blocking. Two deliberately left to implementation:

- **Default task types.** A starting set is seeded on first migration; which names is a
  five-minute conversation with the team, not a design decision.
- **Timeline default window.** Some number of weeks around today; the right number is
  whatever looks right against real build-season data.

## Decisions Made

| Decision | Rationale |
|---|---|
| Attendance deferred, unspecced | An HTTP contract designed against imagined hardware is a contract the hardware cannot satisfy |
| One board, no teams or orgs | One FRC program, no active FTC team; sub-team is a task type |
| Toggles ported, org-wide | A coach can tighten the board mid-season without a rebuild |
| Pure Wt, no custom JS | The inaccessible parts of altinf's widgets are the parts that needed JS |
| Move menu canonical; drag-and-drop deferred out of Part B (amended) | Still wanted, and the only Part B item nothing else depends on — so it is the one that can move. It stays an enhancement over the move menu, never a replacement, and must preserve the live region and focus restoration |
| Timeline is a table, not an SVG | A data table is accessible by construction; the SVG needs a parallel representation that can drift |
| CommonMark descriptions | Links to CAD files and photos, with a renderer that is already safe |
| External images stay blocked | Widening `img-src` weakens the CSP on every page to serve one field |
| Assignments purged on user removal, events kept | Current state must not name someone who is gone; history keeps ids, as `auth_event` does |
| Optimistic concurrency on every task write | A silently discarded edit is rare, and rarity is what makes it dangerous — nobody is watching for it. Wt::Dbo's version field already exists |
| Moves version-checked, not just edits | A move's entire content is which column it is in; a stale board reverting one loses as much as a clobbered description |
| `coach` and `admin` still identical | The divergence `role.hpp` predicts is attendance's, and attendance is deferred |
| Watching is explicit, `is_watching` a stored boolean | A derived relevance set has nowhere to record an opt-out, so the next auto-watch would silently re-subscribe someone who just left |
| Unwatch sticky, but a mention re-watches | A mention that cannot reach an unwatched member is a control that silently does nothing |
| Notifications derived, not materialised | No fan-out write per edit, and a second copy of a fact `task_event` already holds is the denormalisation this spec already refused once |
| A comment does not bump the task's version | Otherwise conversation triggers the conflict panel, training people to click through the guard that exists for real contention |
| Mentions parse display names, never usernames | `52a7dc0` withholds the login-name roster from students on purpose; a `@username` affordance would reverse it |
| Every comment renders "Mentioned: …" | It is the only receipt that a parsed mention resolved; without it a typo fails in total silence |
| Attachment alt text optional; `alt=""` plus a filename `<figcaption>` when absent | Internal working photos behind the members gate are usually genuinely visual, and a required description would be paid in empty-string evasions. The attribute is never omitted — that would fail axe's `image-alt` outright |
| Non-image attachments on an extension allow-list | The line between files a shop needs and arbitrary attacker-chosen bytes at a member-reachable URL |
| `site_shell` takes a built widget, not a session | The badge is members-only; a shell that knew about sessions would put tasks knowledge on every public page |
| The two Part A write-path defects close first | Every Part B surface writes through that path; fixing it afterwards means building on a version guard known to be wrong |
