# Popup closing, the picker from both directions, and WebP/SVG uploads — design

Sub-project 10. Follow-up to sub-project 9 (media worklists and the image picker,
`2026-11-24-media-worklists-design.md`), from the partner's first hands-on pass over it.

## Intent

Sub-project 9 gave admins popups and a picker. Using them turned up five frictions:

1. A popup can only be closed by Esc or its Close button; clicking outside does nothing. And an
   accidental Esc throws away whatever was typed.
2. Only JPEG and PNG can be uploaded. WebP files are refused, and SVG (logos) cannot be uploaded at
   all.
3. Two round trips that should be one: adding an unlisted file to the image list means typing a key
   even when the key you want is one a page already names, and using an unlisted file in an editor
   means adding it on the dashboard first, then picking it.
4. The page editor's section-type dropdown is a different size, with a different font, from every
   other field.
5. A gallery section in the page editor names an album, but the album's photos can only be added
   on `/admin/media`, so there's no way to fill a gallery from the page it appears on.

Success: each of those is one step, and none of them weakens what sub-project 9 and earlier
established — no file in `img/` without an entry, alt text always required, camera details always
stripped, nothing script-capable reaching a browser in a context where it can run.

## Goals

- **Closing a popup.** A click outside a popup closes it. A popup that has had something typed into
  it, or a file chosen in it, asks before closing — however the close was started (outside click,
  Esc, or the Close button).
- **Formats.** WebP and SVG can be uploaded everywhere JPEG and PNG can.
- **The picker, both directions.**
  - The dashboard's "Add to image list" offers the keys content names but has no image for.
  - The picker's Choose tab offers unlisted files.
- **The dropdown.** The page editor's dropdown matches the other fields.
- **Galleries.** A gallery section in the page editor can add a photo to its album directly and
  shows the album's photos.

## Non-goals

- Re-cleaning SVGs already in the store. They were placed by hand, are served as today under the
  media CSP, and are not rewritten.
- Removing or reordering album photos from the page editor. That stays on `/admin/media`'s Gallery
  entries, which the section links to.
- Any change to task attachments. They accept exactly what they accept today (see "Task
  attachments" below).
- AVIF, GIF, HEIC or any other format.
- Server-side SVG rasterising, or any JavaScript-side sanitiser (the DOMPurify route was considered
  and declined: it would put Node in the runtime image).

## Anti-goals

- **An SVG cleaner that becomes the security boundary.** The media CSP (`default-src 'none';
  style-src 'unsafe-inline'; sandbox`, on every media response in the app and in Caddy) remains the
  guarantee; the cleaner is a second layer and the metadata stripper. Nothing in this work may
  weaken, condition or remove that header on any path that can serve an SVG, including
  `/unlisted/`.
- **A confirmation that fires when nothing would be lost.** Asking about an untouched popup, or
  after a successful action the server itself closed, trains people to click Discard without
  reading.
- **Silent loss in the cleaner.** If the cleaner drops something a person would see is missing
  (an embedded picture, a font, an animation), the upload says so. It never quietly produces a logo
  with a hole in it.
- **An album write that looks like it waited for Save.** The page editor's album controls take
  effect at once, and say so.

## Approaches

### Closing with unsaved work

- **A. Outside click closes, and an outside click with typed content does nothing.** Declined:
  this still loses work to an Esc, and "sometimes clicking outside does nothing" reads as a bug.
- **B. A confirmation for every close of a dirty popup (chosen by the partner).** One rule covers
  Esc, Close and outside click alike.
- **C. A browser `confirm()`.** Declined: it can't be styled or themed and can't carry the site's
  focus rule.

### SVG

- **A. Our own allow-list cleaner over a hardened XML parser (chosen by the partner).** It parses,
  then rebuilds from a fixed allow-list. The CSP stays as the real guard. The cost is a libxml2
  dependency and code we own and test.
- **B. DOMPurify on the server.** The best-known sanitiser, but it is JavaScript, so it means Node
  in the runtime image.
- **C. Rasterise to PNG on upload.** Nothing script-capable is ever stored, but logos lose their
  scaling, and it adds a renderer dependency.

### Album writes from the page editor

- **Immediately (chosen by the partner).** "Add to this album" writes the gallery entry as soon as
  the popup is confirmed, the way `/admin/media`'s gallery entries save individually.
- **With the page's Save.** Declined: two stores (page content in `northtown.db`, gallery entries
  in the manifest) written by one button produce a half-saved state the editor would have to
  explain.

## Design

### 1. Closing a popup (`ui::modal_dialog`, `resources/js/dialog.js`)

**Unsaved work ("dirty") is tracked in the browser, per open.**

- It is cleared on every `ntrDialog.open`. It is set by:
  - an `input` event from a text-entry control (`input` other than checkbox, radio, button, submit
    or file, and `textarea`) inside the dialog's content;
  - a `change` event from a `select` or a file input.
- Selecting a picker tile does not set it. Nothing is lost by closing on a selection.
- **Filter controls are exempt** *(builder-check; my call)*. A control carrying
  `data-dialog-ignore` never sets it. The picker's search box carries it: closing after a search
  loses nothing.
- The server can clear it with `ntrDialog.clean(id)`, called through a new
  `modal_dialog::mark_clean()`. A caller uses it when it has kept the dialog open but saved what
  was entered — a step that succeeded and moved on to a second stage.

**A close request.** Three things are close requests:

1. **Esc.** Handled on `keydown` in the capture phase on the dialog. The handler calls
   `preventDefault()` when it intercepts, so no native `cancel` follows. Intercepting at `cancel`
   was rejected: Chromium makes a `cancel` uncancellable when there has been no user activation
   since the last one, and Esc is not an activation, so a second Esc would force the close.
2. **The visible Close button.** It becomes a client-side action (`ntrDialog.requestClose(id)`)
   instead of a server round trip. The resulting native `close` reports back through the existing
   `browser_closed` JSignal with the open's serial, so `closed()` / `on_next_close()` still fire
   exactly once.
3. **An outside click.** A `pointerdown` *and* the matching `pointerup` both land on the
   `<dialog>` element itself, at coordinates outside its content box. Below 48rem the dialog fills
   the viewport, so there is no outside to click.
   - "Both ends" matters. A text selection dragged from inside a field and released over the
     backdrop must not close anything.
   - "Outside the box" matters too. A click on the dialog's own padding also targets the
     `<dialog>` element.

**What a close request does.**

- **Clean dialog:** it closes, as today.
- **Dirty dialog:** the dialog stays open and shows a confirmation strip inside itself, above the
  content.
  - The strip says "Discard what you've entered?" and has two buttons: **Keep editing** and
    **Discard**.
  - Focus moves to Keep editing.
  - **Keep editing** hides the strip and returns focus to the control that had it before the
    request.
  - **Discard** closes. The close's focus rule applies unchanged: back to the opener, or to the
    `return_focus_to()` target.
  - Esc while the strip is showing means Keep editing.
  - A further outside click while the strip is showing does nothing more. The strip is already
    asking.

**Server closes never ask.** `modal_dialog::close()`, called by a handler after a successful
action, closes unconditionally. The server knows the work was used, not lost.

**The strip is server-rendered.** It is part of `modal_dialog`'s own markup, between the heading
and `content()`, hidden until script shows it.

- Its text goes through `ui::` text helpers.
- It is `role="group"` with `aria-labelledby` pointing at its question.
- The question is announced through a polite live region when shown.
- Its two buttons are ordinary `WPushButton`s whose clicks are client-only (`JSlot`), with no
  server handler.

Keeping the text and markup on the server keeps copy and accessibility out of `dialog.js`, which
only shows, hides and focuses. The strip gets a contrast-checked style in `_dialog.scss`.

**No-JavaScript.** No change. A popup is only ever opened by a scripted control
(`ui::scripted_slot`).

### 2. The page editor dropdown (`resources/scss/_forms.scss`)

`.field input, .field textarea` gains `select`: the same width, padding, font, colours, border and
radius. Any other `select` on the site that currently relies on browser defaults inside a `.field`
gets the same look, which is intended. `_members.scss`'s digest-time select keeps its own width
rule.

### 3. The key dropdown, and unlisted files in the picker

**One key chooser, used twice.** Its two callers are the dashboard's "Add to image list" review
(`media_review.cpp`) and the picker's new "add an unlisted file" step (below).

- It is a `select` whose options are:
  - first, a "Choose a key…" placeholder that cannot be submitted;
  - then every key `find_missing_images` returns, sorted, each labelled with the key and where it
    is used;
  - last, "Another key…".
- Choosing "Another key…" reveals a text field for the key.
- A prefill selects that key's option if the key is in the list, and otherwise selects "Another
  key…" with the field filled.
- The adoption rules are unchanged (`adopt_unlisted_file`): alt text required, and a key that
  already has an entry is refused rather than replaced.
- Choosing a missing key resolves that missing image in the same step. The dashboard row leaves
  the Missing list on the next render.

**The picker's Choose tab gains a second group,** "Files not in the image list yet". It is a grid
of the files `find_unlisted_files` returns, `img/` and `pending/` both, with thumbnails from
`unlisted_preview_url`.

- **Only files flagged `is_image`.** `find_unlisted_files` returns every file, each with that
  flag.
- **Permissions** *(builder-check correction)*. Every route to a picker already needs
  `administer_site`, and no role edits content without it. So there is no second audience to
  hide the group from. The gate is the existing one: the group is built for a session that passes
  `may_edit_content`, and each adopt re-checks the actor (`refresh_actor`), as every admin action
  does. A session revoked mid-use is refused, not shown a half-working control.
- **Every picker shows the group,** including the dashboard's missing-key re-point picker and the
  album flow. What adopting does differs by caller:
  - **An editor's image-key field:** as below (adopt, fill the field, close).
  - **The dashboard's re-point picker (with its review step):** adopting under the missing key
    *is* the resolution, so it skips the re-point review, adopts, and closes. The row leaves the
    Missing list.
  - **The album flow:** the key is suggested from the filename (the field holds an album name,
    not a key). After adopting, the flow goes on to the caption step (§4).
- Picking one switches the tab panel to a short form: the picture, the key chooser, alt text
  (required) and credit (optional, as on the dashboard's adopt form), with **Add and use** and
  **Back**. The form is `adopt_unlisted_file`'s fields, so the two adopt forms ask the same
  questions.
  - The key is prefilled with the field's current key if that key has no image. Otherwise it is
    suggested from the filename (`text::slugify` of the stem), as "Another key…".
- **Add and use** adopts the file at once, through the same `adopt_unlisted_file` the dashboard
  uses, then fills the editor's field with the key and closes the picker. As before, picking only
  fills the field: the editor is saved by its own Save.
  - If the editor is then never saved, the file is in the image list and unused. It appears on the
    dashboard's Unused list, which is what that list is for. This is stated in the picker's copy
    under the group's heading.
- Refusals (a taken key, empty alt text, a file that vanished, a manifest conflict) are reported in
  the picker's status region, and the picker stays open.

### 4. Adding to an album from the page editor (`page_editor.cpp`)

Under a gallery section's album field:

- **The album's photos.** Thumbnails in album order, each with its alt text, from a fresh manifest
  read for the album the field names right now.
  - The list re-renders when the field's value changes and after each add.
  - An album with no photos says so.
  - A link, "Edit captions and order", goes to `/admin/media`.
- **"Add image to this album"** opens the picker.
  - If the album field is blank, it refuses instead of opening: "Name the album first", reported
    through the screen's status.
  - The picker has its Choose tab (with the unlisted group, for admins) and its Add tab, as usual.
  - Choosing or uploading an image leads to a final step: the picture, an optional **Caption**
    field and **Add to album**.
- **Add to album** writes a gallery entry through `manifest_writer`, on a fresh load
  (compare-and-set, as every manifest write):
  - `asset_key` = the chosen key;
  - `album` = the album field's trimmed value at the moment of the click;
  - `caption` = the caption (may be empty);
  - `year` = the current calendar year (server local time);
  - `ordinal` = one more than the highest ordinal in that album, or 1.
- An entry with the same `(asset_key, album)` already present is refused: "That image is already in
  this album."
- On success the picker closes, the list re-renders with the new photo, and the screen announces
  "Added <key> to <album>. It's on the site now; the page's Save isn't needed for this."
- **Permissions.** The page editor already requires `administer_site`, which covers media. The
  button follows the editor's existing `may_edit_content` render rule, and Add to album re-checks
  the actor like every admin action.
- **Leaving after an upload or adopt.** On the Add tab, and when adopting an unlisted file, the
  image is in the image list once that step succeeds, before the caption step. The dialog calls
  `mark_clean()` there. The caption step's copy says "<key> is now in the image list. Add it to
  <album>?", so closing then leaves an image that is listed and unused. That is visible on the
  dashboard's Unused list, and no surprise.
- **Only for gallery sections already saved as galleries.** Section fields are built from the saved
  type, and changing the type dropdown doesn't rebuild them until Save. A section switched to
  gallery shows the album controls after the page is saved.
- **Not recorded in `revision_db`**, the same as every other gallery-entry edit. Gallery entries
  are tier 2 and live in the manifest, and the manifest's own backups are their history.
- The album name typed but not yet saved on the page is fine. The entry names the album, and the
  page's Save then makes the section name it too. If the page is never saved, the album exists in
  the image list and no section shows it, which `/admin/media` already allows.

**Fix bundled with this: gallery entries are identified by `(asset_key, album)` on `/admin/media`.**
`media_db` identifies an entry by the pair, so one photo can appear in several albums. But
`media_editor_screen`'s Gallery entries rows key their DOM ids, their `m_caption_fields` map,
`save_item` and `delete_item` on `asset_key` alone. With one image in two albums:

- the two rows share DOM ids;
- Save edits whichever entry the loop finds first;
- Delete removes the photo from **every** album.

The new control makes a second album appearance an ordinary thing to do, so this is fixed here.
Rows, ids, maps and both handlers take the pair, and the ids use a slug of both.

- **A row's Album field is editable, so a save can change the row's own identity.** Save finds
  the entry by the album it had when the screen rendered.
- Changing the album to one that already holds the key is refused: "That image is already in
  <album>."
- `validate_manifest` also gains the rule that no two gallery entries share
  `(asset_key, album)`. A hand-edited manifest with a duplicate is refused at startup with that
  sentence, the same as every other manifest rule.

### 5. WebP and SVG uploads (`src/media/upload_guard.*`, new `src/media/svg_clean.*`)

**`media::image_kind`** gains `webp` and `svg`, and `extension_for` returns `.webp` and `.svg`.

**`media::sniff`.**

- **WebP:** bytes 0–3 `RIFF`, bytes 8–11 `WEBP`.
- **SVG:** after an optional UTF-8 BOM and whitespace, the text begins `<?xml`, `<!--` or `<svg`,
  and `<svg` appears within the first 4 KB. This is a cheap claim, not a verdict. The cleaner is
  the verdict for an upload, and for serving, the CSP makes a wrong claim harmless.
- `sniff` remains the only place a type is decided. `strip_metadata` dispatches the two new kinds
  to `strip_webp` and `clean_svg`.

**`strip_result` gains `std::vector<std::string> notes`.** Each note is a plain sentence about
something removed that a person might notice. It is empty for JPEG, PNG and WebP. `accept_upload`
shows the notes in its success announcement ("Uploaded. Removed from the SVG: an embedded picture;
a font.").

**WebP (`strip_webp`), hand-rolled like the JPEG and PNG strippers.** It walks the RIFF chunks.

- **Validation:** every chunk size is checked against the remaining length, odd sizes are padded,
  and the RIFF size must match.
- **Kept:** `VP8 `, `VP8L`, `VP8X`, `ALPH`, `ANIM`, `ANMF`.
- **Dropped:** `ICCP`, `EXIF`, `XMP ` and every unknown chunk. `ICCP` is dropped because
  `strip_png` keeps only `IHDR`/`PLTE`/`IDAT`/`IEND`/`tRNS` and so drops `iCCP`; WebP follows the
  same policy.
- **Rewritten:**
  - in `VP8X`, the ICC (bit 5), EXIF (bit 3) and XMP (bit 2) flags are cleared;
  - the RIFF size is recomputed.
- Picture data is never re-encoded. Animated WebP is accepted.
- Truncated, oversized, overlapping or misordered chunks (a `VP8X` that isn't first) are refused
  with a sentence naming the rule.
- Tests: the same adversarial style as `tests/test_upload_guard.cpp` (truncated, length-lying,
  chunk-size overflow, nested `ANMF` lies), plus a real lossy, lossless and animated file with
  EXIF/XMP.

**SVG (`clean_svg`), our own allow-list rebuild over libxml2.**

- **Limits.**
  - Input at most 1 MB (`max_svg_bytes`), on top of the 8 MB general cap.
  - Element count at most 20,000.
  - Nesting depth at most 64.
  - Over any of these is refused.
- **Parsing.** libxml2 from memory with `XML_PARSE_NONET`, without `XML_PARSE_NOENT`,
  `XML_PARSE_DTDLOAD`, `XML_PARSE_DTDATTR` or `XML_PARSE_HUGE`.
  - **Any DOCTYPE at all is refused,** internal subset or not. A logo has no use for one, and
    refusing it closes every entity and external-subset question in one rule.
  - A parse error is refused.
  - The flags must exist in both libxml2 2.9 (Ubuntu 24.04, the Docker runtime) and 2.15 (local
    dev). Nothing newer than 2.9's API is used.
- **Root.** It must be `svg` in the SVG namespace (`http://www.w3.org/2000/svg`). Anything else is
  refused as "not an SVG".
- **Rebuild.** A new document is built by walking the parsed tree and copying only what is
  allow-listed. It is serialised as UTF-8 with no XML declaration, and the SVG namespace is
  declared on the root (plus `xlink` only if a kept attribute uses it).
  - **Elements kept** (SVG namespace only): `svg g defs symbol use title desc path rect circle
    ellipse line polyline polygon text tspan linearGradient radialGradient stop clipPath mask
    pattern marker style` and the filter primitives in DOMPurify's `svgFilters` list.
  - **Attributes kept:** presentation and geometry attributes from a fixed list.
    - The builder takes DOMPurify's `svg` attribute profile as the starting point and removes
      anything that can name a URL other than as below.
    - `id`, `class`, `style`, `viewBox`, `preserveAspectRatio`, `transform`, the `fill`/`stroke`
      family, `d`, `points`, coordinates and sizes, `offset`, `stop-color`, `stop-opacity`, the
      `font-*` text-styling attributes, `clip-path`, `mask` and `filter` are kept.
  - **References.** `href` / `xlink:href` are kept only as a same-document fragment (`#id`).
  - **CSS.** In `style` attributes and `<style>` text, every `url(...)` whose target is not a
    same-document fragment is removed, and `@import` and `@font-face` rules are removed.
    - Removing a `@font-face` adds the note "a font".
    - CSS is handled by a small, tested tokeniser that understands strings, comments and escapes.
      It is not a regex.
  - **Dropped silently** (editor metadata, nothing visible lost):
    - `metadata`, `sodipodi:*`, `inkscape:*`, `rdf:*`, `dc:*`, `cc:*`;
    - every element or attribute in a namespace other than SVG and `xlink`;
    - comments and processing instructions.
    - This is what removes Inkscape's `sodipodi:docname` and `inkscape:export-filename`, which can
      carry a local path with a username.
  - **Dropped with a note:**
    - `image`: "an embedded picture". An embedded raster can carry its own camera details, and
      re-stripping it inside an SVG is not worth its own parser.
    - `foreignObject`: "embedded web content".
    - `animate`, `animateTransform`, `animateMotion`, `set`: "an animation". These are where
      `href`-retargeting script vectors live.
    - `font`, `font-face`: "a font".
    - `a`: "a link". Its children are kept, unwrapped.
  - **Dropped, and the upload refused:** `script`, or any `on*` attribute. "This SVG contains
    script, which the site does not accept." A logo with script was not made for a web page; a
    refusal is clearer than a silent rewrite of something deliberate.
- **Output check.** The rebuilt output is non-empty and contains at least one drawable element.
  An SVG that cleans to nothing is refused ("Nothing drawable was left after cleaning").
- **Tests** (`tests/test_svg_clean.cpp):
  - every refusal above;
  - every kept and dropped construct;
  - a corpus of known SVG XSS payloads (script in all namespaces, `javascript:` and `data:`
    hrefs, `use` pointing off-document, `animate` retargeting `href`, entity expansion,
    external entities, CSS `url()` with escapes and comments);
  - real Inkscape and Illustrator exports;
  - **idempotence:** cleaning the output again yields identical bytes and no notes.

**Where the new formats appear.**

- `upload_form.cpp`'s file filter becomes `image/png,image/jpeg,image/webp,image/svg+xml`.
- The copy becomes "JPEG, PNG, WebP or SVG, up to 8 MB (SVG up to 1 MB)".
- `media_resource` already maps `.webp` and `.svg`.
- `/unlisted/` serves whatever `sniff` recognises, as its type, with its existing CSP (which
  includes `sandbox`) and `nosniff`. An unlisted SVG there is uncleaned bytes placed by hand,
  previewed under the same guarantee as every served SVG.
- `media_store`'s `find_unlisted_files` sets `is_image` from `sniff`, so unlisted WebP and SVG
  files are now flagged as images on the dashboard.
- **Adopting an unlisted file runs the cleaner** *(builder-check correction; my call)*. Adoption
  already strips: `adopt_unlisted_file` runs `check_upload` → `strip_metadata` and renames the
  stripped bytes over the file. With the new kinds in `sniff`, an adopted WebP loses its EXIF and
  XMP and an adopted SVG is cleaned, with no bypass. An SVG with script is refused at adoption
  with the upload's sentence. Adoption returns the cleaner's notes and shows them like an
  upload's. The guarantee is then "every listed image went through `strip_metadata`", with no
  exception for adopted files.
- **Every first-bytes read is long enough for `sniff`.** `content_refusal_of` (8 bytes) and the
  reads in `media_store` and `unlisted_resource` change to read `media::sniff_prefix_bytes`
  (4096), a new constant beside `sniff`, so the SVG rule sees what it needs.
- `CMakeLists.txt` adds `find_package(LibXml2 REQUIRED)`, linked into the media library.
- The `Dockerfile` adds `libxml2-dev` to the build stage and the runtime library package to the
  runtime stage.

**Task attachments.** `attachment_guard.cpp` calls `media::sniff` and `strip_metadata`. Without a
change, it would start accepting WebP and SVG as *images* the moment `sniff` learns them. It keeps
its current behaviour exactly:

- an image attachment is a JPEG or PNG;
- a WebP or SVG attachment is judged by the guard's existing non-image rules, as today.

It switches to an explicit check of the kind, and a test pins that an SVG attachment is not
treated as an image.

### Accessibility and tests

- **`e2e/specs/a11y-states.spec.ts` gains states for:**
  - the confirmation strip (shown after typing and pressing Esc);
  - the picker's unlisted group;
  - the adopt-and-use form;
  - the key chooser with "Another key…" revealed;
  - the gallery photo list;
  - the Add-to-album step.
- Every scan goes through the existing two-palette sweep.
- **E2e, closing:**
  - outside click on a clean popup closes;
  - a drag from a field released outside does not;
  - Esc, Close and outside click on a dirty popup each show the strip;
  - Keep editing keeps the typed text and focus;
  - Discard closes, with focus back on the opener;
  - a successful submit closes without asking.
- **E2e, the rest:**
  - adopt-and-use from the robot editor;
  - the key chooser resolving a missing key;
  - add-to-album, including the duplicate refusal and the two-album gallery-entries fix;
  - a WebP and an SVG upload, the SVG's notes shown.

## Left to the builder

- The exact attribute allow-list, starting from DOMPurify's `svg` / `svgFilters` profiles as
  described, with each removal justified in a comment.
- Whether the key chooser is its own small widget (`admin/key_chooser.*`) or part of
  `upload_form.hpp`. It has two callers, so it is one implementation.
- The thumbnail size in the gallery photo list (reuse the worklist thumbnail style).
- The runtime libxml2 package name in the Ubuntu 24.04 stage.
- The new shared utilities' entries in CLAUDE.md (the key chooser, `clean_svg`), and the
  `docs/known-issues.md` notes:
  - an adopted unlisted SVG is uncleaned;
  - the cleaner is a second layer, not the boundary.
