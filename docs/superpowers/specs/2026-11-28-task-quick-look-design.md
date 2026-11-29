# The task quick look — design

**Date:** 2026-11-28
**From:** `docs/future-work.md`, "A task's quick look from the board" (the partner's test drive of
the layout overhaul, 2026-11-27).

## Intent

Clicking a card's title on the board opens the task's own page. The partner wants to open a task
*without leaving the board*, and to **change anything in it there** — status, assignees, dates,
type, title, description, blockers, watching, comments, attachments, archiving — then close it and
carry on scanning the board where they were.

## Decisions the partner made

- **Editable, all of it.** Not a read-only preview; everything the task page can change, the quick
  look can change.
- **One widget, two hosts.** The task page (`task_editor`) is refactored so the same widget fills
  the page at `/tasks/<id>` and sits inside a popup on the board. No second editor.
- **The address bar does not change.** While the popup is open the address stays on the board's
  path (`/tasks`, `/tasks/mine`, …), like every other popup on the site. Back does not close it,
  and a reload shows the board. The popup carries an "Open full page" link for sharing.

- **Links inside the quick look open in a new tab.** Every link to one of the site's own pages
  inside the popup — "Open full page", each "Blocked by" row, task links in the description and in
  comments — opens in a new tab, so the board and the popup (and anything typed in it) stay put.
  The task page itself keeps its same-tab links.

## Goals

- A plain click on a card's title, with JavaScript, opens that task in a popup on the board.
- Every control on the task page works the same in the popup, under the same permission rules,
  sign-in re-checks and stale-save handling, because it is the same code.
- Closing the popup leaves the board showing what was changed, and the board's own Move works
  straight away afterwards (no false "someone else moved it").
- Focus returns to the card's title, in whichever column the card now sits.

## Non-goals

- **No change without JavaScript.** The title stays a `ui::page_link` to `/tasks/<id>`; without
  scripts, and on a Ctrl/Cmd/Shift/middle click, it opens the task page exactly as today.
- **No history entry.** No `setInternalPath`, no pushState, no Back-closes-popup (partner's
  decision above).
- New task's "create and open" keeps going to the task page; it does not open the quick look.
  (A possible follow-up, not this work.)
- The other screens that link to a task (the timeline, notifications, the archive, Accounts) keep
  their links. Only the board's cards gain the quick look.

## Anti-goals

- A second, smaller editor whose rules drift from the task page's.
- A quick look that silently loses typed work when it is closed.
- A board that, after the popup closes, refuses a Move as stale because its rendered versions are
  from before the popup's writes.

## Approaches considered

1. **Refactor `task_editor` into one widget with a page host and a popup host (chosen, the
   partner's own proposal).** One set of permission, stale-save, re-check and save-bar rules.
   Costs a mode switch through the editor and its parts.
2. **A separate quick-edit form on the board.** Rejected: every rule the task page has (permissions,
   the stale-save "What changed / Theirs / Yours" panel, `ui::actor_check`, the save bar) would
   exist twice — the exact drift the shared-utilities list exists to prevent — and the partner wants
   *all* fields, so it would not even be smaller.
3. **A side drawer instead of a popup.** Rejected: it gives up `ui::modal_dialog` (its open/closed
   bookkeeping, focus return, outside click and discard confirmation) for no gain the partner asked
   for.

## Constraints from the codebase

- **One popup per screen, built on the full render.** `board_view` already owns one
  `ui::modal_dialog` (`new-task-dialog`), built in its constructor and refilled per use; a
  `<dialog>` cannot be created in an Ajax update (CLAUDE.md). Today it is built **only for a viewer
  who may create tasks** (`m_dialog` is null otherwise). It must now be built for **every** board
  viewer, and serve both New task and the quick look, with `set_title` per use.
- **The editor's own popup.** `task_editor` owns a second `modal_dialog` (`archive-dialog`). Built
  inside the board popup's freshly added content container, it is written as innerHTML, so its
  `<dialog>` is created correctly (the CLAUDE.md rule: a container that is itself new writes its
  subtree as innerHTML). Native `<dialog>`s stack in the top layer; the archive confirmation opens
  over the quick look. `resources/js/dialog.js` must act only on the innermost open dialog for
  Escape, outside click and the discard check — verify, and fix there if not.
- **Archiving inside the editor.** The editor's archive popup goes through
  `task_editor::toggle_archive` (`task_header.cpp`), which rebuilds the editor and closes its own
  archive dialog; it never navigates (the `setInternalPath` in `archive_form.cpp` belongs to the
  no-JavaScript `/tasks/<id>/archive` page and is untouched). In popup mode, `toggle_archive`'s
  success branch calls the host's `archived()` instead of rebuilding; the host closes the popup,
  the board rebuilds (the archived card disappears) and announces "<title> was archived." The
  editor is destroyed by that rebuild **while its own handler is still on the stack**, so the host
  must defer the clear (retire the editor and drop it at the next event, as `northtown_app`
  retires a screen) rather than destroy it in the handler. `comment_thread.cpp`'s `doJavaScript`
  (the upload iframe patch) is element-scoped and fine in either host.
- **Headings.** The task page's title is the page's one `<h1>` (`task_header.cpp`). The popup is
  labelled by its own `<h2>` (`modal_dialog`'s heading). In the popup host the editor draws no
  `<h1>` and no breadcrumb; the dialog's title is the task's saved title, updated when a Save
  changes it. Section headings below keep their relative order (no skipped levels under the `h2`).
- **The discard confirmation follows the editor's real state (my call, forced by the anti-goal).**
  Today `modal_dialog`'s dirtiness is one flag in `dialog.js`: any `input`/`change` since
  `open()`/`mark_clean()`. The editor holds several independent pieces of unsaved work — the
  save-bar fields, the new-comment box, a comment being edited, a chosen attachment file, the
  archive reason — and one flag is wrong both ways: a title Save followed by `mark_clean()` would
  let Escape throw away a half-typed comment, and after posting a comment Escape would still ask.
  The editor's fields report to the server only on `changed()` (a blur), so the server cannot be
  the one that marks the popup dirty: Escape straight after typing would close without asking.
  The two halves split the job (my call): **the browser marks dirty** on any typing, as today, and
  **the server marks clean** only when it can see nothing is unsaved. After each of the editor's
  own writes (Save, Discard, a status change, a blocker added or removed, Watch, a comment posted,
  edited, cancelled or deleted, an attachment added) the editor emits `settled()`; the popup host
  asks `has_unsaved_work()` — `unsaved_fields()` non-empty, or the comment thread's
  `has_draft()` (a non-blank new comment, an open edit, a chosen file not yet uploaded) — and calls
  `mark_clean()` only when it is false. Every request carries every form control's current value,
  so a half-typed comment is seen at the press of an unrelated Save. A status change made alone
  is therefore clean straight afterwards; typing a field back to its saved value becomes clean at
  the next write. Every other dialog on the site keeps today's behaviour unchanged.
- **Nested dialogs in `dialog.js`.** Its Escape listener is capture-phase on each dialog, so the
  outer quick look sees an Escape meant for the archive confirmation first, and the archive
  reason's `input` events bubble to the outer dialog. Both need fixing: a close request and typed
  work belong to the innermost open dialog only.
- **`ui::actor_check` and retirement.** If the sign-in ended, a press inside the popup returns at
  once as everywhere else; `northtown_app::end_sign_in` retires the board screen, popup and all.
  Nothing new is needed, but nothing app-level may follow the return in the new host code either.
- **Width.** `_dialog.scss` caps a dialog at 40rem; the task page's two columns start at 64rem. The
  quick look needs a wide variant of the dialog (a modifier class on `modal_dialog`, never a second
  dialog), stacking the columns inside it below its own width. Below 48rem it fills the viewport
  as every dialog does. The editor's sticky save bar sticks to the bottom of the dialog's scrolling
  area, not the page.

## The design

### Opening

- `board_view::build_card` keeps the title anchor as `ui::page_link(task_path(id))` and marks it
  `ui::in_place(anchor)` with a `clicked()` handler that ignores a modified click
  (`WMouseEvent::modifiers()`), as the attendance sort headers do. A plain click opens the quick
  look; anything else follows the href.
- The handler runs `m_check()` first (call-site rule), adopts the capabilities it returns, and
  derives permissions fresh from them and the current settings, as `open_new_task` does.
- If the task no longer exists or is archived by the time of the click, the popup is not opened;
  the board rebuilds and announces "<title> is no longer on the board."

### The popup host

- `board_view::open_quick_look(task_id)`: `set_title(<saved title>)`, add the wide modifier, clear
  `content()`, add a fresh container, build a `task_editor` in it in **popup mode**, open, and focus
  the editor's first field (Title, or the first enabled control for a viewer who cannot edit).
- Above the editor's fields, beside the meta line: an **"Open full page"** link,
  `ui::page_link(task_path(id))` (a document load, fine in a new tab, never `?wtd=`).
- `on_next_close`: rebuild the board (fresh `m_rendered` versions, blocker counts and cards), then
  return focus to that task's title anchor in its new place via `return_focus_to`, or to the
  board's status region's heading / "+ New task" when the card is gone (archived).

### The editor's two modes

`task_editor` gains a host mode (an enum, `page` | `popup`, defaulted to `page` so the page and
every test call site are unchanged) and, for `popup`, a small host interface:

- `title_changed(std::string)` — the dialog title follows a saved title.
- `settled()` — after each of the editor's writes; the host calls `mark_clean()` unless
  `has_unsaved_work()`.
- `archived()` — called from `toggle_archive`'s success branch in place of the rebuild; the host
  closes the popup and the board announces it. Unarchive does not arise: the board shows no
  archived tasks.

In popup mode every link to the site's own pages opens in a new tab, and says so the way an
off-site link does: `target="_blank"`, `rel="noopener noreferrer"`, the `external-link` icon with a
hidden " (opens in a new tab)" and the tooltip "Opens in a new tab", built by the icon helpers —
one helper beside `ui::mark_external` (my call: say "new tab" the same way everywhere, never a
second wording). Rendered Markdown (description preview, comments) takes the same option through
`ui::render_markdown`. The href is still `ui::page_link`'s, so it never carries `?wtd=`.

In popup mode the header draws no breadcrumb and no `<h1>`; everything else — the meta line, Watch,
the "⋯" menu, both columns, Activity with the comment box and attachments, the save bar, the
stale-save panel — is the same widget. Statuses, blockers, watching write at once as on the page,
and the board behind is not redrawn until the popup closes (it is inert behind a modal).

### What stays the same

- `/tasks/<id>` renders exactly as now (page mode).
- Without JavaScript the board and the task page are unchanged.
- The New task popup behaves as now; it only shares the dialog.

## Testing

- **Unit (`Wt::Test::WTestEnvironment`):** the board opens the quick look for a task
  (`dialog_open_for_test`, a seam naming which use is open); popup mode draws no `<h1>` and no
  breadcrumb; an archive in popup mode closes the popup and the card is gone, with the board's
  announcement; a status change in the popup followed by the board's Move does not report stale;
  a viewer without `create_tasks` can still open a quick look (the dialog now always exists).
  Per CLAUDE.md, delete the code each test covers and see it fail first.
- **e2e:** open a card's quick look after a `page.goto` (the JSlot hazard), change the status,
  save a title, close, and see the card in its new column with focus on its title; Escape with a
  typed comment asks to discard; choosing a status alone does not; the archive confirmation opens
  over the quick look and Escape closes only it; Ctrl-click on a title opens `/tasks/<id>` in a new
  tab; a blocker link and "Open full page" in the quick look open a new tab and leave the board
  and the popup as they were; a `javaScriptEnabled: false` run still reaches the task page.
- **Axe:** add `a11y-states.spec.ts` entries for "quick look open" and "quick look with the archive
  confirmation open", `present[]` naming the dialog and its heading, scanned in both palettes.
- **No sideways scroll:** the quick look open at 390 and 1280 in `no-sideways-scroll.spec.ts`.

## Left to the builder

- The exact name and shape of the host-mode enum and host interface.
- How `dialog.js` finds the innermost open dialog.
- The wide dialog's breakpoint for stacking the two columns.

## Docs to update when it ships

Remove the entry from `docs/future-work.md`; add the quick look to CLAUDE.md's layout overhaul
paragraph and to the README's task board section; a `docs/known-issues.md` note on the nested
archive dialog and the no-history decision.
