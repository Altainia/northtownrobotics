# People as cards, and "Used in" that lands on the spot — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A library "Used in" link opens the editor scrolled to the section, gallery or image field
that uses the image, briefly highlighted; `/admin/media/people` becomes a grid of person cards (staff
in one grid, alumni grouped by graduation year), each opening a popup (or, without JavaScript, a page)
with that person's fields and a Position block, and cards are dragged to reorder within their grid.

**Architecture:** The alumni order becomes data: the `media` domain gains its first migration
(`alumni.ordinal`, the alumnus's index in the manifest array), filled by the scan and read by
`load_alumni`. A pure module, `src/admin/people_order.{hpp,cpp}`, owns grouping, moves and the position
sentences; `src/admin/people_cards.{hpp,cpp}` draws a grid; `people_editor.cpp` keeps the person form
(today's row) and draws it into `#person-dialog`, or into a person page without JavaScript. The anchors
a Used in link lands on are named once, in `src/admin/editor_anchors.hpp`, used both by the editors
that draw those ids and by `media_worklist`'s `use_anchor`; `resources/js/scroll_to_use.js` scrolls to
and highlights the named element. Drag is `resources/js/people_drag.js`, reusing `album_drag.js`'s pure
half and reporting through a `JSignal` bridge.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo over SQLite, Catch2 (`Wt::Test::WTestEnvironment`), Playwright
(Chromium, and `webkit-iphone` for touch), plain browser JavaScript with Node-run unit tests
(`tests/js/*.mjs`), SCSS with the contrast gate.

**Spec:** `docs/superpowers/specs/2026-12-11-people-cards-used-in-design.md` (including its "Calls I
made", which are binding).

## Global Constraints

- Read `CLAUDE.md` first; it overrides defaults. **Do not edit `CLAUDE.md`**: Task 9 says what text to
  put in your report instead.
- Build `cmake --build build -j8` (never bare `-j`). Unit tests `ctest --test-dir build -j8` (one
  binary: `ctest --test-dir build -j8 -R <name>`). e2e one spec file at a time:
  `cd e2e && npx playwright test specs/<file> --project=main --workers=4 -g "<pattern>"`, with that
  spec's own setup tests in the `-g` pattern too (e.g. `provisions a coach and a mentor` for
  `admin.spec.ts`'s coach browser; `an admin to drag … as` for the drag specs). Touch:
  `--project=webkit-iphone`.
- New `src/**/*.cpp` files are picked up by the main binary's `GLOB_RECURSE`, but every test target
  in `tests/CMakeLists.txt` that links `people_editor.cpp`, `media_library_view.cpp`,
  `media_worklist.cpp` or `album_draft_editor.cpp` must list the new sources too. A pure-module test
  gets its own `add_executable` (copy `test_album_state`'s block). A new `tests/js/test_*.mjs` gets an
  `add_test` like `js_album_drag` (line ~620).
- clang-format 21; format only lines you change (`git clang-format`); a new file whole
  (`scripts/format.sh FILE`).
- **The site is live.** `northtown.db` holds real data; the alumni migration must be additive and
  guarded (`pragma_table_info`), and `media/manifest.json` must keep reading exactly as before (no new
  manifest key: `alumni_entry::ordinal` is never parsed from or written to the manifest).
- **People are tier 2.** No name in any address (anchors and pages use indexes), in any log line, in
  History, or in a Used in label. Never call `revision_db::record` from the people screen.
- **Rows are addressed by identity** (`people_editor.hpp`'s fourth rule): every write from a card,
  popup, page or drop carries `(index, identity)` captured when it was drawn, and goes through the
  existing `staff_identity_check` / `alumni_identity_check` against a fresh read. Never an index alone.
- Every press re-checks the sign-in first (`refresh_actor`, return at once on "signed out", nothing
  app-level after) and then `administer_site` (`may_edit_content(m_session)` as the screen does now).
- Popups: `ui::modal_dialog` / `ui::confirm_popup` built in the screen's **constructor**, refilled
  through a fresh `div`, never built in an Ajax update. No `Wt::JSlot`: browser calls go through a
  `JSignal` whose `window.` function is defined in the constructor and again in `enableAjax()`.
  Buttons only through `ui::add_button` / families (`add_container_button(…, button_family::tile)` for
  a card; a family control carries **no class of its own**: select it as `.people-grid > li > button`).
  Checkboxes `ui::form_checkbox`; text through `ui_text.hpp`; links `ui::page_link` (inside a popup
  `ui::mark_new_tab`); focus after a rebuild `ui::focus_in_place`; messages through `status_region`
  (`announce` / `report`). Wt 4.15 cannot create a `<button>` container inside a rendered one in an
  Ajax update: each grid is drawn whole into a new container through `ui::scripted_slot`, as
  `album_draft_editor.cpp`'s `render_photos` does.
- Colours only as roles (`v.role(...)`); a new colour on a fill is a contrast pair in both palettes and
  in `LIGHT_PAIRS` (`tests/js/test_contrast.mjs`).
- Copy, exactly (American spelling):
  - group headings `Class of <year>`, `No year`; empty sections `No coaches yet.`, `No alumni yet.`
  - card accessible name: staff `<name>, position <n> of <m>`; alumni `<name>, Class of <year>` or
    `<name>, no year`; card tag `Not on site`
  - position (staff): `Position 3 of 7 — after “A”, before “B”`, `Position 1 of 7 — first, before “B”`,
    `Position 7 of 7 — last, after “F”`, `The only coach`
  - position (alumni): `Position 2 of 5 in Class of 2024 — after “A”, before “B”` (and the `first, …` /
    `last, …` forms), `Position 2 of 5 with no year — …`, `The only alumnus in Class of 2024`,
    `The only alumnus with no year`
  - move buttons `First`, `Move earlier`, `Move later`, `Last`; popup announcement `Position <n> of <m>.`
  - after a drag `Moved <name> to position <n> of <m>.`
  - a stale drop or popup move `This list changed since it was shown. Nothing was moved.`
  - a stale person-page post `This list changed since the page was opened.`; link `Back to people`
  - Used in, an album shown somewhere: `Album <name> on <place>` where `<place>` is
    `Page: <title>, section <n>` or `Robot: <name> (<year>)`; an album nobody shows keeps
    `Album <name> (not on any page)`.

## Rulings on what the spec leaves open

Decided here; implement as written.

1. **Staff card name says "position", not "photo".** The spec's `<name>, photo N of M` is the album
   tile's wording; a coach without a photo would be announced as "photo 1 of 7". It is
   `<name>, position N of M`. (Flagged to the partner.)
2. **Rollback after the migration means restoring the backup.** The spec says the previous image still
   runs against the migrated database; it does not: `db::migrator::run` refuses a domain stamped above
   the build's newest migration ("from an older development build and must be recreated"). The README's
   deploy note says to back up `northtown.db` and `media/` first and that rolling back means restoring
   that backup. The migrator is not loosened. (Flagged to the partner.)
3. **One gallery reference, several homes.** `image_reference` keeps one `gallery_entry` reference per
   album photo (so Unused, Missing descriptions, takedowns and `photo_used_only_by_its_person` count as
   today) and gains `homes`: every gallery section (page order) and robot showing the album. Only the
   library's Used in expands `homes` into one entry each. `edit_path` / `view_path` stay the first
   home's.
4. **Worklist "Edit" links stay anchorless.** Only the library popup and `/admin/media/image/<key>` use
   anchors (an a11y state selects `a[href$="admin/media/people"]`).
5. **Anchors:** a page section `section-<id>` / `section-new-<n>` (the section's `<section>` block,
   same spelling as its field prefix today); a robot's hero `robot-hero-image`; a sponsor's logo
   `sponsor-logo-image` (each a new container wrapping the key field and `placed_image_field::build`);
   a robot's gallery `robot-gallery-album` (the album block's outer container, id `<prefix>-album`); a
   person `staff-card-<n>` / `alumni-card-<n>` by stored array index. A draft has none.
6. **Staff moves rewrite `ordinal` only, never the array**, so `staff-card-<n>` (array index) is stable
   across moves; the screen and the public page draw staff by `(ordinal, name)`.
7. **Every alumni write groups the array first** (save, publish, move, add, delete): stable-sorted by
   year, newest first, 0 last. A person's index after the write is found again by identity.
8. **A move from the popup keeps typed fields.** It redraws the grid and refreshes only the Position
   block; the screen's open-person record (`m_open`: kind, index, identity) is updated so Save acts on
   the new index. Save and Publish refill the whole popup for the person at their index after the write.
9. **Grids:** `people-staff-grid`; `people-alumni-grid-<year>` / `people-alumni-grid-none`, under `h3`
   `people-alumni-year-<year>` / `people-alumni-year-none`. Each `ul.people-grid` carries
   `data-people-grid` and `data-drag="on"` with scripts and two or more cards, else `"off"`.
10. **Popup and page ids:** `#person-dialog` (title = the name); its body and the page share one
    builder; field ids keep today's spelling (`staff-name-<n>`, `staff-save-<n>`, `alumni-asset-<n>`,
    `staff-delete-<n>`, `staff-delete-confirm-<n>`, `staff-delete-photo-<n>`, …) but labels are plain
    ("Name", not "Name for staff row 1": `person_naming` with `row_label` empty and `index` set).
    Position: `#person-position`, `#person-first`, `#person-earlier`, `#person-later`, `#person-last`
    (secondary, small; disabled where they cannot move), `#person-status` (polite). Page: `h2`
    `#person-heading` (the name), `#person-back` "Back to people". Opening the popup focuses
    `#<kind>-name-<n>`.
11. **Split of `people_editor.cpp`:** pure order logic to `people_order`, the grid to `people_cards`,
    the person form stays in `people_editor.cpp`. `media_library_view.cpp`'s `picture_url` moves to
    `src/admin/picture_url.hpp` (header-only) for the cards to share.
12. **Drag shares only the pure half.** `people_drag.js` copies `album_drag.js`'s gesture (as that file
    copied `board_drag.js`'s) and calls `window.ntrAlbumDrag.slotAt` / `barBetween` for geometry;
    `album_drag.js` is not changed. `site_shell` requires `people_drag.js` after `album_drag.js`.
13. **The highlight** is a 3px outline (offset 4px) in a new role `use-highlight` (start from
    `album-drop`'s hexes), measured on the page and on the surface fill in both palettes; it fades by
    `outline-color` transition over 2 s, and under reduced motion is shown 2 s then removed. The script
    stops re-scrolling once the person scrolls, presses or types.
14. **e2e drag fixtures** come from `global-setup.ts`: staff `E2E Drag Coach A/B/C` and
    `E2E WebKit Drag Coach A/B/C`, alumni `E2E Drag Graduate A/B/C` (1990) and
    `E2E WebKit Drag Graduate A/B/C` (1991), all published, appended so no existing fixture's index
    changes. A drag spec asserts the relative order of its own three only.

## Review Focus

- **Another tab changed the list** between drawing and a drop, popup move or page post (a person added
  before, or deleted): nothing moves, the message says so, the grid redraws. Tests in Tasks 5 and 7.
- **A hand-edited manifest with alumni out of year order**: drawn grouped on the screen and the public
  page; the first write groups the array without losing anyone. Tests in Tasks 1, 2 and 5.
- **A duplicate alumni identity** (two rows, same name and year): the card opens, but a move or save
  is refused with the existing ambiguity message, never misdirected. Test in Task 5.
- **A Used in anchor that names nothing** (the section deleted, or a person removed since): the editor
  opens at its top, no highlight, no script error. Test in Task 4.
- **A name with markup or a very long one**: the card's text, tooltip and accessible name are plain
  text (no injection), one line, the card's size unchanged. Tests in Task 6.

---

### Task 1: Alumni order in the database (the media domain's first migration)

**Files:**
- Modify: `src/media/asset.hpp` (`alumni_entry`, `alumni_record`)
- Modify: `src/media/media_db.hpp`, `src/media/media_db.cpp` (`open_media`, `upsert_alumni`, `load_alumni`)
- Modify: `src/media/media_scanner.cpp` (the alumni loop, ~line 94)
- Test: `tests/test_media_db.cpp`, `tests/test_media_scanner.cpp`, `tests/test_alumni_section.cpp`

**Interfaces:**
- Produces: `alumni_entry::ordinal` (`int`, the index in the manifest's alumni array; set by the scan,
  never read from or written to the manifest); `alumni_record::ordinal` mapped as `"ordinal"`;
  `inline constexpr int media::media_schema_version = 2;` and
  `std::vector<db::migrator::migration> media::media_migrations();` in `media_db.hpp` (use the namespace
  `media_db` already lives in); `load_alumni` ordered `grad_year desc, ordinal`.

- [ ] **Step 1: Write the failing tests** in `tests/test_media_db.cpp`:
  - `"an existing media database gains alumni.ordinal"`: open a `media_db` on a temp file (`unique_temp_path`),
    then on a raw `Wt::Dbo::Session` run `ALTER TABLE alumni DROP COLUMN ordinal` and
    `UPDATE schema_version SET version = 1 WHERE domain = 'media'`; reopen a `media_db` on the file;
    `CHECK(media_version(path) == media::media_schema_version)` and
    `select count(*) from pragma_table_info('alumni') where name = 'ordinal'` is 1.
  - `"the alumni migration does nothing when the column is already there"`: version set back to 1 with
    the column kept; reopening does not throw and stamps 2.
  - `"load_alumni orders a year by ordinal, not by name"`: upsert `Zed` (2020, ordinal 0), `Amy` (2020,
    ordinal 1), `Bo` (2021, ordinal 2), `Cy` (0, ordinal 3); names in order `Bo, Zed, Amy, Cy`.
  - Update the two existing baseline checks (lines ~303 and ~471) to `media::media_schema_version`;
    grep `tests/` for other `baseline_version` checks on `"media"`.
  In `tests/test_media_scanner.cpp`: `"the scan writes each alumnus's array index as ordinal"` (a
  manifest with alumni `Zed`, `Amy` in 2020; `load_alumni` gives `Zed, Amy` and ordinals 0, 1).
  In `tests/test_alumni_section.cpp`: `"alumni in one year are drawn in their stored order"` (render
  order `Zed` before `Amy`).
- [ ] **Step 2: Run** `ctest --test-dir build -j8 -R "media_db|media_scanner|alumni_section"` after
  building; expect the new cases to FAIL (no column / name order).
- [ ] **Step 3: Implement.** Field `int ordinal{0}` on both structs; `Wt::Dbo::field(a, ordinal,
  "ordinal")`. `media_migrations()` returns one `migration{2, "alumni.ordinal: the order within a
  graduation year", apply}` whose `apply` runs the `pragma_table_info` count query and executes
  `ALTER TABLE alumni ADD COLUMN ordinal integer not null default 0` only when it is 0. Pass it to
  `db::open_domain` in `open_media`. `upsert_alumni` sets ordinal with `set_if_changed`. The scanner
  numbers `accepted.alumni` by position (0-based) on a copy before `upsert_alumni`. `load_alumni`'s
  `orderBy("grad_year desc, ordinal")`.
- [ ] **Step 4: Run** the same `ctest` line, then the whole `ctest --test-dir build -j8`; all PASS.
- [ ] **Step 5: Commit** `feat(media): alumni keep their hand-arranged order within a year (media schema 2)`.

### Task 2: The people order module, and the screen drawn in it

**Files:**
- Create: `src/admin/people_order.hpp`, `src/admin/people_order.cpp`
- Modify: `src/admin/people_editor.cpp` (draw rows in this order; Add alumnus through the module;
  remove `alumni_insert_at` / `next_staff_ordinal` copies there)
- Test: `tests/test_people_order.cpp` (own `add_executable`), `tests/test_people_editor.cpp`

**Interfaces:**
- Produces (namespace `admin`):
  - `std::vector<std::size_t> staff_order(const std::vector<staff_entry>&)` — indices by `(ordinal, name)`, stable.
  - `struct alumni_group { int grad_year; std::vector<std::size_t> indices; };`
    `std::vector<alumni_group> alumni_groups(const std::vector<alumni_entry>&)` — newest year first,
    0 last, array order inside.
  - `std::string alumni_group_label(int grad_year)` — `Class of 2024` / `No year`.
  - `std::vector<std::size_t> group_alumni(std::vector<alumni_entry>&)` — stable grouping in place;
    returns `new_index[old_index]`.
  - `enum class move_to { first, earlier, later, last };`
    `std::size_t target_of(move_to, std::size_t position, std::size_t count)` (clamped).
  - `void move_staff(std::vector<staff_entry>&, std::size_t index, std::size_t to_position)` — moves
    within `staff_order` and renumbers every ordinal 1…N in the new order; array untouched.
  - `std::size_t move_alumnus(std::vector<alumni_entry>&, std::size_t index, std::size_t to_position)` —
    groups, moves within the person's year run, returns their new index.
  - `std::size_t move_alumnus_to_year(std::vector<alumni_entry>&, std::size_t index, int grad_year)` —
    sets the year, groups, places them last in that year's run, returns the new index.
  - `std::size_t alumni_insert_at(const std::vector<alumni_entry>&, int grad_year)` — end of the year's
    run (moved here unchanged).
  - `std::string staff_position_sentence(const std::vector<std::string>& names_in_order, std::size_t position)`
    and `std::string alumni_position_sentence(const std::vector<std::string>& names_in_group, std::size_t position, int grad_year)`
    — the Global Constraints copy, with “ ” quotes as `album_state.cpp`'s `position_sentence`.

- [ ] **Step 1: Write the failing tests** in `tests/test_people_order.cpp`: `"staff are ordered by
  ordinal, then name"`; `"alumni groups run newest first with No year last"`; `"an out-of-order alumni
  array is grouped without losing anyone"` (group_alumni's returned map is a permutation);
  `"each staff move renumbers the ordinals 1 to N"` (all four `move_to`, from the middle and from each
  end; ordinals exactly `{1,…,N}` after); `"an alumnus moves only within their year"`; `"a changed year
  puts the alumnus last in the new year"`; `"the position sentences"` (every copy form above, including
  `The only coach` and `The only alumnus with no year`); `"target_of stays in range"`.
  In `tests/test_people_editor.cpp`: `"staff rows are drawn by ordinal, not array order"` (array
  `[B ord 2, A ord 1]`: A's name appears before B's in the render).
- [ ] **Step 2: Run** `ctest --test-dir build -j8 -R "people_order|people_editor"`; expect FAIL.
- [ ] **Step 3: Implement** the module (no Wt) and make `build_staff` / `build_alumni` iterate
  `staff_order` / `alumni_groups` (row ids stay by stored index, so e2e is unaffected).
- [ ] **Step 4: Run** the same line and the full `ctest`; PASS.
- [ ] **Step 5: Commit** `feat(people): one module for the people order and its sentences`.

### Task 3: Used in names the spot

**Files:**
- Create: `src/admin/editor_anchors.hpp` (header-only)
- Modify: `src/admin/page_editor.cpp` (replace local `section_prefix` with `section_anchor`; `block->setId(prefix)`)
- Modify: `src/admin/robot_editor.cpp`, `src/admin/sponsor_editor.cpp` (wrap the image key field and
  `placed_image_field::build` in a container with the anchor id)
- Modify: `src/admin/album_draft_editor.cpp` (`build`: outer `album` container `setId(block.prefix + "-album")`)
- Modify: `src/admin/media_worklist.hpp`, `src/admin/media_worklist.cpp` (`homes`, `person_index`, `use_anchor`)
- Modify: `src/admin/media_library_view.cpp` (Used in entries and links)
- Test: `tests/test_media_worklist.cpp`, `tests/test_media_library_view.cpp`, `tests/test_page_editor.cpp`,
  `tests/test_entity_editors.cpp`, `tests/test_album_editor.cpp`

**Interfaces:**
- Produces (`editor_anchors.hpp`, namespace `admin`): `std::string section_anchor(long long section_id)`;
  `inline constexpr std::string_view robot_hero_anchor = "robot-hero-image";`
  `sponsor_logo_anchor = "sponsor-logo-image";` `robot_gallery_anchor = "robot-gallery-album";`
  `std::string person_card_anchor(bool staff, std::size_t index)`.
- Produces (`media_worklist.hpp`): `struct album_home { std::string label; std::string edit_path; std::string view_path; std::string anchor; };`
  `image_reference::homes` (`std::vector<album_home>`, gallery entries only),
  `image_reference::person_index` (`std::optional<std::size_t>`, staff and alumni photos only),
  `std::string use_anchor(const image_reference&)` (empty for a draft and a gallery entry).

- [ ] **Step 1: Write the failing tests.** `test_media_worklist.cpp`: `"each kind of place has its
  anchor"` (section → `section-<id>`, robot, sponsor, staff index 2 → `staff-card-2`, alumni →
  `alumni-card-<n>`, draft → empty); `"an album shown by two pages and a robot has three homes, in page
  order then robots"` with each home's label, `edit_path` and anchor; `"a gallery entry is still one
  reference"` (count unchanged). `test_media_library_view.cpp`: Used in for an album shown twice has two
  `li`, texts `Album <name> on Page: …` / `… on Robot: …`, hrefs ending `#section-<id>` and
  `#robot-gallery-album`; a section use's href ends `/admin/pages/<slug>#section-<id>`; a coach's
  `/admin/media/people#staff-card-0`; a draft's has no `#`. `test_page_editor.cpp`: the section block
  `section-<id>` exists (and `section-new-1` for an added one). `test_entity_editors.cpp`:
  `robot-hero-image` contains `robot-hero-asset-key`; `sponsor-logo-image` contains
  `sponsor-logo-asset-key`. `test_album_editor.cpp`: the robot editor has `robot-gallery-album`.
- [ ] **Step 2: Run** `ctest --test-dir build -j8 -R "media_worklist|media_library_view|page_editor|entity_editors|album_editor"`; FAIL.
- [ ] **Step 3: Implement.** `collect_image_references` builds `homes` from the gallery sections it
  already walks (label `Page: <title or slug>, section <ordinal>`, anchor `section_anchor(section.id)`)
  then robots (label `Robot: <name> (<year>)`, anchor `robot_gallery_anchor`), and sets `person_index`
  in the staff and alumni loops. The library builds each link as
  `Wt::WLink{Wt::LinkType::Url, ui::bookmark_url(path) + "#" + anchor}` (no `#` for an empty anchor),
  still through `ui::mark_new_tab` in the popup; a gallery entry with homes draws one `li` per home
  (`use.label + " on " + home.label`, the same words suffix), without homes as today.
- [ ] **Step 4: Run** the same line and the full `ctest`; PASS. Then
  `npx playwright test specs/admin.spec.ts -g "the library"` (its Used in filter matches `Album <name>`).
- [ ] **Step 5: Commit** `feat(media): Used in links name the section, field or card that uses the image`.

### Task 4: Landing on the spot (scroll and highlight)

**Files:**
- Create: `resources/js/scroll_to_use.js`, `tests/js/test_scroll_to_use.mjs`
- Modify: `src/widgets/site_shell.cpp` (require it), `tests/CMakeLists.txt` (`js_scroll_to_use`)
- Modify: `resources/scss/_variables.scss` (role `use-highlight`; pairs `ui-use-highlight`,
  `ui-use-highlight-surface` and their `dark-` twins), `tests/js/test_contrast.mjs` (`LIGHT_PAIRS`),
  `resources/scss/_admin.scss` (`.use-highlight`, `.use-highlight-fading`)
- Test: `e2e/specs/admin.spec.ts` (beside "the library: … Used in …", ~line 4462)

**Interfaces:**
- Produces: `window.ntrScrollToUse = { targetId(hash) }` — the decoded id when `hash` is `#` plus
  `[A-Za-z][A-Za-z0-9_-]*`, else `null` (a `#/…` internal path, empty, or anything else).
- Classes `use-highlight` (outline, `scroll-margin-top: 1rem`) and `use-highlight-fading`.

- [ ] **Step 1: Write the failing tests.** `test_scroll_to_use.mjs`: `targetId('#section-12') ===
  'section-12'`, `'#staff-card-0'`, `null` for `''`, `'#'`, `'#/admin'`, `'#a b'`, `'#<img>'`,
  `'#9x'`. e2e `"a Used in link opens the editor scrolled to the section, highlighted, then not"`:
  viewport height 600; open the library popup of a section image whose page has its section below the
  fold (pick from `global-setup.ts`; else the page with most sections); take the Used in link's popup
  page; `expect(target).toHaveClass(/use-highlight/)`; its `boundingBox().y` is ≥ 0 and < 600; then
  `expect(target).not.toHaveClass(/use-highlight/, { timeout: 5000 })`. And `"an anchor naming nothing
  opens the editor at its top"`: `gotoSettled` the editor with `#section-999999`; no `.use-highlight`
  after 1 s, `scrollY` is 0, no page error (`page.on('pageerror')`).
- [ ] **Step 2: Run** `ctest --test-dir build -j8 -R js_scroll_to_use` and the e2e pair; FAIL.
- [ ] **Step 3: Implement.** Read the hash once at load. Look for the element now and, through a
  `MutationObserver` on `document`, for 5 s; each newly arrived element with that id (a `WeakSet` of
  handled ones; the Ajax upgrade may replace it) gets `use-highlight`, then `scrollIntoView({block:
  'start', behavior: reduced ? 'auto' : 'smooth'})`, then `use-highlight-fading` on the next frame;
  both classes go at `transitionend` (fallback 2.4 s), or after 2 s under reduced motion. Stop
  scrolling (not highlighting) after the first `wheel`, `touchstart`, `keydown` or `pointerdown`. Never
  move the focus. CSS: the fade transition only under `prefers-reduced-motion: no-preference`; outline
  only, so nothing moves.
- [ ] **Step 4: Run** the full `ctest` (contrast gate included) and the e2e pair; PASS.
- [ ] **Step 5: Commit** `feat(admin): an editor opened from Used in scrolls to the use and highlights it`.

### Task 5: The person page (with the Position block and the moves)

**Files:**
- Modify: `src/admin/people_editor.hpp` (`people_view::staff_person`, `alumni_person`;
  `make_people_editor(const render_context&, people_view, std::size_t index = 0)`)
- Modify: `src/admin/people_editor.cpp`
- Modify: `src/admin/admin_shell.cpp` (~line 389: the two exact person paths)
- Test: `tests/test_people_editor.cpp`, `tests/test_admin_shell.cpp`, `tests/test_admin_routes.cpp`,
  `e2e/specs/admin.spec.ts`

**Interfaces:**
- Consumes: Task 2's module.
- Produces (inside `people_editor.cpp`): `struct person_ref { person_kind kind; std::size_t index; std::string name; std::string role; int grad_year; };`
  `void draw_person(Wt::WContainerWidget* body, const person_ref&, bool page)` (today's row: fields,
  photo choice, Save, Publish/Unpublish, Delete…, then the Position block; the popup in Task 6 is its
  second caller); `std::optional<std::size_t> move_person(const person_ref&, move_to)` (re-check,
  identity check, one manifest save through the screen's existing apply path, returns the new index);
  `std::string person_path(person_kind, std::size_t index)` →
  `/admin/media/people/staff/<n>` / `/admin/media/people/alumni/<n>`.
- The staff form loses **Order** (`add_staff_fields`' `with_order`, `staff_controls::ordinal`,
  `save_staff`'s ordinal argument); a Save keeps the stored ordinal. `save_alumni` with a changed year
  uses `move_alumnus_to_year`; every alumni write groups first (ruling 7).

- [ ] **Step 1: Write the failing tests** (`setAjax(false)` for the page): `"a coach's page holds only
  their fields, their position and Back to people"`; `"a person index past the end is the 404"`
  (`make_people_editor` returns null; `render_admin_screen` for `/admin/media/people/staff/9`,
  `/staff/01`, `/staff/x`, `/staff/0/extra`, `/alumni/-1` all null; `/staff/0` not null);
  `"the staff form asks no Order"`; `"Move earlier on a coach's page renumbers the staff"`;
  `"Move later on an alumnus's page stays within their year"`; `"a changed year on an alumnus's page
  moves them last in the new year"`; `"a post whose index now holds someone else changes nothing and
  says the list changed"` (another person inserted before, through `fixture.manifest`, between render
  and press; message `This list changed since the page was opened.`); `"a move on an ambiguous alumnus
  is refused with the ambiguity message"`; `"a demotion between render and a move moves nobody"`;
  `"any alumni write leaves the array grouped"`. In `test_admin_routes.cpp` add the two person paths to
  the drafter and uploader "may not open" lists. Migrate any existing unit test that relied on the
  Order field.
  e2e (admin.spec.ts) `"a person page without JavaScript: Move earlier, Save, and Delete asked in
  place"`: `markUnscripted`; add a coach through `/admin/media/people/staff/new`; follow to their page;
  Move earlier (position sentence changes); Save a role; Delete… answered in place
  (`ui::add_inline_confirmation`); lands on `/admin/media/people` with the takedown notice.
- [ ] **Step 2: Run** `ctest --test-dir build -j8 -R "people_editor|admin_shell|admin_routes"`; FAIL.
- [ ] **Step 3: Implement.** Route only canonical decimals (`std::to_string(n) == segment`). The page
  draws the shared `h1`, then `#person-heading`, `draw_person(…, page = true)`, `#person-back`. A press
  that changes the person's index (a move, an alumni year change) navigates to the new `person_path`
  with the notice and focus carried (`m_carry_notice`, `ctx.carried_focus`; the `go_to` pattern from
  `media_library_view.cpp`: `setInternalPath` with scripts, else `redirect(makeAbsoluteUrl(ui::bookmark_url(path)))`).
  A Delete navigates to `/admin/media/people` with the existing takedown sentence. The list screen is
  unchanged in this task.
- [ ] **Step 4: Run** the `ctest` line, the full `ctest`, then the new e2e test; PASS.
- [ ] **Step 5: Commit** `feat(people): a page per person, with its position and moves`.

### Task 6: Cards and the person popup

**Files:**
- Create: `src/admin/people_cards.hpp`, `src/admin/people_cards.cpp`, `src/admin/picture_url.hpp`, `e2e/people.ts`
- Modify: `src/admin/people_editor.cpp` (the list view; `#person-dialog`; Add focuses the new card)
- Modify: `src/admin/media_library_view.cpp` (use `picture_url.hpp`)
- Modify: `resources/scss/_admin.scss`, `resources/scss/_icons.scss`, `resources/js/tooltip.js`
- Modify: `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts` (existing people tests and states)
- Test: `tests/test_people_editor.cpp`

**Interfaces:**
- Produces: `admin::picture_url(const asset_entry&, bool small)` (moved unchanged).
  `struct person_card { std::string id; std::string name; std::string accessible_name; std::string picture; bool on_site; std::size_t index; std::string page_path; };`
  `void add_people_grid(Wt::WContainerWidget* parent, const std::string& grid_id, std::vector<person_card> cards, std::function<void(std::size_t index)> open)`
  — a `scripted_slot`: scripted, each card a tile `add_container_button` (`aria-label`, `aria-haspopup="dialog"`,
  `data-person-index` = position in the grid) calling `open(index)`; plain, a link to `page_path`
  (`ui::page_link`, `style_as_family(…, tile)`) named the same. Each `li.person-card-slot` holds the
  card: a picture (`img alt=""`, lazy) or a `ui::icon::person` placeholder, the name (one line,
  ellipsis), an `aria-hidden` `.icon-tooltip` with the full name, and `Not on site` (`<id>-off`,
  `aria-describedby`) when unpublished. The picture is `picture_url(*ctx.media.find_asset(key), true)`
  when the manifest lists the key, else the placeholder.
- e2e helper `e2e/people.ts`: `personCard(page, kind: 'staff'|'alumni', name): Locator` (by
  accessible-name prefix `<name>,`), `openPerson(page, kind, name): Promise<number>` (clicks the card,
  waits for `dialog#person-dialog[open]` and `#<kind>-name-<n>` focused, returns n),
  `gotoPersonPage(page, kind, name): Promise<number>`.

- [ ] **Step 1: Write the failing tests:** `"the people screen draws a card per person and no
  fields"` (no `staff-name-0` until a card is opened); `"a card without a photo, or whose key names
  nothing, draws the person placeholder"`; `"a card's name says its position or its class"`; `"a person
  not on the site carries Not on site"`; `"alumni cards are grouped newest first with No year last"`
  (out-of-order array); `"opening a card fills the person popup with that person and their position"`;
  `"Move later in the popup redraws the grid and the position but keeps typed fields"`; `"a name with
  markup is plain text on the card"` (`<b>Al</b>` escaped in text and `aria-label`); `"Delete in the
  popup asks over it and closes it"`. Migrate existing `test_people_editor.cpp` cases: click
  `staff-card-<n>` / `alumni-card-<n>` before acting on a person's controls (ids unchanged), or build the
  person page for the cases about the plain form.
  e2e (admin.spec.ts): `"a coach's card: edit the role in its popup, Save, Close; the card and the
  public Staff section follow"`; `"an alumnus whose year changes in the popup moves to that year's
  group"` (own added alumnus); `"a long name is cut on its card, its tooltip shows it whole, and the
  card keeps its size"` (card box equal to a short-named card's; tooltip visible on focus with the full
  name). Rewrite every existing test that went to `/admin/media/people` and used row fields
  (`grep -n "media/people" e2e/specs/*.ts`: admin.spec ~1299–1307, 2967–3317, 4582, 4699–4767;
  a11y-states ~5415–5426): open the person with `openPerson` / `gotoPersonPage` instead, keeping each
  test's intent; loops that read every row's `inputValue` find the person by card name instead.
- [ ] **Step 2: Run** `ctest --test-dir build -j8 -R people_editor`; FAIL.
- [ ] **Step 3: Implement.** Build `#person-dialog` (and keep the screen's confirm popup) in the
  constructor; open = `set_title(name)`, fresh body, `draw_person(…, page = false)`, `open()`. Grid
  redraw in a new container on every change (Task 2 order; ruling 9 ids). After a write, ruling 8.
  Delete: close the popup, `focus_after(status, section heading)`. Cards' CSS: a grid of tiles like the
  library's (`.people-grid > li > button`, layout only), a 4:5 `object-fit: cover` thumb, name
  `white-space: nowrap; overflow: hidden; text-overflow: ellipsis`. Tooltip: `_icons.scss` shows
  `.person-card-slot:is(:hover, :focus-within):not([data-tooltip-dismissed]) .icon-tooltip`;
  `tooltip.js` adds `.person-card-slot` to its selector and restores on `focusout`.
- [ ] **Step 4: Run** the full `ctest`, then `admin.spec.ts` people tests and `a11y-states.spec.ts`
  (`-g "person"`); PASS.
- [ ] **Step 5: Commit** `feat(people): people as cards, each opening a popup with its fields`.

### Task 7: Dragging cards

**Files:**
- Create: `resources/js/people_drag.js`, `tests/js/test_people_drag.mjs`, `e2e/specs/people-drag.spec.ts`
- Modify: `src/admin/people_editor.cpp` (a `people_drop_bridge`, the drop handler, the drawn grids),
  `src/widgets/site_shell.cpp`, `tests/CMakeLists.txt` (`js_people_drag`), `resources/scss/_admin.scss`
- Modify: `e2e/playwright.config.ts` (`peopleDrag*` and `peopleDragWebkit*` accounts, `--create-admin`
  lines, `testMatch: /(board|album|people)-drag\.spec\.ts$/`), `e2e/global-setup.ts` (ruling 14)
- Test: `tests/test_people_editor.cpp`

**Interfaces:**
- Consumes: `window.ntrAlbumDrag.slotAt`, `barBetween`.
- Produces: `window.ntrPeopleDrop(gridId, from, to)` (defined by `people_drop_bridge` in its constructor
  and `enableAjax()`, `Wt::JSignal<std::string, int, int>`); `window.ntrPeopleDrag = { finalIndex(from, slot) }`
  (`slot > from ? slot - 1 : slot`, `null` when that equals `from`). The screen keeps
  `std::map<std::string, std::vector<person_ref>> m_drawn` per grid id from its last draw.

- [ ] **Step 1: Write the failing tests:** `test_people_drag.mjs` for `finalIndex`. Unit: `"a drop
  renumbers the staff and says where it went"` (emit the signal: `Moved <name> to position 3 of 3.`);
  `"a drop inside a year reorders only that year"`; `"a drop whose person changed since moves nothing"`
  (message `This list changed since it was shown. Nothing was moved.`); `"a drop naming an unknown grid
  or index moves nothing"`. e2e `people-drag.spec.ts` (serial, own admin per project, like
  `album-drag.spec.ts`): mouse drag own coach A after C → B, C, A on the grid and the public Staff
  section; Escape and a drop in place change nothing; alumni A after C inside 1990 (public Alumni
  follows); a drag from 1990 released over the 2020 grid shows no bar and changes neither; touch long
  press (copy that spec's `finger`) in `webkit-iphone`. Each test computes its expectation from the
  order it reads first.
- [ ] **Step 2: Run** `ctest --test-dir build -j8 -R "people_editor|js_people_drag"`; FAIL.
- [ ] **Step 3: Implement** `people_drag.js` from `album_drag.js` (lift after 6 px or a 450 ms hold,
  `body > .people-drop-bar`, `.is-drag-origin`, `html.people-drag-active`, Escape / blur / hidden /
  cancel put back; only `[data-people-grid][data-drag="on"]`, only within the lifted card's grid). The
  handler re-checks, validates grid and index against `m_drawn`, runs the identity check on a fresh
  read, applies `move_staff` / `move_alumnus`, redraws, `ui::focus_in_place({card id})`, announces.
- [ ] **Step 4: Run** the `ctest` line, then `people-drag.spec.ts` in `main` and `webkit-iphone`; PASS.
- [ ] **Step 5: Commit** `feat(people): drag a card to reorder, within its grid`.

### Task 8: Coverage gates

**Files:**
- Modify: `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts` (~line 392),
  `e2e/specs/drafts-visitor.spec.ts` (~line 57)

- [ ] **Step 1: Add** a11y states (each with `present[]` visible): `person popup open` (coach;
  `dialog#person-dialog[open] #person-position`); `person popup's delete question` (stacked
  `staff-delete-confirm-<n>` open, nothing confirmed; use the photo-holding fixture coach so "Also
  delete their photo" shows); `person page without JavaScript` (`scripted: false`,
  `#person-heading`, `#person-back`); `person page's delete asked in place` (`scripted: false`,
  `posted: true`, the inline confirmation group); `an editor scrolled to a highlighted use`
  (`.use-highlight`). Add `/admin/media/people/staff/0` and `/admin/media/people/alumni/0` to
  no-sideways-scroll's list and to drafts-visitor's 404 list.
- [ ] **Step 2: Run** each spec alone (with its setup tests in `-g`); PASS in both palettes.
- [ ] **Step 3: Commit** `test(people): axe, sideways scroll and drafter coverage for cards and pages`.

### Task 9: Documentation

**Files:**
- Modify: `README.md` ("Deploying": back up `northtown.db` and `media/` before deploying this release;
  the `media` schema moves to 2 at first start; the previous image refuses the migrated database, so
  rolling back means restoring the backup. "Administering the site": people as cards, drag, Position,
  the person pages)
- Modify: `docs/known-issues.md` (the paragraph near line 1492 on the first migration: it has
  happened, `media` v2 and its guard; the person page refusing a changed list; a highlight is not
  re-run after the person scrolls)

- [ ] **Step 1: Write** the README and known-issues text above.
- [ ] **Step 2: In your report, give the CLAUDE.md text** for the lead to paste: a paragraph after the
  accounts/documents follow-ups (people as cards, `#person-dialog`, person pages and their routes,
  `people_order`, `people_cards`, drag, Used in anchors and `scroll_to_use.js`); a replacement for
  "Every domain is at its baseline" saying `media` is at version 2 (`media_migrations`, guarded) and
  every other domain at its baseline; Shared utilities entries for `editor_anchors.hpp`,
  `picture_url.hpp` and `people_order.hpp`.
- [ ] **Step 3: Run** the full `ctest` once more (format check included).
- [ ] **Step 4: Commit** `docs: people as cards, Used in landing, and the media schema's first migration`.
