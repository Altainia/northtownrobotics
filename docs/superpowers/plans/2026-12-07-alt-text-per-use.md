# Alt Text Per Use Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every place an image is shown carries its own alt text, credit and Decorative tick, kept in the
gitignored image list; the image itself carries none.

**Architecture:** A place's words live in the manifest. Album photos, coach photos and alumni photos are
already manifest entries, so their words go on those entries. Content places (a page section's image, a
robot's main photo, a sponsor's logo) go in a new top-level `places` array keyed `section:<id>`,
`robot:<id>`, `sponsor:<id>`. `media_db` mirrors both as it mirrors the rest of the manifest, and the
renderers ask `image_source` for a place's words. A one-time migration copies each image's old alt and
credit onto every place that uses it.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2 under ctest, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-07-alt-text-per-use-design.md`

**Branch:** `feat/alt-text-per-use`, from `main` after `feat/team-documents` merges.

## Global Constraints

- **Build and test:** `cmake --build build -j8` (never bare `-j`; JS/SCSS also `--target copy_resources`);
  unit binaries directly; full ctest `ctest --test-dir build -j8`. e2e one spec at a time on port 9120,
  in the background, and **one build at a time** in `build/`. A single a11y state needs its fixture:
  `-g "provisions a coach|<state>"`. Never `pgrep -f`/`pkill -f` on a pattern.
- **TDD:** watch every behavior test fail first; `touch` a restored source before rebuilding.
- **Tier 2:** no description in `content/*.json`, `--export-content`, History snapshots or any content
  table. Descriptions live only in `media/manifest.json` and its `media_db` mirror.
- **Undescribed:** a place with neither non-blank alt text nor Decorative is drawn as nothing publicly
  (as an unresolved key is, no frame, nothing announced), never with filler or a missing `alt`. Decorative
  is `alt=""`.
- **The startup gate refuses only a malformed place**: a `places` entry or entry words with blank alt and
  Decorative false, or a `places` key that does not parse. It is dropped with an error line, as an empty
  alt is today (`validate_manifest`); the site still boots. An image entry no longer needs alt text.
- **One place, one set of words**: a publish writes only the places its draft holds; nothing rewrites
  words by image key.
- **Shared utilities only** (CLAUDE.md): `ui::form_checkbox`, `dirty_form.hpp`, `ui::confirm_popup`,
  `status_region.hpp`, `media::manifest_writer`'s compare-and-set save, `db::open_domain` /
  `read_then_write`, `image_source` for every renderer. `resources/js/part_toggle.js`
  (`data-part-clears`, `data-part-requires`) hides and clears Alt text when Decorative is ticked.
- **Docs in the same commit as the rule**: CLAUDE.md (the image-list hazard, Shared utilities'
  `image_source` entry, the media domain's version), `docs/known-issues.md`, the spec; remove "Alt text per
  use" from `docs/future-work.md` in the last task. American spelling.
- **Commits** end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

**Exact copy:** field labels "Alt text", "Credit", "Decorative (screen readers skip it)"; hint under Alt
text "Describe what this image shows here."; refusals "Describe this image, or tick Decorative." (a
place in a draft or an editor) and "Describe this photo, or tick Decorative." (an album photo or a person's
photo); worklist tile and page heading "Missing descriptions", row text "No description"; review fact
heading "Used in", per place its alt text, "Decorative", or "No description"; picker search label "Search
by key, file name or description".

## Review Focus

- **Two places, one image:** the home page and Tim's page show one photo with different words; editing
  one never changes the other, through an editor, a publish, an album add or the picker. Pinned in Tasks
  3 and 4.
- **A publish that adds a section:** a draft's new section (`section:new-<n>`) gets its words under the
  real id the publish assigned, not lost and not left on a stale key. Pinned in Task 4.
- **A site restarted mid-migration or twice:** the migration runs again on a manifest that already has
  `places` and changes nothing; a crash between the backup and the save leaves the old manifest, which
  migrates next start. Pinned in Task 2.
- **A drafter restoring an old draft:** an unsaved copy or draft from before the change, naming an image
  with no placement, is refused at Publish with "Describe this image, or tick Decorative." and never
  publishes an undescribed place. Pinned in Task 4.
- **A person renamed on People:** a coach's photo keeps its words through a name or role change (the words
  sit on the entry, not on a key built from the name). Pinned in Task 5.

---

### Task 1: The model — words in the manifest and in `media_db`

**Files:**
- Modify: `src/media/asset.hpp` (records and entries), `src/media/manifest_document.hpp/.cpp` (parse,
  validate, serialise), `src/media/media_db.hpp/.cpp` (a `place_record` table, the new columns, migration
  version 3), `src/media/media_scanner.cpp` (reconcile places)
- Create: `src/media/place.hpp` (header-only, no Wt)
- Test: `tests/test_manifest_document.cpp`, `tests/test_media_db.cpp`, `tests/test_media_scanner.cpp`,
  `tests/test_place.cpp` (new)

**Interfaces — Produces:**
```cpp
namespace media {
  struct place_words { std::string alt_text, credit; bool decorative{false};
                       bool described() const; /* decorative || !trim(alt_text).empty() */ };
  enum class place_kind { section, robot, sponsor };
  struct place_key { place_kind kind; long long id; };
  std::string to_string(place_key);                    // "section:12", "robot:3", "sponsor:7"
  std::optional<place_key> parse_place_key(std::string_view); // refuses "section:", "section:-1", "x:1", "section:1a"
  struct place_entry { place_key key; std::string image_key; place_words words; }; // image_key: the image it described when written
}
```
- `manifest_document` gains `std::vector<place_entry> places`. `media_item_entry`, `staff_entry` and
  `alumni_entry` gain `place_words words`. JSON: a top-level `"places": [{"place": "section:12", "image":
  "<key>", "alt": "…", "credit": "…", "decorative": false}]`; on media items, staff and alumni, the keys
  `"alt"`, `"credit"`, `"decorative"` (absent → empty, false). `serialise_manifest` writes `places` only
  when the document has it (see Task 2), and no longer writes `alt`/`credit` on images.
- `asset_entry` keeps `alt_text` and `credit` **read-only, for the migration**: parsed from an old
  manifest's images, never serialised, never required (delete the empty-alt check at
  `manifest_document.cpp` ~478). Add `bool has_places_section` to `manifest_document` (true when the JSON
  had the `places` key, even empty).
- `media_db`: migration version 3 adds `alt_text`, `credit`, `decorative` columns to the media-item,
  staff and alumni tables (each guarded on `pragma_table_info`) and creates `place` (guarded on
  `sqlite_master`); `media_db::find_place(const place_key&) -> std::optional<place_entry>` and the
  scan's reconcile upserts and prunes places like the rest. The entries read back from `media_db` carry
  their words.

- [ ] **Step 1: Write the failing tests:** `parse_place_key` accepts the three kinds and refuses the
  listed shapes; `place_words{.alt_text="  "}.described()` is false, `{.decorative=true}` true; a manifest
  with `places`, and with words on an album item, a staff and an alumni entry, round-trips through
  `parse_manifest` → `serialise_manifest` byte-stably; an image with no `alt` is accepted; a `places`
  entry with blank alt and `decorative: false` is dropped with an error naming its place, and an
  unparseable place key likewise; an old manifest's image `alt`/`credit` are read into `asset_entry` and
  not written back; `has_places_section` is false without the key and true with `"places": []`; a
  database at media version 2 migrates to 3 keeping its rows; a scan mirrors places and item words into
  `media_db`, and `find_place` returns them.
- [ ] **Step 2: Run** the four binaries. Expected: build errors, then FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them and full ctest. Expected: pass, except tests elsewhere that assert an image's
  alt text is rendered or required — list each in your report; Tasks 3–5 own them, so mark them
  `[!mayfail]` only if they cannot be fixed by a one-line expectation change here, and say which.
- [ ] **Step 5: Commit** — `feat(media): words for each place in the image list`. CLAUDE.md: the media
  domain at version 3, the manifest's `places` array and the hazard that descriptions are tier 2.

---

### Task 2: The one-time migration

**Files:**
- Create: `src/media/alt_migration.hpp/.cpp`
- Modify: `src/main.cpp` (run it after both `media_db` and `content_db` are open and before the scan)
- Test: `tests/test_alt_migration.cpp`

**Interfaces — Consumes:** Task 1. **Produces:**
`struct alt_migration_result { bool ran; int places_written; std::vector<std::string> errors; };`
`alt_migration_result migrate_alt_to_places(media::manifest_writer&, content_db&);`

Runs only when the loaded manifest has `has_places_section == false`. For every section with an image
key (`section_asset_key_is_image`; a gallery's album name is not one), every robot with a hero key and
every sponsor with a logo key, it writes a `place_entry` with the image's old alt and credit (Decorative
false); for every album item, staff and alumni entry with an image, it copies the image's old alt and
credit onto the entry; it then saves with `places` present (empty if there were none) through the
writer's compare-and-set save, which takes the backup. An image with no old alt gives an undescribed place
(no entry) rather than a blank one. A save that fails leaves the manifest unchanged and reports why.

- [ ] **Step 1: Write the failing tests:** a fixture manifest (images with alt and credit, an album, a
  staff photo, an alumni photo) and a content database (a section using image A, a second section using
  A, a gallery section naming album X, a robot hero B, a sponsor logo C): after the run, both sections
  have places with A's words, robot and sponsor have theirs, the album items, staff and alumni carry
  their image's words, the gallery section has no place, the saved file has no image `alt`, and
  `has_places_section` is true; a second run returns `ran == false` and leaves the file byte-identical;
  an image with an empty old alt yields no place for its users; a manifest changed on disk between load
  and save is not overwritten (`changed_on_disk`) and the run reports it.
- [ ] **Step 2: Run** `build/tests/test_alt_migration`. Expected: FAIL.
- [ ] **Step 3: Implement and call it from `main`** (print its errors to stderr the way the scan's are).
- [ ] **Step 4: Run** it and full ctest. Expected: pass.
- [ ] **Step 5: Commit** — `feat(media): copy each image's words onto every place that uses it, once`.

---

### Task 3: Drawing a place's words

**Files:**
- Modify: `src/media/image_source.hpp/.cpp` (`live_images`, `draft_images`, `withholding_images`),
  `src/widgets/asset_image.hpp/.cpp`, the seven call sites: `section_renderers.cpp` (:50 section image,
  :224 gallery item), `robot_page.cpp` (:91 hero, :106 gallery item), `sponsors_section.cpp` (:90),
  `staff_section.cpp` (:70), `alumni_section.cpp` (:48)
- Test: `tests/test_asset_image.cpp`, `tests/test_section_renderers.cpp`, `tests/test_robot_page.cpp`,
  `tests/test_sponsors_section.cpp`, `tests/test_staff_section.cpp`, `tests/test_alumni_section.cpp`,
  `tests/test_image_source.cpp` (use the existing test files where they exist; create the rest)

**Interfaces — Consumes:** Task 1's `place_words`, `place_key`, `media_db::find_place`. **Produces:**
- `virtual std::optional<media::place_words> image_source::words_for(const media::place_key&)` —
  `live_images` reads `media_db::find_place`; `draft_images` answers the draft's placement for that place
  (`where` `section:<id>` / `section:new-<n>` / `robot-hero` / `sponsor-logo`, mapped from the key) over
  the base; `withholding_images` forwards, and for a withheld key draws no words.
- `std::unique_ptr<Wt::WWidget> make_asset_image(image_source&, const std::string& asset_key, const
  std::optional<media::place_words>& words)` and `resolve_image(…, words)`: no words or not `described()`
  → null (and no log line; an undescribed place is not an unresolved key); decorative → `<img alt="">`;
  else the place's alt. The old two-argument forms are deleted, so every call site must choose its words.
- Album, staff and alumni call sites pass the entry's own `words`; `draft_images::load_album` applies an
  album add's placement words to the added item. Credit, where a renderer prints one, comes from the same
  words.

- [ ] **Step 1: Write the failing tests:** one image used by two sections with different place words →
  each section's `<img>` has its own alt; a Decorative place → `alt=""`; a place with no entry → no
  `<img>` and no `media: unresolved asset key` line; an album item, a staff photo and an alumni photo use
  their entry's words; a robot hero and a sponsor logo use `robot:<id>` / `sponsor:<id>`; `draft_images`
  for a draft whose placement changes a section's words shows the draft's words there and the live words
  in another section using the same image; a drafter's `withholding_images` preview still draws a
  withheld key as words with no picture.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them, full ctest, and `cd e2e && npx playwright test specs/public.spec.ts
  specs/drafts-visitor.spec.ts --project=main` (one run, in the background). Expected: pass. The e2e
  server's manifest must describe its places: update the e2e fixtures' manifest (`e2e/` setup) so every
  seeded place has words, and keep `serial-after-all/unresolved-assets.spec.ts` green.
- [ ] **Step 5: Commit** — `feat(pages): each place draws its own description`. CLAUDE.md: `image_source`'s
  entry gains `words_for`.

---

### Task 4: Drafts and publishing

**Files:**
- Modify: `src/admin/draft_payload.hpp/.cpp` (`placement` gains `bool decorative`; drop `base_alt`),
  `src/admin/draft_checks.hpp/.cpp`, `src/admin/draft_publish_steps.hpp/.cpp`, `src/admin/draft_publish.cpp`,
  `src/admin/placed_image_field.hpp/.cpp`, `src/admin/album_draft_editor.cpp`, `src/admin/page_editor.cpp`,
  `src/admin/draft_item_editor.hpp`, `resources/js/part_toggle.js` (only if a new attribute is needed)
- Test: `tests/test_draft_checks.cpp`, `tests/test_draft_publish.cpp`, `tests/test_page_editor.cpp`,
  `tests/test_entity_editors.cpp`, `tests/test_album_draft_editor.cpp`, `e2e/specs/page-drafts.spec.ts`,
  `e2e/specs/robot-drafts.spec.ts`, `e2e/specs/sponsor-drafts.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces — Consumes:** Tasks 1 and 3. **Produces:**
- `draft_refusal places_refusal(const std::vector<placement>&, const std::vector<std::string>& wheres)` in
  `draft_checks.hpp`: every `where` with an image needs a placement whose words are `described()`; marks
  name the field. `page_draft_refusal` and `item_draft_refusal` call it for **every** image place, not only
  tray photos, and `run_publish` calls the kind's refusal before any step (the same function), so Publish
  refuses an old draft with "Describe this image, or tick Decorative.".
- `struct place_write { media::place_key key; std::string image_key; media::place_words words; };`
  `std::string write_place_words(const render_context&, const std::vector<place_write>&, std::vector<place_write>* previous);`
  replaces `rewrite_alt_texts` / `alt_rewrite` (delete both). Publishing: the media step still lists tray
  photos first; **after** the content step (so `section:new-<n>` maps to the id the content write
  assigned — `write_content` returns that mapping, or the kind's ops expose it), `write_place_words` writes
  the draft's places in one manifest save; a failure undoes it like the media step and says so in the
  message. A section the publish deletes loses its place in the same save. Album adds carry their
  placement's words onto the new `media_item_entry` in `apply_album_changes`.
- `placed_image_field` shows Alt text, Credit and Decorative for every image (not only tray photos),
  prefilled from the place's own current words (`words_for`), never another place's; Decorative uses
  `ui::form_checkbox` with `data-part-clears` on Alt text and `data-part-requires` making it
  `aria-required`. The page editor's section images get the same three fields (through
  `placed_image_field` or its parts). The album add form gains Decorative.

- [ ] **Step 1: Write the failing tests:** Save draft with a section image and blank alt is refused with
  the sentence on that field; ticking Decorative passes; Publish of a draft whose payload has an image place
  with no placement (an old draft) is refused, nothing written; publishing a sponsor's logo words leaves
  another sponsor's words for the same logo unchanged; a draft adding a section with words publishes
  `section:<real id>` with those words and no `section:new-…`; a failing place write after the content step
  leaves History and content and reports it; an album add with Decorative publishes an item with
  `decorative: true`; the field prefills from the place's own words. e2e: a coach gives one photo different
  words in two pages' sections and both public pages show their own; a11y-states: "page editor, section
  image with Decorative ticked" and "… refused for a missing description".
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them, full ctest, and the three drafts specs and the two new a11y states. Expected: pass.
- [ ] **Step 5: Commit** — `feat(drafts): every place in a draft is described, and publishing writes only its own`.
  Update CLAUDE.md's drafts paragraphs (placements, Publish's steps) and remove the known-issues note that a
  sponsor logo's publish rewrites its words everywhere.

---

### Task 5: The direct screens — Media, People, the picker, the review popups

**Files:**
- Modify: `src/admin/upload_form.hpp/.cpp` (no alt field), `src/admin/media_editor.hpp/.cpp` (image rows
  lose Alt text and Credit; `check_upload` and `store_upload` stop requiring alt; gallery entry form and
  rows gain the three fields; `add_gallery_entry` takes `place_words`), `src/admin/people_editor.cpp`
  (each coach and alumni row gains the three fields beside the photo), `src/admin/image_picker.cpp`
  (tiles `alt=""` with key and file name as visible text; search label and match: key, file name, and any
  place's words for that image; no prefill from the image; the adopt step asks no alt),
  `src/admin/media_review.cpp` ("Alt text" fact → "Used in"; adopt asks no alt), `adopt_unlisted_file`
  (drops its alt and credit parameters)
- Test: `tests/test_media_editor.cpp`, `tests/test_people_editor.cpp`, `tests/test_image_picker.cpp`,
  `tests/test_media_review.cpp`, `tests/test_upload_form.cpp`, `e2e/specs/admin.spec.ts`,
  `e2e/specs/photo-tray.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces — Consumes:** Tasks 1 and 3. **Produces:** none new for later tasks beyond the changed
signatures named above.

- [ ] **Step 1: Write the failing tests:** an upload with no alt text is accepted; `/admin/media`'s image row
  has no alt field; a gallery entry saved with blank alt and no Decorative is refused with "Describe this photo,
  or tick Decorative."; saved with words, the public album shows them; a coach's photo words survive a change to
  the coach's name and role on People; the picker's search finds an image by a place's words and by file name,
  and choosing it leaves the place's fields empty for a new place; the review popup lists "Used in" with each
  place's words, "Decorative" or "No description". a11y-states: the gallery entry form with Decorative, a People
  row's photo words.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them, full ctest, `admin.spec.ts`, `photo-tray.spec.ts`. Expected: pass.
- [ ] **Step 5: Commit** — `feat(admin): Media, People and the picker describe places, not images`. CLAUDE.md:
  the upload hazard line ("alt text required") and `upload_form.hpp`'s Shared utilities entry.

---

### Task 6: Deletes, the worklist, the export

**Files:**
- Modify: `src/content/content_db.cpp` callers that delete a section, robot or sponsor
  (`draft_publish.cpp` dropped sections, `history_view.cpp`, `draft_item_editor.cpp`'s erase, page delete) to
  remove the place in the manifest; `src/admin/media_worklist.hpp/.cpp` (a "Missing descriptions" list),
  `src/admin/dashboard_view.cpp` (the tile), `src/admin/worklist_pages.*` (`/admin/worklists/descriptions`),
  `admin_routes` for the path; `docs/future-work.md`; CLAUDE.md
- Test: `tests/test_media_worklist.cpp`, `tests/test_dashboard_view.cpp`, `tests/test_content_export.cpp`,
  `tests/test_draft_publish.cpp`, `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`,
  `e2e/specs/no-sideways-scroll.spec.ts`

**Interfaces — Consumes:** Tasks 1–4. **Produces:** `std::vector<image_reference>
find_undescribed_places(const std::vector<image_reference>&, const manifest_document&)` — every reference
whose image resolves and whose place (or entry) has no `described()` words, for the tile and the page, each
with its editor's link.

- [ ] **Step 1: Write the failing tests:** deleting a section, a robot, a sponsor or a page removes their places
  from the manifest; a History revert that restores a section under a new id leaves it undescribed (no crash, not
  drawn, listed); `find_undescribed_places` lists a section with no place, an album item with blank words and a
  coach photo with none, and not a Decorative one; the tile appears only with work in it and links to the page;
  `--export-content` output contains none of a fixture's alt or credit strings. e2e: the page lists an undescribed
  place and its link opens the right editor; `/admin/worklists/descriptions` joins no-sideways-scroll and
  a11y-states.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them, full ctest, `admin.spec.ts`, `no-sideways-scroll.spec.ts`. Expected: pass.
- [ ] **Step 5: Commit** — `feat(admin): Missing descriptions, and a deleted place takes its words`. Remove "Alt
  text per use" from `docs/future-work.md`; add the completed sub-project's paragraph to CLAUDE.md naming the
  spec.
