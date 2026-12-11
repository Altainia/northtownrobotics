# Adding coaches and alumni on /admin/media/people

Short design, approved 2026-12-11.

## Why

`/admin/media/people` (`src/admin/people_editor.cpp`) edits, publishes, unpublishes and deletes the Staff and
Alumni rows that exist, but nothing creates one: a new coach or alumnus has to be typed into
`media/manifest.json` by hand. The partner expected an Add control.

## Goals

- **"+ Add coach"** under Staff and **"+ Add alumnus"** under Alumni, for whoever may open this screen today
  (`administer_site`).
- Each opens one popup (`ui::modal_dialog`, built in the screen's constructor) holding the fields a row of
  that kind already has: a coach's Name, Role, Email and Photo; an alumnus's Name, Graduation year, Role on the
  team, Note and Photo. Without JavaScript, a page of its own: `/admin/media/people/staff/new` and
  `/admin/media/people/alumni/new`, routed like the screen's other no-JavaScript paths, and the ordinary 404 for
  anyone else.
- **Name is the only required field.** Everything else can be filled in later on the row.
- **A new person starts unpublished** (`published = false`), like a new robot, sponsor or event, and appears
  as an ordinary row; the row's own Publish puts them on the site.
- A new coach goes at the end of Staff (`ordinal` one above the highest). A new alumnus takes their place in
  the list's existing order (graduation year).
- The photo is chosen with the image picker (`add_choose_image_button`), and its words follow the row's
  rules: Decorative, Alt text and Credit (`admin::place_fields`), "Describe this photo, or tick Decorative."
  for a photo with neither, nothing asked with no photo, and a key the image list lacks asked nothing.
- One manifest save per Add, through the same writer and backup as a row's Save (`manifest_writer::save`),
  with History or not exactly as a row's Save does today.
- After Add: the popup closes, the new row is drawn, "Added <name>. They are not on the site until you
  publish them." is announced, and the focus goes to the new row's Publish button.

## Non-goals

- No reordering of Staff beyond what exists today.
- No bulk import, and no change to how rows are edited, published or deleted.
- Person-identifying text stays tier 2: the new entry goes only into the manifest and its `media_db` mirror,
  never into `content/*.json`, History or `--export-content`.

## Tests

- Unit (people editor): Add with a name creates an unpublished row at the end of Staff and opens nothing on the
  site; a blank name is refused on the Name field and writes nothing; a photo with no words is refused; an
  alumnus lands in graduation-year order; the no-JavaScript page adds the same way.
- e2e: add a coach through the popup, publish the row and see them on the Staff page; add an alumnus without
  JavaScript. The popup goes in `a11y-states.spec.ts`'s states, and the no-JavaScript page in the route sweep
  and `no-sideways-scroll.spec.ts`.

## Left to the builder

- Whether the popup's form shares code with the row's form (it should, rather than a second copy of the
  fields and their checks).
- The exact ids, following the screen's `staff-…` / `alumni-…` scheme (`staff-add`, `staff-add-dialog`, …).
