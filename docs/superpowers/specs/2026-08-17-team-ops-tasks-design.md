# Team Ops: Task Tracking — Design

**Date:** 2026-08-17
**Status:** Approved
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
- No custom JavaScript. The board, the timeline and the drag-and-drop enhancement are all
  server-rendered Wt widgets.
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

**Part B — the collaboration layer.** Task comments; in-app notifications; task attachments;
the drag-and-drop enhancement.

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

### Data model

Eleven tables in a new `tasks` migrator domain, with its own row in `schema_version` so it
versions independently of `auth`, `content` and `media`.

**Part A (seven):** `task`, `task_type`, `task_assignee`, `task_event`, `task_field_change`,
`task_settings`, `task_settings_event`.

**Part B (four):** `task_comment`, `task_comment_event`, `task_read_mark`,
`task_attachment`.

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
- Images require alt text. Empty alt text is refused, matching the manifest's accessibility
  gate.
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

**Part B**

10. Comments and their audit.
11. In-app notifications and the read watermark.
12. Task attachments.
13. Drag-and-drop enhancement over Wt's native `setDraggable`/`dropEvent`.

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
| Move menu canonical, drag-and-drop an enhancement | Drag-and-drop is unreachable by keyboard; it cannot be the only path |
| Timeline is a table, not an SVG | A data table is accessible by construction; the SVG needs a parallel representation that can drift |
| CommonMark descriptions | Links to CAD files and photos, with a renderer that is already safe |
| External images stay blocked | Widening `img-src` weakens the CSP on every page to serve one field |
| Assignments purged on user removal, events kept | Current state must not name someone who is gone; history keeps ids, as `auth_event` does |
| Optimistic concurrency on every task write | A silently discarded edit is rare, and rarity is what makes it dangerous — nobody is watching for it. Wt::Dbo's version field already exists |
| Moves version-checked, not just edits | A move's entire content is which column it is in; a stale board reverting one loses as much as a clobbered description |
| `coach` and `admin` still identical | The divergence `role.hpp` predicts is attendance's, and attendance is deferred |
