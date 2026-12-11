# The media library and the album editor

Date: 2026-12-11. Status: approved by the partner in conversation (the album editor, option A
refined; the library, option A; the whole-state draft). Mockups:
`.superpowers/brainstorm/2115480-1796964636/content/album-editor-v2.html` and `library.html`.

## Why

The partner tried to reorder a gallery's photos on `/admin/media` and found the screen unworkable:
every album photo is a row carrying its key, caption, ordinal, alt text, credit and Decorative, and
every standalone image a row of its own, so finding the one photo to change means scrolling a long
form. Their words: "it would be overwhelming trying to find the photo you want to edit, even
standalone photos, since each usage of a photo carries with it several other pieces of
information." They asked whether galleries could get their own editor.

Two things follow:

1. **A gallery is edited where it is shown**: in the page editor's gallery section and a robot's
   gallery, as pictures you can see and drag, with each photo's words one click away.
2. **`/admin/media` becomes a library**: a grid of thumbnails you can search and filter, where each
   image says where it is used, and opens to its details. It edits files, not words.

## Goals

- Reordering a gallery is seeing the photos in order and moving one, with the place it lands
  visible before and after the move: never counting positions.
- Drag to reorder, the way a task card is dragged between board columns (mouse, pen, touch long
  press), with buttons for everyone who does not drag.
- A photo's caption, alt text, credit and Decorative are edited in a popup from that photo.
- Gallery changes wait for Publish, like every other change in a drafted editor, and Preview shows
  them.
- Find any image by its key, its file name or the words of any place it is used, and see at a glance
  where each image is used.

## Non-goals

- No word editing in the library. Words belong to places; the library links to each place's editor.
- No multi-select or bulk actions in the library.
- No change to how the public gallery draws (Display: Automatic, Grid, Strip stays as it is).
- No change to People (`/admin/media/people`, its own design: `2026-12-11-add-people-design.md`),
  the Photos tab (the tray) or `/admin/media/tasks`.
- No album that is not shown by a page or robot gets an editor of its own. (Today none exists
  outside seeded data; see "Albums nobody shows".)

## Anti-goals

- A reorder that saves at once to the live site. Gallery edits are draft edits.
- A position typed as a number, or a move whose result can only be seen after closing the popup.
- A drag that is the only way to reorder (keyboard and no-JavaScript users must have one).
- A second gallery renderer for the editor's preview. Preview stays the public renderer over
  `draft_images`.

## Approaches considered

**How a gallery's edits wait for Publish.**

- **A. The draft holds the album's whole intended state (chosen).** Per album the draft names, an
  ordered list of photos, each with its caption and words, plus the album as it was live when the
  copy began (its base). Publish writes that state into the image list, merging any change made
  to the live album since the base (below). Reordering is a new list; nothing is replayed; the
  preview draws exactly that list.
- B. More step kinds on today's `album_change` list ("move", "set caption", "set words"). Smaller
  to add, but a long session becomes a long list replayed against a live album that may have moved
  on, and the preview has to replay it too. Rejected.

**The library's layout.** A (chosen): one grid, newest first, with search, filter chips and a
sort. B: grouped by where used (Albums / Pages / Robots & sponsors / Not used) as sections; rejected
by the partner in favour of A, since an image used in two places would be listed twice.

**The album editor's reorder.** Chosen: drag plus First / Move earlier / Move later / Last in the
photo's popup, the popup showing a strip of the whole album with the photo's place outlined and a
sentence naming its neighbours. Rejected: a numeric position field (the partner: nobody should
have to count before opening the popup).

## The album editor

Wherever `album_draft_editor` is used today: a page's gallery section and a robot's gallery. It
replaces that editor's list.

### The grid

- One thumbnail per photo, in album order, as the person's working copy (else the draft, else
  live) has it, each with its position number ("1", "2", …) in a corner, its caption (or the key
  when there is no caption) under it, and the state tag it has today: "Added, not on the site yet"
  for a photo the draft adds, and a photo the draft removes is no longer in the grid (a line under
  the grid says "N photos removed, still on the site until published", with Undo per photo in a
  `ui::add_disclosure`).
- A photo is a `button` (the `tile` family, `add_container_button`) whose accessible name is
  "<caption or key>, photo N of M"; pressing it opens the photo popup.
- "+ Add image to this album" stays at the end, opening the picker as today.
- A photo whose key the image list lacks (deleted from the library) shows a stand-in tile with
  the key and "This image was deleted", and Publish leaves it out (see Publish).
- A drafter sees a key outside `drafter_visible_keys` as today's stand-in (no picture, no words).

### Drag

- `resources/js/album_drag.js`, modelled on `board_drag.js`: a mouse or pen drag lifts after 6px,
  a touch long press after 450 ms; an orange bar between tiles shows where the photo will land; a
  drop calls `window.ntrAlbumDrop(editorId, key, newIndex)`, a `JSignal` defined in the editor's
  constructor and again in `enableAjax()`, never a `JSlot`.
- The server applies the move to the working copy (a store like any other), redraws the grid and
  refocuses the moved tile with `ui::focus_in_place`, and says "Moved <caption or key> to position
  N of M." in the editor's polite live region.
- Escape during a drag cancels it. A drag that ends where it began changes nothing.
- Tiles carry `data-album-key` and the grid `data-album-editor`; the grid always carries
  `data-drag="on"` or `"off"` (Wt cannot remove an attribute), off for a viewer who may not edit.

### The photo popup

One `ui::modal_dialog` per editor host, built in the host screen's constructor (the `<dialog>`
hazard), refilled per photo:

- The photo at a readable size, its key and file name.
- **Position**: "Position 4 of 8 — after 'Pit crew', before 'Awards'" (first: "Position 1 of 8 —
  first, before …"; last: "… — last, after …"; one photo: "The only photo in this album"), a strip
  of the whole album's thumbnails, small, with this photo's outlined, and First / Move earlier /
  Move later / Last (each disabled at an end). Each press moves the photo in the working copy at
  once, redraws the strip and the sentence in place, keeps the focus on the button pressed (or the
  next enabled one at an end), and announces "Position N of M." politely. The grid behind redraws
  too.
- **Caption** (one line), then `admin::place_fields` (Decorative only, Alt text, Credit), the
  photo's words in this album.
- **Remove from album** (destructive, asked through the host's `ui::confirm_popup`: "Remove <caption
  or key> from this album?" / "It stays on the site until the page is published." / Keep it /
  Remove).
- **Done** closes the popup. Caption and words are stored as typed (the working copy's usual
  store), so Done and Close lose nothing; the popup's form is `ui::track_working` like the
  editor's, never `data-dirty-form`, so closing asks no "Discard?" question.

### Without JavaScript

No drag and no popup. The grid becomes a list (the same tiles, each a link
`<editor path>/album/<n>` to a page of its own for photo n), and that page is the popup's content as
a form: the position block with its four buttons (each a form post that moves the photo and
redraws the page on its new position), the caption and words with Save, and Remove from album with
`ui::add_inline_confirmation`. "Back to the editor" returns to the editor. The path is
`/admin/pages/<slug>/album/<section id>/<n>` and `/admin/robots/<id>/album/<n>`; anything else under
those is the ordinary 404.

### Checks

Submit for review and Publish ask what they ask today of an album add (a photo with no words in
this album and not Decorative: "Describe this photo, or tick Decorative.", naming the photo), now
for every photo whose words the copy changed or added. Moving a photo asks nothing.

## The draft's album state

`draft_payload::album_changes` becomes **`album_states`**, one per album the copy or draft has
touched:

```
album_state {
  album:  name,
  base:   [{key, caption, words}, …]   // the live album, in order, when this copy first touched it
  photos: [{key, caption, words}, …]   // the intended album, in order
}
```

- Stored in the existing `album_changes_json` column (draft and working copy alike) as
  `{"albums": [...]}`. **A stored value in the old form** (a JSON array of `album_change`, which the
  live site's drafts may hold) is read by applying those changes to the live album at the read,
  giving its state with the live album as base. No schema change.
- An album the copy has not touched has no state; the editor shows live.
- **States follow the names the copy shows**: a store drops the state of any album no gallery
  section (or, for a robot, its slug) in the copy still names, so renaming a section's Album leaves
  the old album untouched at Publish. Two sections of one page naming the same album edit one
  state. A page and a robot naming the same album are separate drafts; the Publish merge reconciles
  them. (My call.)
- Editing a photo's words in the album editor writes them to that photo's state entry, never a
  `placement`. (Today an album add's words go through an `album:<name>` placement: they move into
  the state entry; the placement form stays readable for old drafts.)
- `admin::image_keys_of` counts every photo of every state as a use; a photo in `base` but not in
  `photos` is not a use.
- **Equal to base is no change**: a state whose photos equal the live album's (same keys, order,
  captions, words) is dropped from the payload, so the working copy's "typed back to base ends the
  copy" rule still holds.
- A robot's slug change moves its album at Publish as today (`move_robot_album`, before the album
  step); the state is keyed by the draft's album name.

## Publish

The album step (`apply_album_changes`, renamed `apply_album_states`) runs where it runs now, after
the content and places steps. For each state, under the manifest write lock:

1. Read the live album now (`live`).
2. Start from `photos`, dropping any key the image list no longer lists (deleted meanwhile).
3. Merge changes made to the live album since `base`: a key in `live` but not in `base` and not in
   `photos` (added elsewhere since) is appended at the end, with its live caption and words; a key in
   `base` and in `photos` but no longer in `live` (removed elsewhere since) is dropped unless this
   copy changed its caption or words (its entry in `photos` differs from its entry in `base`).
4. Write the album: each entry's ordinal its index + 1, its caption and words from the result, its
   `year` kept from the live entry or the current year for a new one. (`media_db` keys album
   entries by key and album, so a key that stays keeps its row.)

A failure leaves the content live and the draft holding only the album states, as the album step's
failure does today ("The draft now holds only the gallery change; publish it again."). History
records nothing for albums (as today: History covers content, never the image list).

## What leaves with the Gallery entries list

Decided with the partner: **an album photo's words, caption and order change only through a
draft and Publish.** Today's rows on `/admin/media` edited them live at once; that goes, and an
urgent fix (alt text naming a student) is the album editor and Publish, which publishes the rest of
that draft too. Also gone: editing a photo's **year** (stored and never shown publicly; only a
worklist label falls back to it for an entry with no album name; kept as stored, a new photo gets
the current year) and **moving a photo to another album** (remove, then add in the other).

## Albums nobody shows

An album that no page section or robot names has no editor. The library lists its photos like any
image, their "Used in" saying "Album <name> (not on any page)". Deleting such a photo from the
library removes its entry, as Delete… does today. Its words cannot be edited (decided with the
partner): to change them, show the album in a gallery section.

## The library: `/admin/media`

Replaces today's two lists ("Images" and "Gallery entries"). Same route and access
(`administer_site`).

- **Header**: "Media" `h1`, "+ Add an image" (today's upload form, in a popup with JavaScript and on
  `/admin/media/new` without), the links to People and Task attachments kept.
- **Search**: one field, "Search images", matching (case-insensitively, any word) the key, the file
  name and the words (alt text, credit, caption) of every place that uses the image. With
  JavaScript it filters as typed (server-side on `textInput()`, as the Accounts search does, the
  address written on Enter or blur); without, a
  "Search" button; the query is in the address (`/admin/media/find/<query>`), like Accounts'.
- **Chips** (`style_as_filter_chip`, `ui::in_session`): All · In albums · On pages · Robots & sponsors ·
  Not used, each a path (`/admin/media/in/albums`, `…/pages`, `…/items`, `…/unused`), combinable
  with a search (`/admin/media/in/albums/find/<query>`). "On pages" is a page section's own image;
  "Robots & sponsors" a robot hero or sponsor logo; "Not used" what the Unused worklist counts.
- **Sort**: a select, Newest first (default) · Oldest first · Key A–Z, with a "Sort" button without
  JavaScript; in the address as `/sort/<oldest|key>` (the default omitted).
- **Grid**: thumbnails (the 800 px copy where there is one), each a tile button named by its key,
  showing the key and a few words of where it is used: "Album 2014.gallery", "FRC page", "Robot Tim
  · 2 albums", "Not used". 60 per page with "Show more" appended in place (`/admin/media/page/<n>`
  without JavaScript). Empty states: "No images yet." and "No images match."
- **The image popup** (`#media-image-dialog`, built in the screen's constructor; without JavaScript
  `/admin/media/image/<key>`): the image, its key, file name, type, size on disk, pixels, date added
  (`ui::short_when`); **Used in**, one line per place with a link to its editor (`ui::page_link`,
  `ui::mark_new_tab` inside the popup), and that place's words ("Alt: …", "Decorative", or "No
  description"), drafts and working copies included as the worklists name them
  (`admin::subject_of`, "someone's unsaved changes"); **Replace file…** (today's upload with the
  key fixed, `existing_key::replace`); **Delete…** (today's delete and its question, which already
  lists the places that lose the image).
- Date added: nothing records it today, so it is the image file's modification time under
  `media/img/` (an upload, adoption or tray publish writes the file). No manifest field is added.
  (My call: a new field would touch the parser, the mirror and the scanner for a sort order.)

The worklists (`/admin/worklists/*`) and their review popups are unchanged. Anything else
`/admin/media` drew (the unlisted-files section, if present) keeps its place below the grid.

## Testing

Unit (Catch2, `WTestEnvironment` where a widget is drawn):
- `album_state` JSON round-trip; the old array form read against a live album; malformed input is
  empty, never a throw.
- The publish merge: each of the four rules of step 2–3 alone, and a combination; ordinals
  contiguous from 1; ids kept.
- Equal-to-base drops the state; a working copy typed back to base ends.
- `image_keys_of` over states.
- The album editor: moving to first/earlier/later/last updates order, sentence and disabled ends;
  the sentence for one photo, first, last; a deleted image's stand-in; a drafter's withheld key.
- The library's filter and search over a fixture manifest: each chip, a search on a place's alt
  text, a search on a file name, sort orders, paging.

e2e (Playwright):
- Drag a photo from position 1 to 3 with a mouse; with a touch long press in `webkit-iphone`
  (added to that project's spec list); Escape cancels.
- The popup's Move later twice, the strip and sentence updating, focus kept; Publish; a visitor
  sees the new order.
- Edit a caption and alt text in the popup, Preview shows them, Publish, the public gallery has
  them.
- Remove from album asks, then the photo leaves the grid and the removed line offers Undo.
- No JavaScript: the photo page's Move earlier, Save and Remove.
- Library: search by alt text finds the image; each chip; the popup's Used in links to the page
  editor; Replace file; Delete asks and lists places.
- Axe: `a11y-states.spec.ts` gains the album popup open, the photo page without scripts, the
  library popup open, the library with a search that matches nothing; both palettes.
- `no-sideways-scroll.spec.ts` gains the album photo page and the library at 390 and 1280.

## Left to the builder

- Thumbnail sizes, the strip's exact look, and grid breakpoints (follow the mockups and the
  site's tokens; contrast pairs for the orange drop bar in both palettes).
- Whether `album_drag.js` shares code with `board_drag.js` or copies its gesture handling
  (prefer extracting a shared gesture module if it stays small).
- Splitting `media_editor.cpp` (1,900 lines) into the library view and the image popup.

## Calls I made (not discussed with the partner)

- A removed photo leaves the grid and is listed under it with Undo, rather than staying in the
  grid struck through.
- Caption and words in the popup store as typed; Done is only a close.
- The library pages at 60 with "Show more".
- The library's sort has three orders; "Date added" is the file's modification time.
- The album state's `base` holds each photo's caption and words as well as its key.
- An album state follows the names the copy shows; a renamed Album drops the old name's state.
- The merge rules at Publish (step 3), so a change made elsewhere to a shared album is not lost.
