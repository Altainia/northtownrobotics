# Drafts for robots, sponsors and events (sub-project 14 Part B)

Approved 2026-12-02. This is an addendum to `2026-12-01-content-drafts-design.md`, which remains the
design: grants, the tray, drafts as saved copies, preview, the three publish steps, Live / Not on
site, alt text written where a photo is used. Part A built all of that for pages. This document adds
only what Part B decides on top of it.

## Why

The partner wants a student to be responsible for every public page, with a coach reviewing it.
Part A covered pages, and robots, sponsors and events are the rest of the public site.

## What Part B builds (from the spec, unchanged)

- **A `published` column on robots, sponsors and events.**
  - It is the content domain's first migration, version 2, guarded on `pragma_table_info`.
    Existing rows are set to 1, so nothing visible changes on the day this ships.
  - Every public read filters on it: the robot list and robot pages, the sponsor list, the
    schedule and Upcoming Events. A robot that is Not on site is the ordinary 404.
  - `--export-content` writes the flag and the seed loader reads it.
- **Drafts in the three editors.** Each editor gets the same parts the page editor has:
  - the banner and the Live / Not on site pill;
  - the bottom bar: Discard draft…, Preview, Save draft, Publish…;
  - the "This robot / sponsor / event" block: Unpublish… and Delete…;
  - preview and publish, and discard checked against the draft's version.

  A new item starts Not on site with a draft, so no "Untitled robot" is live from the moment it is
  created.
- **Images.**
  - The picker offers placements for a robot's hero (`robot-hero`) and a sponsor's logo
    (`sponsor-logo`). Drafters see the tray and are asked for alt text as it is used there.
  - A robot's gallery (the album named by its slug) is edited inside the draft.
  - A slug change moves the album on publish, through `move_robot_album`.
- **Access.**
  - `admin::may_open` opens `/admin/robots`, `/admin/sponsors` and `/admin/events` to a drafter,
    along with each item's editor and its `/preview`.
  - The worklists, the drafts list and `collect_draft_references` gain a label for each kind.
- **A coach edits through the same draft.** "Save & publish…" makes a one-step fix possible, as it
  does on pages. Part B's bar replaces the "nothing to save" Save button that the admin polish gave
  these three editors.

## Decided here

### Order of the work

1. **Extract the editor frame before anything else.** The page editor's bar (with its
   `ui::follow_dirty` wiring and labels), the banner, the "This …" block and the confirmation host
   move into a shared piece in `src/admin/`, and the page editor is rebuilt on it.
   - The confirmation host is a `ui::modal_dialog` with JavaScript, and the inline
     `#editor-confirm` box without it.
   - The page editor's existing e2e tests (`page-drafts.spec.ts`, `drafts-visitor.spec.ts`) must
     pass unchanged.
   - Then the frame's a11y states are registered once, and each editor adds only its own.
2. **Lift the publish sequence out of the page.** `draft_publish.cpp`'s media step
   (`plan_media` / pending → publish → flip / undo) and its album step leave the file's anonymous
   namespace. Each kind gets its own content step, under the same order and `publish_outcome`:
   History is recorded first, and the media step is undone if the content step fails. There is one
   sequence, never a second copy.
3. **The `published` column and the public filters**, with the migration, export and seed.
4. **The three editors on the frame:** robots first, because it carries the gallery and the slug
   move; then sponsors, because the logo placement and the tier and order fields are in the draft;
   then events.
5. **Routes, worklists, the drafts list labels, and docs.**

### Approaches considered

- **A shared frame, chosen.** One copy of the bar, the confirmations and their no-JavaScript
  forms. Part A's reviews found most of their defects in exactly these parts.
- **Copying the page editor's parts into each editor, rejected.** It would make four copies of the
  most-fixed code. `docs/future-work.md` ("The editor's bar and confirmations, shared before
  Part B") recorded this before Part B began.

## Left to the builder

- The frame's exact interface: callbacks or a small host interface.
- File names.
- How each kind's snapshot is diffed for the Publish confirmation's "what changes" list.
- The wording of per-kind labels, in American spelling.
