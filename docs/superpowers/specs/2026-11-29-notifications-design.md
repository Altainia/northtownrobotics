# Notifications, one at a time — design

**Date:** 2026-11-29
**Closes:** the "Notifications" line of `docs/future-work.md`'s "Layout findings not in the approved
mockups", and three notes under "Notifications" in `docs/known-issues.md` (no notice of an
assignment, the backlog flood on a re-watch, the one-second blind spot at the start of a watch).

## Why

Every site people already use with notifications treats each one as its own thing: it can be read
on its own, the act that deals with it (looking at what changed) clears it, and the ones already
read can still be found. This board does none of that — read state is one watermark per task, a
"Mark read" clears the whole task, opening the task clears nothing, and a read notification
vanishes for good. The site is not deployed, so no member has hit this; the partner's view is
that anything else would be jarring, and that the finer grain is more useful in its own right.

The case that shows it: a student is assigned a task they already know (they were helping the
previous owner), and someone has also edited it. They want to acknowledge the assignment now,
without opening the task, and leave the edit unread until they have time to look properly. Today
they cannot — and in fact today they are never told of the assignment at all.

## Goals

1. **Each notification is read or unread on its own.** "Mark read" on one row changes only that
   row. Each read row offers "Mark unread".
2. **Viewing a task marks every notification about it read**, because viewing the task in its
   changed state is what resolves each of them. Every way of viewing counts: the task page, the
   board's quick look, and the page without JavaScript.
3. **Past notifications can be seen.** Read ones are kept forever and the list pages through them.
4. **"Show read notifications"**, off by default, remembered per member.
5. **Two new kinds:** "assigned you to this task" and "removed you from this task".

## Non-goals

- No change to *who* watches what (the auto-watch rules, explicit Watch/Unwatch, mentions
  re-engaging a watch). Watching decides who is notified of a task's activity; it is unchanged.
- No new notification for a comment being edited or deleted, an attachment being added, or a
  board-settings change — none notify today.
- No pruning, retention job, or per-person cap.
- No change to the contact-message group in the bell or the attendance notice (they are injected
  into `notification_badge` and have their own read rules).
- No push, sound, or browser notification.

## Anti-goals (would be a failure even if it works)

- The bell's count, the bell's preview, the sub-nav's "(N unread)" and the list disagreeing about
  what is unread.
- Anyone notified of their own action.
- A notification that silently fails to exist because of a timestamp comparison (the class of bug
  the watermark had).
- Opening a task clearing notifications about a *different* task, or a manual Mark read clearing
  more than one row.
- A page that only works with JavaScript.

## Approaches considered

**A. A stored notification per recipient (chosen).** When activity is recorded on a task, one row
is written for each person it notifies — who it is for, what happened, who did it, when, and when
(if ever) it was read. Viewing a task sets `read_at` on that person's rows for that task; Mark read
and Mark unread change one row; the past list is that person's rows. This is how the sites people
know work. Cost: every place that records task activity must write the rows too, there is a
migration, and the per-task watermark is retired.

**B. Keep computing, add per-item exceptions.** The watermark stays and viewing advances it; a
table of items marked read by hand, and another of items marked unread behind the watermark.
Fewer write paths change, but "is this read?" becomes a three-way rule, and unwatching a task
makes its past notifications vanish because they are derived from what is watched *now*.
Rejected.

**C. Keep computing, store only per-item read marks.** Every event or comment on a watched task is
a notification; a row per item records that it was read. Same vanishing-on-unwatch problem as B,
and "you were assigned" still needs somewhere to live, because it is about a person, not a
timeline entry. Rejected.

## Decided

### The record

A new `task_notification` table (`task_notification_record`):

| field | meaning |
|---|---|
| `user_id` | the recipient |
| `task_id` | the task it is about |
| `actor_id` | who did it (0 = the system, as `assignee_purged` already uses) |
| `kind` | `commented`, `mentioned`, `assigned`, `unassigned`, or a `task_event` type |
| `event_id` | the `task_event` row it came from, or 0 |
| `comment_id` | the `task_comment` row it came from, or 0 |
| `created_at` | when it was written |
| `read_at` | null/invalid while unread |

Indexes: `(user_id, read_at)` or equivalent for the unread query, `(user_id, task_id)` for
"viewing marks read", and a unique index on `(user_id, event_id, comment_id, kind)` so a retried
write never doubles a row.

Ordering is by row id, newest first. Because every notification is now one table, the id is a true
"which came first" across comments and events alike — which retires `unread_for`'s comment about
an arbitrary same-second tie between two tables' counters.

### Who gets a row, and when

Rows are written **inside the same transaction as the activity they describe**, so the activity
and its notifications commit or roll back together. The recipients are read at that moment:

- **A task event** (`edited`, `moved`, `archived`, `unarchived`, `blocked`, `unblocked`,
  `blocker_added`, `blocker_removed`, `attachment_removed`, `assignee_purged`): every member with
  `is_watching = true` on the task, minus the actor. `record_event_locked` (`task_db.cpp`) is the
  choke point, but it needs a set of user ids to leave out, because `update_task` calls it once
  for `edited` and the people that edit assigned or removed get their own kind instead (below).
  `created` notifies nobody: inside `create_task`'s transaction no one watches the task yet
  (auto-watch runs after the commit), and the assignees get `assigned`.
  `purge_assignments_on` writes its event by raw SQL on the user_db's session; it must write the
  watcher rows by raw SQL too, reading the event's id back with `last_insert_rowid()`, leaving out
  the departed member, and then deleting the departed member's own rows.
- **A comment**: every watcher, plus every member mentioned in it, minus the author. A mentioned
  member gets one row of kind `mentioned`, never a `commented` as well. The mention's watch
  engagement still happens after the commit (`engage_watches_for_comment`), unchanged — the row
  no longer depends on it, so the `seed_at = created_at - 1s` offset loses its reason (see
  "Retired").
- **An assignment** (at creation, or an edit that adds someone): the person added gets
  `assigned`, from the actor, whether or not they watch the task. Assigning yourself notifies
  nobody.
- **An unassignment** (an edit that removes someone): the person removed gets `unassigned`, whether
  or not they watch it. Unassigning does not change their watch (it does not today either).
  A departed member's purge is *not* an unassignment notice to them — their rows are deleted.
- **One edit, one row per person.** If an edit both assigns (or removes) someone and changes other
  fields, that person gets only `assigned` (or `unassigned`); every other watcher gets `edited`.
  The edit's own timeline entry is unchanged.

The auto-watch that follows a create or an assigning edit still runs after the commit, as today.
It no longer seeds anything, because there is no watermark.

### Reading and marking

- `unread_for(user, limit)` becomes a query on `task_notification` where `read_at` is unset and the
  task still exists, newest first, joined to the task for its title. **Archived tasks are
  included** (an `archived` notice is about an archived task). The bell and the list still derive
  their count and their rows from **one** call, as now; `unread_count` stays "the same
  computation", and may become a `count(*)` over the same `where` clause only if it is the same
  clause in code (one function builds it).
- `notifications_for(user, include_read, before_id, limit)` — the list's page: newest first,
  `limit` rows (50), older than `before_id` when given.
- `mark_notification_read(user, id)`, `mark_notification_unread(user, id)` — one row, and only if
  it is the caller's (a forged id for someone else's row is refused as not found).
- `mark_task_viewed(user, task)` — every unread row of this user's on this task. Called when the
  task page is built for a viewer (in `render_tasks_screen`, **before** it computes the sub-nav's
  unread count, which today is taken before the editor is built), when the quick look opens on a
  task, and on the no-JavaScript task page; the bell is refreshed after it (`refresh_notifications`).
- **The sub-nav's "(N unread)" must follow every mark.** Today it is baked into `tasks_shell` at
  render (`tasks_shell.cpp`) and `on_read` refreshes only the bell (`refresh_badge`), so a Mark
  read on the list leaves the sub-nav stale — the first anti-goal, already broken. `tasks_shell`
  gains a way to update its count, and `on_read` / the quick look's mark both call it.
- `mark_all_read(user)` — every unread row of theirs.
- **A row marked unread by hand is cleared by the next view like any other** (partner's decision):
  "viewing a task marks its notifications read" has no exception.
- **Unwatching leaves existing rows as they are** (partner's decision): it stops new rows, and
  what was already delivered still needs dealing with.

### The list (`/tasks/notifications`)

```
Notifications                          [ ] Show read notifications
                                       [Mark all as read]
──────────────────────────────────────────────────────────────────
Fix the intake roller   (link to the task)
  ● Sam Rivera assigned you to this task.    Nov 28, 4:10 pm   [Mark read]
  ● Ana Ortiz edited this task.              Nov 28, 4:12 pm   [Mark read]
    Jo Park commented on this task.          Nov 27, 3:00 pm   [Mark unread]   ← read, shown
Order bearings
  ● Jo Park mentioned you on this task.      Nov 27, 9:02 am   [Mark read]

                                       [Show older notifications]
```

- Rows grouped under their task as today (`group_by_task`), groups ordered by their newest row.
  Grouping is within the page shown; a task may head a group on more than one page.
- **Unread rows** carry a visible marker (a dot) and stronger text; **read rows** (shown only with
  the toggle on) are quieter and carry no dot. The difference must not be colour alone: the unread
  state is also in text for a screen reader (e.g. a visually hidden "Unread:" before the sentence),
  and any new colour goes through `v.role(...)` and a contrast pair in both palettes.
- **Each row has its own button**: "Mark read" on an unread row, "Mark unread" on a read one, its
  accessible name naming the row (WCAG 2.5.3), e.g. "Mark read: Ana Ortiz edited Fix the intake
  roller". The per-task "Mark read" button goes. Focus after a press: the same row's new button
  if the row stays on screen (toggle on); otherwise the next row's button, else the previous
  row's, else the heading (today's next-group / previous-group / heading rule, per row).
- **"Show read notifications"** is a `ui::form_checkbox`, saved as it changes with JavaScript, with
  its own Save without (the My account pattern). Stored on `task_user_prefs` as a new column.
  Off by default. It travels in `user_prefs_entry`, because `set_prefs` writes every field and a
  save from My account's notifications card would otherwise reset it.
- **Empty states**: toggle off and nothing unread — "You have no unread notifications." (today's
  sentence); toggle on and no notifications at all — "You have no notifications."
- **Paging**: 50 rows, then "Show older notifications". With JavaScript it appends in place; without,
  it is a page link, `/tasks/notifications/before/<id>` (routed by the tasks shell; anything
  malformed is the ordinary 404). A mark's rebuild keeps every row already loaded (it rebuilds
  down to the oldest id shown), never dropping back to the first 50.
- **"Mark all as read"** stays, shown whenever anything is unread.

### The bell

Count and preview are unread only, from the one `unread_for` call (unchanged shape). Opening the
bell marks nothing read.

### The task digest

Unchanged in what it says: every unread notification the member has, as today, built from
`unread_for` (now the stored rows). The `digest_verb` table (`digest_source.cpp`) gains `assigned`
and `unassigned`; it already has `attachment_removed`.

### Wording

`verb_phrase` gains: `assigned` "assigned you to this task", `unassigned` "removed you from this
task", and `attachment_removed` "removed an attachment from this task" (today it falls through to
"updated this task").

### The migration — `tasks` version 5

- Creates `task_notification`, **guarded on `sqlite_master`**, so it can run twice. (Version 2's
  generated SQL comes only from the classes mapped in `part_b_creation_sql`, so the new table must
  **not** be added there.) Its indexes go in `task_db`'s constructor with the others, never in the
  migration, so `test_task_migration`'s fresh-versus-upgraded schema comparison holds.
- Adds `task_user_prefs.show_read_notifications`, **guarded on `pragma_table_info`**, for the same
  reason version 3 is.
- **Backfills the unread set**: for each live watch row **that has a read mark**, every event and
  comment after the mark, not the watcher's own, becomes an unread row (`mentioned` where the
  comment named them). A watch row with no mark — only a watch flipped back on, the backlog flood
  this design closes — backfills nothing. History behind a mark is *not* reconstructed as read
  rows. The comparison is done in C++ on parsed `WDateTime`s, never as text in SQL (the purge
  writes `occurred_at` in its own text format); `task_read_mark` is read by raw SQL, since its
  record type is gone; rows are inserted in (time, source id) order with `created_at` set to the
  source's own time, so row ids keep the old order. If `task_read_mark` does not exist, the
  backfill is empty.
- **Drops `task_read_mark`** once the backfill has run. Its record type goes from the code and from
  `part_b_creation_sql`, and `idx_task_read_mark_user_task` from the constructor (left there it
  throws once the table is gone and aborts the index statements after it). Every step idempotent:
  running version 5 twice changes nothing.

### Account deletion

`purge_assignments_on` (the user_db removal hook, raw SQL on the caller's session) also deletes the
departed member's own `task_notification` rows. Rows they caused, in other people's lists, stay,
and render "a removed member" through `auth::display_name_for` as today.

### Retired

- `task_read_mark_record`, `mark_read(user, task)`, the watermark seeding in `set_watching_seeded`
  and `engage_watch`'s `seed_at` parameter.
- The three `docs/known-issues.md` notes on the assignment blackout, the re-watch backlog flood and
  the one-second blind spot — each is closed by there being no watermark, and the note becomes a
  line saying so (the file's "— FIXED" convention).
- `unread_for`'s per-watched-task scan, and its known-issues note on the scale ceiling.

### Tests

- Unit (`tests/test_task_notifications.cpp` and friends): one row per watcher per event, never the
  actor; a mention gets `mentioned` only; assign and unassign notify the person whether or not they
  watch; an edit that assigns and edits gives the assignee one row; marking one row leaves its
  sibling; viewing marks only that task's rows and only that viewer's; Mark unread; someone else's
  id refused; a rolled-back edit leaves no rows; the purge deletes the departed member's rows; the
  migration from a version-4 database with watermarks backfills exactly today's unread set, and is
  idempotent; a version-1 jump.
- e2e: the Student A case end to end (assigned and edited, mark the assignment read, the edit
  still unread, open the task, the edit read); the toggle persists across a reload and a new
  sign-in; the quick look marks read; the page without JavaScript (toggle, Mark read, Mark unread,
  paging); the bell's count follows each step.
- `a11y-states.spec.ts`: the list with "Show read" on (read and unread rows both visible), and a
  page after "Show older notifications". Both palettes, as every scan.
- `no-sideways-scroll.spec.ts`: the list with long titles at 390.

## Left to the builder

- The exact visual treatment of read versus unread rows, within the rules above (not colour alone,
  roles and contrast pairs for anything new).
- Whether "Show read"
  also appears in My account's Task board notifications card (it may; one stored value).
- Whether `unread_count` stays `unread_for(...).size()` or becomes a `count(*)`; if the latter, both
  are built from one function that writes the `where` clause.
- Where in `task_editor` / the quick look the `mark_task_viewed` call sits, provided it runs once
  per opening for the viewing member and never for a retired editor.
