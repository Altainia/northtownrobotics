# Test-drive feedback Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Center the form pages, open inbox messages by their subject, fix and regroup the Decorative
checkbox, make uploads faster and state their true limit, tag draft album changes inline, and give
galleries a Grid / Strip / Automatic display that copes with mixed photo shapes.

**Architecture:** Six independent tasks, one per item of the design, each its own commits. Server-rendered
Wt throughout; the only new scripts are the browser-side shrink and the strip's optional buttons.

**Tech Stack:** C++23, Wt 4.15, libvips 8.15 API only, SCSS, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-08-test-drive-feedback-design.md`

## Global Constraints

- Build `cmake --build build -j8` (never bare `-j`; JS/SCSS also `--target copy_resources`), one build at
  a time; full ctest before each commit. e2e one spec at a time on 9120 in the background, `ss -ltnp`
  first; **never `pkill -f` / `pgrep -f`, never a wait loop that greps for its own text**. 10 sign-ins per
  username an hour.
- TDD; `touch` a restored source before rebuilding.
- CLAUDE.md binds: colour roles and contrast pairs (`v.role`, `$contrast-pairs`, `scss_no_raw_colour`),
  `ui::add_button` and the button gate, `ui::form_checkbox`, `ui::page_link`, `ui::add_scroll_region`,
  `ui::scripted_slot`, no `JSlot`, `image_source` for every renderer, `media::request_limit`, libvips 8.15.
- Exact copy: "Decorative only", "Screen readers skip this image here.", "(no subject)", "Added in this
  draft", "Removed in this draft", "Display", "Automatic", "Grid", "Strip".
- Every new or changed screen state joins `a11y-states.spec.ts` (both palettes); every new layout joins
  `no-sideways-scroll.spec.ts` at 390 and 1280.

## Review Focus

- **The strip with a keyboard:** the strip region takes focus and scrolls with arrow keys; Previous/Next
  never trap focus or appear without scripts. Pinned in Task 6.
- **A phone-shot portrait in a 4:3 grid:** a very tall photo is shown whole, not cropped to a sliver.
  Pinned in Task 6.
- **An HEIC or a huge photo in the browser shrink:** a file the browser cannot decode is sent as is, and the
  server answers as today. Pinned in Task 4.
- **Two inbox messages with the same subject:** their links differ by sender for a screen reader. Pinned in
  Task 2.
- **Decorative ticked without scripts:** the post ignores Alt text and saves decorative. Pinned in Task 3.

---

### Task 1: Form pages centered

**Files:** `resources/scss/_sections.scss` (or a new `_form_page.scss`), `src/pages/claim_page.cpp`,
`src/pages/verify_page.cpp`, `src/widgets/members_section.cpp`. Tests: `tests/test_claim_page.cpp`,
`tests/test_members_section.cpp`, `e2e/specs/public.spec.ts` (or a new `form-pages.spec.ts`).

- [ ] **Step 1: Failing tests:** the claim page, every verify state and signed-out `/members` carry
  `.form-page`; signed-in `/members` does not. e2e at 1280: the form's center is within 8 px of the page's
  center and its left edge is right of the heading's; at 390 nothing touches the viewport edge (≥ 16 px).
- [ ] **Step 2–4:** run (FAIL), implement (heading left-aligned with the page, form column centered), run
  with full ctest and the spec (PASS).
- [ ] **Step 5: Commit** `fix(layout): center the sign-in, claim and verify forms`.

### Task 2: The inbox subject is the link

**Files:** `src/admin/inbox_view.cpp`. Tests: `tests/test_inbox_view.cpp`, `e2e/specs/inbox*.spec.ts` and
every spec that clicks "Read the message from…".

- [ ] **Step 1: Failing tests:** no Actions column; the subject cell holds one `ui::page_link` to
  `/admin/inbox/<id>` whose accessible name is the subject (or "(no subject)") followed by ", from
  <sender>"; new rows bold; at 390 the link is visible without scrolling the region.
- [ ] **Step 2–4:** run (FAIL), implement, update the specs' selectors, run (PASS).
- [ ] **Step 5: Commit** `feat(inbox): open a message by its subject`.

### Task 3: The checkbox rule and "Decorative only"

**Files:** `resources/scss/_forms.scss`, `src/admin/placed_image_field.cpp` (`add_place_fields`),
`resources/scss/_admin.scss`. Tests: `tests/test_placed_image_field.cpp` (or where `add_place_fields` is
tested), `e2e/specs/a11y-states.spec.ts`, an e2e layout check.

- [ ] **Step 1: Failing tests:** every `ui::form_checkbox` inside a `.field` draws box and label on one row
  (e2e: the box's vertical center within the label's line box, box width < 2rem) on the screens that have
  one (list them by grep); `add_place_fields` orders Decorative, Alt text, its hint, then Credit outside
  the group; the box's label is "Decorative only" with the hint "Screen readers skip this image here."; ids
  unchanged; without scripts a ticked box saves decorative with any typed Alt text ignored.
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS).
- [ ] **Step 5: Commit** `fix(forms): checkboxes beside their labels, and Decorative only first`.

### Task 4: Uploads faster, and the true limit

**Files:** create `resources/js/upload_shrink.js`; modify `src/admin/upload_form.cpp` (and the Photos tab,
the picker's Add tab, task attachments' image path), `src/media/media_store.cpp`, `src/media/scan.cpp` (or
where `media::scan` lives), `src/media/media_db.cpp`, `src/admin/media_editor.cpp`,
`src/media/image_shrink.cpp`, `src/media/manifest.hpp` (width, height), the renderers' `<img>`. Tests:
`tests/test_media_store.cpp`, `tests/test_media_db.cpp`, `tests/test_image_shrink.cpp`,
`tests/test_upload_form.cpp`, `tests/js/test_upload_shrink.mjs` (ctest `js_upload_shrink`),
`e2e/specs/admin.spec.ts`, `photo-tray.spec.ts`.

**Interfaces — Produces:** `media::stated_upload_limit_bytes()` — the smaller of `max_received_bytes()` and
`max_request_bytes()` less 2 MB; every upload help text uses it. `asset_entry::width`, `height` (0 unknown).

- [ ] **Step 1: Failing tests:** the scan writes in one transaction and leaves unchanged rows untouched
  (row versions unchanged); the pending save triggers no scan; an upload records width and height and an
  `<img>` drawn from it carries them; a startup fill-in sets them for an image without; the help text says
  the smaller limit (10 MB with a 12 MB request size); `upload_shrink.js`'s pure part chooses the target
  size (long side 2400, no upscale, SVG and small files untouched, undecodable files untouched); the
  progress text appears while sending and is announced at start and end only; `/admin/media` after an
  upload redraws only the new row (the other rows' DOM nodes survive, e2e).
- [ ] **Step 2–4:** run (FAIL), implement, run with full ctest, the two specs, and `test_image_shrink` in
  an `ubuntu:24.04` container (CLAUDE.md's libvips rule) (PASS).
- [ ] **Step 5: Commit** in two parts: `perf(media): one transaction per scan, and no rescan mid-upload`,
  then `feat(upload): shrink in the browser, show progress, record sizes, state the true limit`.

### Task 5: "Added in this draft" is a tag

**Files:** `src/admin/album_draft_editor.cpp`, `resources/scss/_admin.scss` (a new tag class and its
colour pair), `tests/test_album_draft_editor.cpp` (or where the album editor is tested).

- [ ] **Step 1: Failing tests:** the tag follows the key in the row, never wraps (e2e: one line at 390 and
  1280), Remove sits at the row's end (below 48rem on its own line, visible text "Remove", accessible name
  unchanged); "Removed in this draft" the same.
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS).
- [ ] **Step 5: Commit** `fix(album): the draft state as a tag beside the photo`.

### Task 6: Gallery display

**Files:** `src/content/page.hpp` (`section_entry::gallery_display`, "automatic" | "grid" | "strip"),
`src/content/content_db.cpp` (content migration version 4, guarded), the seed loader and
`--export-content` and `entity_snapshot` (a missing key reads "automatic"), `src/admin/page_editor.cpp` (a
Display select on a gallery section), `src/widgets/section_renderers.cpp` (`render_gallery`),
`src/pages/robot_page.cpp` (a robot's gallery: Automatic), `resources/scss/_sections.scss` (grid frames,
strip, the count-and-width rule), a small `resources/js/gallery_strip.js` for Previous/Next, a resized copy
of each image (`media` stores `<file>.800.<ext>` beside it at upload and at the startup fill-in).
Tests: `tests/test_section_renderers.cpp`, `tests/test_content_db.cpp`, `tests/test_page_editor.cpp`,
`e2e/specs/public.spec.ts`, `a11y-states.spec.ts`, `no-sideways-scroll.spec.ts`.

- [ ] **Step 1: Failing tests:** migration 4 adds the column (default "automatic") once; export and seed
  round-trip it; the editor's select saves it into the draft; the renderer marks the gallery with its mode
  and photo count; Grid draws each photo in a 4:3 frame, `cover` unless its recorded ratio is wider than
  2:1 or taller than 1:2 (then `contain`); Strip is a `ui::add_scroll_region` named by the section heading
  (or the page title), each photo whole at the strip's height; Automatic is a strip above 6 photos at 1280
  and above 3 at 390, else the grid (e2e); Previous/Next exist only with scripts, scroll by one photo, and
  never autoplay; each `<img>` has a `srcset` with the 800 px copy and the original.
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS).
- [ ] **Step 5: Commit** `feat(gallery): Grid, Strip or Automatic, and photos of any shape`.
