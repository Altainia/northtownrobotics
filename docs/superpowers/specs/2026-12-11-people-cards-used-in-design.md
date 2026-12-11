# People as cards, and "Used in" that lands on the spot

Date: 2026-12-11. Status: approved by the partner in conversation (both improvements; alumni grouped
by year, hand-arranged within a year, the public page following). Follows `2026-12-11-media-library-album-editor-design.md` and
`2026-12-11-add-people-design.md`.

## Why

After v1.1.0 the partner wanted two improvements in the same direction as the media library:

1. In the Media library's image popup, a "Used in" link opens the editor of the page, robot or
   sponsor that uses the image, but at its top. On a long page the person then has to hunt for the
   section. The link should land on the place that uses the image.
2. `/admin/media/people` lists every coach and alumnus with all their fields open. The alumni list
   keeps growing every year, so the screen becomes a long form. The partner wants it condensed like
   the library: a card per person with their picture and name, opening an editor for that person
   alone, and cards draggable to reorder.

## Goals

- A "Used in" link opens the editor scrolled to the section, gallery or image field that uses the
  image, briefly highlighted so the eye finds it.
- People are shown as cards (picture or placeholder, name), each opening a popup with only that
  person's fields; without JavaScript, a page of its own.
- Staff are reordered by dragging, or by First / Move earlier / Move later / Last in the person's
  popup.
- Alumni are grouped under a heading per graduation year, newest year first, "No year" last;
  dragging reorders within a year only, and changing a person's year moves them to that year's
  group.

## Non-goals

- No change to the public Staff and Alumni sections' look. Staff are drawn by `ordinal` as today;
  alumni by year, then (new) their hand-arranged order within the year.
- No drafts for people: a person's edits, moves, Publish and Delete stay live at once, as they are
  today.
- No bulk actions; no search on the people screen (may come later if the list keeps growing).
- No change to a person's fields or their rules (`add_staff_fields` / `add_alumni_fields`, the
  photo's words, "Also delete their photo", the duplicate rule), except that a coach's typed
  **Order** field goes: drag and the four moves replace it (two ways to set one number would
  disagree).

## Anti-goals

- A drag that can move an alumnus out of their year group.
- A scroll that lands somewhere other than the use, or a highlight that stays (it must fade and
  never hide content or move the layout).
- A popup that can be the only way to reach a person's fields (no-JavaScript visitors get a page).

## Approaches

**"Used in" landing.** Chosen: each Used in link carries a fragment naming the place (the element id
the editor already gives that section, gallery or field), and a small script on the editor scrolls
to it once the editor has drawn and adds a highlight class that fades over about 2 s. Rejected:
a query parameter the server reads to set the focus (it would need every editor to know about it,
and the link opens in a new tab where the editor's first render is plain HTML anyway); and relying
on the browser's own fragment scroll (it runs before the Ajax upgrade redraws the editor, so it
lands in the wrong place or nowhere).

**People screen.** One sensible way, mirroring the library and the album editor: a card grid per
section, the card a `tile` family button opening `#person-dialog` (built in the screen's
constructor, refilled per person), drag through a script modelled on `album_drag.js`, and a page per
person without JavaScript. Alumni: the partner chose year groups with drag inside a group (B) over a
single hand-arranged list (A), because a long list would otherwise need people dragged across dozens
of cards and could end up out of year order.

## 1. "Used in" lands on the spot

- Every Used in entry in the library's image popup (`#media-image-dialog`) and its no-JavaScript
  page (`/admin/media/image/<key>`) that names a place in an editor links to
  `<editor path>#<anchor>`:
  - a page section's own image or a gallery section: that section's container in the page editor,
    which gains an id (`section-<id>`; `section-new-<n>` for an unsaved one) since today only its
    fields have one;
  - a robot's hero, a sponsor's logo: that editor's image field block (`placed_image_field`);
  - a robot's gallery: the robot editor's album block;
  - an album: **one Used in entry per gallery section or robot that shows it**, each landing on its own
    gallery (today's `album_homes` names only the first);
  - a coach's or alumnus's photo: that person's card on `/admin/media/people`, `#staff-card-<n>` or
    `#alumni-card-<n>` by the person's index when the popup is drawn (never their name in the
    address; a list changed since lands on the screen's top or another card, harmlessly), scrolled
    to and highlighted, the popup not opened; references gain the person's index for this, never
    their name in a label;
  - a draft or working copy: the item's editor, at its top (draft references carry no section
    today; extending them is not worth it here).
  The anchor is built by one function beside the place's `edit_path` (the worklists' "Edit" links
  may use it too; builder's call), and the link is built on `ui::bookmark_url(path)` with `#…`
  appended, never a bare `bookmarkUrl` (CLAUDE.md, `page_link`).
- `resources/js/scroll_to_use.js` (required by `site_shell`): on load and after the Ajax upgrade,
  when `location.hash` names an element (looked for again until it appears, up to a few seconds,
  since the editor may be drawn after the first paint), scroll it into view (`block: 'start'`,
  respecting the sticky header and bottom bar, and `prefers-reduced-motion`: no smooth scroll),
  and add `.use-highlight`, removed after the fade. The focus is not moved.
- `.use-highlight`: an outline or tint in a colour role with its contrast pair in both palettes,
  fading over about 2 s (no animation under `prefers-reduced-motion`: shown, then removed).
- An anchor that names nothing (the section was deleted since) does nothing.

## 2. People as cards

### The screen

- `/admin/media/people` keeps its `h1`, its links and "+ Add coach" / "+ Add alumnus" (the Add
  popups and pages are unchanged), and replaces the rows with:
  - **Staff**: one grid of cards in stored order.
  - **Alumni**: an `h3` per graduation year ("Class of 2024"), newest first, each with its grid;
    alumni without a year under "No year", last.
- **A card** is a `tile` family button (`add_container_button`) holding the person's photo
  (cover-fit, the 800 px copy where there is one) or a person placeholder (`ui::icon::person`, as the
  board's initials fallback) when there is none or the key names nothing, and the name on one line,
  cut with an ellipsis when too long, with the full name shown as a tooltip on hover and focus
  (`ui::add_tooltip_text` / the icon tooltip pattern, never a `title` attribute) and as the
  button's accessible name ("<name>, photo N of M" in Staff; "<name>, Class of 2024" in Alumni).
  A person not on the site carries a "Not on site" tag on the card (the state pill's words).
- Cards are rebuilt inside a new container on every change (Wt 4.15 cannot create a `<button>`
  container inside a rendered one in an Ajax update; the album grid's rule).

### The person popup

- `#person-dialog`, built in the screen's constructor, refilled per person, titled with the name.
  It holds exactly today's row for that person, built by `add_staff_fields` / `add_alumni_fields`:
  the fields, the photo with its picker and words, "Also delete their previous photo if you change
  it", Save (following `dirty_form`), Publish / Unpublish, and Delete… with "Also delete their
  photo" (asked through the screen's `confirm_popup`).
- For a coach, a **Position** block like the album photo popup's: "Position 3 of 7 — after <name>,
  before <name>", First / Move earlier / Move later / Last, each moving at once (a live save),
  keeping the focus, announcing "Position N of M." politely. For an alumnus the same block counts
  within their year ("Position 2 of 5 in Class of 2024").
- A save, Publish or move redraws the grid behind; Delete closes the popup and sends the focus to
  the screen's status (or the section heading), as `confirm_popup::focus_after` does.
- Closing with unsaved typing asks "Discard what you've entered?" (the popup's usual rule).

### Drag

- `resources/js/people_drag.js`, modelled on `album_drag.js` (mouse or pen after 6px, touch long
  press after 450 ms, the orange drop bar, Escape cancels), on grids marked `data-people-grid` with
  `data-drag="on"|"off"`. A drop reports `(grid id, person index in the grid, new index)` through a
  `JSignal` defined in the constructor and in `enableAjax()`. A drag never leaves its grid, so an
  alumnus cannot change year by dragging.
- The server applies the move in one manifest save (staff: renumber ordinals; alumni: reorder the
  array within that year's run), redraws, refocuses the moved card with `ui::focus_in_place`, and
  says "Moved <name> to position N of M." A drop whose person or grid changed since (another tab)
  redraws and says so, changing nothing.

### Order

- **Staff**: `ordinal` is the order. The screen draws staff by `ordinal, name` (as the public page
  does; today the screen uses the array order, which can disagree). Every move renumbers the staff
  1…N in one save, so ordinals are never tied or sparse afterwards.
- **Alumni**: the order is the manifest's alumni array, drawn **grouped by year** (newest first, no
  year last) with the array order inside a group, on the screen and on the public Alumni section
  alike. Today `media_db::load_alumni` orders `grad_year desc, name` and `alumni_record` has no
  order column, so the public page ignores the array within a year: the mirror gains an
  **`ordinal` column** (the alumnus's index in the manifest array, written by the scan) and
  `load_alumni` orders `grad_year desc, ordinal`. **This is the live database's first schema
  change**: a `media` domain migration adding the column with a `pragma_table_info` guard (CLAUDE.md,
  "Every domain is at its baseline"), the scan filling it on the first start. An array out of year
  order (hand-edited) still reads grouped; the first move or save that touches the alumni writes the
  array in grouped order.
- Changing an alumnus's year in the popup moves them to the end of the new year's group.
- "+ Add alumnus" places the new person at the end of their year's group.
- Before deploying this release, `northtown.db` and `media/` are backed up (the release notes say
  so). The previous image refuses a database stamped `media` v2, so rolling back means restoring that
  backup.

### Without JavaScript

- Each card is a link to `/admin/media/people/staff/<n>` or `/admin/media/people/alumni/<n>` (n the
  person's index as stored; anything else under `/admin/media/people/` stays the 404, as the Add
  pages' exact matches do), a page holding the popup's content as a form: the fields with Save, the
  Position block's four moves as posts, Publish / Unpublish, and Delete… asked in place
  (`ui::add_inline_confirmation`), then "Back to people".
- An unknown index is the ordinary 404. A post whose index no longer holds the identity the page
  was drawn with (the list changed) changes nothing and says "This list changed since the page was
  opened." with a link back.

## Testing

Unit (Catch2, `WTestEnvironment`):
- The anchor for each kind of place; a deleted place's link has no anchor (or one that names
  nothing harmlessly).
- Cards: picture or placeholder, the name and its accessible name, "Not on site", year groups in
  order with "No year" last, an out-of-order array drawn grouped.
- Moves: staff first/earlier/later/last renumber ordinals; alumni moves stay in the year; changing
  a year moves the person to the end of the new group; a stale drop changes nothing.
- Permissions: every press re-checks the actor and `administer_site`.

e2e (Playwright):
- From a library image popup, a Used in link opens the editor in a new tab scrolled so the section
  is in view, with `.use-highlight` on it, then gone after the fade.
- Open a coach's card, edit the role, Save, Close; the card's name and the public Staff section
  follow.
- Drag a coach from 1 to 3 (mouse) and in `webkit-iphone` (touch); the public order follows.
- Alumni: drag inside a year and the public Alumni section follows; a drag cannot drop into another
  year; change a year in the popup and see the card move groups.
- Unit: the migration adds `ordinal` to an existing `alumni` table (and is a no-op on a fresh one),
  the scan fills it, and `load_alumni` orders by it within a year.
- No JavaScript: the person page's Move earlier, Save, Delete asked in place.
- A long name is cut on the card, its tooltip shows it whole, and the card keeps its size.
- Axe: `a11y-states.spec.ts` gains the person popup open, its delete question, the no-JS person
  page and its in-place question, and a page scrolled to a highlighted use; both palettes.
- `no-sideways-scroll.spec.ts` gains the people screen and a person page at 390 and 1280.

## Left to the builder

- Card size and grid breakpoints (follow the library's tiles and the site's tokens).
- The highlight's exact look and the fade's timing.
- Splitting `people_editor.cpp` into the grid view and the person form.
- Whether `people_drag.js` and `album_drag.js` share a gesture module (prefer sharing if it stays
  small and the board's `board_drag.js` is left alone).

## Calls I made (not discussed with the partner)

- A "Not on site" tag on cards of people not published.
- A coach's or alumnus's Used in link scrolls to their card and does not open the popup.
- Alumni groups newest year first, "No year" last; a year change moves the person to the end of the
  new group.
- The public Alumni section draws in the same grouped order, so an out-of-order array cannot show
  the public a jumbled list.
- No-JS person pages and moves are addressed by index plus the person's identity ((name, role) for a
  coach, (name, graduation year) for an alumnus), refused when the identity no longer matches or is
  not unique: the screen's existing rule (`people_editor.hpp`), not a name-only check.
- The coach's typed Order field is removed; staff are renumbered 1…N on every move.
- An album's Used in lists every gallery that shows it, each landing on its own spot.
- A draft's Used in link lands on the editor's top.
- A person's Used in link anchors by index, never by name.
