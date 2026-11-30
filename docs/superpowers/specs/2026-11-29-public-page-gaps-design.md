# Public pages show only what is there — design

**Date:** 2026-11-29
**From:** `docs/future-work.md`, "Layout findings not in the approved mockups", first bullet (the
page-by-page review of 2026-11-26).

## Intent

A visitor should never see the site's bookkeeping. Today four kinds of gap leak onto public pages:

1. **NEEDS-INPUT text.** Every robot page prints "NEEDS-INPUT: robot specifications are not
   published on the live page" under Specifications and the same under Awards; two (Dennis
   Copperbottom, Robbie) print a marker as their whole About. In `content/pages.json` the markers
   are only in `meta_description`, which nothing renders, so no content page shows one today — but
   a section body that is a marker would.
2. **A missing image** (an asset key that resolves to nothing) renders `.asset-placeholder`: an
   empty dashed frame, `role="img"`, "Image not available".
3. **The Media page** prints eleven year headings ("2024", "2023", …) whose albums are empty, each
   with nothing under it.
4. **Section headings repeat the page title:** Resources / "Resources", Sponsors / "Our Sponsors",
   Upcoming Events / "Upcoming Events", Season Schedule / "Season Schedule" (unpublished), Alumni /
   "Team Alumni".

The team finds and fills gaps from the admin side, which already tracks them: the overview's
"Missing" and "Needs input" worklists (`/admin/worklists/missing`, `/admin/worklists/needs-input`).
The public page does not need to advertise them.

## Goals

- No NEEDS-INPUT marker reaches a public page.
- An unresolved image renders nothing: no frame, no placeholder, no announced "Image not available".
- A section with nothing under its heading is not rendered at all.
- No section heading repeats its page's title.
- Heading levels still never skip (axe runs with zero exclusions).

## Non-goals

- Filling the gaps. The 35 markers are content the team owes; they are filled through `/admin`.
- A marker *inside* otherwise real prose (a sentence mid-body). None exists in the content; hiding a
  whole body for one would hide real text. Only a body that **is** a marker is hidden (see the rule
  below). The e2e gate below is what notices if one ever appears.
- Admin previews. `make_asset_image` is public-page only (callers: section renderers, robot page,
  staff, alumni, sponsors); admin screens have their own previews and are unchanged.
- `meta_description`. Nothing renders it; leave it.

## Anti-goals

- Hiding a gap from the **admin** side. The worklists must keep finding every marker and every
  missing key; nothing here may change what `admin::find_needs_input` or the missing-key worklist
  counts.
- A row of coach cards falling out of line because one photo is missing.

## Approach

One sensible way, agreed in conversation: the renderers skip what has nothing real behind it, and
the repeated headings are a content edit.

Rejected: a render-time rule that drops a heading "repeating" the title. Exact equality catches
three of five; "Our Sponsors" and "Team Alumni" need fuzzy matching, which is guessing. Rejected:
a CSS-only hide (`:has()`, `display:none`) — the markup and its announcements would still ship, and
only the server can tell a marker from prose.

## Design

### The marker rule

`content::is_needs_input(text)`: true when `text`, trimmed (`text::trim`), starts with the marker.
The marker constant moves from `src/admin/needs_input.hpp` to a `src/content/` header (the public
renderers must not include `admin/`); `admin::needs_input_marker` becomes an alias for it, so the
README's `grep` and the overview still count the same spelling.

A body for which `is_needs_input` is true is treated exactly as an empty one, everywhere a public
page renders prose:

- `robot_page.cpp`'s `add_prose`: About, Specifications and Awards each skip their heading and body.
- `section_renderers.cpp`'s `add_body`, and `is_split` (a marker body is not "body text", so a
  section with a marker body and an image is single-column).
- A cards section whose body is a marker has no cards.

*(Builder-check call:)* **the rule covers every text field a public page prints**, not only prose:
section headings, a robot's `season`, events (title, location, description), sponsors (name, url —
`sponsors_section.cpp`'s hand-written `has_real_link` check becomes this rule), and staff and
alumni text. A marker in a field that **identifies** the item (an event's title, a sponsor's name,
a person's name, a robot's name) hides the whole item; a marker in any other field hides that field
alone. A list left with no items shows its type's existing empty state.

### Unresolved images render nothing

`make_asset_image` returns `nullptr` for a key that resolves to nothing (still logging the
`media: unresolved asset key` line to stderr, which is how an operator notices). Every caller skips
a null:

- Section renderers and the robot page (hero and gallery figures — a figure with no image is not
  rendered, caption and all).
- `is_split` also requires the image to **resolve**, so a section whose image is missing is laid out
  as plain text, not as a split with an empty column.
- **Sponsors:** no logo plaque; the sponsor's name still renders as today.
- **Alumni:** the card starts at the name.
- **Staff:** a key that resolves to nothing is treated as no key. That keeps the existing
  row-levelling rule: the empty, `aria-hidden` `.staff-photo-none` frame appears only when another
  coach in the section has a photo **that resolves**, so `any_photo` counts resolvable photos only.
  `tests/test_staff_section.cpp`'s "a staff photo key naming nothing keeps the placeholder" changes
  deliberately to assert this.

`.asset-placeholder` and its CSS (`_sections.scss`) are deleted, with the selectors that mention it.

**The e2e gate must be replaced, not kept.** `e2e/specs/assets.spec.ts` counts `.asset-placeholder`
on every published route and calls itself the hard gate for unresolved images; once a missing image
renders nothing it passes whatever happens, and a renderer asking for the wrong key, or fixture
media drifting from the content, becomes invisible. *(Builder-check call:)* the e2e server's stderr
goes to a log file, and a check run after every route has been visited (in `serial-after-all`, or
the global teardown) fails the run on any `media: unresolved asset key` line, naming the keys.
`global-setup.ts` already provisions every key the content uses, so a clean run has none. The
placeholder count is removed with the class.

### A section with nothing under its heading is not rendered

For hero, text, cards and gallery sections: after the two rules above, if there is no body, no
image that resolves, and (gallery) no album item whose image resolves, `render_section` returns `nullptr`;
`content_page.cpp` already skips a null. A heading on its own is not content. This is what removes
the Media page's empty years: they reappear the moment the team adds a photo to the album. The
robot page's own "Gallery" heading follows the same rule: no item whose image resolves, no heading.

The other section types (schedule, upcoming, sponsors, staff, alumni, contact form, members) keep
their own empty states ("No upcoming events are scheduled right now…"), which are real messages to
a visitor, not gaps.

### Repeated headings

Edit `content/pages.json`: clear the section heading on Resources, Sponsors, Upcoming Events, Season
Schedule and Alumni. The page's `h1` names the page.

**Heading levels must not skip** once the section `h2` is gone. Every renderer whose children are
headings takes one level up when the section has no heading:

- sponsors: tier names `h3` → `h2`
- upcoming: event titles `h3` → `h2`
- schedule: season `h3` → `h2`, event titles `h4` → `h3`
- alumni: names `h3` → `h2`
- staff and cards: the same rule, for consistency, though their seeded sections keep a heading

`schedule_section` already takes its title tag from the caller; the rest follow that pattern. One
small shared function for "the level below this section" is the builder's call, but there must not
be five copies of the rule.

**Tier-1 content seeds only once.** The edit reaches a fresh database (the cutover seed, the e2e
server's). An existing database — today only a dev one under `build/` — is changed through `/admin`,
not by re-seeding; nothing here migrates headings.

## Tests

- Unit (Wt test environment, as `test_staff_section.cpp`): a marker body, a marker About/Specs/Awards,
  an unresolved hero, an unresolved split image (falls back to single column), an empty gallery
  (not rendered), a gallery with one item (rendered), a sponsor with an unresolved logo, a staff row
  where only one coach's key resolves, and each heading-level shift with and without a section
  heading.
- Unit: a marker in each non-prose field above, both an identifying one (item hidden) and another
  (field hidden), and a gallery whose only item does not resolve (not rendered).
- e2e: a sweep over every published public route (the list `a11y.spec.ts` uses) asserting the page
  text contains no `NEEDS-INPUT`. Robot pages are the ones it must cover. The unresolved-key log
  gate above replaces the placeholder count.
- The axe sweeps already cover heading order on these routes; they run unchanged.
- Existing e2e that look for "Our Sponsors" or the other cleared headings are updated (the builder
  greps for them).
- Per CLAUDE.md, each new test is confirmed to fail with its code removed.

## Docs

Remove the first bullet from `docs/future-work.md`. Note in CLAUDE.md's `media/` hazard that an
unresolved key now renders nothing on public pages (the worklist is where it shows).

## Left to the builder

The helper's exact name and home for the heading-level rule; how `render_section` tests "nothing
under the heading" per type; test file layout.
