# Drafts, review and the photo tray

Sub-project 14. A student can be responsible for a public page while a coach reviews it before it
goes out: edits are saved as a **draft**, previewed as the public page would show it, and put live
only by someone allowed to **publish**. Photos come in through a shared **tray** of unlisted
uploads, from students who may only upload, and reach the site when a draft that uses them is
published.

## Why

Today every content Save is live at once, only coaches and admins can edit content, and a new
robot or sponsor is on the public site from the moment it is created ("Untitled robot"). The
partner wants students to run the website (a media team, some with professional cameras from the
photography club) without a coach having to retype their work, and without anything a student wrote
or shot reaching the public before a coach has seen it. Publishing is a big deal and should look
like one.

It also fixes three things found while looking at the page editor:

- The page's Save sits between "Page details" and "Sections" though it saves both, so it reads as
  belonging to the details alone, and "Sections" crowds it.
- Save is enabled with nothing to save, and nothing shows that a save happened.
- Add section and Delete section write at once and rebuild the form from the database, discarding
  anything typed and not yet saved, without a word.

And publishing a page does not change the nav bar until the next page load, because
`northtown_app` builds the shell's nav once per session (`nav::build`, `northtown_app.cpp`).

## Goals

1. Two per-person grants, given by an admin in `/admin/accounts`' Manage popup: **May upload
   photos** and **May draft site content** (drafting includes uploading).
2. One shared draft per page, robot, sponsor and event; preview; publish; discard.
3. Every page, robot, sponsor and event is **Live** or **Not on site**. New ones start Not on site.
4. A shared photo tray: upload without a draft, browse it from the picker, use a tray photo in a
   draft, and have it listed when the draft is published.
5. Photos from a camera are accepted and shrunk on upload.
6. The person placing a photo writes its alt text (and caption) in context; the uploader writes
   none.
7. Album changes (adding and removing photos in a gallery) are part of the draft.
8. The editor's actions in a bar fixed to the bottom of the window (approved mockup A, below), with
   Save draft disabled when there is nothing to save and "Saved ✓" after a save.
9. Publishing or unpublishing a page updates this tab's nav bar at once.

## Non-goals

- Per-page or per-kind permissions. One drafting grant covers all four kinds.
- A "submit for review" step or notifications to coaches. A saved draft is waiting; the overview
  shows it. ("Ready for review" with a bell notice can be added later.)
- Alt text per use (option B below): recorded in `docs/future-work.md`, not built.
- Drafts for anything outside the four kinds: the media list, People (staff, alumni), the inbox,
  board settings, accounts.
- Updating the nav bar of *other* open sessions when a page is published. They see it on their next
  page load, as today.
- Merging two people's concurrent drafts. One draft, versioned; the second save is refused.

## Anti-goals (a failure even if it works)

- **Anything a drafter or uploader made reaching a visitor before someone with publish rights
  published it**: a draft's text, a tray photo, an album change, a new item.
- A drafter or uploader reading what they never could: the inbox (messages from the public), People
  (staff contacts, alumni), Accounts, History, or the alt text and captions of images no published
  page shows (staff and alumni photos among them; §4 has the picker's rule).
- A published page pointing at an image key the image list does not hold (the startup gate and the
  e2e unresolved-asset gate would both fire, and visitors would see a gap).
- Unsaved typing silently lost — the bug this replaces.

## Constraints

- Everything in `CLAUDE.md`'s hazards applies, notably: `<details>`/`<dialog>` not created in an
  Ajax update; no `JSlot` for client-only behaviour; `ui::form_checkbox` for every checkbox (the
  grants, Published); `bookmarkUrl` / `ui::page_link` for links that may open in a new tab
  (Preview); `ui::add_button` for every button; colour roles and contrast pairs for the new
  Live / Draft pills and the bottom bar; every new popup through `ui::modal_dialog`; every new
  state in `e2e/specs/a11y-states.spec.ts`.
- **Without JavaScript every action still works**: Save draft is always enabled (the server cannot
  know what is typed), Publish and the confirmations are pages, Preview is a link. *(Amended during
  build: Publish, Unpublish, Discard draft, Delete page and Delete section confirm in an inline box
  at the top of the form without JavaScript, as the Photos tab and `/admin/media/tasks` do, not on
  pages of their own; there are no `/publish`, `/unpublish` or `/delete` routes.)*
- **No public query may learn about drafts.** Public renderers keep reading the live tables.
- `media/` is outside git; the tray lives there.
- Mail stays optional; nothing here sends mail.

## Approaches considered

1. **A draft is a saved copy, as a History entry is** — *chosen.* One row per item holding the
   item's full serialized state (`admin::to_json`, as `content_revision` already stores), plus its
   album changes and tray-photo uses. Preview parses and draws it; publish applies it the way a
   revert does. Public queries are untouched, so a draft cannot leak.
2. **Draft rows beside live rows** (a draft flag on page, section, robot, sponsor, event). Preview is
   free, but every public query, the export and the worklists must filter, and one missed filter
   publishes a student's unreviewed text.
3. **Drafts as pending History entries.** Reuses the most, but History stops meaning "what
   happened", and revert, the History screen and Recent changes must all learn to skip them.

1 keeps the risk in one place; 2 and 3 spread "is this a draft?" through code that works today.

Alt text, two models:

- **A — alt text belongs to the image** (today's model), written by whoever first places a tray
  photo, saved into the image list on publish; re-using a listed image shows its alt text and
  lets the drafter change it (the change is part of the draft). *Chosen*, to hold scope.
- **B — alt text belongs to each use** (section, robot hero, sponsor logo, album photo), so one
  photo can be described differently in two places. The right model; it touches every image
  renderer, the manifest format and the startup gate. Future work. **Build A so that B only
  changes the image layer**: the draft stores each placed photo's alt text *with the placement*
  (the section / hero / logo / album entry it belongs to), and publish copies it onto the image
  entry. Under B, publish would keep it on the placement instead.

## Design

### 1. Permissions

Two new capabilities, both per-person grants OR-ed into the session's set exactly as
`edit_attendance` is (never returned by `capabilities_for()`; see the comment on `edit_attendance`
in `src/auth/capability.hpp` for why):

| Capability | Grant (on the account) | What it allows |
|---|---|---|
| `upload_photos` | "May upload photos" | The tray: upload, browse, delete one's own unused uploads. |
| `draft_content` | "May draft site content" | The four editors in draft mode, preview, discard, create new items; **implies `upload_photos`** (the session gets both). |

`administer_site` (coach, admin) holds everything a drafter can plus **publish, unpublish, delete,
revert**, and keeps every screen it has today. Coaches and admins therefore never need the grants;
the Manage popup offers them only on accounts whose role lacks `administer_site`. *Which roles may
be given them (student, mentor, parent?) is the builder's call; at least student.* Granting is an
admin-or-coach action under `manage_users`, logged in `auth_event` like the attendance grant.

Stored as two columns on `auth_user` (auth migration version 6, each guarded on
`pragma_table_info`, default 0).

What a drafter sees in `/admin`: the tab bar shows **Pages, Robots, Sponsors, Events** and a new
**Photos** tab (the tray); Overview shows only the drafts tile. An uploader without
`draft_content` sees only **Photos**. Every other admin path stays the ordinary 404 for them, as
today for anyone without `administer_site`. Every write re-checks the actor at the press
(`admin::refresh_actor`, `content_write_refusal` or its draft-specific sibling), as every admin
write already does.

### 2. Live and Not on site

`page.published` exists. Robots, sponsors and events get a `published` boolean, added by the
**content domain's first migration (version 2)**, guarded on `pragma_table_info`, existing rows set
to 1 so nothing visible changes on the day this ships. Every public read of a robot, sponsor or
event filters on it: the robot list and robot pages (Not on site is the ordinary 404, as an
unpublished page is), the sponsor list, the schedule and Upcoming Events. An administrator may
still preview a Not-on-site item, as they can an unpublished page today. `--export-content` writes
the flag; the seed loader reads it, defaulting to published when absent.

A new item (any kind, created by a drafter or a coach) starts **Not on site with a draft**; the
first Publish puts it live. **Unpublish** (publish rights only, confirmed) takes a live item off
the site and keeps it, and any draft, in the editor. Both are History entries
("Published …", "Unpublished …").

### 3. Drafts

A new table `content_draft` (new domain `draft`, or within `revision` — builder's call), one row
per item at most:

- `entity_kind`, `entity_id` (unique together)
- `snapshot_json` — the item as the draft has it, in `admin::to_json`'s format, plus, for a page,
  each section's id (so a draft can say which live section it edits, adds or removes; the format
  gains an optional `id` the revert path ignores)
- `based_on_revision` — the latest `content_revision` id for the item when the draft was started
- `album_changes_json` — photos added to and removed from albums (§5)
- `placements_json` — each tray photo or re-described listed image the draft places, with the alt
  text and caption written for it (§4, and the option-B note above)
- `saved_by`, `saved_at`, `created_by`, `created_at`, `version`

Behaviour:

- **Save draft** writes the row (insert or update, version-checked: a stale version is refused with
  the editors' usual "someone else changed this" report, and the form is not overwritten). The
  first Save draft on a live item with no draft starts one from the live state plus what was typed.
- **Add section / Delete section / reordering** change the draft, never the live page, and keep
  what is typed: they save the form's current values into the draft first, then add or remove,
  then rebuild from the draft. Delete section stays confirmed.
- **Preview** is a page, `/admin/<kind>s/<key>/preview` (exact paths: builder's call, through
  `admin_routes.hpp`), that parses the draft and draws it with the public renderer the live item
  uses, inside a clearly marked frame ("Preview of a draft — not on the site"). Tray photos resolve
  in it (§4). Opened with `ui::page_link` so it works in a new tab and without JavaScript. Visible
  to anyone who may open the editor.
- **Publish** (publish rights) runs in three steps, because the manifest is a file and content is
  in SQLite and the two cannot share a transaction. **An image key the published content names
  must be listed before the content naming it is live.** *(Builder-check answer, my call.)*
  1. **Media, first.** Under the manifest's write hold, list each tray photo the draft places
     (its file moved `media/tray/` → `media/img/` through the existing pending → publish → flip
     sequence, its placement's alt text, credit and, in an album, caption), and apply any alt-text
     rewrites of listed images. Nothing shows these yet: no live content names a new key. (A
     moved file is reachable at `/asset/img/<file>` from this moment, since Caddy file-serves it;
     neutral keys and file names (§4) make that harmless.) If this step fails, nothing is
     published and the editor says why.
  2. **Content.** One immediate transaction, in the order the revert path uses: record the current
     live state as a History entry with a summary from the existing `describe_*_change`
     ("Changed title and section content"), prefixed with the draft's author when it is not the
     publisher ("Published Ava Quill's draft: changed …"); apply the snapshot; set Live. If it
     fails, **step 1 is undone** (the files moved back to the tray, their tray rows kept, the
     manifest entries removed and any alt-text rewrite restored), and nothing is published.
     *(Amended during build: the History entry is recorded first, on the revision store's own
     connection, before the content transaction opens, as a revert's is; a publish it cannot
     record undoes step 1 and does not happen. A content write that then fails leaves that entry,
     whose snapshot is still the live state, as a failed revert does; step 1 is undone.)*
  3. **Album changes, last**, because an album change shows at once on every live gallery using
     that album. If this step fails, the content stays live, the draft is kept holding only its
     album changes, and the editor says the gallery was not updated and offers Publish again.
  Then delete the draft. Each media step leaves a valid manifest, as `media_store` does today.
- **Save & publish** is Save draft then Publish in one press.
- **Publish asks first**, in a `ui::modal_dialog` (or a page without JavaScript): what will change
  (the summary), and a list of every field still holding a NEEDS-INPUT marker
  (`content::is_needs_input`), each saying what a visitor will see instead (the field is dropped,
  or — for a page title or robot name — the whole page is the 404). Publishing with markers is
  allowed; the list is a warning. *(Amended during build: it also lists each key the draft
  introduces that is neither in the image list nor in the tray — "Not in the image list yet: <key> —
  the section shows nothing until it is added." — which is publishable, as a live edit naming such a
  key is. The confirmation carries the draft version it described: a draft saved again meanwhile,
  or one saved where there was none, is refused ("…so nothing was published. Look it over, then
  publish again."), and the published draft is discarded only at that version, so one saved during
  the publish is kept.)*
- **Discard draft** (confirmed) deletes the row; tray photos it used stay in the tray. A drafter may
  discard any draft (it is shared); *builder may restrict to the draft's creator if that reads
  better in testing*.
- **Delete** (publish rights) deletes the item and its draft, as today, recorded in History.
- **A revert from History while a draft exists** reverts the live item and leaves the draft; the
  editor's banner then says "The page has changed since this draft was started. Publishing the
  draft replaces the current page." (detected by `based_on_revision` no longer being the latest,
  which any recorded change to the live page does, not only a revert, hence the neutral wording).
- **Every image worklist counts drafts**: a key a draft uses is not Unused; a tray photo a draft
  uses is listed in Unlisted as "in a draft (FRC page)" with delete refused while it is; a key a
  draft names that nothing holds is Missing, labelled as the draft's; NEEDS-INPUT in a draft is
  listed under Needs input as the draft's. A takedown (deleting a person, "Also delete their
  photo") must check drafts as well as live content before deleting a file.

### 4. The photo tray

- **Where**: tray files in `media/tray/` (created on first upload, outside git like the rest of
  `media/`), one row each in a new `photo_tray` table: file name, generated key, uploader, uploaded
  at, original file name, pixel size. *Separate from `media/img` so "unlisted because it is in the
  tray" and "unlisted because someone copied a file in by hand" stay distinguishable; builder may
  choose otherwise if the existing `find_unlisted_files` makes the merge cleaner.*
- **Upload** (the new Photos tab; several files at once; JavaScript-free form too): the existing
  `accept_upload` rules **except alt text** — sniffing, `strip_metadata`, SVG cleaning — then the
  resize (§6). No alt text, no caption, no key asked for. **The key and stored file name are
  neutral, never derived from the uploaded file's name** (`photo.2026-12-01-3`: upload date and a
  counter, unique against the manifest, the tray and every draft), because a key ends up in tier-1
  fields, History and `--export-content`, and a file named after a student would put their name
  there permanently. The original file name is kept only on the tray row, for the Photos tab.
  *(Builder-check answer, my call.)*
- **Browse**: the Photos tab lists the tray newest first, thumbnails, uploader and date, which
  drafts use each, and Delete (own unused uploads; anyone's for publish rights).
- **Serving**: tray files are served only through an app resource gated on `upload_photos` or
  `draft_content` or `administer_site`, re-checked per request, contained by
  `media::resolve_within`, sniffed before serving (the `/unlisted/` rules). It is a fourth path that
  **must reach the app over the reverse proxy and never be file-served** — a claimed prefix in
  `paths::claimed_prefixes`, the `Caddyfile` checked, `docs/known-issues.md` updated. The public
  never sees a tray file; a preview of a draft shows them because the previewer holds one of those
  capabilities.
- **The picker**: the Choose tab shows the tray to drafters (and coaches), marked "Not yet on the
  site". **Which listed images a drafter sees** (decided by the partner): only those that
  published content already shows, whose alt text is already in public HTML, plus the tray and
  images other drafts place. *(Amended during build: "images other drafts place" is narrowed to
  tray photos, because a listed image a coach places in a draft would otherwise show its picture and
  alt text to every drafter. A drafter sees what published content shows plus the tray; a hidden key
  a coach placed in a draft stays hidden, drawn in the drafter's preview as a stand-in, and a drafter
  saving that draft keeps the hidden key the saved draft already holds for that section without
  seeing it.)* Staff and alumni photos and images nothing published uses are not shown to a drafter; coaches see every listed image, as today. Choosing a tray photo, or a listed
  image, asks for **alt text as used here** (prefilled from the image list for a listed image,
  empty for a tray photo; required before Save draft for a tray photo), **credit** (empty by
  default; not filled from the uploader, since crediting a student publicly is the drafter's
  choice), and, only when the placement is an album photo, **caption** (captions exist only on
  album rows, `media_item.caption`; a section image, hero or logo has no caption). Under model A a
  rewritten alt text reaches every place the image appears once published, so the picker names
  those places ("Also shown on: Home, FRC"). Coaches keep today's Add tab and existing behaviour.
  *(Credit and caption: builder-check answers, my calls.)*
- **On publish**: each tray photo the draft places becomes a manifest entry under its key with the
  placement's alt text and caption, its file moved from `media/tray/` to `media/img/` through the
  existing pending → publish → flip sequence, and its tray row deleted. A tray photo placed by two
  drafts is listed by the first publish; the second publish sees it listed and only applies its own
  alt-text change if any.
- **Uploads by coaches through the existing Add tab** keep going straight into the image list, with
  alt text, as today (but resized, §6).

### 5. Albums in drafts

A gallery's album is a tag on each manifest image. In a draft, the page editor's "Add image to
this album" (and removing a photo from the album) records the change in `album_changes_json`
instead of writing the manifest; Preview shows the album as the draft has it; Publish applies it.
A robot's gallery (the album named by its slug) works the same from the robot editor, and a slug
change in the draft moves the album on publish, through `move_robot_album`.

**Every album change made in an editor goes into the draft, coaches' included**; a coach who wants
it live at once uses Save & publish. Albums are shared (a gallery section names one by free text,
and several pages may show the same album), so publishing one item's draft can change another live
page's gallery: the publish confirmation names every other live page showing an album the draft
changes. *(Builder-check answer, my call.)* The media list's own album editing on `/admin/media`
(coaches only) stays immediate, as today.

The drafter's view of an album lists its photos without the captions of photos the picker would
not show them (§4).

### 6. Shrinking uploads

Raster uploads (JPEG, PNG, WebP; never SVG) up to **40 MB** are accepted, then, when the long side
exceeds **2400 px**, scaled to 2400 px, after applying the camera's orientation and converting to
sRGB, and re-encoded in the same format (JPEG quality ~85). Applies to every upload path (tray, the
picker's Add tab, `/admin/media`). The 8 MB `max_upload_bytes` becomes the limit on the *stored*
file; the 40 MB limit on the received one. SVG's 1 MB stays.

This needs an image library; the repository decodes no pixels today (`strip_jpeg` and friends
rewrite containers). **My call: libvips** (Ubuntu 24.04 ships 8.15; it does orientation, ICC to
sRGB, high-quality downscaling and all three formats, streaming, without holding a 40 MB camera
file's full bitmap in memory). Decoding untrusted images is new attack surface: bound the pixel
count before decoding (refuse over, say, 100 megapixels), and *the builder decides whether decoding
runs in a short-lived child process*. **libvips 8.15's API only**: the Docker runtime is Ubuntu
24.04's 8.15 while a development host may have newer (26.04 has 8.18), so, as with libxml2 2.9,
nothing newer is called and the resize tests are run once in an `ubuntu:24.04` container. The
Dockerfile gains `libvips-dev` (build) and the runtime library; the README's dependency list gains
it too. Re-encoding drops all metadata anyway; `strip_metadata` still
runs first so a refusal is the same as today's.

### 7. The editor

Approved mockup **A** of three (2026-12-01; the others were a publishing panel beside the form and
a toolbar fixed to the top), for all four editors:

- **Banner** at the top when a draft exists: "Draft — Ava Quill saved this Nov 30, 7:12 pm. The
  live page has not changed. *Preview the draft*" — and the older-version note from §3 when it
  applies. A Live / Not on site pill beside the item's name.
- **Bottom bar**, fixed to the bottom of the viewport while the editor is on screen (the task page's
  sticky save bar is the precedent): a status on the left ("Unsaved changes", "Saved by you, 7:41
  pm", "Published by you, 7:45 pm"), and on the right **Discard draft…** (destructive; only when a
  draft exists), **Preview**, **Save draft**, **Publish…** (primary; publish rights only).
- **Publish's label says what it does**: "Publish draft…" with no unsaved changes and a draft;
  "Save & publish…" with unsaved changes; disabled "Published ✓" right after publishing; disabled
  "Publish…" with nothing new. Not-on-site items say "Publish…" / "Put on the site…" — exact
  wording builder's call, consistent across kinds.
- **Save draft** is disabled when there is nothing unsaved, and reads "Saved ✓" (disabled) right
  after a save until the next change. "Nothing unsaved" is tracked by the browser marking the form
  dirty on input and the server cleaning it after a save, as the task quick look's dirty marking
  does; without JavaScript Save draft is always enabled.
- **"This page" block** at the very end of the form, separated from Sections: the Live / Not on site
  state, **Unpublish…** (or nothing, when not live) and **Delete page…**, both destructive and
  confirmed, publish rights only.
- **Spacing**: "Page details" and "Sections" are visibly separate groups (a rule or a gap of at
  least the space between sections), so nothing reads as belonging to the wrong group.
- **Published checkbox removed** from Page details; publishing is the button.
- Leaving the editor with unsaved changes gets the **browser's own "Leave page?" prompt**
  (`beforeunload`, set while the form is dirty), for every way out: a link, the admin tabs, back,
  closing the tab. It cannot carry our wording; one mechanism that covers every route is worth
  more than our wording on some of them. *(Builder-check answer, my call.)* An in-session admin tab
  press (`ui::in_session`) does not unload the page, so it must check the dirty mark too and ask
  before navigating; how it asks is the builder's call.
- Phones: the bar wraps to two rows, Publish on its own row; nothing scrolls sideways
  (`no-sideways-scroll.spec.ts` gets the new routes).

### 8. The nav bar

After Publish, Unpublish or Delete of a page (or a Save & publish that changes its title, nav label
or order), the shell's public nav is rebuilt in this tab from `load_pages(false)` — `site_shell`
gains a way to replace its nav items. Other sessions update on their next page load.

### 9. The overview

A **"Drafts waiting for review"** tile under Needs attention when any draft exists, linking to
`/admin/worklists/drafts`: each draft's item, kind, Live / Not on site, who saved it last and when,
and how many tray photos and NEEDS-INPUT markers it has, each row linking to its editor. Drafters
see this tile too (their Overview shows only it).

## Testing

- Unit: draft save / version refusal; publish ordering (media listed before content, a failed
  media step publishes nothing); every public query ignoring drafts and Not-on-site items; key
  generation; worklists counting drafts; the resize (orientation, sRGB, size bound, pixel bound);
  the capability grants (never from `capabilities_for`, drafting implying uploading).
- E2E: a drafter drafts, uploads, places a tray photo with alt text, previews, cannot publish; a
  coach publishes; a visitor sees nothing until then (text, photo, album, new item); a drafter's 404s
  on every other admin route and on `/unlisted/`; the tray resource's 404 for a visitor; the nav
  updating; Save draft's disabled / "Saved ✓" states; Add section keeping typing; without
  JavaScript, the whole flow. Every new state (banner, bar states, publish confirmation with
  NEEDS-INPUT list, picker alt-text step, Photos tab, drafts worklist) in `a11y-states.spec.ts`.

## Phasing

Build in two parts, each mergeable:

- **Part A — pages**: grants, the tray, resizing, drafts and the editor for pages, albums from the
  page editor, preview, publish, the nav, the overview tile, worklists.
- **Part B — robots, sponsors, events**: their `published` column and filtering, drafts in their
  editors (the same parts), robot galleries.

## Left to the builder

Exact paths, table and column names, the domain the draft table lives in, wording of labels and
confirmations (American spelling), which non-coach roles may hold the grants (at least student),
whether decoding runs in a child process, tray storage location if merging with unlisted reads
better, and whether Discard is limited to the draft's creator.

## Recorded elsewhere

- `docs/future-work.md` gains **"Alt text per use"** (option B above), when this spec is committed.
