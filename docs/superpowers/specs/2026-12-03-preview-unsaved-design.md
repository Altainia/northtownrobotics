# Previewing unsaved changes

Approved 2026-12-03. Builds on drafts (sub-project 14, Parts A and B): pages, robots, sponsors and
events share one editor bar (`src/admin/draft_editor_frame`).

## Why

Pressing Preview after typing triggers the "Discard what you've entered?" warning. Preview is a page
link to the saved draft, and the form is dirty. The partner wants to look at the changes before saving
them, without leaving a draft in "Drafts waiting for review" for every quick look. A person may also
make changes, then wait days for a detail or a photo, and the site may restart in between. The
unsaved work must survive both.

## Approaches considered

- **Preview saves the draft first ("Save & preview")**. This is the simplest. Every look becomes a
  shared draft, though, and that clutters the review list. Rejected by the partner.
- **Preview of the typing in a popup, nothing stored**. It is not the real page, it cannot be
  reloaded or shared, and it means a second rendering path. Rejected.
- **A stored personal copy of the unsaved typing that the preview renders (chosen)**. The partner's
  design, with the copy kept in the database with no time limit.

## Decided

### The unsaved copy

- **One per person per item.** It covers pages, robots, sponsors and events. It holds what the
  editor would save as a draft: the snapshot, the placements and the album changes, in
  `draft_payload` form. It also records the draft version it was based on (none when there was no
  draft) and when it was stored.
- **Stored in the database**, in a new table in the `draft` domain. This is that domain's first
  migration, guarded on `sqlite_master` (CLAUDE.md's migrations hazard). It survives restarts and has
  **no time limit**.
- **Not the draft.** It is not in History, not in `--export-content`, not in the drafts list, and not
  shown to anyone but its owner.
- **It ends only when the owner ends it:** Save draft, Publish, Discard them, or the item or the
  owner's account being deleted.
- **It counts as a use of its images**, as a draft does: a tray photo it places cannot be deleted
  from the Photos tab, and the image worklists count it. `admin::image_keys_of` (or a sibling that
  reads the copies) is the one place that answers this.

### Preview

- **With unsaved changes**, the bar's Preview stores the copy, then opens the preview in the same tab.
- **With nothing unsaved**, Preview works as today.
- **Without JavaScript**, Preview is a submit button that does the same thing, because the server
  cannot tell whether the form was edited.
- The preview of a copy renders the public renderer over `draft_images` built from the copy's
  payload, with `withholding_images` for a drafter. That is the same composition as the draft
  preview.
- **The bar on that preview reads:** "You're previewing unsaved changes." It offers:
  - **Back to editing**;
  - **Save draft**, with the same checks as the editor; a refusal says why and offers Back to editing;
  - **Publish…**, for a publisher only, with the same confirmation as the editor;
  - after a successful Save draft, the bar says so and the preview shows the saved draft.
- **Leaving the preview** by any way other than Back to editing or the browser's Back asks "Discard
  what you've entered?". Confirming discards the copy. `form_dirty.js`'s guard is the mechanism: the
  preview carries a dirty form marker, and Back to editing is exempt. There is one guard, never a
  second listener.

### The editor

- **Opening an item's editor when its owner has a copy** loads the copy into the fields, so the form
  starts dirty. A note says: "You have unsaved changes from <date>. They're not in the draft yet."
  The note offers Save draft, Preview and "Discard them".
- **Back from the preview** is the same rule: the typing comes back.
- **Save draft or Publish from a copy** uses the copy's base version. If someone saved or published
  since, the save is refused as a stale save is today, and the typing is kept. Nothing newer is
  overwritten.

## Not included

- Storing typing automatically when someone leaves the editor without previewing (autosave).

## Left to the builder

- Table and column names.
- Whether the preview of a copy is its own path (e.g. `/admin/<kind>/<id>/preview/unsaved`) or a mode
  of the existing preview.
- Exact wording beyond the sentences above, in American spelling.
- How "Discard them" asks: it is destructive, so it confirms through the frame's `ask`.
