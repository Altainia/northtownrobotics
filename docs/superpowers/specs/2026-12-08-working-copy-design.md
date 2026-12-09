# A working copy in place of unsaved changes — design

**Date:** 2026-12-08. **From:** `docs/future-work.md`, "A working copy in place of unsaved changes". The
partner's reason: looking to the future. The site has not been deployed anywhere but the development
computer, so nothing stored today has to be carried across.

## Intent

In the four drafted editors (pages, robots, sponsors, events) an item's content can be in four places:
live, the shared draft, a person's unsaved copy (made by Preview), and typing the server has not seen.
Each layer carries its own "changed since" check, and `resources/js/form_dirty.js` grew kept, restored,
discard and exempt modes because part of the state lives only in the browser. Every later change to these
editors has paid for that.

This work makes each person's editor save continuously into their own stored **working copy**, so nothing
typed lives only in the browser. Three places remain: live, the shared draft, and each person's working
copy.

## Goals

1. **Saving as you go.** In the four drafted editors, what a person types is stored in their working copy
   a moment after they stop typing (about two seconds, the builder's call), and at once when a field's
   value changes (a select, a checkbox, a field left), an image is picked, a section is added or deleted,
   or an album photo is added or removed.
2. **Private until handed over.** The working copy is its owner's alone, as the unsaved copy is today:
   never in the drafts list, History or `--export-content`, never shown to anyone else.
3. **The bar's actions act on the working copy.**
   - **Submit for review** (today's "Save draft", renamed, my call: with saving as you go, "save" no
     longer says what the button does) hands the working copy to the shared draft, then ends the copy.
   - **Publish…** (a publisher only) publishes the working copy, with today's checks and confirmation.
   - **Preview** shows the working copy when there is one, else the draft, else live.
   - **Discard my changes…** asks first (a `ui::confirm_popup`, or in place without JavaScript), then
     ends the copy and shows the draft (or live) again.
4. **Leaving asks nothing** in those four editors, because nothing is lost: no "Discard what you've
   entered?" on a link, no Back guard entry, no `beforeunload`.
5. **One "changed since" check.** Each item has one revision, raised by every draft save or discard and
   every publish, unpublish or revert. A working copy records the revision it started from. Submit and
   Publish refuse a copy whose item has moved on since, keeping the copy: "This <kind> changed since you
   started editing. Discard your changes to start again from the current version." (the current stale
   sentence's job, from one number in place of `base_draft_version` and `base_revision`).

## What a person sees

```
  ┌ Draft of the FRC page ─────────────────────────────── Live ┐
  │ Your changes from Dec 7, 3:12 pm aren't submitted yet.     │
  │                                                            │
  │  …the fields…                                              │
  │                                                            │
  │ All changes saved    [Discard my changes…] [Preview]       │
  │                      [Submit for review]  [Publish…]       │
  └────────────────────────────────────────────────────────────┘
```

- **The save status** beside the bar: "Saving…", then "All changes saved". It is ordinary text, not a live
  region, so a screen reader is not interrupted every few seconds. A failure is announced (the
  `status_region` report): "Your last changes couldn't be saved. They're still on this page; we'll try
  again." It retries at the next change and on a "Try again" button.
- **Coming back:** reopening an editor with a working copy shows it, with "Your changes from <when> aren't
  submitted yet." (`display::` formatting).
- **Without JavaScript:** there is no saving as you go. Every press in the form (Submit, Preview,
  Publish, Add section, an album add, Discard) first stores the form as the working copy, as Preview does
  today. Typing left by following a link is lost, as today.

## Decisions

- **Scope: the four drafted editors only** (the partner's choice). The task page, People, Media rows,
  Board settings, My account and the other editors save straight to live data, where saving as you go
  would put half-typed changes live; they keep today's Save and leave guard.
- **The record.** The `unsaved_copy` row (one per person per item, `admin::draft_db`, domain `draft`)
  becomes the working copy. Its payload is unchanged (snapshot, placements, album changes in
  `draft_payload` form); its two base fields become one `base_item_revision`. The draft domain gets a
  migration for that, guarded as CLAUDE.md requires. No stored copies need converting (nothing deployed);
  the migration may drop and recreate the copy columns.
- **The item revision.** One integer per item (on the content row, or a small table keyed by kind and id,
  the builder's call), raised in the same transaction as each draft save, draft discard, publish,
  unpublish and History revert. It replaces the draft version and live revision as the staleness check for
  copies; the draft keeps its own version for two Submit presses racing.
- **Each save re-checks.** Every store re-runs the sign-in check (`admin::refresh_actor`) and the item's
  permission, as a press does today; a signed-out tab is retired as today. A store writes only when the
  payload differs from what is stored.
- **Two tabs, one copy.** The copy carries a version; a tab whose store finds a newer copy than the one it
  loaded stops saving and says "You're editing this in another tab or window. Reload this page to
  continue here." (my call: last-write-wins would silently lose one tab's typing).
- **What carries over unchanged:** a copy counts as a use of its images and never as Missing; a person-photo
  takedown strips the key from every copy and the owner is told; a copy ends with its item or its owner's
  account; `draft_checks.hpp` answers what Submit and Publish may accept; the preview is the public
  renderer over `draft_images`.
- **What retires.** For the four editors: `form_dirty.js`'s kept, restored and discard modes, the history
  guard entry and `beforeunload`, the `ntrUnsavedLeave` signal, `/preview/unsaved` (Preview shows the copy
  at `/preview`), the restored-copy banner logic, and the "Preview keeps what was typed" path. A popup
  inside these editors (the image picker, the link popup, a confirmation) keeps `dialog.js`'s own
  "Discard what you've entered?" rule. `form_dirty.js` stays for every other editor; whatever no longer
  has a caller is removed.

## Settled after the builder check (my calls)

- **Typing an entry cannot hold** (an event's date or time picker that does not read, any field whose text
  does not parse): the working copy's payload gains a small map of such fields' raw text by field id,
  stored with the rest and put back into the fields on restore. Submit, Publish and Preview refuse while
  any is present, naming the field, as Preview does today (`draft_item_editor::previewable`). Nothing
  typed is left only in the browser, and no store fails because of it.
- **Leaving while a store is pending or has failed** still asks, in the site's own `#leave-dialog`
  ("Your last changes aren't saved yet. Leave anyway?"); a same-tab link first waits for a pending store
  and follows the link once it lands, asking only if it fails. `beforeunload` asks only in those states.
  When everything is stored, leaving asks nothing. So `form_dirty.js` keeps a reduced guard for these
  editors: "unstored or failed", never "differs from the draft".
- **What raises the item revision:** draft save, draft discard, publish, unpublish, History revert, and
  `admin::repoint_references` (it rewrites live content and records History; a copy from before it could
  otherwise publish the old key back). A person-photo takedown does not: it strips the key from every copy
  and tells the owner, and the rest of the copy stays usable.
- **A copy exists only once its owner changes something:** a store whose payload equals its base (the
  draft, else live) writes nothing and, if a copy existed and now equals its base, ends it. Opening an
  editor or pressing Preview with nothing changed never creates a copy, with or without JavaScript.
- **Reviewing a submitted draft:** the drafts list and the editor's draft banner link
  `/admin/<kind>/<id>/preview/draft`, which always shows the shared draft. The editor's Preview shows the
  person's own copy when they have one, else the draft, else live.
- **What a store accepts:** anything the payload can hold; it runs no Save-draft checks (Submit and Publish
  do). An image key the owner may not see is kept in their copy but never counted as a use of that image
  (no delete blocked, no Unused change), so a drafter's typing cannot hold another person's photo in
  place. The album host's write keeps no separate check: an album change is a store like any other.
- **Publish:** with a copy, it publishes the copy (after the stale check) and deletes the shared draft, as
  a publish deletes the draft today; with no copy, it publishes the shared draft as today. A copy started
  before the draft's latest save is stale.

## Non-goals

- Saving as you go anywhere but the four drafted editors.
- Seeing or merging someone else's working copy.
- Undo history beyond the browser's own within a field.
- Offline editing.

## Anti-goals

- Typing lost because a person left an editor, closed the tab or pressed Back.
- A half-typed change visible to anyone but its author before Submit or Publish.
- A screen reader announcing every save.

## Testing

- Unit: store, restore, discard; one item revision raised by each draft and live change and refusing a
  stale Submit and Publish; two tabs; each store re-checking the sign-in and permission; the takedown and
  image-use rules over working copies; no store when nothing changed.
- e2e, per kind: type, leave without a question, come back to the typing; Submit; Publish; Discard;
  Preview of the copy; a stale copy refused; two tabs; a failed store reported and retried; without
  JavaScript, a press storing the form first. The specs that relied on the leave guard in these editors
  change; the guard's own tests stay for the other editors. New states join `a11y-states.spec.ts`.

## Left to the builder

The debounce interval, how the browser asks for a store (a `JSignal` sent by a small script, never a
`JSlot`), the item revision's home, the exact retry, and how `form_dirty.js`'s remaining modes are trimmed.
