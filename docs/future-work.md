# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Ask before removing a password

**From:** the button system's final review, which made My account's "Remove password"
(`remove-credential`, `members_section.cpp`) destructive but left what it does unchanged. Today it
never renders (`can_remove_credential` always says no, because a password is the only way to sign
in) and has no handler. Build it with the second sign-in method that would let it render, and have
it ask first the way "Remove my email" does: in place, naming what stops, Keep it first and taking
the focus, and a confirming press within a second of the question ignored (spec
`2026-11-30-confirm-remove-email-design.md`). Its state goes in `e2e/specs/a11y-states.spec.ts`.

What is ready for it: `user_db::can_remove_credential()` is a real, tested function that always says
no today, so the second method is additive. Change that one body to "more than one credential is
present", implement `unset_password` behind it, and the control renders without `members_section`
changing. `has_usable_credential_locked()` is the one term a second method extends (see "Changing a
password, and signing out elsewhere" in `docs/known-issues.md`).

## Format the tree, then format automatically

**From:** the audit of known-issues' debt list (2026-11-30), which took option (b) for
`clang-format`: the config describes a style this repository has never followed, and nothing runs it.
When the repository gets its own remote: choose a real `ColumnLimit`, reflow the whole tree in one
commit on a quiet branch (no other change in it), correct the alignment and brace options the
known-issues entry lists, and format automatically from then on (a hook or a CI check). Then remove
the warning at the top of `.clang-format` and the "By design" entry.

## Drafts for robots, sponsors and events (sub-project 14 Part B)

**From:** the drafts design (spec `2026-12-01-content-drafts-design.md`, "Phasing"). Part A built
drafts for pages only. Part B gives robots, sponsors and events the same: a `published` column
(the content domain's first migration, version 2, guarded on `pragma_table_info`, existing rows set
to 1 so nothing visible changes), every public read filtering on it (the robot list and pages, the
sponsor list, the schedule and Upcoming Events; Not on site is the ordinary 404), `--export-content`
writing the flag and the seed loader reading it; drafts in the three editors with the same banner,
bottom bar, "This" block, preview, publish, unpublish and discard; a new item starting Not on site
with a draft (no more "Untitled robot" live at creation); the picker's placements for a robot's hero
(`robot-hero`) and a sponsor's logo (`sponsor-logo`); and a robot's gallery (the album named by its
slug) edited in the draft, a slug change moving the album on publish through `move_robot_album`.
Until then `may_open` keeps `/admin/robots`, `/admin/sponsors` and `/admin/events` from drafters.

What is ready for it:

- **`image_source`** (`src/media/image_source.hpp`): every page section renderer already takes one,
  and `draft_images` (tray photos, placement alt text, album changes) and `withholding_images` (a
  drafter's stand-ins) wrap any of them. A robot or sponsor renderer that takes an `image_source`
  previews a draft through the same overlay; `draft_images::placement_for` matches `section:` and
  `album:` placements today and needs the `robot-hero` and `sponsor-logo` cases that
  `draft_payload.hpp` already names.
- **`draft_db` is kind-agnostic**: `content_draft` is keyed on `(entity_kind, entity_id)`,
  `draft_payload` and `image_keys_of` read any kind's placements and album changes (only the
  snapshot's sections are read for a page), and `snapshot_json` is `admin::to_json`'s format, which
  already covers all four kinds. The worklists' `collect_draft_references` and the drafts list skip a
  non-page draft today; they gain a label per kind.
- **The publish steps** (`src/admin/draft_publish.cpp`): the media step (list tray photos through
  pending → publish → flip, rewrite alt text only where a person changed it, undo on a later
  failure) and the album step do not depend on the page; lift them out of the file's anonymous
  namespace and add a content step per kind, recorded in History first as the page's is.
- **The routes** (`admin::may_open`) open a drafter's paths by a list; add the three editors and
  their `/preview` there.

## The editor's bar and confirmations, shared before Part B

**From:** sub-project 14 Part A, where the page editor grew the bottom bar (status, Discard draft…,
Preview, Save draft, Publish…, with `form_dirty.js` driving its labels), the banner, the "This page"
block and one confirmation host (a `ui::modal_dialog` with JavaScript, the inline `#editor-confirm`
box without) inside `page_editor.cpp`. Part B needs the same in three more editors. **Extract them
first**, into a shared editor frame (the bar, its dirty wiring and labels, the banner, the
confirmation host and its no-JS box) that the page editor then uses, before the robot, sponsor and
event editors are written against it; otherwise Part B makes three copies of the part that already
had the most fixes. The a11y states for the bar, banner and confirmations then cover the frame once
plus one per editor.

## Alt text per use

**From:** the drafts design (spec `2026-12-01-content-drafts-design.md`, option B), which kept alt
text on the image (option A) to hold scope. Alt text depends on what an image is meant to convey
where it is used, so one photo may need different descriptions on two pages. Move alt text (and
credit) from the image list's entry onto each use: a section's image, a robot's hero, a sponsor's
logo, an album photo. That changes every image renderer, the manifest format and the startup
alt-text gate (which would check each use instead of each image), and needs a migration that copies
each image's current alt text onto every place it is used.

What is ready for it: drafts already store each placed photo's alt text with its placement
(`placements_json`), and publishing copies it onto the image entry. Under per-use alt text,
publishing keeps it on the placement instead, so the draft side does not change.

## Replying to a contact message from the site

Today (spec `2026-12-02-admin-polish-design.md`) "Reply by email" opens the coach's own mail app. The
next step, if the team wants a shared record of who answered and what they said: a reply box on the
message, sent through the outbox from `NORTHTOWN_SMTP_FROM` with a `Reply-To` of the team address
(the mail layer has no `Reply-To` yet), stored in a new contact table under the message (a contact
migration, guarded on `sqlite_master`), shown to every inbox reader, and marking the message handled.
Offered only when mail is configured. Inbound mail threading was considered and rejected: new
infrastructure and spam handling for little over this.
