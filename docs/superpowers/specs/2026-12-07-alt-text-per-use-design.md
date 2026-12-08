# Alt text per use — design

**Status:** design, 2026-12-07. From `docs/future-work.md`, "Alt text per use" (the drafts design's
option B, deferred).

## Why

Alt text says what a picture is meant to convey where it is shown, so one photo may need different
words in two places: "Tim lifting a crate at the 2026 regional" on Tim's page, "Our team at the 2026
regional" on the home page. Today an image carries one alt text and one credit in the image list, every
place shows those, and publishing a draft rewrites them for every place at once (a sponsor's logo
published with new words changes them on every card that shows it). Moving the description to the place
an image is used fixes both.

## Goals

- **Every place an image is shown carries its own description**: alt text, credit, and a **Decorative**
  tick. A place is described (non-empty alt text) or decorative (drawn with `alt=""`, no description
  asked for). A place with neither is **undescribed**: never drawn publicly, and listed on the worklist.
- **The image no longer carries alt text or credit** (the partner's choice, option 2): an upload asks for
  neither, `/admin/media` shows neither, and choosing an image for a place asks for its description there.
- **Descriptions stay tier 2** (the partner's choice, option 1): they live in the image list
  (`media/manifest.json`, gitignored), keyed by place. Content tables and `content/*.json` keep only the
  image key a place uses, so `--export-content` never writes a student's name into git.

## The places

| Place | Its key (the builder may choose the spelling) | Edited in |
|---|---|---|
| A page section's own image | page slug + section id | the page editor |
| A robot's main photo | robot id | the robot editor |
| A sponsor's logo | sponsor id | the sponsor editor |
| A photo in an album (a page gallery, a robot gallery, the Media page's year albums) | album name + image key | the album editor (`album_draft_editor`) in a draft; the gallery entry form on `/admin/media` for a direct add |
| A coach's photo | staff id | People (`/admin/media/people`) |
| An alumni photo | alumni id | People |

A place's key must not change when its words do; it uses stable ids, never titles. Where a robot's
album is named by its slug, the album place follows the album (below).

## Decisions

- **The fields.** Each place's editor shows, beside its image control: **Alt text** (`aria-required`
  unless Decorative is ticked), **Credit** (optional), and **Decorative** (`ui::form_checkbox`, "Decorative
  (screen readers skip it)"); ticking Decorative hides and clears Alt text (as `part_toggle.js` does for
  the event pickers). `placed_image_field`'s Alt text and Credit, today only for tray photos, become
  these fields for every image. The words: "Describe what this image shows here." under Alt text.
- **Drafts.** A draft's placements already hold alt text and credit per place; they gain `decorative`.
  Publishing writes the draft's places' descriptions into the image list **for those places only**
  (`rewrite_alt_texts` becomes a per-place write), so nothing else changes. Unsaved copies hold them
  the same way. A drafter must describe (or tick Decorative for) every place in a draft before Save draft,
  as a tray photo needs its alt text today (`draft_checks.hpp`).
- **Renames and moves carry descriptions.** A page's slug change, a robot's slug change (its album
  moves, `move_robot_album`), a section's or card's move keep their descriptions; the write that renames
  moves the manifest's places in the same step that already rewrites the manifest.
- **Deletes.** Deleting a place (a section, a card, a robot, a sponsor, a person, an album photo)
  deletes its description. A person-photo takedown removes the person's place with their photo, and the
  backups purge as today.
- **A direct album add.** `/admin/media`'s gallery entry form (how the Media page's year albums are
  filled, outside any draft) gains the same three fields, and refuses a save with neither alt text nor
  Decorative ("Describe this photo, or tick Decorative."), as Save draft does (my call, from the builder
  check).
- **Publish checks too.** Publish runs the same "every place described or decorative" check as Save
  draft (one function in `draft_checks.hpp`, shared), so a draft or unsaved copy saved under the old
  rules cannot publish an undescribed place; it is refused with Save draft's sentence until edited. Old
  drafts are not rewritten (my call).
- **History and export.** A History revert restores content and not descriptions; a reverted place whose
  description no longer exists is drawn as **undescribed**, which the admin "Missing description"
  worklist (below) shows, and the public page draws nothing for it (like an unresolved key) until a coach
  describes it. `--export-content` writes no descriptions; the seed loader reads none.
- **The startup gate** (my call, from the builder check) refuses only a malformed place entry in the
  manifest: one with empty alt text and Decorative unticked, or a key that does not parse. A place with
  no entry is undescribed, which is allowed: the site boots, draws nothing for it publicly, and lists it.
  So a History revert, a fresh seed, or a restored section with a new id never stops the boot, and the
  gate needs nothing from the content database.
- **The worklist.** The overview gains a "Missing descriptions" tile and
  `/admin/worklists/descriptions`, listing every place whose image resolves but which has neither alt
  text nor Decorative, each with a link to its editor.
- **The migration.** Once, at startup: for every place that uses an image today, copy that image's
  current alt text and credit into the place (Decorative unticked); then remove `alt` and `credit` from
  the image entries. A manifest backup is taken first, as every manifest write does. It is idempotent: a
  manifest that already has places is not migrated again.
- **The admin's own thumbnails** (the picker's tiles, `/admin/media`, the review popups, the worklists)
  use `alt=""` with the image's key and file name as visible text beside them (my call). The picker's
  search matches the key, the file name and the words of any place that uses the image (search only:
  choosing an image never fills its words in from another place). The review popups' "Alt text" fact
  becomes "Used in", each place with its words or "Decorative" or "No description".
- **What does not change.** Task attachments keep their own optional alt text. The photo tray stores no
  alt text (it never did). The public renderers keep reading only through `image_source`
  (`live_images`, `draft_images`, `withholding_images`), which gains the place to look descriptions up
  by.

## Non-goals

- Per-use descriptions for task attachments or document files.
- Per-card images in a cards section (a section has one image, its own).
- Suggesting a description from another place's.
- History entries for description changes.

## Anti-goals

- A student's name in `content/*.json`, an export, or History.
- An image drawn publicly with filler or no alt attribute.
- A publish changing the words of a place it did not touch.

## Testing

- Unit: the manifest reads and writes places; the migration (every place gets its image's old words,
  images lose theirs, run twice changes nothing); each renderer draws a place's own words and `alt=""`
  for Decorative; two places sharing one image show different words; publishing one sponsor's logo
  leaves another's words; a slug rename keeps descriptions; deletes remove them; the startup gate's rule;
  `--export-content` output contains no description.
- e2e: a coach gives one photo different words on two pages and a visitor's page shows each; Decorative
  renders `alt=""`; the worklist lists an undescribed place and its link opens the editor. The editors'
  new fields join `a11y-states.spec.ts`.

## Left to the builder

The place-key spelling, the manifest's exact shape, how `image_source` is handed a place, and the fresh
seed rule's exact form within the constraint above.
