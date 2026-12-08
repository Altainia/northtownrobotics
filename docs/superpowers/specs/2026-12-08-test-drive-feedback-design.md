# Test-drive feedback, 2026-12-08 — design

**From:** the partner's notes while using the Docker test-drive site, investigated the same day (screenshots
at 1280 and 390 px, a timed upload, the old site's `/media`). Each item below records the finding and the
partner's decision. To be built on its own branch after Google sign-in merges (items 1–2 touch the same
pages).

## 1. Form pages centered (claim, verify, signed-out `/members`)

**Found:** `/claim/<token>` and `/verify/<token>` have no container or gutter (text at x = 0; on a phone it
touches the edge). Signed-out `/members` is inside the 70rem container but excluded from the 35rem centered
column (`_sections.scss`, `.section:not(.section-members)`) because My account needs wide cards.

**Decided:** one shared `.form-page` rule (the 35rem column plus side gutters, as `/contact`), applied to
the claim page, the verify page (every state, the invalid link included) and `members_section` only while
signed out. **The page heading stays left-aligned like the public pages** (the partner's choice): the
heading keeps the page's left edge and the form column is centered below it.

## 2. The inbox: the subject is the link

**Found:** the Actions column only ever holds "Read the message from X", in every state, with or without
scripts; on a phone it is scrolled out of view, so no message can be opened.

**Decided:** the subject is the link to the message (`ui::page_link`), "(no subject)" when blank, as the
mail icon's panel does; the Actions column goes. The link carries the sender as visually hidden text
(", from Benji") so two equal subjects differ in a screen reader's links list. **No whole-row click** (the
partner: not yet). New rows stay bold.

## 3. The Decorative checkbox

**Found:** a CSS bug: `ui::form_checkbox` renders `<label><input><span>`, but the checkbox rules in
`_forms.scss` match only an input that is a direct child of `.field`, so the generic rules draw the box
full-width with its glyph above its own label. Other `form_checkbox` fields inside a `.field` share it.
Ticking Decorative hides Alt text, Credit slides up into its place, and nothing says why.

**Decided:**
- Fix the checkbox rule globally (box and label on one row; the input not full width); check every
  `form_checkbox` inside a `.field`.
- In `admin::add_place_fields`: the box comes first, labelled **"Decorative only"** (the partner's words),
  then Alt text and its hint; ticking it hides Alt text and its hint (as today). Credit stays outside that
  group. The ids stay (`<prefix>-decorative`, `-alt`, `-alt-hint`, `-credit`).
- My call: the box keeps a short hint so its meaning survives without Alt text beside it: "Screen readers
  skip this image here."

## 4. Upload speed, and the size it states

**Found:** the server takes 0.2–1 s; the delay a person feels is the browser sending a 5–8 MB original
(roughly 2–13 s on a home or school connection). Server costs: two manifest saves each with a full rescan
that writes every row in its own transaction and `modify()`s unchanged rows; the whole `/admin/media`
screen rebuilt; `strip_metadata` run and discarded for photos. Uploads never record width and height. The
help text says "up to 40 MB" (the shrinker's own ceiling, `media::max_received_bytes`) while the server's
`max-request-size` may be lower (10 MB on the test drive); only the refusal sentence used the server's
limit.

**Decided (all, the partner approved):**
- **Shrink in the browser** before sending: a photo is scaled to 2400 px on its long side and re-encoded in
  the browser when scripts run; the server's checks and its own shrink are unchanged (it is the boundary).
  SVG and an image already under the limit are sent as is. Without scripts, the original is sent as today.
- **A progress indicator** while the file is sent (Wt's `dataReceived`), with its text announced at start
  and end only.
- **Server:** one transaction per rescan, unchanged rows skipped; no rescan after the intermediate pending
  save; redraw only the affected row of `/admin/media`; skip `strip_metadata` for photos the shrink
  re-encodes anyway.
- **Record width and height** on every upload and adoption, drawn as `width`/`height` on `<img>`; a
  one-time fill-in at startup for images without them.
- **The stated size** is the smaller of the shrinker's ceiling and what the running server accepts
  (`media::max_request_bytes()` less the request overhead), in every upload help text.

## 5. "Added in this draft" is a tag

**Found:** it reuses the 44 px "No picture" stand-in box, so the sentence wraps into three lines; the key
breaks mid-word on a phone and the Remove buttons do not line up.

**Decided:** a small inline tag after the photo's key ("Added in this draft", "Removed in this draft"),
no wrapping, with Remove at the row's end; below 48rem the button wraps onto its own line and reads
"Remove" (its accessible name still names the photo).

## 6. Galleries

**Found:** the gallery grid draws images at their natural ratio, so mixed shapes leave ragged rows and
captions at different heights, and the full stored file (up to 2400 px) is served into a ~330 px cell. The
old site's `/media` is a per-year sliding strip with Previous/Next and thumbnails that autoplays (which
fails WCAG 2.2.2).

**Decided:** a gallery section gains **Display: Automatic (default), Grid, Strip** (the partner's choice).
- **Grid:** every photo in one 4:3 frame. My call: `object-fit: cover` (cropped to fill); a photo whose
  shape is far from 4:3 (a wide banner) is shown whole (`contain`) on the surface fill instead, decided by
  its recorded size.
- **Strip:** one row at a fixed height (20rem, 16rem on a phone), photos whole (`contain`), sliding
  sideways by CSS scroll-snap inside `ui::add_scroll_region` (a labelled, focusable region); Previous and
  Next buttons only with scripts (`ui::scripted_slot`); never autoplay.
- **Automatic** accounts for screen width: the server marks the photo count, and the stylesheet chooses
  by width with no script: a strip when there are more than 6 photos on a wide screen or more than 3 below
  48rem, else the grid (my calls for the thresholds).
- A smaller copy (about 800 px) of each photo is served with `srcset` for the grid and the strip.
- The setting is content (the section's own field, in `content/*.json` and History), a content migration.

## Testing

Each item gets unit tests for its server part, e2e at 390 and 1280 (`no-sideways-scroll` for the new
layouts), and new `a11y-states` entries: the centered form pages, the inbox list, Decorative ticked and
unticked, the upload progress, the album list's tags, and each gallery display.
