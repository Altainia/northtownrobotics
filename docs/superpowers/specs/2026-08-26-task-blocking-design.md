# Task blocking — design

**Date:** 2026-08-26
**Status:** approved. Implemented and merged 2026-08-26 — the join table and migration, derived
reads, the write path and transition helper, the badge and border, the editor fieldset, and the
e2e and axe coverage.
**Sub-project:** 8 (standalone; depends on nothing in flight)

## The problem

The board has four columns and no way to say that one task cannot start until another
finishes. Teams work around that by writing it in a description — "waiting on the intake
redesign" — which nothing reads, nothing updates, and nobody is told about when the wait ends.

The person who needs to know is specifically the one already watching the blocked task. They
have said, by watching it, that they care what happens to it. When the last thing standing in
its way clears, that is the single most useful notification the board could send them, and
today it sends nothing.

## Decisions

### A join table, and blocked-ness is never stored

`task_blocker(blocked_task_id, blocker_task_id)`, many-to-many, unique on the pair.

**A task is blocked iff it has at least one link whose blocker is neither Done nor archived.**
That predicate is computed, never persisted. `task.hpp` already argues this case for
assignments — altinf carries an `assigned_to` string alongside its join table, "which is two
sources for one fact", and this schema refused to. A stored `is_blocked` column would render
the board without a join and would drift silently the first time any write path forgot to
maintain it, with nothing on screen or in the tests able to tell.

Rows are never deleted by the task lifecycle. Tasks here are archived, never deleted, so a
link outlives archiving and takes effect again if the blocker is unarchived. The only deleter
is an explicit Remove.

### Done and archived both satisfy a blocker, and both are reversible

"Closed" means the Done column **or** archived. Either satisfies a blocker; so does removing
the link.

The reverse holds symmetrically: moving a blocker back out of Done, or unarchiving it,
**re-blocks** its dependents. This falls out of the derived predicate for free — there is no
separate re-block rule to keep in step, because there is no stored flag to disagree with.

### Both transitions notify, not only the unblock

A task crossing into blocked writes a `blocked` event; crossing out writes `unblocked`.

The unblock is what was asked for. The re-block is included because it is the more urgent half:
learning that work you were about to pick up is unavailable again matters more than learning it
became available, and a board that announced only the good news would train people to distrust
the badge.

### The events ride the existing notification path

`unread_for` derives notifications from `task_event` and `task_comment` rows; there is no
notification table. So a `blocked` / `unblocked` row on the dependent task reaches the badge,
`/tasks/notifications` and the per-member mail digest **with no new notification code at all**.

Two consequences, both correct and both worth stating:

- The actor is whoever performed the write — archived the blocker, moved it to Done, removed
  the link. `unread_for` already skips a viewer's own actions, so the person who cleared the
  blocker is not notified about the task they just unblocked.
- Watching is the subscription, exactly as it is for every other event. Being assigned to a
  blocked task notifies nobody unless the assignment created a watch, which
  `consider_auto_watch` already governs.

### Blocking is advisory

The badge, the border, and the notification. A blocked task can still be moved anywhere,
edited, assigned and archived.

Enforcement was considered and rejected: refusing to move a blocked task to Done adds a
refusal path to `move_task`, a new `task_error`, a coach-override question, and a live-region
message — all to forbid something teams legitimately do. People start partially-blocked work
constantly, and a board that fights that gets its dependency links deleted rather than obeyed.

### Cycles are refused at write time

Adding a link is refused if the blocker is already reachable from the blocked task — a
depth-first walk over `task_blocker`, any length, plus the degenerate self-link.

A cycle is a permanent mutual block: neither task can ever satisfy the other, and nothing on
screen would explain why two tasks are stuck forever. The walk covers **all** links, not only
live ones, because a Done blocker still closes the loop structurally the moment someone reopens
it — and reopening is a supported move here, not a hypothetical.

The write-time refusal is the guarantee. The editor's picker does not pre-filter candidates
that would cycle; it offers every unsatisfied task except this one and those already linked
(see "A new blocker must be unsatisfied" below), and the refusal explains itself when it fires.
One authoritative check beats a filter and a check that can disagree.

### Link editing rides `edit_details`

Anyone who may edit a task's details may edit its blockers. No new capability, no sixth board
setting, no new column on `task_settings`.

The archived freeze outranks it, as it outranks every assignment toggle: an archived task's
links are frozen with the rest of it.

`remove_blocker` refuses only on an archived *blocked* task. Removing a link whose blocker has
since been archived or finished is ordinary tidying of a live task, and forbidding it would
strand the link.

### A new blocker must be unsatisfied

`add_blocker` refuses a blocker that is already Done or archived — `blocker_satisfied` — and
the picker does not offer one. Adding a link that is satisfied the moment it is written buys
nothing on screen: no badge, no border, no event, no notification. It would sit in the table
doing nothing until somebody happened to reopen the blocker.

This constrains **adding only**. An existing link whose blocker later reaches Done or archived
stays, stays listed in the editor marked as satisfied, and re-blocks if that blocker is
reopened. That is the whole point of the derived predicate, and it is why the cycle walk still
covers satisfied links.

The picker and the refusal therefore agree by construction: everything the picker offers is
addable, and the refusal is a backstop for the race where a blocker is finished between the
form rendering and the click.

### The dependent task's timeline records everything; the blocker's records nothing

Four event types, all written against the **blocked** task: `blocker_added`,
`blocker_removed`, `blocked`, `unblocked`.

Each carries one `task_field_change` row naming the other task — `field_name = "blocker"`, the
title in `new_value` for added/blocked and `old_value` for removed/unblocked. A **title
snapshot, not an id**, because every other field change in this schema is a text snapshot and
inventing a second convention for one field is worse than the cost, which is that the timeline
row cannot link to the blocker task.

The blocker's own timeline stays clean. Symmetry would double the rows and put entries on a
timeline whose own task did not change.

## Data layer

`task_blocker_record` in `task.hpp`, two scalar fields, **no `belongsTo`** — the generated-SQL
migration depends on Dbo emitting no foreign keys for tables the scratch session has not
mapped, exactly as `part_b_creation_sql` records.

```cpp
struct task_blocker_record
{
    long long blocked_task_id{0};
    long long blocker_task_id{0};
};
```

`blocker_entry` is the plain read struct the editor renders from — no Dbo, matching the other
entry structs:

```cpp
struct blocker_entry
{
    long long   id{0};      // the blocker task
    std::string title;
    status      task_status{status::todo};
    bool        is_archived{false};

    bool satisfied() const { return is_archived || task_status == status::done; }
};
```

**Migration version 4**, `"Blocking: a task_blocker join table"`. SQL generated from a
throwaway session mapping only this class, as version 2 does. One `create table`, so no
statement-splitting loop. **Guarded** — `select count(*) from sqlite_master where type='table'
and name='task_blocker'` — for the reason CLAUDE.md states: every `tasks` migration must be
idempotent, and a database still at version 1 applies every delta in one run.

Two indexes, **outside** the migration, in the constructor's existing `CREATE INDEX` block, so
a fresh database and an upgraded one gain them identically and `test_task_migration.cpp`'s
schema-equality test never has to know about them:

- `idx_task_blocker_pair` — unique on `(blocked_task_id, blocker_task_id)`. The real guarantee
  behind the application-level duplicate check, mirroring `idx_task_watch_user_task`.
- `idx_task_blocker_blocker` — on `blocker_task_id`, the lookup every move and archive runs to
  find dependents.

## `task_db` surface

Reads:

- `std::map<long long, std::vector<long long>> live_blockers()` — every task's unsatisfied
  blockers. Two queries and an in-memory pass, not a join, matching this file's stated
  preference for a loop that can be checked by reading. The board calls it once per rebuild.
- `std::vector<blocker_entry> blockers_of(long long task_id)` — every link on one task, with
  the blocker's id, title, status and archived flag, so the editor can show a satisfied blocker
  marked rather than hidden.

Writes, both immediate rather than folded into the editor's version-checked Save — the
attachment precedent in `comment_thread.cpp`; the alternative is putting a graph into
`update_fields` and teaching the conflict UI to merge it:

- `std::expected<void, task_error> add_blocker(blocked_id, blocker_id, actor_id)`
- `std::expected<void, task_error> remove_blocker(blocked_id, blocker_id, actor_id)`

Four new `task_error` values: `blocker_self`, `blocker_exists`, `blocker_cycle` and
`blocker_satisfied`. `archived` (the blocked task's own freeze), `not_found` and
`nested_transaction` already cover the rest.

### The transition helper

One private function, four call sites:

```
record_blocking_transitions_locked(affected_ids, before, actor_id)
```

Each caller, **inside its existing transaction**: collect the affected ids, snapshot
`is_blocked_locked` for each, perform its write, then call the helper, which recomputes and
writes a `blocked` or `unblocked` event for every id that flipped.

The affected set is always small and exact:

| Call site | Affected |
|---|---|
| `move_task` | dependents of the moved task |
| `set_archived_flag` (archive and unarchive) | dependents of that task |
| `add_blocker` | the one blocked task |
| `remove_blocker` | the one blocked task |

`create_task` is not a call site: a new task has no links and cannot be blocked.

**Archived dependents are skipped.** They are frozen, and a notification about work nobody can
act on is noise.

This means archiving or moving a task can now write events onto tasks the actor was not looking
at. That is not new — `purge_assignments_for_user` already writes across tasks — but it is new
for `move_task`, and it is recorded in `docs/known-issues.md`.

## What people see

### The board card

A badge below the type label:

```
[icon] Blocked by 2
```

**The text is the accessible signal**; the icon and the border only reinforce it — the rule
`_tasks.scss` already states for `--card-type-color` ("The type NAME is the accessible
signal... the colour below only reinforces it").

The icon is a literal inline SVG in a `WText` set to XHTML with a **compile-time constant
string and no interpolation** — the only safe use of that text format on this board — and
`aria-hidden="true"` so it is not announced alongside the text that already says it. The count
is a separate `WText` set to Plain.

Colour reuses the existing **`$pair-warning`** (`$warning-ink` on `$warning-tint`), already
routed through `emit-contrast-pairs` and already described in `_variables.scss` as
reinforcement-only for the draft banner — precisely this role. **No new colour pair, so no new
entry in the contrast gate.** The card border becomes `2px solid v.$warning-ink` under
`.board-card.is-blocked`, replacing the 1px pale purple.

`board_view` calls `live_blockers()` once per `rebuild()`. Archived tasks never render the
badge.

### The task editor

A `Blocked by` fieldset modelled on `build_assignees`, below the assignees:

- One row per link: the blocker's title (Plain format set before the text, always), its state
  as text (`In progress`, `Done`, `Archived`), and a **Remove** button whose `aria-label` is
  `Remove blocker <title>` — the per-control naming rule `card-move` already follows.
- **A satisfied blocker stays listed**, visibly marked, rather than vanishing. Hiding it would
  make a link disappear from the UI while still existing in the table, and reopening the
  blocker would make it reappear from nowhere.
- An add row: a `WComboBox` of candidates — every task that is neither Done nor archived,
  except this one and those already linked — plus an `Add blocker` button.
- The archived freeze disables both controls without removing them, matching the assignee
  checkboxes; lacking `edit_details` removes them instead, which does not. The assignee
  checkboxes must exist either way because Save reads them — an id with no control on the page
  would silently drop out of the next save. Blocker links are never part of Save: Add and Remove
  write immediately, so a viewer who cannot use them has no reason to see a control implying
  otherwise, and nothing is lost by omitting it.
- Refusals render as field errors in the fieldset and go to the editor's live region. The cycle
  message names the problem in words: *"Adding this would make the two tasks block each
  other."*

Add and Remove act immediately and rebuild the section. They do not participate in the Save
version check.

### Deliberately out of scope

**A "Blocks" reverse view** — what this task holds up. It is the mirror of the timeline
decision to keep the blocker's side clean, and nothing in the requirement needs it. It is easy
to add later off the same table.

## Accessibility

The three gates apply unchanged, and the second axe sweep is the one this feature must feed.

`e2e/specs/a11y-states.spec.ts` gains **three entries**, because all three are controls that
exist only after an action and the route sweep is therefore blind to them — the reasoning that
has already failed five times on this branch:

1. the board with a blocked card rendered (badge and border present),
2. the task editor with a populated Blocked-by fieldset and its add control,
3. the fieldset showing a cycle refusal, reachable only after clicking Add.

Each with its session, a `reach()`, and a `present[]` of selectors that must be **visible**
before the scan counts.

## Testing

Unit (`ctest --test-dir build`):

- `tests/test_task_blockers.cpp` — add and remove, the unique-pair refusal, `blocker_self`,
  `blocker_cycle` at depth 1 and depth 3, `blocker_satisfied` for a Done blocker and for an
  archived one, the archived freeze on the blocked task, that an existing link survives its
  blocker reaching Done and re-blocks on reopen, and the shape of `blockers_of` and
  `live_blockers`.
- `tests/test_task_blocking_transitions.cpp` — each call site emitting exactly the right event:
  move to Done unblocks, move back out re-blocks, archive unblocks, unarchive re-blocks,
  removing the last link unblocks, removing a non-last link emits nothing, and an archived
  dependent gets no event.
- `tests/test_blockers_section.cpp` — the editor fieldset under `Wt::Test::WTestEnvironment`,
  as `test_staff_section.cpp` does: rows render, Remove is gated by the freeze and by
  `edit_details`, and a refusal reaches the live region.
- `test_board_view.cpp` — the badge and the `is-blocked` class appear for a blocked task and
  not for a satisfied one.
- `test_task_migration.cpp` — version 4's upgrade path, the fresh-versus-upgraded schema
  equality it already enforces, and **running the migration list twice** to prove the
  `sqlite_master` guard.
- One notification test: `unread_for` returns an `unblocked` entry to a watcher and **not** to
  the actor who cleared the blocker.

Per CLAUDE.md, each new test is validated by deleting the code it covers and confirming it
fails — and `touch`ing the source after restoring it, or `make` skips the rebuild and the
reading is false in both directions.

e2e (`cd e2e && npm test`): flows in `tasks.spec.ts`, plus the three `a11y-states.spec.ts`
entries above.

Build: the new sources go into the existing `src/tasks` and `tests` source groups — one edit
adds one source — and the duplicate-source guard covers them.

## Documentation deliverables

- `CLAUDE.md` — `tasks` migrations now at version 4; sub-project 8 in the read-before-changing
  list; the four new event types.
- `docs/known-issues.md` — the timeline row cannot link to the blocker task (title snapshot
  only); there is no reverse "Blocks" view; cycle detection walks the full graph on every add
  (fine at this board's size, stated so nobody rediscovers it); archiving or moving a task can
  now write events onto tasks the actor was not looking at.
- `README.md` — how to add and remove a blocker.

## Risks

**A wide dependency web makes archiving loud.** Archiving a task that blocks twenty others
writes twenty events and notifies every watcher of each. Correct, and at this board's size
(fifty people, hundreds of tasks) not a volume problem — but it is the first write here whose
notification fan-out is unbounded by anything the actor can see on screen.

**The cycle walk is unbounded in principle.** Depth-first over the whole link graph on every
add. At this board's size it is nothing; it is recorded rather than optimised, because a depth
cap would refuse legitimate links and a memoised walk would be code with no test pressure
behind it.

**Second-resolution timestamps.** `blocked` and `unblocked` events land in the same second as
the move or archive that caused them. `unread_for` already tiebreaks same-second rows by
`task_event.id` within one table, which is exactly this case, so the ordering is sound — but a
transition event and its causing event share a second by construction here, more often than
anything else on this board.
