# The media library and the album editor Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A gallery is edited where it is shown (a grid of the album's photos in the page and robot
editors, dragged or moved with buttons, each photo's caption and words in a popup), its changes held in
the draft as the album's whole intended state and merged into the live album at Publish; and
`/admin/media` becomes a searchable, filterable library of thumbnails that edits files, not words.

**Architecture:** A pure model, `src/admin/album_state.{hpp,cpp}` (the state, its JSON, the reading of
the old `album_change` array, the Publish merge, moves and the position sentence), replaces
`draft_payload::album_changes` with `album_states` everywhere a payload is read: storage (`draft_db`,
which converts an old array against the live album at the read), preview (`draft_images`), the checks,
and Publish (`apply_album_states`). `album_draft_editor` keeps its two callers and its host struct
(reshaped for states) and draws a grid, a photo popup and, without JavaScript, a photo page; drag is
`resources/js/album_drag.js` reporting through a `JSignal` bridge widget. The library is a new screen,
`src/admin/media_library_view.cpp`, over a pure filter/search/sort module
`src/admin/media_library.{hpp,cpp}`; `media_editor.cpp` keeps only its free functions (upload, delete,
adopt, detach).

**Tech Stack:** C++23, Wt 4.15, Catch2 (`Wt::Test::WTestEnvironment`), Playwright (Chromium, and the
`webkit-iphone` project for touch), plain browser JavaScript with Node-run unit tests (`tests/js/*.mjs`).

**Spec:** `docs/superpowers/specs/2026-12-11-media-library-album-editor-design.md`. Mockups the partner
approved: `.superpowers/brainstorm/2115480-1796964636/content/album-editor-v2.html` and `library.html`.

## Global Constraints

- Read `CLAUDE.md` first; it overrides defaults. **Do not edit `CLAUDE.md`**: Task 9 gives the text to put
  in your report.
- Build `cmake --build build -j8` (never bare `-j`). Unit tests `ctest --test-dir build -j8` (one binary:
  `ctest --test-dir build -j8 -R <name>`). e2e, one spec file at a time:
  `cd e2e && npx playwright test specs/<file> --project=main --workers=4 -g "<pattern>"`. `admin.spec.ts`
  tests that use the coach browser need `provisions a coach and a mentor` in `-g` too; check how each spec
  you run gets its accounts (most make their own through a bootstrap admin, `playwright.config.ts`).
  Touch tests: `--project=webkit-iphone`.
- New `src/*.cpp` files are picked up by the main binary's `GLOB_RECURSE`, but every test target that
  links `album_draft_editor.cpp` or `media_editor.cpp` (`tests/CMakeLists.txt`, the big list near line
  170–230) must list the new sources too; a pure-module test gets its own `add_executable` like
  `test_draft_payload` (line ~2639). A new `tests/js/test_*.mjs` gets an `add_test` like `js_md_editor`
  (line ~583).
- clang-format 21; format only lines you change (`git clang-format`); a new file whole
  (`scripts/format.sh FILE`).
- **The site is live with real drafts.** The `album_changes_json` column of `content_draft` and
  `unsaved_copy` may hold the old form (a JSON array of `{album, key, add, caption}`), and old drafts'
  `placements` may hold `album:<name>` entries carrying an added photo's words and caption. Both must keep
  reading and publishing correctly. **No schema change**: the new form goes in the same column.
- Popups: a `ui::modal_dialog` / `ui::confirm_popup` built in the host screen's **constructor**, refilled
  through a fresh `div`, never built in an Ajax update (the `<dialog>` hazard). No `Wt::JSlot`; browser
  calls go through a `JSignal` whose `window.` function is defined in the constructor and again in
  `enableAjax()`. Buttons only through `ui::add_button` / families (`add_container_button` with
  `button_family::tile` for a photo or library tile; `style_as_filter_chip` for chips); checkboxes only
  `ui::form_checkbox`; text through `ui_text.hpp`; links `ui::page_link` (inside a popup
  `ui::mark_new_tab`); focus after a rebuild `ui::focus_in_place`; failures/successes through
  `status_region`. Every press re-checks the sign-in first (`refresh_actor` / the host's `may_write`) and
  returns at once on "signed out".
- Words belong to places: the library never edits words. Album photo words are tier 2: never logged,
  never in History, `--export-content` or `content/*.json`.
- Copy, exactly (American spelling):
  - tile name `<caption or key>, photo <n> of <m>`; deleted stand-in `This image was deleted`
  - removed line `1 photo removed, still on the site until published` /
    `<N> photos removed, still on the site until published`; its Undo `Undo` named `Undo removing <name>`
  - position: `Position 4 of 8 — after “Pit crew”, before “Awards”`, `Position 1 of 8 — first, before “X”`,
    `Position 8 of 8 — last, after “X”`, `The only photo in this album`
  - move announcement in the popup `Position <n> of <m>.`; after a drag `Moved <name> to position <n> of <m>.`
  - buttons `First`, `Move earlier`, `Move later`, `Last`, `Remove from album`, `Done`
  - remove question `Remove <name> from this album?`, explanation
    `It stays on the site until the <kind> is published.`, safe `Keep it`, action `Remove`
  - undescribed album photo: `“<name>” has no description. Describe this photo, or tick Decorative.`
    (the sentence part is `undescribed_photo`, `draft_checks.hpp`)
  - library: `Search images`, chips `All`, `In albums`, `On pages`, `Robots & sponsors`, `Not used`; sort
    `Newest first`, `Oldest first`, `Key A–Z`; `Show more`; `No images yet.`; `No images match.`
  - "where used" for an album nobody shows: `Album <name> (not on any page)`
  - `<name>` above is the caption, else the key (`album_photo_name`).

## Rulings on what the spec leaves open

Decided here; implement as written.

1. **Old drafts are converted at the read, inside `draft_db`.** `to_entry` / `to_copy` read the album
   column with `read_album_json`; an old array is turned into states by `states_from_legacy` against the
   live album, read by raw SQL from the `media_item` table on the draft store's own session (same
   database file; a missing table reads as an empty album). Each `album:<name>` placement whose key an add
   names is **folded into** that photo's entry (its words, and its caption when the change carried none)
   and **removed from `placements`**. A removal of a key the live album lacks is a no-op; an add of a key
   the live album already holds sets that entry's caption (if given) and words (if a placement gives
   them). The next store writes the new form. New code never writes an `album:<name>` placement.
2. **No `from_tray` on an album photo.** Whether a key is a tray photo is looked up (`ctx.tray`) where it
   matters (preview, Publish's media step). `draft_db::tray_keys_in_use` adds every key in every state's
   `photos` (a superset is harmless: the set is only asked about tray keys).
3. **Equal-to-live is judged against the live album now**, by key, order, caption and words, and a state
   for an album no gallery section (page) or slug (robot) in the copy names is dropped; both happen in
   one pure function, `prune_album_states`, which each host calls when it builds a payload.
4. **Preview and Publish share one merge**, `merge_album_state`; preview passes "listed" as "the image
   list or the tray holds it", Publish (after its media step listed tray photos) "the image list holds
   it". A key neither holds is left out, so the preview never asks `make_asset_image` for a missing key
   and never logs `media: unresolved asset key`.
5. **Publish's media step never refuses for an album photo** that is missing (left out by the merge); it
   lists an album photo that is in the tray and not yet listed, with that photo's words, exactly as a
   tray placement is listed today. An undescribed one is refused earlier by `album_states_refusal`.
6. **Which photos need words** (Submit, Publish, `run_publish`): a photo in `photos` whose key is not in
   `base`, or whose `words` differ from its `base` entry's. Caption-only edits and moves ask nothing. A
   drafter is not asked about a key outside `drafter_visible_keys`.
7. **A robot's slug change** renames its state's `album` to the copy's slug (as the placements rename
   does today, `robot_editor.cpp` ~line 451), keeping `base` (the live album under the old slug, which is
   what `move_robot_album` will leave under the new one before the album step runs).
8. **New state on first touch**: `base` = the live album as the editor shows it (for a robot with a
   changed slug, `live` name's photos then the draft name's, as `album_names` already shows), `photos` =
   a copy of it, then the edit applied.
9. **Undo of a removal** puts the photo back with its `base` entry at its `base` index, clamped to the
   list's length.
10. **Drag index**: `ntrAlbumDrop(editorId, key, newIndex)` — `newIndex` is the 0-based index the photo
    takes in the final list (counted over every tile, withheld ones included, with the lifted one taken
    out). The server ignores an unknown editor or key, clamps the index, and treats "same index" as no
    change (no store, no announcement).
11. **A drafter's withheld photo** (key outside `drafter_visible_keys`) is a tile with no picture, no
    key, no caption and the words `Photo not shown to you`, not a button, with no `data-album-key` (so it
    cannot be lifted) but counting in positions; the popup's strip draws it as a blank square.
12. **`album_drag.js` copies `board_drag.js`'s gesture constants and approach** rather than extracting a
    shared module: `board_drag.js` is shipped and hand-checked on a real phone, and refactoring it reopens
    that check. Its pure helpers are `window.ntrAlbumDrag` and unit-tested.
13. **One popup per host**: `add_album_popups(body)` builds `album-photo-dialog` (a `ui::modal_dialog`,
    title "Photo"), `album-confirm` (a `ui::confirm_popup`) and the drop bridge, in the page editor's and
    the robot editor's constructors beside the picker. The popup has its own polite region
    `#album-photo-status` (the editor's live region sits behind a modal).
14. **Popup storing**: the popup's form is an `admin::working_form` with id `album-photo-form`,
    `ui::track_working`; its `store_requested` reads the popup's fields into the photo's state entry and
    calls the host's `write`. The frame's result call becomes a free function,
    `admin::answer_working_store(form_id, seq, store_outcome)` (`draft_editor_frame.hpp`), used by both.
    Check `resources/js/working_copy.js` finds a `data-working-copy` form that arrives later inside a
    `<dialog>`; if it binds only at load, make it bind by delegation (a test in Task 3).
15. **No-JavaScript photo page** is the editor screen in a mode: `make_page_editor(slug, ctx,
    album_photo_ref)` / `make_robot_editor(id, ctx, album_photo_ref)`. The section segment is the
    section's id as its placement key spells it (`12`, or `new-1` for a section not yet published). In
    that mode the screen builds its frame (for `store_now`) but draws, instead of the form and bar, only
    the photo page and "Back to the editor"; the host's payload is the loaded payload (copy, else draft,
    else live) with the album edit applied, never `form_state()` (no fields are drawn). `n` is 1-based;
    anything that does not parse, or is past the end, is the ordinary 404.
16. **Library routes**, one spelling each, built by `library_path` and parsed by `library_view_from`:
    `/admin/media[/in/<albums|pages|items|unused>][/sort/<oldest|key>][/page/<n>][/find/<query>]` (find
    last: its query is the rest of the path, as Accounts'), plus `/admin/media/new` and
    `/admin/media/image/<key>`. `/page/<n>` shows the first `n × 60` (what "Show more" pressed `n − 1`
    times shows); `n` ≥ 2, `/page/1` is the 404 (one spelling).
17. **Library search** matches, case-insensitively and any word of the query, the key, the file name
    (last path segment) and the **live** words of every place using the image (`image_reference::words`:
    alt text, credit) and every album caption for it. Drafts' words are not searched.
18. **Chips** count over the whole library (not the search), shown after the word (`All 34`, the count in
    `.chip-count`). "In albums" = a `media_items` entry names the key; "On pages" = a `section`
    reference; "Robots & sponsors" = a `robot` or `sponsor` reference; "Not used" = `find_unused_images`
    over `collect_image_references(ctx, doc)`, as the dashboard's Unused tile counts.
19. **A tile's "where used" line** is the first reference's label (sorted as `collect_image_references`
    sorts), then ` · <N> more` when there are more; `Not used` when none. Gallery references are relabelled
    in `media_worklist.cpp`: `Album <name>`, or `Album <name> (not on any page)` when no page section or
    robot shows the album, and their `edit_path` becomes that page's or robot's editor (first by page
    order, then robot), empty when none.
20. **Date added** = `last_write_time(media_dir / path)`, shown through `admin::format_modified`
    (`media_worklist.hpp`), which already handles an unreadable time. Size on disk through
    `text::human_size`; type through `media::type_label` of the extension's kind.
21. **Replace file…** is `add_upload_form` with its key field filled with the image's key and read-only;
    the press re-checks the key equals the popup's and submits with `existing_key::replace`.
22. **e2e accounts**: two new specs, each with its own bootstrap admin added to the `webServer` command
    and `playwright.config.ts` like `pageDraftsAdmin*`: `album-editor.spec.ts` (`e2e-album-editor-admin`)
    and `media-library.spec.ts` (`e2e-media-library-admin`); the touch drag runs in a third,
    `album-drag.spec.ts`, which picks its admin by project like `board-drag.spec.ts`
    (`e2e-album-drag-admin`, `e2e-album-drag-webkit-admin`) and joins `webkit-iphone`'s `testMatch`.
23. **Drop bar colour** is a new role `album-drop` (orange), with a `ui`-strength contrast pair against
    `surface` in both palettes (the four edits CLAUDE.md lists for a new colour).

## Review Focus

- **A live old-form draft whose album moved on since it was saved** (a photo it adds was added live
  meanwhile; a photo it removes was removed live): it must open, preview and publish without duplicating
  or resurrecting anything. Tests: Task 1 `states_from_legacy` cases, Task 2 `draft_db` read test.
- **An image deleted from the library while a copy or draft still names it in a state**: the editor shows
  the stand-in, the preview draws nothing and logs nothing, Publish leaves it out with contiguous
  ordinals. Tests: Task 2 (`draft_images`, publish), Task 3 (stand-in tile).
- **Another tab or a signed-out session while the photo popup is open** (a move or a typed caption whose
  store is `other_tab`, `failed` or signed out): nothing moves on screen that was not stored, the popup
  says why in `#album-photo-status`, and a signed-out tab is retired as for any press. Test: Task 3.
- **Captions with quotes, markup, right-to-left text or great length** in the position sentence, the tile
  name and the drag announcement: always plain text, the sentence's curly quotes around it, never
  truncated mid-character. Tests: Task 1 (`position_sentence`), Task 3 (tile name through Wt's escaping).
- **A forged or stale drop** (`ntrAlbumDrop` with an unknown editor, a key no longer in the album, an
  index out of range, or arriving after the copy changed in another tab): ignored or clamped, never a
  crash or a move of the wrong photo. Test: Task 4.

---

### Task 1: The album state model (pure)

**Files:**
- Create: `src/admin/album_state.hpp`, `src/admin/album_state.cpp`
- Test: `tests/test_album_state.cpp` (new `add_executable(test_album_state …)` linking
  `album_state.cpp`, Catch2, `Wt::Wt` for `Wt::Json`)

**Interfaces:**
- Consumes: `media::place_words` (`media/place.hpp`), `admin::album_change`, `admin::placement`
  (`draft_payload.hpp`, unchanged in this task), `media_item_entry` (`media/asset.hpp`).
- Produces (namespace `admin`):
  ```cpp
  struct album_photo { std::string key; std::string caption; media::place_words words;
                       bool operator==(const album_photo&) const = default; };
  struct album_state { std::string album; std::vector<album_photo> base; std::vector<album_photo> photos;
                       bool operator==(const album_state&) const = default; };
  using live_album_reader = std::function<std::vector<album_photo>(const std::string& album)>;

  std::string album_states_to_json(const std::vector<album_state>&);       // {"albums":[...]}
  struct album_json { std::vector<album_state> states; std::vector<album_change> legacy; bool is_legacy{false}; };
  album_json read_album_json(const std::string& text);                     // never throws
  // Applies old changes in order to the live album; folds and removes album:<name> placements (ruling 1).
  std::vector<album_state> states_from_legacy(const std::vector<album_change>&, std::vector<placement>& placements,
                                              const live_album_reader& live);
  std::vector<album_photo> album_photos_of(const std::vector<media_item_entry>& items, const std::string& album);
  std::vector<album_photo> merge_album_state(const album_state&, const std::vector<album_photo>& live,
                                             const std::function<bool(const std::string&)>& listed);
  void move_photo(std::vector<album_photo>&, std::size_t from, std::size_t to); // no-op when out of range
  std::string album_photo_name(const album_photo&);                        // caption, else key
  std::string position_sentence(const std::vector<album_photo>&, std::size_t index);
  bool photo_needs_words(const album_state&, const album_photo&);         // ruling 6
  void prune_album_states(std::vector<album_state>&, const std::set<std::string>& names_shown,
                          const live_album_reader& live);                  // ruling 3
  album_state& state_for(std::vector<album_state>&, const std::string& album,
                         const std::vector<album_photo>& live_now);         // ruling 8: find or make
  ```
  JSON keys: `album`, `base`, `photos`; each photo `key`, `caption`, `alt_text`, `credit`, `decorative`.

- [ ] **Step 1: Write the failing tests** in `tests/test_album_state.cpp`, tag `[album_state]`:
  - `TEST_CASE("album states round-trip through JSON")`: two states with captions, words, a Decorative
    photo; `read_album_json(album_states_to_json(s)).states == s`, `is_legacy == false`; an empty vector
    round-trips to empty.
  - `TEST_CASE("the old array form reads as legacy changes")`: `[{"album":"2014","key":"a","add":true,"caption":"A"}]`
    → `is_legacy`, one change equal to `album_change{"2014","a",true,"A"}`.
  - `TEST_CASE("malformed album JSON is empty, never a throw")`: `""`, `"{"`, `"42"`, `{"albums":7}`,
    `{"albums":[{"album":3}]}` each give no states and no legacy, without throwing.
  - `TEST_CASE("an old draft becomes a state over the live album")`: live `[x, y]`; changes
    `remove y`, `add z (caption "Zed")`; placements hold `album:2014 / z` with alt "Zed at kickoff" and an
    unrelated `section:4`. Result: one state, `base == [x, y]`, `photos == [x, {z, "Zed", alt}]`, and
    `placements` now holds only `section:4`.
  - `TEST_CASE("an old draft whose album moved on since")`: live `[x]` (y already removed live, z already
    added live with caption "Old"); changes `remove y`, `add z caption ""` with an `album:` placement
    caption "New", alt "A". Result `photos == [{x}, {z, "New", alt "A"}]` (no duplicate z, no error).
  - `TEST_CASE("the publish merge keeps the copy's order")`: base `[a,b,c]`, photos `[c,a,b]`, live
    `[a,b,c]` → `[c,a,b]`.
  - one `TEST_CASE` per merge rule: (1) a key no longer listed is dropped; (2) a key added live since base
    and not in photos is appended with its live caption and words; (3) a key in base and photos but gone
    from live is dropped when its entry equals base's; (4) the same key is kept when the copy changed its
    caption or words; and one combination of all four, asserting the exact result list.
  - `TEST_CASE("moving a photo")`: `[a,b,c,d]`: move 0→2 → `[b,c,a,d]`; 3→0 → `[d,a,b,c]`; 1→1 unchanged;
    5→0 unchanged.
  - `TEST_CASE("the position sentence")`: 8 photos with captions, index 3 →
    `Position 4 of 8 — after “Pit crew”, before “Awards”`; index 0 → `Position 1 of 8 — first, before “…”`;
    index 7 → `… — last, after “…”`; one photo → `The only photo in this album`; a photo with no caption is
    named by its key; a caption `He said "hi" <b>` appears byte for byte.
  - `TEST_CASE("which photos need words")`: new photo yes; words changed yes; caption-only change no;
    unchanged no.
  - `TEST_CASE("pruning states")`: a state equal to live is dropped; a state for an album not in
    `names_shown` is dropped; a reordered state is kept.

- [ ] **Step 2: Run, expect a build failure** (`album_state.hpp` missing):
  `cmake --build build -j8 --target test_album_state`.

- [ ] **Step 3: Implement `src/admin/album_state.{hpp,cpp}`.** JSON through `Wt::Json` with
  `draft_payload.cpp`'s `put_string`/`get_string` approach (copy those two helpers' behaviour; the
  object root distinguishes the new form from the old array root). The merge, in this order:
  ```
  result = [p in state.photos if listed(p.key)]
  for p in result (iterate a copy): if p.key in base and not in live and entry(base,p.key) == p: drop p
  for l in live: if l.key not in base and not in result: append l
  ```
  `position_sentence` uses U+2014 with spaces around it and U+201C/U+201D.

- [ ] **Step 4: Run** `ctest --test-dir build -j8 -R album_state` — all pass.

- [ ] **Step 5: Commit** `feat(albums): the album state model, its JSON and the old form`.

---

### Task 2: Drafts hold album states (storage, preview, checks, Publish)

The switch: `draft_payload::album_changes` becomes `album_states` in one task, because every reader of
the field must move with it. The existing list editor keeps its look; only its data changes.

**Files:**
- Modify: `src/admin/draft_payload.{hpp,cpp}` (field `std::vector<album_state> album_states`; delete
  `album_changes_to_json`; keep `album_change` and `album_changes_from_json` only as `album_state.cpp`
  needs them for reading), `src/admin/draft_db.{hpp,cpp}`, `src/media/image_source.{hpp,cpp}`,
  `src/admin/draft_publish_steps.{hpp,cpp}`, `src/admin/draft_publish.cpp`, `src/admin/draft_checks.{hpp,cpp}`,
  `src/admin/album_draft_editor.{hpp,cpp}`, `src/admin/page_editor.cpp`, `src/admin/robot_editor.cpp`,
  `src/admin/draft_item_editor.{hpp,cpp}`, `src/admin/draft_preview.cpp`, `src/admin/image_picker.cpp`
  (the album placement step's result), and every test that names `album_changes`
  (`grep -rln album_change tests`).
- Test: `tests/test_draft_db.cpp`, `tests/test_draft_publish_steps.cpp`, `tests/test_image_source.cpp`,
  `tests/test_draft_payload.cpp`, `tests/test_page_editor.cpp`, `tests/test_entity_editors.cpp`.

**Interfaces:**
- Consumes: Task 1's whole interface.
- Produces:
  - `draft_payload::album_states` (replaces `album_changes`).
  - `std::string apply_album_states(const render_context&, const draft_payload&)` in
    `draft_publish_steps.hpp` (replaces `apply_album_changes`, same return convention: empty on success).
  - `draft_refusal album_states_refusal(const render_context& ctx, const std::vector<album_state>&)` in
    `draft_checks.hpp` (ruling 6; empty `sentence` when none).
  - `album_draft_host` reshaped: `saved_changes` → `std::function<std::vector<album_state>()> states`;
    `write` → `std::function<album_write(std::vector<album_state> states)>`; `placements` stays (the
    picker's tray-step still reads it) but album adds no longer go into it.

- [ ] **Step 1: Write the failing tests.**
  - `test_draft_db.cpp`, `TEST_CASE("an old album_changes array reads as a state over the live album", "[draft_db][album]")`:
    in one temp database open `media_db` and `draft_db`; upsert live album `2014` = `[x (ordinal 1), y (2)]`;
    insert a `content_draft` row by raw SQL with `album_changes_json` =
    `[{"album":"2014","key":"y","add":false,"caption":""},{"album":"2014","key":"z","add":true,"caption":"Zed"}]`
    and `placements_json` holding `album:2014 / z` alt "Zed". `find(page, id)->payload.album_states`
    is one state, base `[x,y]`, photos `[x,z]` with z's words; `payload.placements` is empty. Same for an
    `unsaved_copy` row through `find_unsaved`. And a database with no `media_item` table reads the same
    array as a state with empty base (no throw).
  - `test_draft_db.cpp`: `image_keys_of` over a state counts every `photos` key and not a key only in
    `base`; `strip_key_from_payload` removes a key from `photos` and leaves `base`; `tray_keys_in_use`
    includes a state photo's key.
  - `test_draft_publish_steps.cpp`, `[album]`: `apply_album_states` writes the merged order with ordinals
    `1..n`, keeps a surviving entry's `id` and `year`, gives a new one `current_year()`, writes captions
    and words from the state; leaves out a key the image list lacks; appends a live-added key (the merge's
    rule 2 end to end through the manifest). `run_publish` with a state whose new photo has no words is
    refused with `Nothing was published: “<name>” has no description. Describe this photo, or tick Decorative.`
    and writes nothing; a tray photo in a state is listed by the media step and ends in the album.
  - `test_image_source.cpp`: `draft_images::load_album` over a state returns the merged photos in order
    with captions and words and ordinals `1..n`, omits a key neither listed nor in the tray, and an album
    with no state returns the base's.
  - `test_page_editor.cpp` / `test_entity_editors.cpp`: the existing album add/remove tests now assert
    on `album_states` (add appends with its words; remove drops from `photos`; a store whose state equals
    live ends the copy); a robot copy that changes its slug stores its state under the new slug.

- [ ] **Step 2: Run** `cmake --build build -j8` — expect compile errors at every `album_changes`; that
  list is the work list.

- [ ] **Step 3: Storage.** `draft_db.cpp`: `to_entry` / `to_copy` call `read_album_json`; when
  `is_legacy`, `states_from_legacy(legacy, payload.placements, reader)` where `reader` runs
  `select asset_key, caption, alt_text, credit, decorative from media_item where album = ? order by ordinal, id`
  on `dbo()` (inside the read's transaction; any `Wt::Dbo::Exception` → empty album, logged once without
  the album name). Every write uses `album_states_to_json`. `payload_image_keys`, `insert_tray_keys`
  (ruling 2) and `strip_key_from_payload` move to states.

- [ ] **Step 4: Preview.** `draft_images::load_album(album)`: with a state for `album`,
  `merge_album_state(state, album_photos_of(base items), listed)` where `listed(key)` is
  `m_base.find_asset(key) || m_tray.find_by_key(key)`; convert to `media_item_entry` (ordinal = index+1,
  year from the base item or 0); `draft_uses` reads states. `draft_preview.cpp`'s `renamed_album` stays
  (it sits under `draft_images`).

- [ ] **Step 5: Checks and Publish.** `album_states_refusal` (ruling 6, words via `described()`).
  `run_publish`: replace the `album_changes` loop (~line 512) with `album_states_refusal` led by
  `Nothing was published: `. `plan_media`: used keys += every state photo key; list a state photo that is
  in the tray and unlisted, with its state words (ruling 5); remove the "adds an image … not in the image
  list" refusal. `apply_album_states` under `hold_writes()`: for each state, live = `album_photos_of`,
  merged = `merge_album_state(..., image_list_holds)`, rewrite that album's `media_items` (an existing
  entry for the key is updated in place: ordinal, caption, words; a new key a new entry), save. The
  failure path keeps `rest.album_states = payload.album_states` (same sentences as today).
  `draft_publish.cpp`: "gallery" in the summary when `!album_states.empty()`; `other_pages_with_album`
  from the states' album names.

- [ ] **Step 6: Editors.** `album_draft_editor`: rows come from the state when there is one (else live),
  marked added (not in base) as today; removed rows from `base` keys not in `photos`; Add appends an
  `album_photo` (key, caption, words from the picker's placement step) through `state_for`; Remove erases
  from `photos`; undo of a removal is ruling 9. Hosts (`page_editor.cpp`, `draft_item_editor.cpp`,
  `robot_editor.cpp`): hold `std::vector<album_state> m_album_states`; `payload_of` / `payload_for` set
  them and call `prune_album_states` with the names the copy shows (a page: every gallery section's album
  in `form_state()`; a robot: its slug) and a reader over a fresh `ctx.manifest.load()`; the robot's
  slug rename is ruling 7. Submit and Publish (press and confirm) ask `album_states_refusal` after the
  kind's own refusal, marking nothing (the sentence names the photo). Remove the coach-only "Edit
  captions and order" link (`-album-edit-link`).

- [ ] **Step 7: Run** `ctest --test-dir build -j8` — all pass. Then e2e:
  `cd e2e && npx playwright test specs/page-drafts.spec.ts --project=main --workers=4 -g "album"` and
  `specs/robot-drafts.spec.ts -g "gallery|album"` — pass (update an assertion only where it checked the
  removed edit link).

- [ ] **Step 8: Commit** `feat(albums): drafts hold each album's whole intended state`.

---

### Task 3: The album grid, the photo popup and its reorder buttons

**Files:**
- Modify: `src/admin/album_draft_editor.{hpp,cpp}` (the list becomes the grid; the popup),
  `src/admin/draft_editor_frame.{hpp,cpp}` (`answer_working_store`), `src/admin/page_editor.cpp`,
  `src/admin/robot_editor.cpp` / `draft_item_editor.{hpp,cpp}` (build the popups in the constructor),
  `resources/scss/_admin.scss` (grid, tile, number badge, strip, outlined current), possibly
  `resources/js/working_copy.js` (ruling 14).
- Test: `tests/test_album_editor.cpp` (new, `WTestEnvironment`, added to the big widget test target or
  its own executable linking what `test_page_editor` links).

**Interfaces:**
- Consumes: Task 1 (`move_photo`, `position_sentence`, `album_photo_name`, `state_for`), Task 2's host.
- Produces:
  ```cpp
  struct album_popups { ui::modal_dialog& photo; ui::confirm_popup& confirm; album_drop_bridge& drop; };
  album_popups add_album_popups(Wt::WContainerWidget* body);       // ids: album-photo-dialog, album-confirm
  album_draft_editor(const render_context&, ui::modal_dialog& picker, album_popups popups, album_draft_host);
  void answer_working_store(const std::string& form_id, int seq, store_outcome); // draft_editor_frame.hpp
  ```
  `album_drop_bridge` is declared here (a `Wt::WContainerWidget` subclass) and given its signal in Task 4.
  Ids: tile `<prefix>-album-photo-<n>` (1-based), grid `<prefix>-album-photos` (kept, with
  `data-album-editor="<prefix>"`, `data-drag="on|off"`), removed disclosure `<prefix>-album-removed`, its
  Undo `<prefix>-album-undo-<n>`; popup `#album-photo-position`, `#album-photo-strip`,
  `#album-photo-first|earlier|later|last`, form `#album-photo-form`, `#album-photo-caption`, place fields
  prefix `album-photo` (`#album-photo-decorative`, `-alt`, `-credit`), `#album-photo-remove`,
  `#album-photo-done`, `#album-photo-status`.

- [ ] **Step 1: Write the failing widget tests** in `tests/test_album_editor.cpp`, a page with a gallery
  section over a live album of four captioned photos:
  - the grid has four tiles in order, each a `button` whose accessible name is `<caption>, photo <n> of 4`
    and whose number badge reads `n`; a tile pressed opens `album-photo-dialog` with
    `#album-photo-position` = `Position 2 of 4 — after “A”, before “C”`.
  - `Move later` stores the copy (state photos reordered), the sentence becomes `Position 3 of 4 …`, the
    grid behind is redrawn in the new order, `#album-photo-status` says `Position 3 of 4.`; at position 4
    `Move later` and `Last` are disabled and the focus target is `Move earlier`; `First` from 3 gives 1.
  - one photo: `The only photo in this album`, all four buttons disabled.
  - typing a caption and firing the popup form's `store_requested` stores the caption in the state entry
    and the tile's name follows; typing alt text likewise stores `words`.
  - Remove from album asks through `album-confirm` with the exact question/explanation/labels; Remove
    drops the photo from the grid, the removed line reads `1 photo removed, still on the site until published`,
    and its Undo puts it back at its old place.
  - a state naming a key the image list lacks draws a tile with the key and `This image was deleted`.
  - as a drafter, a live photo outside `drafter_visible_keys` is a tile `Photo not shown to you`, not a
    button, no `data-album-key`, and the others' numbers count it.
  - a host `write` answering `other_tab` leaves the order unchanged on screen and puts `other_tab_words`
    in `#album-photo-status`.

- [ ] **Step 2: Run, expect failures** (`-R album_editor`).

- [ ] **Step 3: Implement.** The grid replaces `render_photos`' list (same data as Task 2); each tile via
  `ui::add_container_button(parent, ui::button_family::tile)`, the thumbnail through one helper
  `thumb_url(ctx, doc, key)` (listed → `media_prefix + path` unless pending; else tray → `/unlisted/tray/`).
  The popup refills its body per photo (one fresh `div`): picture, key and file name, the position block
  (sentence, strip, four buttons), the working form (caption `WLineEdit`, `add_place_fields`), Remove and
  Done. Each move: re-check, `move_photo` on the state, host `write`, then on success redraw the strip,
  sentence and grid and `ui::focus_in_place` the pressed button or the next enabled one; on refusal show it
  in `#album-photo-status` and redraw nothing. Done is a `data-dialog-action` close. The removed line is a
  `ui::add_disclosure`. Popup and confirm are built by `add_album_popups` in each host's constructor.

- [ ] **Step 4: Run** `ctest --test-dir build -j8` — pass; `page-drafts.spec.ts -g "album"` and
  `robot-drafts.spec.ts -g "gallery|album"` — update selectors from the old row's `Remove` to the popup's
  Remove where they press it; pass.

- [ ] **Step 5: Commit** `feat(albums): the album grid and the photo popup with its moves`.

---

### Task 4: Drag to reorder (`album_drag.js`)

**Files:**
- Create: `resources/js/album_drag.js`, `tests/js/test_album_drag.mjs` (ctest `js_album_drag`)
- Modify: `src/admin/album_draft_editor.{hpp,cpp}` (`album_drop_bridge`), `src/widgets/site_shell.cpp`
  (`app->require("/js/album_drag.js?v=" BUILD_VERSION)` beside `board_drag.js`),
  `resources/scss/_admin.scss`, `resources/scss/_variables.scss`, `resources/scss/_contrast.scss`,
  `tests/js/test_contrast.mjs` (ruling 23)
- Test: `tests/test_album_editor.cpp`

**Interfaces:**
- Consumes: Task 3's grid attributes and `album_drop_bridge`.
- Produces: `window.ntrAlbumDrop(editorId, key, newIndex)`; `Wt::JSignal<std::string, std::string, int>`
  named `albumDrop` on `album_drop_bridge`, which routes to the `album_draft_editor` registered for that
  prefix. `window.ntrAlbumDrag.dropIndex(rects, x, y, fromIndex)` (pure: tile rectangles in order, the
  pointer, the lifted tile's index → the final 0-based index per ruling 10) and
  `window.ntrAlbumDrag.barBetween(rects, index)` (where the orange bar is drawn).

- [ ] **Step 1: Write the failing tests.**
  - `tests/js/test_album_drag.mjs`: a 4×2 grid of rects; pointer left half of tile 5 with tile 2 lifted →
    index 4; right half of the last tile → 7; over the lifted tile itself → its own index (no change); a
    pointer outside every rect → `null`.
  - `test_album_editor.cpp`: emitting `albumDrop("section-3", "<key of photo 1>", 2)` stores
    `[b, c, a, d]`, redraws, announces `Moved <caption a> to position 3 of 4.` in the editor's live region;
    the same index → nothing stored; an unknown prefix, a key not in the album, or index `-1` / `99` →
    ignored or clamped (99 → last) with no crash; a viewer without the drafting grant gets
    `data-drag="off"` and a drop is ignored.

- [ ] **Step 2: Run, expect failures** (`-R "album_editor|js_album_drag"`).

- [ ] **Step 3: Implement** `album_drag.js` following `board_drag.js`'s header comment and constants
  (6 px lift, 450 ms hold, 8 px slop, edge scroll, document-level listeners, `touchcancel` ends a touch
  drag, Escape / blur / visibility cancels, the swallowed click after a drag), on
  `[data-album-editor][data-drag="on"] [data-album-key]`; the lifted tile `.is-drag-origin`, a copy
  `body > .album-drag-copy` (aria-hidden, ids stripped), the bar `body > .album-drop-bar` placed by
  `barBetween`. No drop bar of board-drag's phone kind. The bridge defines `window.ntrAlbumDrop` in its
  constructor and `enableAjax()`.

- [ ] **Step 4: Run** `ctest --test-dir build -j8` (incl. `contrast_css`, `scss_no_raw_colour`,
  `button_system`) — pass.

- [ ] **Step 5: Commit** `feat(albums): drag a photo to a new place in its album`.

---

### Task 5: The photo page without JavaScript

**Files:**
- Modify: `src/admin/admin_shell.cpp` (dispatch), `src/admin/admin_routes.hpp` (`may_open` for a
  drafter), `src/admin/page_editor.{hpp,cpp}`, `src/admin/robot_editor.{hpp,cpp}` /
  `draft_item_editor.*` (ruling 15), `src/admin/album_draft_editor.{hpp,cpp}` (`build_photo_page`)
- Test: `tests/test_admin_routes.cpp`, `tests/test_album_editor.cpp`

**Interfaces:**
- Consumes: Task 3's popup body builder (the page draws the same pieces as a form).
- Produces: `struct album_photo_ref { std::string section; std::size_t n; };` (section empty for a
  robot); `std::string album_photo_path(...)` for both kinds:
  `/admin/pages/<slug>/album/<section>/<n>`, `/admin/robots/<id>/album/<n>`.

- [ ] **Step 1: Write the failing tests.**
  - `test_admin_routes.cpp`: a drafter `may_open` `/admin/pages/frc/album/12/3`,
    `/admin/pages/frc/album/new-1/1`, `/admin/robots/7/album/2`; not `/admin/pages/frc/album/12`,
    `/admin/pages/frc/album/12/3/x`, `/admin/robots/7/album/0`, `/admin/robots/7/album/x`.
  - `test_album_editor.cpp`, `WTestEnvironment` without Ajax: the grid's tiles are links to
    `album_photo_path(..., n)`; the photo page for n = 2 of 4 shows the sentence, the four buttons as form
    posts, caption and place fields with Save, Remove from album with `ui::add_inline_confirmation`
    (ids as Task 3's), and a "Back to the editor" `ui::page_link`; `Move earlier` stores and redirects to
    `/album/<section>/1`; Save stores the caption and words; confirmed Remove stores and returns to the
    editor; n past the end renders the 404 (`nullptr`).

- [ ] **Step 2: Run, expect failures.**

- [ ] **Step 3: Implement** the dispatch before the slug/id parses (`/album/` segment), the editor mode
  (ruling 15), and `may_open`'s drafter rule for the two shapes.

- [ ] **Step 4: Run** `ctest --test-dir build -j8` — pass.

- [ ] **Step 5: Commit** `feat(albums): a photo's own page without JavaScript`.

---

### Task 6: The library: grid, search, chips, sort, paging

**Files:**
- Create: `src/admin/media_library.{hpp,cpp}` (pure), `src/admin/media_library_view.{hpp,cpp}` (screen)
- Modify: `src/admin/media_editor.{hpp,cpp}` (delete `media_editor_screen` and `make_media_editor`; keep
  every free function), `src/admin/admin_shell.cpp` (route `/admin/media` and everything under it but
  `people` and `tasks` to `make_media_library(path, ctx)`), `src/admin/media_worklist.cpp` (ruling 19),
  `resources/scss/_admin.scss`
- Test: `tests/test_media_library.cpp` (pure, own executable), `tests/test_media_editor.cpp` (delete the
  gallery-entry and row tests: `a media item is edited…`, `a gallery entry is described…`, `two gallery
  entries…`, `a malformed gallery number…`, `saving a gallery entry that was deleted…`, and the screen's
  row tests; keep the upload/delete/adopt function tests), `tests/test_media_worklist.cpp`

**Interfaces:**
- Consumes: `collect_image_references(ctx, doc)`, `find_unused_images`, `format_modified`.
- Produces:
  ```cpp
  enum class library_chip { all, albums, pages, items, unused };
  enum class library_sort { newest, oldest, key };
  struct library_view { library_chip chip{library_chip::all}; library_sort sort{library_sort::newest};
                        int pages{1}; std::string query; bool operator==(const library_view&) const = default; };
  std::string library_path(const library_view&);
  std::optional<library_view> library_view_from(std::string_view rest);   // what follows /admin/media
  struct library_image { asset_entry asset; std::filesystem::file_time_type added;
                         std::vector<image_reference> uses; std::vector<std::string> captions; bool unused{false}; };
  std::vector<library_image> library_images(const media::manifest_document&, const std::vector<image_reference>&,
                                            const std::filesystem::path& media_dir);
  bool library_matches(const library_image&, library_chip, const std::string& query);
  void library_sort_images(std::vector<library_image>&, library_sort);
  std::string library_usage_line(const library_image&);                   // ruling 19
  inline constexpr std::size_t library_page_size = 60;
  ```

- [ ] **Step 1: Write the failing tests** (`tests/test_media_library.cpp`, a fixture manifest of six
  images: two in album `2014` (one only there), one on a page section with alt "Kickoff crowd", one a
  robot hero, one a sponsor logo, one unused, files with distinct mtimes set by
  `std::filesystem::last_write_time`):
  - each chip selects exactly the expected keys; `all` selects six;
  - query `kickoff` finds the section image by its alt text; `crowd KICK` (any word) too; a query matching
    a file name finds it; a caption match finds the album photo; `zzz` finds none;
  - `newest` / `oldest` / `key` orders (ties by key);
  - `library_path` ↔ `library_view_from` round-trip for every combination of chip, sort, pages 1–3 and a
    query containing `/` and spaces; `""` is the default view; `/in/x`, `/sort/newest`, `/page/1`,
    `/page/0`, `/find/` (empty) and `/foo` are nullopt;
  - `library_usage_line`: `Not used`; one use → its label; three → `<first> · 2 more`;
  - `test_media_worklist.cpp`: a gallery reference's label is `Album 2014` and its `edit_path` the page
    editor showing it; an album no page or robot shows reads `Album x (not on any page)` with an empty
    `edit_path`.

- [ ] **Step 2: Run, expect failures.**

- [ ] **Step 3: Implement** the pure module, then the screen: `h1` "Media", "+ Add an image" (Task 7
  gives it its popup; here it may link to `/admin/media/new`, the existing upload form moved onto that
  page), the People and Task attachments links (ids `media-people-link`, `media-attachments-link` kept),
  the search field `#media-search` (`textInput()` filters server-side, the address written on Enter or
  blur, a "Search" button that exists only without JavaScript, built as `md_editor`'s no-JavaScript Preview button is), chips
  (`ui::style_as_filter_chip`, `ui::in_session`, the current `aria-current="true"`), the sort select
  `#media-sort` with a no-JS "Sort" button, the grid `#media-grid` of tiles (`add_container_button`,
  tile family, named by the key, the 800 px copy when `media_db::find_asset(key)->small_copy`, the usage
  line), `#media-show-more` appending the next 60 in place and focusing the first new tile, the empty
  states `#media-empty` (`No images yet.` / `No images match.`). A manifest that fails to load shows only
  `#media-load-error` as today.

- [ ] **Step 4: Run** `ctest --test-dir build -j8` — pass. e2e `admin.spec.ts`: delete or rewrite the
  tests that drove gallery rows on `/admin/media` (around lines 2566, 3310–3415; their behaviour is now
  the album editor's, covered in Task 8) and run the rest of the media tests with
  `-g "media|provisions a coach and a mentor"`; rewrite `robot-drafts.spec.ts`'s `removeAlbumEntries` (it
  pressed the old `item-delete-*` rows) to empty the album through the robot's own album editor: each
  photo's popup, Remove from album, then Publish; run `robot-drafts.spec.ts -g "gallery|album"`.

- [ ] **Step 5: Commit** `feat(media): /admin/media is a library of thumbnails`.

---

### Task 7: The image popup, Replace file and Delete

**Files:**
- Modify: `src/admin/media_library_view.{hpp,cpp}`, `src/admin/admin_shell.cpp`
- Test: `tests/test_media_library_view.cpp` (new, `WTestEnvironment`; replaces the screen tests deleted
  from `test_media_editor.cpp`, e.g. Delete asks, Cancel keeps, no-JS asks in place with the same ids,
  the announced gallery count read from disk)

**Interfaces:**
- Consumes: `delete_asset_and_file` / the existing delete question (`delete_question` moved here),
  `add_upload_form` / `submit_upload` with `existing_key::replace`, `admin::subject_of` for draft uses.
- Produces: `#media-image-dialog` (built in the constructor), `#media-add-dialog` (the upload form in a
  popup), and the pages `/admin/media/image/<key>` and `/admin/media/new`.

- [ ] **Step 1: Write the failing tests:** pressing a tile opens `#media-image-dialog` holding the image,
  key, file name, type, size, `W × H` pixels and the date added; "Used in" lists one line per place with
  a link to its editor marked to open in a new tab, and its words (`Alt: …`, `Decorative`, or
  `No description`); a draft use is named by `subject_of` and a working copy as "someone's unsaved
  changes"; Delete… asks through the screen's `confirm_popup` with the existing words and lists the
  places; confirmed, the entry, its album entries, its places and its file are gone and the grid redraws
  without it, focus on `#media-grid`'s first tile or the search field when none; Replace file… with a
  valid PNG replaces the file under the same key; a key changed in a forged post is refused. Without
  JavaScript, `/admin/media/image/<key>` renders the same content with inline confirmation, an unknown
  key is the 404, and `/admin/media/new` renders the upload form.

- [ ] **Step 2: Run, expect failures.**

- [ ] **Step 3: Implement** the popup, the two pages and the routes.

- [ ] **Step 4: Run** `ctest --test-dir build -j8` — pass.

- [ ] **Step 5: Commit** `feat(media): each image's popup, with Replace file and Delete`.

---

### Task 8: End-to-end, accessibility and sideways-scroll coverage

**Files:**
- Create: `e2e/specs/album-editor.spec.ts`, `e2e/specs/album-drag.spec.ts`, `e2e/specs/media-library.spec.ts`
- Modify: `e2e/playwright.config.ts` (ruling 22: four bootstrap admins in the `webServer` command and
  their credential/state constants; `webkit-iphone`'s `testMatch` → `/(board-drag|album-drag)\.spec\.ts$/`),
  `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts`, `e2e/draft-fixtures.ts`
  (`plantLegacyAlbumDraft(pageId, json)`, writing `content_draft.album_changes_json` with `sqlite3` as
  `corruptUnsavedCopiesOf` writes)

Each spec makes a coach through its bootstrap admin, publishes its own page `e2e-album-<stamp>` with a
gallery naming album `e2e-album-<stamp>`, and fills it with four tray photos placed and published
(`uploadToTray`, `placeFromTray`), so no other spec's album moves.

- [ ] **Step 1: Write the tests.**
  - `album-editor.spec.ts`: Move later twice in the popup — the sentence and the outlined strip square
    follow, the focus stays on Move later; Publish; the public page's gallery `img` order matches.
    Caption and alt text typed in the popup, Done, Preview shows them, Publish, the public gallery has
    them. Remove from album asks, the photo leaves the grid, the removed line's Undo puts it back. A
    planted old-form draft (`plantLegacyAlbumDraft` removing photo 2) opens with three tiles and photo 2
    under the removed line, and publishes to a three-photo gallery. Without JavaScript
    (`markUnscripted`): open `/admin/pages/<slug>/album/<section>/2`, Move earlier lands on `/1`, Save a
    caption, Remove with its inline confirmation.
  - `album-drag.spec.ts` (main and `webkit-iphone`): a mouse drag (Chromium) or a synthesised long press
    (WebKit, `board-drag.spec.ts`'s `finger`) from photo 1 to between 3 and 4 puts it at position 3 and the
    live region says `Moved … to position 3 of 4.`; Escape mid-drag puts everything back and stores nothing.
  - `media-library.spec.ts`: search by a place's alt text finds the image; each chip filters as expected
    on its own images; the popup's Used in link opens the page editor in a new tab; Replace file replaces
    (the served bytes change); Delete asks, lists the places, and removes the tile.
  - `a11y-states.spec.ts` states (both palettes, `present[]` visible): the album photo popup open
    (`#album-photo-dialog`, `#album-photo-strip`); the photo page without scripts (`scripted: false`);
    the library image popup open (`#media-image-dialog`); the library with a search matching nothing
    (`#media-empty` reading `No images match.`).
  - `no-sideways-scroll.spec.ts` routes: the album photo page and `/admin/media` (and
    `/admin/media/image/<a seeded key>`), at 390 and 1280.

- [ ] **Step 2: Run each spec alone** (`--project=main --workers=4`; `album-drag.spec.ts` also with
  `--project=webkit-iphone`; `a11y-states.spec.ts -g "album|library"`; `no-sideways-scroll.spec.ts`) —
  fix what fails in the app, not by loosening a test.

- [ ] **Step 3: Commit** `test(e2e): the album editor, its drag and the media library`.

---

### Task 9: Documentation

**Files:**
- Modify: `docs/known-issues.md` (album drag on a real phone is a hand check before release, as board
  drag; an urgent album word fix now waits for Publish; a page and a robot naming one album are separate
  drafts merged at Publish; old-form drafts are converted at each read against the live album until
  stored again), `README.md` (adding a gallery photo, if it describes `/admin/media` rows)
- Report (not a file): the CLAUDE.md text below.

- [ ] **Step 1: Update the two docs**, removing any sentence that says gallery entries are edited on
  `/admin/media`.

- [ ] **Step 2: Put this CLAUDE.md text in your report** for the partner to apply:
  - In the spec list, after the 2026-12-10 entry:
    `` - `docs/superpowers/specs/2026-12-11-media-library-album-editor-design.md` — the album editor (a
    gallery edited where it is shown: grid, drag, the photo popup) and the draft's whole album state, and
    `/admin/media` as a library that edits files, not words ``
  - A paragraph after the accounts/documents follow-ups: **The album editor and the library are
    complete.** A gallery section's and a robot's album is a grid (`album_draft_editor`), photos dragged
    (`resources/js/album_drag.js`, `window.ntrAlbumDrop` through `album_drop_bridge`'s `albumDrop`
    `JSignal`) or moved with First / Move earlier / Move later / Last in `#album-photo-dialog`, whose
    caption and words store as typed (`album-photo-form`, `track_working`); without JavaScript
    `/admin/pages/<slug>/album/<section>/<n>` and `/admin/robots/<id>/album/<n>`. **A draft holds each
    touched album's whole state** (`admin::album_state`, `src/admin/album_state.hpp`: `base` and
    `photos`, in `album_changes_json` as `{"albums": …}`); an old array is converted at the read against
    the live album, its `album:<name>` placements folded in. Publish's album step is
    `apply_album_states`, `merge_album_state`'s rules (a deleted key left out, a live add appended, a live
    removal kept only when the copy changed that photo's words or caption), and the preview uses the same
    merge. `/admin/media` is the library (`media_library_view.cpp` over `media_library.hpp`): search,
    chips, sort, 60 a page, `#media-image-dialog` with Used in, Replace file… and Delete…; album words and
    order change only through a draft and Publish.
  - Under "Shared utilities", one entry: **`src/admin/album_state.hpp` — an album as a draft holds it.**
    The state, its JSON and the old form, `merge_album_state` (Publish and preview), `move_photo`,
    `position_sentence`, `prune_album_states`; a second reading of an album's draft is the copy that
    disagrees with Publish. Bump the header's count by one and mention it in the paragraph's history.
  - In "Shared utilities"' `admin::image_keys_of` entry: "every photo an album change adds" → "every photo
    in an album state's `photos`".
  - The `draft_publish.hpp` entry: "apply album changes (each added photo with its `album:<name>`
    placement's words)" → "apply album states (`apply_album_states`)".
  - The `album_draft_editor.hpp` entry: rewrite to describe the grid, popup, drag and photo page above.
  - The colour paragraph needs nothing; the new `album-drop` role followed its four edits.

- [ ] **Step 3: Commit** `docs: the album editor and the media library`.

---

## Self-review notes

- Spec coverage: grid/tags/removed line/stand-ins (T3), drag (T4), popup and moves (T3), no-JS pages (T5),
  checks (T2), album_state and old form (T1, T2), states follow names (T1 prune, T2 hosts), image_keys_of
  (T2), publish merge and failure (T1, T2), what leaves `/admin/media` (T6), albums nobody shows (T6
  ruling 19), library header/search/chips/sort/grid/paging (T6), popup/Replace/Delete/date added (T7),
  unit and e2e testing lists (T1–T8).
- Not in scope (spec non-goals): People, the Photos tab, `/admin/media/tasks`, public gallery drawing,
  multi-select.
