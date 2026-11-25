# Popup closing, the two-way picker, and WebP/SVG uploads — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Popups close on an outside click and confirm before discarding typed work. The picker
adopts unlisted files and offers missing keys. Gallery sections add photos to their album. WebP and
SVG can be uploaded, with SVG rebuilt from an allow-list.

**Architecture:** The dirty and confirm logic lives in `dialog.js`, with the confirmation strip's
markup and copy rendered server-side by `ui::modal_dialog`. Picker additions are new
`picker_options` hooks rather than caller-specific branches. The format work extends `media::sniff`
/ `strip_metadata`, the single type gate, with a hand-rolled RIFF stripper and a libxml2-based SVG
rebuild in its own file.

**Tech Stack:** C++23, Wt 4.15, libxml2 (≥ 2.9 API only), Catch2 + `Wt::Test`, SCSS, Playwright +
axe.

**Spec:** `docs/superpowers/specs/2026-11-25-popups-picker-formats-design.md`. Read it before
each task; it is the authority. Section numbers below (§1–§5) are its.

## Global Constraints

- **Branch.** Work on `feat/popups-picker-formats`, made from `main` at `42dc832`.
- **Builds.** Always `cmake --build build -j8`, never a bare `-j`; a bare `-j` ran this machine
  out of memory twice.
- **Never use `pkill -f` / `pgrep -f`** with a pattern that appears in your own command line.
- **`media/` and `northtown.db` are never committed, deleted or re-seeded.** Never touch the Docker
  containers `northtown-testdrive` or `northtown-media-worklists`.
- **Text goes through `ui::` helpers.** Every text widget uses `ui::set_plain_text` / `add_*`.
  Status goes through `status_region` `report()` / `announce()`. Popups use `ui::modal_dialog`.
- **No raw colours outside `_variables.scss` / `_contrast.scss`.** A new colour on a fill is a role
  plus a contrast pair in both palettes, plus `LIGHT_PAIRS` in `tests/js/test_contrast.mjs`.
- **Every control that appears only after a click gets an `a11y-states.spec.ts` entry** whose
  `present[]` selectors are visible before the scan. Every scan runs in both palettes.
- **The media CSP is not weakened anywhere:** `default-src 'none'; style-src 'unsafe-inline';
  sandbox`, plus `nosniff`, on `media_resource` and `unlisted_resource`.
- **`media::sniff` is the only place a type is decided**, and `media::strip_metadata` is the only
  entry point callers use.
- **No `revision_db` records** for gallery entries, adoptions or uploads.
- **Exact copy** (spec):
  - "Discard what you've entered?" / **Keep editing** / **Discard**
  - "Choose a key…" / "Another key…"
  - "Files not in the image list yet"
  - **Add and use** / **Back**
  - "Name the album first"
  - "That image is already in this album." and "That image is already in <album>."
  - "Added <key> to <album>. It's on the site now; the page's Save isn't needed for this."
  - "<key> is now in the image list. Add it to <album>?"
  - **Add to album**, **Caption**, "Add image to this album", "Edit captions and order"
  - "JPEG, PNG, WebP or SVG, up to 8 MB (SVG up to 1 MB)"
  - "This SVG contains script, which the site does not accept."
  - "Nothing drawable was left after cleaning"
  - The note phrases: "an embedded picture", "embedded web content", "an animation", "a font",
    "a link"
- **Limits:** `max_svg_bytes` = 1 MB (1024×1024); 20,000 elements; depth 64;
  `sniff_prefix_bytes` = 4096.
- **Mutation-check every new test.** Delete or break the code it covers and confirm it fails.
  `touch` a restored file before rebuilding.

## Review Focus

1. **An Esc pressed in a dirty popup while a native control has its own Esc behaviour** (an open
   `<select>`, a search field). The user expects the select to close, or the search to clear,
   without the popup closing or the strip appearing on that same keypress. Covered in Task 1,
   Step 1 (e2e "Esc inside an open select").
2. **An SVG whose `style` attribute hides `url(` behind CSS escapes or comments** (`u\72l(`,
   `url/**/(`). The user expects it removed like a plain `url(`. Covered in Task 4's tokeniser
   tests.
3. **A WebP whose `VP8X` flags claim EXIF but which has no `EXIF` chunk, or which has an `EXIF`
   chunk after the image data.** The user expects either way to come out with no EXIF and the
   flag cleared. Covered in Task 3's tests.
4. **The same photo in two albums** on `/admin/media`. The user expects Save and Delete on one row
   to affect only that row. Covered in Task 2.
5. **Adopting from a picker opened on a key that already has an image** (the editor's field names
   a listed key). The user expects the key chooser to start on "Another key…" with a
   filename-derived key, never on the taken key. Covered in Task 6.

---

### Task 1: Popup closing and the dropdown size (§1, §2)

**Files:**
- Modify: `resources/js/dialog.js`
- Modify: `src/widgets/modal_dialog.{hpp,cpp}`
- Modify: `resources/scss/_dialog.scss`, `resources/scss/_forms.scss`
- Modify: `src/admin/image_picker.cpp` (`data-dialog-ignore` on the search box only)
- Test: `tests/test_modal_dialog.cpp`, `e2e/specs/admin.spec.ts` (or a new
  `e2e/specs/dialog.spec.ts`), `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Produces:
  - `void ui::modal_dialog::mark_clean()`: sends `ntrDialog.clean('<id>')`.
  - The confirm strip, DOM id `<id>-confirm`, hidden by default (`hidden` attribute). Its buttons
    are `<id>-keep` and `<id>-discard`, and its question is `<id>-confirm-q`.
  - `data-dialog-ignore` is the opt-out attribute for filter controls.
  - JS: `ntrDialog.requestClose(id)` and `ntrDialog.clean(id)`.

- [ ] **Step 1: Write the failing tests.**
  - **Unit** (`test_modal_dialog.cpp`):
    - "the confirm strip is rendered hidden, labelled by its question": the strip exists with
      `role="group"`, `aria-labelledby="<id>-confirm-q"` and `hidden`, and the question text is
      exactly "Discard what you've entered?".
    - "mark_clean sends the clean call": `doJavaScript` output contains `ntrDialog.clean('<id>')`.
    - "the Close button closes through the browser, not the server": after a click on `<id>-close`
      under `Wt::Test`, `is_open()` is still true until `browser_closed()` is emitted with the
      current serial, and `closed()` then fires once.
  - **E2e** (popup closing): use the dashboard's Add image picker.
    - An outside click on a clean popup closes it.
    - A mouse drag from inside the key field, released on the backdrop, does not close it.
    - After typing in the alt text, each of Esc, the Close button and an outside click shows
      `#…-confirm`, and focus is on Keep editing.
    - Keep editing: the strip is hidden, the typed text is intact, and focus is back in the alt
      field.
    - Discard: the popup is closed and focus is on the opener.
    - Esc while the strip shows equals Keep editing.
    - Typing only in the search box, then Esc, closes without the strip.
    - Esc inside an open `<select>` (the page editor's section type is not in a popup, so use the
      key chooser once Task 5 exists; until then, a search field) does not close the popup on
      that keypress.
    - A successful upload closes without the strip.
  - **E2e** (dropdown): on `/admin/pages/<slug>`, the section-type select's computed `font-size`
    and `height` equal those of the "Order" input beside it.
  - **A11y state:** "popup discard confirmation": `present: ['[id$="-confirm"]:not([hidden])']`.

- [ ] **Step 2: Run them and confirm they fail.**
  - `cmake --build build -j8 && ctest --test-dir build -R modal_dialog`
  - `cd e2e && npx playwright test -g "popup closing|dropdown"`

- [ ] **Step 3: Implement.**
  - **`modal_dialog`:**
    - Build the strip between the heading row and `content()`.
    - Wire Close, Keep editing and Discard as client-only `JSlot`s: `ntrDialog.requestClose(id)`,
      `ntrDialog.keep(id)` and `ntrDialog.discard(id)`. The existing `browser_closed` path keeps
      reporting the close.
  - **`dialog.js`**, following spec §1 exactly:
    - Dirty tracking: delegated `input` and `change` listeners on the dialog, the control-type
      rules, and `data-dialog-ignore`. Dirty is reset in `open` and `clean`.
    - `keydown` in the capture phase on the dialog: Escape → request close, and `preventDefault`.
      Skip this when `event.target` is an open `select`, or a `type=search` with a non-empty value.
    - Outside click: `pointerdown` and `pointerup`, both with `target === dialog` and outside
      `getBoundingClientRect()` of the dialog's first child box.
    - `requestClose`: clean → `dialog.close()`. Dirty → show the strip, then announce through a
      polite live region inside the strip, `aria-live="polite"` on the question.
    - Remember the focused element so `keep` can restore it.
  - **`_dialog.scss`:** the strip, using existing roles only (`v.role(surface)`, `v.role(text)`,
    `v.role(border)`). If a new fill is unavoidable, add its contrast pair.
  - **`_forms.scss`:** add `.field select` to the `.field input, .field textarea` rule.

- [ ] **Step 4: Run all the tests and confirm they pass.**
  - `ctest --test-dir build` all pass.
  - `cd e2e && npm test` all pass, a11y included.

- [ ] **Step 5: Commit.** `feat(dialog): close on outside click, confirm before discarding typed
  work; size selects like inputs`

### Task 2: Gallery entries are identified by (asset_key, album) (§4, the bundled fix)

**Files:**
- Modify: `src/admin/media_editor.{hpp,cpp}` (`build_items`, `save_item`, `delete_item`,
  `m_caption_fields`)
- Modify: `src/media/manifest_document.cpp` (`validate_manifest`)
- Test: `tests/test_media_editor.cpp`, `tests/test_manifest_document.cpp`

**Interfaces:**
- Produces:
  - `save_item(asset_key, original_album, album_control, year_control, ordinal_control)` and
    `delete_item(asset_key, album)`, both private.
  - Row DOM ids are `item-<save|delete|caption|album|year|ordinal>-<slug(key)>--<slug(album)>`,
    using `text::slugify`.
  - `validate_manifest` error text: `That image is already in <album>.`, prefixed the way the
    validator's other messages are.

- [ ] **Step 1: Write the failing tests.**
  - "a photo in two albums renders two rows with distinct ids": both rows are present, and no DOM
    id is duplicated.
  - "Save on one album's row edits only that entry": caption A is changed, and caption B is
    unchanged in a fresh manifest read.
  - "Delete on one album's row removes only that entry": the other album still has it.
  - "moving an entry into an album that already holds the key is refused": the error equals
    `That image is already in <album>.`, and the manifest is unchanged.
  - `validate_manifest`: "two gallery entries sharing (asset_key, album) are refused".
- [ ] **Step 2: Run and confirm they fail.** `ctest --test-dir build -R "media_editor|manifest_document"`
- [ ] **Step 3: Implement.** Find the entry by `(asset_key, original_album)` captured at render.
  `delete_item` erases only the matching pair.
- [ ] **Step 4: Run and confirm they pass.** All of `ctest` passes.
- [ ] **Step 5: Commit.** `fix(media): gallery entries keyed by (asset_key, album), not asset_key`

### Task 3: WebP uploads (§5, WebP)

**Files:**
- Modify: `src/media/upload_guard.{hpp,cpp}`
- Modify: `src/tasks/attachment_guard.cpp`
- Modify: `src/admin/media_editor.cpp` (`content_refusal_of`), `src/media/media_store.cpp`,
  `src/media/unlisted_resource.cpp` (first-bytes reads)
- Create: `tests/webp_fixtures.hpp`
- Test: `tests/test_upload_guard.cpp`, `tests/test_attachment_guard.cpp`,
  `tests/test_unlisted_resource.cpp`

**Interfaces:**
- Produces:
  - `media::image_kind::webp`.
  - `inline constexpr std::size_t media::sniff_prefix_bytes = 4096;`
  - `strip_result strip_webp(std::string_view)`.
  - `strip_result` gains `std::vector<std::string> notes;`.
  - `extension_for(webp) == ".webp"`.
  - `unlisted_resource` serves `image/webp`.

- [ ] **Step 1: Write the failing tests.**
  - **Fixtures** (`webp_fixtures.hpp`): a builder for RIFF/WEBP byte strings from a list of
    `(fourcc, payload)` chunks. Payloads are synthetic; the stripper does not decode VP8.
  - **Tests:**
    - "WebP is recognised by RIFF….WEBP": `sniff` gives `webp`; a `RIFF` with `WAVE` gives
      nullopt.
    - "stripping a WebP drops ICCP, EXIF, XMP and unknown chunks and clears their VP8X flags":
      - the output holds exactly `VP8X`, `ALPH`, `VP8 `;
      - `VP8X` byte 0 has bits 5, 3 and 2 clear;
      - the RIFF size equals `output.size() - 8`;
      - `notes` is empty.
    - "a simple lossy and a lossless WebP pass through unchanged" (`VP8 `-only and `VP8L`-only
      files).
    - "an animated WebP keeps ANIM and every ANMF in order".
    - "a VP8X flag claiming EXIF with no EXIF chunk comes out with the flag clear".
    - "an EXIF chunk after the image data is dropped" (Review Focus 3).
    - "stripping refuses malformed WebPs", with one `CHECK` each:
      - a truncated header;
      - a chunk size past the end;
      - a chunk size of `0xFFFFFFFF`;
      - a RIFF size that lies;
      - `VP8X` not first;
      - no image chunk;
      - an odd size without its pad byte at the end.
      - Each `error` is non-empty, and `bytes` is empty.
    - Attachments: "a WebP attachment is not treated as an image" (whatever the guard's existing
      non-image path does with it, the result is not `kind == image`).
    - `unlisted_resource`: "an unlisted WebP is served as image/webp with the media CSP".
- [ ] **Step 2: Run and confirm they fail.**
- [ ] **Step 3: Implement** `strip_webp` per spec §5, and dispatch it from `strip_metadata`. Make
  `attachment_guard` treat only `jpeg` and `png` as images. Change every first-bytes read to
  `sniff_prefix_bytes`.
- [ ] **Step 4: Run and confirm everything passes.** All of `ctest`.
- [ ] **Step 5: Commit.** `feat(media): accept WebP uploads, metadata chunks stripped`

### Task 4: The SVG cleaner, and notes reaching the person (§5, SVG)

**Files:**
- Create: `src/media/svg_clean.{hpp,cpp}`, `tests/test_svg_clean.cpp`, `tests/svg_corpus/`
  (`*.svg` inputs, hand-written; one Inkscape-style and one Illustrator-style export,
  hand-authored to their shapes, no real files)
- Modify: `CMakeLists.txt` (`find_package(LibXml2 REQUIRED)`, link `LibXml2::LibXml2` into the
  media library), `tests/CMakeLists.txt`
- Modify: `Dockerfile` (`libxml2-dev` in build; the runtime libxml2 package for ubuntu:24.04, which
  is `libxml2`, in runtime). Do **not** change its `-j"$(nproc)"`.
- Modify: `src/media/upload_guard.{hpp,cpp}` (`image_kind::svg`, the SVG sniff rule,
  `extension_for`, dispatch)
- Modify: `src/admin/media_editor.{hpp,cpp}`, `src/admin/upload_form.cpp`,
  `src/admin/media_review.cpp`, `src/admin/image_picker.cpp` (notes shown in success messages;
  filter and copy)
- Test: also `tests/test_media_editor.cpp`, `tests/test_upload_guard.cpp`,
  `e2e/specs/admin.spec.ts`

**Interfaces:**
- Produces:
  - In `svg_clean.hpp`: `media::strip_result media::clean_svg(std::string_view input);`
  - `inline constexpr std::size_t max_svg_bytes = 1024 * 1024;`
  - `media::image_kind::svg`.
  - `accept_upload(..., existing_key on_existing = replace, std::vector<std::string>* notes_out =
    nullptr)` and `adopt_unlisted_file(..., std::vector<std::string>* notes_out = nullptr)`. On
    success, each copies the strip's notes into `*notes_out`.
  - `std::string admin::notes_sentence(const std::vector<std::string>&)` returns `""` for none,
    else `"Removed from the SVG: " + join(notes, "; ") + "."`. It is used by every success
    announcement after an upload or adopt.

- [ ] **Step 1: Write the failing tests** in `test_svg_clean.cpp`, one `TEST_CASE` per spec §5
  bullet group.
  - **Refusals, each with its exact sentence:**
    - over 1 MB;
    - over 20,000 elements;
    - depth over 64;
    - any DOCTYPE (with and without an internal subset);
    - parse error;
    - a root that is not `svg` in the SVG namespace;
    - `script`, in the SVG namespace and in another one;
    - an `onload` attribute;
    - output with nothing drawable.
  - **Kept:** every listed element and an attribute sample. `href="#a"` is kept.
  - **Dropped silently:**
    - `href` to `http:`, `javascript:`, `data:` and `//host`;
    - `metadata`, `sodipodi:docname`, `inkscape:export-filename`;
    - comments and PIs.
    - Assert the output contains none of these strings.
  - **Dropped with a note:** each of `image`, `foreignObject`, `animate`, `set`, `font`, `a`
    (children kept). Each yields its exact note phrase, once, however many occurrences.
  - **CSS:**
    - `url(http://x)`, `u\72l(http://x)`, `url/**/(x)` and `url("x")` inside `style=` and
      `<style>` are removed;
    - `url(#g)` is kept;
    - `@import` is removed;
    - `@font-face` is removed with the note "a font".
  - **XSS corpus:** each file in `tests/svg_corpus/xss-*.svg` comes out either refused, or
    containing no `script`, no `on`-prefixed attribute, no `javascript:` and no non-fragment
    `href`.
  - **Exports:** the Inkscape and Illustrator samples clean with no refusal and keep their paths.
  - **Idempotence:** `clean_svg(clean_svg(x).bytes)` gives identical bytes and empty notes, for
    every accepted corpus file.
  - **Elsewhere:**
    - `test_upload_guard`: "an SVG is sniffed after a BOM and whitespace, and HTML is not".
    - `test_media_editor`:
      - "uploading an SVG with an embedded image reports the note": `notes_out` is
        `{"an embedded picture"}`;
      - "adopting an unlisted SVG with script is refused with the script sentence";
      - "adopting an unlisted WebP strips its EXIF".
    - E2e: upload an SVG with an `<image>` on `/admin/media`, and the announcement contains
      "Removed from the SVG: an embedded picture.". The file input's `accept` lists
      `image/webp,image/svg+xml`.
- [ ] **Step 2: Run and confirm they fail.** First check that libxml2 is found. If
  `pkg-config --modversion libxml-2.0` works locally but CMake doesn't find it, fix the
  `find_package`, not the system.
- [ ] **Step 3: Implement `clean_svg`.**
  - Parse with `xmlReadMemory(..., XML_PARSE_NONET | XML_PARSE_NOBLANKS)`, an explicit absence of
    `NOENT` / `DTDLOAD` / `DTDATTR` / `HUGE`, and a `xmlSetStructuredErrorFunc`-style local error
    capture, never global stderr output. If `doc->intSubset || doc->extSubset`, refuse.
  - Rebuild into a new `xmlDoc` and serialise with `xmlDocDumpMemoryEnc` and no declaration. Use
    `xmlSaveToBuffer` with `XML_SAVE_NO_DECL`, available in 2.9.
  - Write the CSS tokeniser as a separate static function, tested through `clean_svg`.
  - Use the attribute allow-list from DOMPurify's `svg` / `svgFilters` profiles, minus URL-bearing
    ones, with a comment per removal.
  - Fill `notes` deduplicated, in first-seen order.
  - Wire `sniff`, `strip_metadata`, `upload_form` (filter `image/png,image/jpeg,image/webp,image/svg+xml`
    and the copy line), `notes_out` and `notes_sentence` in the dashboard review's adopt
    announcement, `/admin/media`'s upload announcement, and the picker's Add announcement.
- [ ] **Step 4: Confirm everything passes.** All of `ctest`, then `cd e2e && npm test`. No Docker build is
  required; check the Dockerfile change by reading it.
- [ ] **Step 5: Docs.**
  - CLAUDE.md: add `clean_svg` to "Shared utilities" (the header count goes up by one), and
    update `upload_guard`'s "Only JPEG and PNG" comment.
  - `docs/known-issues.md`:
    - the cleaner is a second layer, the CSP the boundary;
    - a hand-placed SVG is served uncleaned until adopted.
- [ ] **Step 6: Commit.** `feat(media): SVG uploads rebuilt from an allow-list; notes on what was
  removed`

### Task 5: The key chooser, on the dashboard's Add to image list (§3)

**Files:**
- Create: `src/admin/key_chooser.{hpp,cpp}`
- Modify: `src/admin/media_review.cpp` (the adopt form uses it), `tests/CMakeLists.txt`
- Test: `tests/test_key_chooser.cpp`, `tests/test_admin_shell.cpp` or the existing review tests,
  `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `admin::find_missing_images(refs, doc)` and `collect_image_references`
  (`media_worklist.hpp`).
- Produces:

  ```cpp
  namespace admin {
  class key_chooser {
  public:
      // Builds a labelled <select> ("Key") and a hidden "Key" text field inside `parent`, ids
      // `<id_prefix>-key-select` / `<id_prefix>-key-other`. Options: "Choose a key…"
      // (value ""), one per missing key labelled "<key> — <where used>", "Another key…".
      key_chooser(Wt::WContainerWidget* parent, const std::string& id_prefix,
                  const std::vector<missing_image>& missing, const std::string& prefill);
      // The chosen key, trimmed; "" when the placeholder is selected, or "Another key…"
      // with an empty field.
      std::string key() const;
      // For the caller's report(): the control to focus and mark invalid.
      Wt::WFormWidget* focus_target() const;
  };
  }
  ```

  The "where used" text is the existing worklist description of a `missing_image`'s uses, from
  `media_worklist.hpp`. Reuse it; don't write a second one.

- [ ] **Step 1: Write the failing tests.**
  - "options are the placeholder, every missing key sorted, then Another key…".
  - "a prefill that is a missing key selects it".
  - "any other prefill selects Another key… with the field filled and shown".
  - "an empty prefill selects the placeholder, and key() is empty".
  - Review: "adopting under a chosen missing key resolves that row": after adopt, a fresh
    `find_missing_images` no longer has the key.
  - E2e: in the unlisted review, choose a missing key, add alt text, Add to image list; the
    Missing list no longer shows that key.
  - A11y state: "key chooser with Another key revealed", `present: ['[id$="-key-other"]']`.
  - Task 1's deferred e2e: "Esc inside an open select" uses this select.
- [ ] **Step 2: Run and confirm they fail.**
- [ ] **Step 3: Implement.** Replace the review's key line edit with `key_chooser`. Empty key
  reports "Choose a key, or pick Another key… and type one." against `focus_target()`.
- [ ] **Step 4: Confirm everything passes.** `ctest` and e2e.
- [ ] **Step 5: Docs.** Add `key_chooser.hpp` to CLAUDE.md's shared utilities.
- [ ] **Step 6: Commit.** `feat(admin): choose a missing key when adding an unlisted file`

### Task 6: Unlisted files in the picker's Choose tab (§3)

**Files:**
- Modify: `src/admin/image_picker.{hpp,cpp}`, `src/admin/dashboard_view.cpp` (the re-point
  picker's `on_adopted`), `resources/scss/_picker.scss`
- Test: `tests/test_image_picker.cpp`, `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes:
  - `media::find_unlisted_files`, filtered to `is_image`;
  - `admin::unlisted_preview_url`;
  - `adopt_unlisted_file(..., notes_out)` from Task 4;
  - `key_chooser` from Task 5;
  - `ui::modal_dialog::mark_clean()` from Task 1.
- Produces, new `picker_options` members:

  ```cpp
  // When set, a successful adopt calls this instead of chosen(key) (the dashboard's re-point
  // picker: adopting under the missing key IS the resolution, so no review). Called inside
  // the close, like chosen().
  std::function<void(const std::string& key)> on_adopted{};
  // When set, runs after ANY route produces a key (Use, upload, adopt), in place of closing,
  // drawn in the picker_review host — for the album flow (Task 7). `review` still runs first
  // for Use when both are set. After an upload or adopt the dialog is mark_clean()ed first.
  std::function<void(const picker_review& step, const std::string& key)> finish_step{};
  ```

  Tile DOM ids are `picker-unlisted-<n>`. The adopt form's ids use the `picker-adopt` prefix.

- [ ] **Step 1: Write the failing tests.**
  - "the Choose tab lists unlisted image files under 'Files not in the image list yet'": a
    non-image file is not listed, and a `pending/` file is.
  - "picking an unlisted file shows the adopt form, prefilled with the field's key when that key
    has no image".
  - "a prefill naming a listed key starts on Another key… with the filename's slug" (Review
    Focus 5).
  - "Add and use adopts and fires chosen(key)": the manifest has the entry.
  - "with on_adopted set, Add and use calls it and not chosen".
  - "a refused adopt (taken key, empty alt text) stays open with the refusal in the picker's
    status".
  - "Back returns to the Choose tab".
  - The copy line under the group's heading says an adopted file that is never used shows on the
    dashboard's Unused list.
  - E2e:
    - from the robot editor's Choose image…, adopt an unlisted file; the hero field holds the key;
      Save; the robot page shows the image;
    - from the dashboard's missing-key picker, adopt under the missing key; the row leaves the
      Missing list.
  - A11y states: "picker unlisted group" and "picker adopt form".
- [ ] **Step 2: Run and confirm they fail.**
- [ ] **Step 3: Implement.**
  - The group sits below the existing grid, reusing the tile markup (aria-pressed buttons).
  - The adopt form replaces the panel content, the same way the review host does. Its fields
    are the key chooser, alt text (required) and credit (optional), the same questions as the
    dashboard's adopt form.
  - The gate is `may_edit_content(session)` at build, plus the existing actor re-check inside
    `adopt_unlisted_file`'s path.
  - `finish_step` is plumbed now, but no caller sets it until Task 7.
- [ ] **Step 4: Confirm everything passes.**
- [ ] **Step 5: Commit.** `feat(admin): adopt an unlisted file from the image picker`

### Task 7: Add to an album from the page editor (§4)

**Files:**
- Modify: `src/admin/media_editor.{hpp,cpp}` (`add_gallery_entry`), `src/admin/page_editor.cpp`,
  `resources/scss/_picker.scss` or `_worklist.scss` (thumbnail list reuse)
- Test: `tests/test_media_editor.cpp`, `tests/test_admin_shell.cpp` (page editor), `e2e/specs/admin.spec.ts`,
  `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `picker_options::finish_step` (Task 6) and `ui::modal_dialog::mark_clean()`.
- Produces:

  ```cpp
  // Appends a gallery entry {key, album (trimmed), caption, year, ordinal = max in album + 1
  // or 1} through manifest_writer on a fresh load. Error message, empty on success.
  // Refusals: empty album → "Name the album first"; key not in the image list; an existing
  // (key, album) → "That image is already in this album."; conflict / parse failure as
  // media_editor's other writes word them.
  std::string add_gallery_entry(const render_context& ctx, const std::string& key,
                                const std::string& album, const std::string& caption, int year);
  ```

  The caller passes the current calendar year, from `std::chrono` in server local time. Tests
  pass explicit years.

  Section DOM ids are `<prefix>-album-photos` (the list), `<prefix>-album-add` (the button) and
  `<prefix>-album-edit-link`.

- [ ] **Step 1: Write the failing tests.**
  - `add_gallery_entry`:
    - "appends with ordinal max+1 and the given year";
    - "the first photo in a new album gets ordinal 1";
    - "a duplicate (key, album) is refused with the exact sentence";
    - "a blank album is refused";
    - "an unknown key is refused".
  - Page editor:
    - "a saved gallery section shows its album's photos in ordinal order, with alt text";
    - "an empty album says so";
    - "a non-gallery section has no album controls";
    - "a section whose type was changed but not saved has none".
    - "Add image to this album with a blank album field reports 'Name the album first' and opens
      no picker".
  - Finish step:
    - after Use, the step shows the picture, **Caption** and **Add to album**;
    - after an upload or adopt, it starts with "<key> is now in the image list. Add it to
      <album>?";
    - Add to album writes the entry, closes, re-renders the list, and announces the exact success
      sentence.
  - E2e:
    - on a page with a gallery section, Add image to this album → Choose an image → caption →
      Add to album; the list shows it; the public page's gallery shows it without the page being
      saved;
    - adding the same image again gives "That image is already in this album.".
  - A11y states: "gallery photo list" and "add-to-album step".
- [ ] **Step 2: Run and confirm they fail.**
- [ ] **Step 3: Implement.**
  - The list reads a fresh manifest each render for the album field's current value. It
    re-renders on the field's `changed()` and after an add.
  - The button is built only for a section whose saved type is `gallery`, and only when `may_edit_content`.
  - "Edit captions and order" links to `/admin/media`.
- [ ] **Step 4: Confirm everything passes.** All of `ctest` and all of `cd e2e && npm test`.
- [ ] **Step 5: Docs.** `docs/known-issues.md`: album adds take effect immediately, outside the
  page's Save; an abandoned flow after an upload leaves an unused listed image.
- [ ] **Step 6: Commit.** `feat(admin): add a photo to a gallery section's album from the page
  editor`
