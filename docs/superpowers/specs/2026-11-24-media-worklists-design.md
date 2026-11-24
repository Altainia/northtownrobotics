# Media worklists and the image picker (project C) — design

The third of three projects from the partner's 2026-11-24 findings (A: quick fixes, merged;
B: dark theme, merged; C: this).

## Intent

The admin dashboard tells a maintainer that images need attention but gives them no way to
act on it. Two of its lists are each a single comma-joined paragraph
(`src/admin/dashboard_view.cpp`, `dashboard-unresolved` and `dashboard-orphans`). With many
entries they are hard to read, and fixing one means leaving the dashboard, finding the right
screen, and then finding the dashboard again for the next one. The partner wants a worklist:
each problem is one row, each row has the action that resolves it, and finishing one leaves you
on the list, ready for the next.

The same need shows up wherever an image key is typed by hand: the robot hero, the sponsor
logo, page sections, and alumni photos. A maintainer has to know or look up the exact
key. The partner wants an image picker in each of those places that can either choose an
existing image or add a new one on the spot.

Behind this is due diligence. The media store holds student photographs. An image file that
nothing uses, or that has fallen out of the image list, should be easy to find, look at, and
delete, so that unwanted pictures of students are not left on the server by default.

### A gap found while designing this, which this project closes

The dashboard says image files with no manifest entry "are not served". **That is false.**
`media_resource` (development) serves any file under `media/img/` by its filename, without
looking at the manifest, and in production Caddy file-serves `/asset/img/*` straight from disk.
Two things leave such files behind today:

- `/admin/media`'s Delete removes the manifest entry and leaves the file at the address it was
  published under (its own confirmation says so).
- `accept_upload` writes the file before the manifest entry, on purpose, so a failed manifest
  write leaves the file in `media/img/`. Its filename comes from the key
  (`media::filename_for`), so it is guessable.

The partner chose to close this at the source (see Approaches).

## Goals

- The dashboard shows **three worklists**, each a real list with one row per problem and the
  action that resolves it beside it.
- Resolving a row happens **in a popup**, and afterwards the maintainer is back on the list
  with focus on the next row.
- **Every image-key field** in the admin gets a "Choose image…" picker: choose an existing
  image, or add a new one.
- **An image file is publicly reachable only while it is in the image list.** New uploads are
  not reachable before their entry is saved, and removing an entry removes the file.
- A maintainer can look at, delete, or adopt (add to the image list) a file that is not in the
  image list, **without shell access to the server**.
- Every popup state is reachable from the axe state registry and scanned in both themes.

## Non-goals

- Serving images through the app in production. Caddy keeps file-serving `/asset/img/*`, which
  is fast and already has its security headers.
- A general media library or gallery editor. `/admin/media` keeps its current Assets and
  Gallery entries sections; only its Delete changes.
- Bulk actions ("delete all unlisted files"). Each file is looked at and deleted one at a time,
  which is the due diligence.
- Editing alumni records from the picker. The picker only fills in the photo key.
- **Staff photos.** Staff entries have no photo field today (`staff_entry` has no `asset_key`),
  and adding one would mean a manifest schema change and a public rendering change. Staff
  are not image references and have no picker. *(Builder check finding; settled as out of
  scope.)*
- **A picker or re-pointing for gallery entries.** They are created on `/admin/media` from an
  existing image, and an entry is identified by its key and album together, so re-pointing
  one changes which entry it is and can collide with another. Gallery entries count as uses,
  and a dangling one is shown as a missing image, but changing it stays on `/admin/media`.
- **Checking gallery sections' album names.** See "What counts as a reference" below.
- Undo for any delete.
- The header wrap at 1280px. It is a separate open question.

## Anti-goals (would make this a failure even if it "works")

- **A worklist that loses your place.** If finishing a row drops focus to `<body>` or the top of
  the page, the popup has not done its job.
- **An editor that loses typed edits** because the picker was opened.
- **A preview of an unlisted file that anyone but a site administrator can open**, or that a
  browser or proxy caches. The file may be a student photograph that was never meant to be
  published.
- **A delete that removes a file another image-list entry still names.**
- **A control that does nothing without JavaScript.** Without JavaScript a row's action may
  take the maintainer elsewhere or explain what JavaScript is needed for, but it never sits
  there inert.
- **A popup that is light-only, traps focus badly, or cannot be closed with Escape.**

## Approaches considered

### The popup

- **A. Wt's `WDialog`.** Wt manages the overlay and modality. Nothing on the site uses it yet,
  its markup and styling would need overriding in both themes, and its focus containment,
  Escape and focus-return behaviour would have to be verified and probably patched by hand.
  This project has already fixed focus bugs in a hand-managed popup more than once.
- **B. The browser's native `<dialog>`, chosen by the partner.** The dialog's contents are
  ordinary Wt widgets built on the server. A small script opens it with `showModal()` and
  closes it, loaded the way `nav.js`, `tooltip.js` and `theme.js` are. The browser provides
  focus containment, Escape, an inert background, the top layer, `::backdrop`, and focus return
  to the control that opened it. It styles with roles like any other element.
- *Dropped:* an inline disclosure in the row instead of a popup. It works without JavaScript,
  but in an editor the picker's grid would push the form around, and it is not what the
  partner asked for.

### On a phone

The partner noted that a large popup on a phone is effectively its own page. Below the
site's existing narrow breakpoint (48rem) the dialog fills the viewport and reads as a page,
but it is still a dialog over the editor or the dashboard, so nothing underneath is lost and
closing it returns you to where you were.

### The dashboard rows

- **A. Text rows.**
- **B. Rows with a small picture where one exists. Chosen by the partner.** Missing images have
  no picture. An unlisted file's picture comes from the admin-only preview.

### The picker's layout

- **A. Two tabs, "Choose an existing image" and "Add a new image". Chosen by the partner.**
- **B. One panel**, with the grid above the upload form.

### Closing the gap

- **Stop it at the source. Chosen by the partner.** New uploads wait in a directory that is
  not served until their manifest entry is saved. Every delete of an image-list entry also
  deletes its file. Caddy keeps serving `media/img/` directly.
- **Leave it**, and rely on the worklist and on maintainers clearing unlisted files promptly.

Files that are already unlisted stay public until someone deletes them. This project makes
that easy but does not move or delete anything on its own.

## Decided design

### Words used below

- **Image list:** `media/manifest.json`'s `assets`.
- **Missing image:** a key that something refers to, with no image-list entry.
- **Unlisted file:** an image file in `media/img/` or `media/pending/` that no image-list entry
  names.
- **Unused image:** an image-list entry that nothing refers to.

**What counts as a reference.** Page sections, robot heroes and sponsor logos (all tier 1, in
`northtown.db`), plus gallery entries and alumni photos (all tier 2, in the manifest).
`content_db::referenced_asset_keys()` covers only the first three today. **A `gallery`
section is not an image reference.** It reuses the section's `asset_key` field for an album
name (`"2025"` in `content/pages.json`; see `section_types.hpp`). Today's
`referenced_asset_keys()` counts it, so the dashboard currently reports album names as
missing images, which is a bug this project fixes. Whether a gallery section's album has any
entries is a different check, and it is out of scope. The new
lists need to know **where** each reference is, not just the key, so that a row can say
"Robot: Unnamed Robot (2025)" and link to it. *(The builder chooses the shape: a richer query
beside the existing one, or a replacement.)* Alumni photos and gallery entries are not
checked against the image list today (`validate_manifest` checks only that a gallery entry has
a key), so a dangling one is currently silent. It now appears as a missing image.

### Closing the gap

- **Uploads land in `media/pending/`.** A second directory beside `media/img/`, created on
  first use like `media/tasks/`, and never served by Caddy or by `media_resource`, whose served
  boundary is `<media>/img`. The upload order becomes:
  1. The stripped file is written to `media/pending/<file>`.
  2. The manifest entry is written through `manifest_writer` with `path` set to
     `pending/<file>`. `validate_manifest` requires the named file to exist, and it does, so
     the startup gate and the takedown guarantee are unchanged. The image is listed but not
     yet reachable; a page using it shows its alt text for a moment.
  3. The file is copied (or hard-linked) to `img/<file>`. Both copies now exist.
  4. A second manifest write flips `path` to `img/<file>`.
  5. The `pending/` copy is deleted.

  A failure at step 1 or 2 deletes the pending file. **Every state between the steps is a valid
  manifest**, because the file the entry names always exists. Between steps 3 and 4 the `img/`
  copy is reachable while its entry still names `pending/`. That is acceptable, because the
  image is listed and meant to be published, but it is not reported as an unlisted file. An
  entry naming `pending/` is an unfinished upload. The app finishes it (steps 3 to 5, each
  skipped if already done) at startup and on the next dashboard load, and the dashboard says so
  if it cannot. *(Builder check finding: the original two-write order was refused by
  `validate_manifest`, and a manifest error disables all tier-2 reconciliation, takedowns
  included. The builder chooses the exact recovery code. The constraints are that no file
  sits in `img/` without an entry for its key, and that no reachable state leaves the manifest
  failing validation.)*
- **A file in `pending/` is unlisted only if no entry names it.** Such a file is a leftover
  from a failure at step 1 or 2. A file that an unfinished upload's entry names is never
  offered for Delete.
- **Deleting an image-list entry deletes its file.** This applies to `/admin/media`'s existing
  Delete and to the worklist's Remove alike. The manifest write happens first and the file
  delete second, so a failed file delete leaves an unlisted file, which the worklist shows,
  rather than an entry pointing at nothing. **A file that another remaining entry still names
  is not deleted.** `/admin/media`'s confirmation text changes to match.
- **Hand-provisioning is unchanged.** `scripts/provision-media.sh` and the no-JavaScript upload
  instructions still put files in `media/img/`. A file placed there without an entry is
  reachable, as it always was, and the worklist shows it.

### The dashboard

The "At a glance" count rows stay, renamed to the words above. Below them, three sections, each
a heading, one sentence on what the list means, and a list (`<ul>`) with one row per item. A
section with no items says so in a sentence rather than rendering an empty list, as the history
section already does.

1. **Images referenced but missing.** Each row shows the key and where it is used. One key
   used in several places is one row naming all of them. Actions:
   - **Add image** opens the picker popup on its Add tab, with the key filled in.
   - **View <thing>** goes to the public page, robot or sponsors page that uses it. For an
     unpublished page or an alumni photo, it goes to that thing's admin editor instead, and for
     a gallery entry to `/admin/media`.
     *(Builder's call on the exact link text and target per kind.)*
2. **Image files not in the image list.** Each row has a small picture (from the admin-only
   preview), the file's path, its size and its date. **Review** opens the review popup.
3. **Unused images.** Each row has a small picture (from `/asset/img/`), the key and its alt
   text. **Review** opens the review popup.

When a popup finishes successfully, the row leaves the list, the count updates, and focus moves
to the next row, or to the previous one if it was the last, or to the section's heading if the
list is now empty. A Cancel or Escape returns focus to the control that opened the popup.

The paragraph that says unlisted files "are not served" is replaced by an accurate one: they
are reachable by anyone who knows the address until they are deleted or added to the list.

### The popups

One dialog widget, used for every popup below: a native `<dialog>`, `aria-labelledby` its own
heading, opened modally by script, with a visible Close control as well as Escape. Below 48rem
it fills the viewport. Its colours are roles, and any new fill gets its contrast pairs in both
palettes (the CLAUDE.md "four edits").

**The picker** has two tabs: **Choose an existing image** and **Add a new image**. *(Builder's
call on the tab markup, as long as it is a correct, keyboard-operable tab pattern or an
equivalent that axe and a screen reader both accept.)*

- **Choose:** a search box filtering by key or alt text, and a grid of the image list, each
  tile a picture, its key, and its alt text as the picture's own alt. Picking a tile and
  confirming (**Use <key>**) closes the popup.
- **Add:** the same fields and the same `accept_upload` rules as `/admin/media`'s upload
  (JPEG/PNG, 8 MB, alt text required, metadata stripped), plus the key, prefilled when one is
  known. A successful upload closes the popup as though the new image had been chosen.

Where the picker is opened decides what choosing does:

- **From an editor field** (robot hero, sponsor logo, page section with an image field, or
  alumni photo; the four editors that type a key today), a
  **Choose image…** button sits beside the field. Choosing only fills in the field. Nothing is
  saved until the editor's own Save, so unsaved edits elsewhere in the form are untouched.
  Adding a new image does write the image list immediately, because it is an upload, but it
  does not save the editor.
- **From a missing image on the dashboard** it opens on Add, with the key prefilled.
  - **Add** uploads under that key, which resolves every reference at once.
  - **Choose** is the partner's "use this existing image instead": confirming re-points every
    reference to the missing key at the chosen key. Before confirming, the popup says how many
    references will change and where. Page, robot and sponsor references are content edits, so
    they go through the same save paths, version checks and revision history as editing them by
    hand. Alumni references are manifest edits through `manifest_writer`. Gallery entries are
    not re-pointed. The summary names how many use the key and says they are changed on
    `/admin/media`, and the row stays in the list until they are. A stale
    version on any of them refuses that one and reports it, never silently overwriting a
    concurrent edit. *(Builder's call on whether it is all-or-nothing or
    per-reference-with-a-report. The constraint is that the maintainer is told exactly what
    changed and what did not.)*

**The review popup for an unlisted file** shows the picture at a useful size (from the
admin-only preview), its path, size and date, and two actions:

- **Delete** asks for confirmation inside the popup, then deletes the file from disk. There is
  no undo.
- **Add to image list** asks for a key and alt text (and an optional credit, matching
  `/admin/media`). The file's bytes go through the same checks and metadata stripping as an
  upload, are rewritten, and are entered into the image list. A file from `pending/` is moved
  into `img/` as an upload's final step would. A file already in `img/` stays where it is,
  under its existing name. A file that fails the upload rules (an SVG, or over 8 MB, say) can
  only be deleted, and the popup says why.

**The review popup for an unused image** shows the picture, key, alt text and credit, and
**Remove**. After confirmation it removes the entry and deletes the file, as `/admin/media`'s
Delete now does.

**History.** `/admin/media` records no revision history today, and an image key or alt text can
name a person, which is tier 2, so it must not land in `northtown.db`. Deleting, removing and
adopting are therefore **not** recorded in the admin history. They are reported in the popup's
and the dashboard's status region, and the manifest backups are the record, as for every other
media edit. Re-pointing content references is an ordinary content edit and **is** recorded,
exactly as editing the field by hand would be. *(This corrects a proposal made in
conversation, that every delete would be recorded.)*

### The admin-only preview

A stateless `Wt::WResource` that serves an unlisted file's bytes, for the dashboard's small
pictures and the review popup:

- Mounted at a new prefix, which joins `paths::claimed_prefixes` (a thirteenth entry), so the
  seed loader refuses a page with that slug. *(Builder's call on the name.)*
- Answers only a signed-in session holding `administer_site`. Anyone else gets the site's
  ordinary 404, never a sign-in prompt or a 403, as `/admin/` and `/attachment/` do.
- Serves only a file that is **currently unlisted**, under `media/img/` or `media/pending/`,
  resolved with the same containment rules as `media_resource::safe_resolve`. A listed image is
  served by `/asset/img/` and this resource refuses it, so it cannot become a second public
  route to anything.
- Sends `Cache-Control: no-store, private` and the same CSP and `nosniff` headers as
  `media_resource`.
- Must reach the app through Caddy and **never** be file-served, exactly as for
  `/attachment/*`. The `Caddyfile` gets the same kind of warning comment, and
  `docs/known-issues.md` gets the cutover note.

### Without JavaScript

Uploading already needs JavaScript. The dashboard's lists, pictures and **View** links work
without it. **Add image**, **Review** and **Choose image…** are buttons that open a dialog.
Without JavaScript they are replaced, using the same progressive-enhancement pattern as the
quick-fixes media screen, by a sentence saying the action needs JavaScript and what to do on
the server instead. *(Builder's call on the wording and mechanism, within the anti-goal that no
control is inert.)*

### Testing

- Unit tests:
  - the reference-with-location query;
  - the three list computations, including alumni and gallery-entry references, and gallery
    sections excluded;
  - the pending upload order, including each failure point and the recovery of an unfinished
    upload;
  - delete-removes-file, and that a shared file is kept;
  - the preview resource's refusals: signed out, without `administer_site`, a listed image, a
    path escape, a missing file, and its headers;
  - re-pointing, including a stale version.
- e2e:
  - each list's rows and actions;
  - focus after finishing, after Cancel and after Escape;
  - the picker in each of the four editors, filling the field without saving it, with a typed
    edit elsewhere in the form surviving;
  - re-pointing a missing key;
  - a deleted image's address answering 404 afterwards;
  - an unlisted file's preview answering 404 to a signed-out and to a non-admin session.
- **`e2e/specs/a11y-states.spec.ts` gets an entry for every popup state:**
  - picker on Choose and on Add;
  - each review popup;
  - each confirmation;
  - the re-point summary;
  - a refusal.

  All of them go through `scanBothSchemes`, per CLAUDE.md.
- `docs/known-issues.md`: the corrected "not served" claim, the pending directory, the
  preview's Caddy rule, and that already-unlisted files are public until deleted.

## Left to the builder

- Names: the preview prefix, the dialog widget and script, and the reference-with-location type.
- How the dialog's open and closed state is kept in step between the server and the script,
  including a close by Escape that the server must hear about.
- The tab markup, the search's matching rule, and the grid's size and paging if the image list
  is long.
- Step 3's failure recovery in the upload order, within the constraint above.
- Whether re-pointing is all-or-nothing, within the constraint above.
- How the work is split into tasks. **Suggested:**
  1. close the gap (pending directory, delete-removes-file);
  2. the reference query and the three lists, without popups;
  3. the dialog widget and the preview resource;
  4. the review popups;
  5. the picker in the editors;
  6. re-pointing from the dashboard.
