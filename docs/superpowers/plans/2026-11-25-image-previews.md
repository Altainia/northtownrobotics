# Image previews Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Each upload form previews the chosen file before upload. Each image-key field previews
the image its key names.

**Architecture:** The upload preview is built client-side in a small script attached by
`admin/upload_form`, so the file never leaves the browser before Upload. The key preview is a
server-rendered widget built once by `add_choose_image_button` and refreshed on the field's
`changed()` and after a pick.

**Tech Stack:** C++23, Wt 4.15, vanilla JS, SCSS, Catch2 + `Wt::Test`, Playwright + axe.

**Spec:** `docs/superpowers/specs/2026-11-25-image-previews-design.md`

## Global Constraints

- **Branch:** `feat/popups-picker-formats`, from `cebc23c`. Build with
  `cmake --build build -j8`, never a bare `-j`.
- **Never** use `pkill -f` / `pgrep -f` with a pattern that appears in your own command line.
  Never touch `media/`, `northtown.db` or any Docker container.
- **Exact copy:**
  - "This file can't be previewed here; it's checked when you upload it."
  - "This image's upload hasn't finished yet."
  - "No image has this key yet."
- **No upload before Upload.** The preview uses `URL.createObjectURL`, revoked when the file
  changes and when the form is removed.
- **Alt text.** The upload preview `<img>` has `alt=""`. The key preview uses the image's own alt
  text.
- **Announcements.** State changes are announced through a polite live region, never as an alert.
- **Text.** All text goes through the `ui::` helpers. There are no raw colours, only roles.
- **a11y states.** Every new state gets an `a11y-states.spec.ts` entry with visible `present[]`.
- **Mutation-check every new test.** `touch` a file after restoring it.

## Review Focus

1. **Choosing a second file after a first.** The old preview and its object URL are replaced, not
   stacked. Covered by Task 1's e2e.
2. **A file the browser can't decode**, e.g. bytes that aren't an image. The fallback sentence is
   shown instead of a broken image. Covered by Task 1's e2e.
3. **The picker filling a field whose key is unchanged.** The preview still matches. Covered by
   Task 2's unit test "pick refreshes the preview".
4. **A key edited to one whose upload is still in `pending/`.** The pending sentence is shown, not
   a broken image. Covered by Task 2.
5. **A page section switched to gallery and saved.** Its album field has no key preview. Covered
   by Task 2.

---

### Task 1: Preview the chosen file in every upload form

**Files:**
- Create: `resources/js/upload_preview.js`
- Modify: `src/admin/upload_form.{hpp,cpp}`, `resources/scss/_forms.scss` (or `_picker.scss`)
- Test: `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`, and
  `tests/test_image_picker.cpp` or the upload_form test site

**Interfaces:**
- Produces:
  - DOM: a container `<form-id>-preview` after the file control, with a polite live region.
  - JS: `ntrUploadPreview.bind(inputId, previewId)`, loaded with `WApplication::require()`.

- [ ] **Step 1: Write the failing tests.**
  - **Unit:** "the upload form renders an empty preview region and binds the script". The
    container exists, empty, and the bind call is in the emitted JS.
  - **E2e**, on `/admin/media` Add an image:
    - `setInputFiles` with a PNG: the preview `img` is visible with `alt=""`, and the file name is
      shown.
    - Choose a second PNG: exactly one preview `img`, and its `src` changed.
    - Choose a non-image (`fixture.txt` bytes named `.png`): the fallback sentence is visible and
      no `img` is shown.
    - Clear the input: the preview is empty.
    - On the picker's Add tab, choosing a file shows the preview.
  - **A11y state:** "upload form with a preview" (`present: ['[id$="-preview"] img']`).
- [ ] **Step 2: Run them and confirm they fail.**
  - `ctest --test-dir build -R image_picker`
  - `cd e2e && npx playwright test -g "upload preview"`
- [ ] **Step 3: Implement.**
  - Write the script with object URLs and `onerror` → the fallback sentence.
  - The fallback sentence comes from the server: it is rendered hidden in the container.
  - `upload_form` attaches the binding on the Ajax upgrade (`ui::scripted_slot`'s reasoning
    applies: the first response is plain HTML).
- [ ] **Step 4: Run all of `ctest` and all of `cd e2e && npm test`.** Every test passes.
- [ ] **Step 5: Commit.** `feat(admin): preview a chosen image before uploading it`

### Task 2: Preview the image a key names, beside every image-key field

**Files:**
- Modify: `src/admin/image_picker.{hpp,cpp}` (`add_choose_image_button`, or a helper it calls)
  and `resources/scss/_picker.scss`
- Test: `tests/test_image_picker.cpp`, `e2e/specs/admin.spec.ts`,
  `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `resolve_image(media_db&, key)` from `widgets/asset_image.hpp`, and the manifest
  entry's `pending/` path rule the picker's tiles already use.
- Produces: DOM `<field-id>-preview` after the Choose image… button, with a polite live region.

- [ ] **Step 1: Write the failing tests** in `test_image_picker.cpp`, using the robot editor and
  page editor test sites.
  - "an empty key shows no preview".
  - "a listed key shows its thumbnail with its alt text".
  - "an unknown key says No image has this key yet." (exact copy).
  - "a pending key says the upload hasn't finished" (exact copy).
  - "editing the field and leaving it refreshes the preview".
  - "a pick refreshes the preview", including a pick of the key already in the field.
  - "a gallery section's album field has no key preview".
  - Each of the four editors (robot, sponsor, page section, alumni) shows a preview: one
    assertion each.
  - **E2e:** in the robot editor, choose an image in the picker; the hero field's preview shows
    it.
  - **A11y states:** "image-key preview with a missing key" and "image-key preview with an
    image".
- [ ] **Step 2: Run them and confirm they fail.** `ctest --test-dir build -R image_picker`
- [ ] **Step 3: Implement** one preview widget built by `add_choose_image_button`. Refresh it
  from `field.control->changed()` and from the chosen handler. Use the worklist thumbnail sizing.
- [ ] **Step 4: Run all of `ctest` and all of `cd e2e && npm test`.** Every test passes.
- [ ] **Step 5: Docs.** One line in CLAUDE.md's sub-project 10 status sentence: "with previews of
  a chosen file and of the image a key names".
- [ ] **Step 6: Commit.** `feat(admin): preview the image an image-key field names`
