# Task checklists, copying a task, and task search

Three pieces of one wish, built in this order: **checklists**, then **copying a task**, then **search**. Each is
its own branch and merge.

## Why

The team keeps lists on tasks: a coach's **shopping** task (things to buy), and **packing** for a competition. A
packing list is used twice per event — packing to go, and packing up at the end so everything comes home — and
what is packed differs by kind of event: **local** (pack light, the school is near), **travelling** (pack what we
think we need), **official** or **off-season** (less serious). There is no single master list; each kind of event
has its own, which improves each time it is used.

So: tasks get checklists; a task can be **copied** (partly) into a new one, which serves both "packing up" (copy
"Pack for Regionals" into "Pack up at Regionals", boxes empty) and "next time" (copy last travelling
competition's packing task, from the archive); and since that means finding an old task, tasks get **search**.

Success: a coach makes next competition's packing task from the last similar one in under a minute, and two
people ticking items on the same list at the same time never lose a tick.

## Non-goals

- Saved checklist templates in Board settings (copying from the archive replaces them).
- An item's own assignee or due date; nested items; Markdown in items.
- Notifications or digest lines for ticks; the board's toggles governing checklists separately.
- Full-text indexing, stemming beyond a plain-plural rule, searching comments.
- Copying comments, attachments, history, dates or status.

Anti-goals: a tick lost to a concurrent edit; a copied task carrying another task's comments or a student's
attachment; search that reveals a task to someone without `use_task_board`.

## Approaches (chosen)

- **Checklist storage — own tables** (chosen) over a JSON column on the task: each tick, edit and move is a small
  write of its own row, so two people ticking at once never overwrite each other. Added by the `tasks` domain's
  next migration (v3; `sqlite_master` guards; the migrator's backup first, as every migration).
- **Search — matching in our own code** (chosen) over SQLite FTS5: a team's board, archive included, is hundreds to
  a few thousand tasks; scoring them in C++ is instant, keeps the weighting ours, and needs no index kept in step
  with edits. FTS5's stemming is approximated by a plural rule.
- **Reuse — copy a task** (chosen, the partner's idea) over "Uncheck all" (loses what went out) and checklist
  templates (another settings screen to keep up).

## Part 1: Checklists

**What a checklist is.** A task has zero or more checklists, in an order. A checklist has a **name** (plain text,
1–80 characters after trimming, e.g. "Shopping", "Tools", "Spares") and **items** in an order. An item is **one
line of plain text** (1–200 characters after trimming, never Markdown), and is ticked or not; a ticked item
remembers **who ticked it and when** (cleared on unticking).

**Where.** On the task page, under the description, in the left column: "+ Add checklist" (asks for a name), then
each checklist as a block:

```
Checklist: Shopping                    3 of 8      ⋯
  ☑ Zip ties (100)                     Sam · Dec 4
  ☑ AA batteries
  ☐ 2" omni wheels ×4
  + Add an item
```

- The heading is the name (an `h3` on the page, one level below the section's), the count "3 of 8" beside it.
- Each item is a checkbox (`ui::form_switch` is for on/off settings; an item is a **checkbox drawn as a box**,
  through `ui::form_checkbox`, added to `test_switch_system.mjs`'s allowed list with a reason) with its text as its
  label; who ticked it and when (`ui::short_when`) is quiet text after it, named in the box's
  `aria-describedby`.
- "+ Add an item": a field; Enter adds the item and keeps the focus in the field for the next. Pasting several
  lines adds one item per non-blank line.
- Each item's own small buttons: Edit (in place), Delete (no question: it is one line, retyped in a moment),
  Move up / Move down; and drag to reorder with the shared gesture
  (`resources/js/drag_gesture.js`, a new configuration, `keyboard: true`). Items move only within their checklist.
- The checklist's "⋯": Rename…, Move up / Move down (among checklists), "Uncheck all…" (asked), Delete checklist…
  (asked through `ui::confirm_popup`, naming how many items it holds).
- Without JavaScript every action is a post; ticking is a box plus a "Save ticks" button per checklist (the boxes
  are `form_checkbox`, so an un-tick is read). *(Builder's call, settled here.)* The form carries what was drawn,
  and a post applies **only the boxes whose posted state differs from what was drawn**; every other item is left as
  it is now, so a tick someone made since is never undone. "Uncheck all…" (asked first) clears every item ticked
  at the press, ticks made since included: that is what the question says it does.

**Who.** Reading: anyone who can view the task. Ticking, adding, editing, moving, renaming, deleting: anyone whose
board permissions include `edit_details` for this task (as the partner asked: "anyone who can edit the task
already"), re-derived at every press (`tasks::permissions_for`); refused with the board's usual sentence and a
redraw when it has gone. An **archived task's checklists are read-only** (like its comments). A review task
(`task_review`) has no checklists (its "+ Add checklist" is not drawn; the data layer refuses).

**Saving.** Each action writes at once (no Save bar; checklists are not part of the task form, so they never make
the task page "Unsaved changes", and the task's own `version` is not raised by them). Writes are per row, under
an immediate transaction; an item edited or deleted by someone else since it was drawn is refused with "This
checklist changed since it was shown." and a redraw of that checklist, keeping any text typed into an edit field.
A tick on an item that is gone is refused the same way. Ticking an already-ticked item is a no-op success.

**Live.** Every checklist write raises `tasks::board_revision_now()` (the card shows the count) after its commit.
**The task page `/tasks/<id>` ticks every 5 s** (the partner's choice: two people packing side by side see each
other's ticks within seconds): `ui::live_period_ms` gives it the board's period, and the task page registers as a
`ui::live_screen`. At a tick, the task page and **the board's quick look** redraw any checklist another tab
changed, in place, keeping an open add or edit field's typing and the focus (`ui::focus_in_place_if_lost`); the
quick look's "This task was changed since you opened it" stays about the task's own version only, which checklist
writes never raise. The timeline's quick look has no ticks and is not given any.

**The board card** shows "☑ 3/8" (all checklists together) when the task has any items, `aria-label`
"Checklist: 3 of 8 done"; part of the card's fingerprint (`board_diff`). The quick look shows the checklists in
full, editable as on the page.

**Activity.** Adding, renaming and deleting a checklist are task history events in the Activity feed ("added the
checklist Shopping", "deleted the checklist Shopping (8 items)"). Ticks and item edits are not history and notify
nobody.

**Limits.** At most 20 checklists per task and 200 items per checklist, refused with a sentence.

**Elsewhere.** `--export-content` is not involved (tasks are not content). The task digest mail is unchanged.
Deleting a task (if anything does) or an account removal: checklist rows go with their task; a removed account's
ticks show `auth::removed_member_name`.

## Part 2: Copying a task

**Where.** The task page's "⋯" menu (and the quick look's) has **Copy…** (`#task-copy`), on live and **archived**
tasks alike, for anyone holding `create_tasks` on the board. It opens a popup like New task (the board's
`board-dialog` pattern, `tasks/new_task_form`'s fields where they apply), or `/tasks/<id>/copy` without
JavaScript (exact; anything under it the 404; the ordinary 404 for anyone without `create_tasks`).

**The form.**
- Title: prefilled "Copy of <title>", selected for retyping.
- Column: which column the copy starts in (default: the board's first column, as New task's default).
- Boxes (`ui::form_switch`), each shown only when the source has that part:
  | Part | Default |
  |---|---|
  | Type | on |
  | Description | on |
  | Checklists (every item unticked) | on |
  | Assignees | off |
  | Blocked by (live blockers only) | off |
- Never copied: start/end dates, status, comments, attachments, history, watches, notifications, archived state,
  a review link.
- "Create copy" (primary, last) and Cancel (§ the action-button rule); "Create copy and open" as New task has
  "Create and open".

**What it does.** One write transaction: create the task (through the same path as New task, so its history says
"created"), with the chosen parts; the checklists and items copied in order, all unticked; assignees copied only
those still holding `use_task_board`; blockers only those not archived. The new task's history records "copied
from #<id>" with a link. The source task is untouched (not even its version). A source archived or changed since
the popup opened still copies what it holds now. The creator watches the new task, as with New task.

**Review tasks are not copied** *(builder's call, settled here)*: Copy… is not offered on a review task (as
Archive is not), `/tasks/<id>/copy` is the 404 for one, and the data layer refuses it. A review belongs to its
draft; a copy would be a task with the Site review type and none of the review's behaviour.

**Refusals.** Title rules as New task; `create_tasks` re-derived at the press ("You are no longer permitted to
create tasks."); the source gone: "That task no longer exists."

## Part 3: Search

**Where.** A search box on the board and on the Archive, in the address:
`/tasks[/mine|/unassigned][/type/<id>]/find/<q>` and `/tasks/archive/find/<q>` (encoded as Accounts' search is,
through the same `history_path.js` behaviour; `tasks::board_path` / `board_filter_from` extended; anything else
the 404). `ui::live_period_ms` treats every board path with `/find/` as a board path (5 s). Typing filters as you
type (as Accounts' search), Enter too; without JavaScript a "Search" button posts and redirects to the address.

**Matching.** The query is split into words (whitespace), each lower-cased (ASCII; other letters compared as
typed). A task matches when **every** query word is found in it, as the start of a word or anywhere inside one in
its title, description (the Markdown source, its symbols treated as spaces) or any checklist item or checklist
name. A word also matches its plain plural or singular ("wheel" ↔ "wheels", "battery" ↔ "batteries", by "s",
"es" and "y/ies" only).

**Weighting.** Each query word scores **3** when found in the title, else **1** when found only in the
description or a checklist; a task's score is the sum.
- **Board:** matching cards are shown in their columns' own order (that order is the team's); non-matching cards
  are hidden; an empty column says "No matching tasks." The weighting does not reorder the board.
- **Archive:** results are sorted by score, highest first, then most recently archived. Each result shows where it
  matched ("in the title", "in a checklist").
- Nobody matching: "No tasks match “<q>”." with the query.

**Who.** Exactly who can see the board and the archive today; search never shows a task the list would not.

## Constraints

- Everything in CLAUDE.md: Wt `<dialog>`/`<details>` hazards, `ui::confirm_popup`, `dirty_form`, `page_link`,
  `focus_in_place`, the button system and the action-button rule of `2026-12-17-forms-polish-design.md` (Cancel
  first, the act last, right-aligned), `form_checkbox` without JavaScript, live ticks and `holdLiveTicks`, the axe
  state registry for every new popup and state, both palettes.
- The `tasks` migration to v3: `sqlite_master` guards, the migrator's backup, indexes made in `task_db`'s opener.

## Left to the builder

Ids and class names; table and column names; the drag configuration's details; how the checklist blocks are
split into widgets; the exact text of refusals not given here; where the history events' wording lives.
