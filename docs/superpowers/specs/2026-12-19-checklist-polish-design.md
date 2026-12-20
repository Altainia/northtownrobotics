# Checklist polish: pending adds, a grip in the quick look, stacked moves, the save bar's padding

Approved 2026-12-19 (the partner chose "adds wait for Save"). This changes the checklists spec
(`2026-12-17-checklists-copy-search-design.md`, Part 1) where it says so.

## Why

The partner tried checklists in the task popup:

- Adding an item wrote it at once. They expected it to wait for "Save changes" like the rest of the task's edits.
- The items had no drag handle there.
- Each item's Move up and Move down sat side by side.
- In the popup, the save bar's "No unsaved changes" and "Save changes" touched the edges of the bar's band.

## Decisions

1. **Adding an item waits for Save** (the partner's choice).
   - An item added in "Add an item" is shown at once at the end of its checklist, marked as pending:
     - a visible "Not saved" tag (`checklist-item-pending`);
     - no box, no Edit, no moves;
     - Remove (`#checklist-pending-<n>-remove`), which discards it.
   - The add says "Added." (or "Added N items.") as a toast, and keeps "Save changes to keep it." (or "… keep them.")
     in the checklists' note, since an instruction is never only a toast.
   - It is written by the task's **Save changes**, with the task's other edits.
   - Pending items make the task form dirty (`ui::mark_changed`), so:
     - Save is enabled;
     - the unsaved line names them, e.g. "Unsaved changes: Title and 2 checklist items." / "Unsaved changes: 1 checklist
       item.";
     - leaving the page asks first;
     - closing the quick look asks "Discard what you've entered?" (`has_unsaved_work`);
     - **Revert changes…** discards them too; its question says "The checklist items you added are removed." (or,
       with fields changed too, "The fields go back to what was last saved, what you typed in them is lost, and the
       checklist items you added are removed.").
   - A multi-line paste is one pending item per line, under the same all-or-nothing limits as today. Those limits are
     counted against the stored items plus the pending ones, and checked again at Save.
   - **Everything else stays immediate:** ticking, editing, deleting and moving an item, and adding, renaming, moving,
     unchecking or deleting a checklist. So a teammate's tick still reaches every open screen live, and the task's
     version still never moves for a checklist write.
   - **At Save:**
     1. The task's own fields are saved first (`update_task`, version-checked, as now).
     2. Then each checklist's pending items are written through `task_db::add_items` in their own write. This is the same
        per-row rule as before, so it still never raises the task's version.
   - A save refused for staleness keeps the pending items.
   - An add the store refuses keeps those items pending and says why in the save bar's summary:
     - the checklist was deleted elsewhere: "These items weren't added: the checklist “<name>” was deleted.";
     - the limit is reached: the limit sentence of today.
   - When the fields were saved and some items were refused, the toast says "Saved the task's fields." beside the
     summary's refusal.
   - A Save with only pending items writes only them, saying "Saved." as now. If the task was archived, deleted or
     locked for review since the form loaded, the checklists turn read-only and the summary says the fields' own
     sentence ("This task was not saved: it has been archived, …").
   - **Live ticks** redraw a checklist around its pending items and never drop them while the checklists can be
     edited. Whenever the checklists turn read-only (archived, or `edit_details` lost, at a tick or a press), the items
     go, but never silently: their words are kept in the note, "These items weren't added: “a”, “b”." (one item: "This
     item wasn't added: “a”."), to copy.
   - Deleting a checklist that holds pending items asks about them too (its words are under Copy, below) and drops them
     with it, saying nothing about a deletion elsewhere.
   - **Without JavaScript**, pending items are held by the screen until "Save changes" posts. This is the same post the
     task form makes, and every press carries the form, so a pending item survives other presses on the page. A
     navigation away loses it, as any unsaved field is lost without scripts.
   - An archived task's checklists stay read-only, and a review task has none, both as now.
2. **A grip in the quick look** (changes "never in the quick look").
   - `drag_gesture.js` lifts nothing inside an open `<dialog>` today, because its copy and drop bar are drawn in
     `document.body`, under the modal top layer.
   - A configuration may opt in with `inDialog: true`. Its copy and bar are then drawn inside the innermost open dialog
     holding the press, as the mention list is.
   - `checklist.js` opts in.
   - The checklist's drop bridge and the grip help are built in the quick look too.
   - Other configurations are unchanged.
3. **Move up and Move down stacked.**
   - An item's two move buttons are one vertical pair of icon buttons at the right, as a document's are on
     `/admin/documents`.
   - They reuse that look. No new button look is made.
4. **The save bar's padding.**
   - `.task-save-bar` gains horizontal padding (`v.$space-md`), so its status and buttons sit inside the band on the task
     page and in the popup.
   - It is checked at 390 px and 1280 px, with no sideways scroll.

## Copy

Delete checklist…'s explanation, one sentence for what the checklist holds and one for what becomes of it:

| Holds | Explanation |
| --- | --- |
| nothing | It holds no items. |
| 1 stored item | It holds 1 item. The item is deleted with it. |
| 2 stored items | It holds 2 items. They are deleted with it. |
| 1 pending item | It holds 1 item not saved yet, which goes with it. |
| 2 pending items | It holds 2 items not saved yet, which go with it. |
| 2 stored, 1 pending | It holds 2 items and 1 item not saved yet. They are deleted with it. |

## Non-goals

- Pending edits, ticks, deletes or moves.
- Pending new checklists.
- Storing pending items across a reload.

## Testing

- Unit tests (`checklist_panel`, `task_editor`):
  - an add is not written until Save;
  - the unsaved line, `has_unsaved_work`, Revert and the quick look's close;
  - Save writing the items after the fields;
  - a stale save keeping them;
  - a deleted checklist refusing them;
  - limits counted with pending items;
  - a live redraw keeping them;
  - no-JavaScript Save.
- e2e:
  - pending add, then Save, on the task page and in the quick look;
  - dragging an item in the quick look (Chromium, and WebKit touch in `webkit-iphone` if the checklist drag spec runs
    there);
  - the stacked moves;
  - the bar's padding measured in the popup.
- a11y states:
  - a pending item;
  - the quick look with a grip.
