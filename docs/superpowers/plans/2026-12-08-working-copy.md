# A working copy in place of unsaved changes Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** In the page, robot, sponsor and event editors, typing is stored in the person's own working copy
as they go; Submit for review hands it to the shared draft, Publish makes it live, and leaving asks
nothing once everything is stored.

**Architecture:** The `unsaved_copy` row becomes the working copy, stored by a debounced browser request
(a `JSignal`) through `draft_editor_frame`, which both the page editor and `draft_item_editor` use. One
item revision per item (a `draft`-domain table) replaces the copy's two base checks. Preview shows the
person's copy; `/preview/draft` shows the shared draft for review.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-08-working-copy-design.md`

## Global Constraints

- Build `cmake --build build -j8` (never bare `-j`; JS/SCSS also `--target copy_resources`), one build at
  a time; full ctest before each commit. e2e one spec at a time on port 9120 in the background, `ss -ltnp`
  first; **never `pkill -f` / `pgrep -f`, never a wait loop that greps for its own text**. 10 sign-ins per
  username an hour on the e2e server.
- TDD: every behavior test fails first; `touch` a restored source before rebuilding.
- CLAUDE.md binds, especially: no `JSlot` (a `JSignal` from a required script); no `<dialog>`/`<details>`
  in an Ajax update; `dirty_form.hpp` for any remaining guard; `ui::confirm_popup`; `status_region`;
  `admin::refresh_actor` on every store; `draft_checks.hpp` for Submit and Publish; `image_source` for
  every preview; `display::` dates.
- **Scope:** only the page, robot, sponsor and event editors; every other editor keeps today's Save and
  leave guard unchanged.
- **Exact copy:** "Submit for review", "Discard my changes…", "Saving…", "All changes saved", "Your last
  changes couldn't be saved. They're still on this page; we'll try again.", "Try again", "Your changes from
  <when> aren't submitted yet.", "This <kind> changed since you started editing. Discard your changes to
  start again from the current version.", "You're editing this in another tab or window. Reload this page
  to continue here.", "Your last changes aren't saved yet. Leave anyway?".
- The save status text is not a live region; only a failure is announced (`status_region` report).
- Nothing deployed: no stored copy needs converting; the draft migration may drop and recreate copy
  columns (guarded per CLAUDE.md).

## Review Focus

- **A store landing after Submit:** a debounced store arriving after Submit ended the copy must not
  recreate it from stale typing. Pinned in Task 1 (copy version) and Task 3 (e2e: type, Submit at once).
- **A drafter without the image:** typing a key the drafter may not see neither blocks that image's delete
  nor changes Unused. Pinned in Task 1.
- **Signed out mid-typing:** a store after the sign-in ended retires the tab as a press does, and the typing
  is not written under nobody. Pinned in Task 3.
- **An event with a half-typed date:** reopening restores the raw text; Submit, Publish and Preview are
  refused naming the field. Pinned in Task 3.
- **No JavaScript:** every press stores the form first; an unchanged form creates no copy. Pinned in Task 3.

---

### Task 1: The working copy and the item revision

**Files:** Modify `src/admin/draft_db.hpp/.cpp` (draft migration version 5), `src/admin/draft_payload.hpp/.cpp`,
`src/admin/draft_worklists.cpp` (or wherever `collect_draft_references` reads copies). Test
`tests/test_draft_db.cpp`, `tests/test_draft_payload.cpp`, `tests/test_media_worklist.cpp`.

**Interfaces — Produces:**
- Table `item_revision (kind, entity_id, revision)`; `long long draft_db::item_revision(entity_kind, long
  long id)`; `void draft_db::raise_item_revision(entity_kind, long long id)` (also callable inside an open
  transaction: `raise_item_revision_locked`).
- `unsaved_copy` gains `copy_version` (int) and `base_item_revision`; `base_draft_version`,
  `has_base_revision`, `base_revision` are removed (migration version 5, guarded).
- `draft_payload::raw_fields` — `std::map<std::string, std::string>` (field id → typed text), round-tripped
  by `draft_payload` JSON, absent when empty.
- `enum class store_outcome { stored, unchanged, ended, other_tab, failed };` and
  `struct store_result { store_outcome outcome; int copy_version; };`
- `store_result draft_db::store_working(long long owner, entity_kind, long long id, const draft_payload&
  payload, const draft_payload& base, int loaded_copy_version)` — `unchanged` when equal to the stored copy;
  `ended` (copy deleted) when equal to `base`; nothing written and `unchanged` when there is no copy and the
  payload equals `base`; `other_tab` when the stored copy's version is not `loaded_copy_version`; else
  stores with `base_item_revision = item_revision(...)` when new, keeps it when replacing, and bumps
  `copy_version`.
- Draft save and draft discard raise the item revision in their own transaction.
- Image use: `collect_draft_references` counts a copy's key only when the owner may see it
  (`drafter_visible_keys` for a drafter; every key for `administer_site`).

- [ ] **Step 1: Write the failing tests** for each `store_working` outcome above; the copy version
  refusing a stale tab and a store after the copy was ended (`loaded_copy_version` of a copy no longer
  there → `other_tab` unless the payload equals base); `raw_fields` JSON round trip; draft save and discard
  raising the revision; migration 5 on a version 4 database (twice); a drafter's copy naming an image they
  may not see neither counted as a use nor blocking that image's delete.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** them and full ctest. Expected: PASS.
- [ ] **Step 5: Commit** `feat(drafts): a working copy per person and one revision per item`.

### Task 2: Every live change raises the item revision, and the one stale check

**Files:** Modify `src/admin/draft_publish_steps.cpp` (publish, unpublish), `src/admin/history_view.cpp`
(revert), `src/admin/media_repoint.cpp`, `src/admin/draft_checks.hpp/.cpp`. Test `tests/test_draft_publish.cpp`,
`tests/test_history_view.cpp`, `tests/test_media_repoint.cpp`, `tests/test_draft_checks.cpp` (or the file
that holds `page_draft_refusal`'s tests).

**Interfaces — Consumes:** Task 1. **Produces:** `std::optional<std::string>
admin::stale_copy_refusal(draft_db&, const unsaved_copy&, kind_noun)` — the exact sentence when
`copy.base_item_revision != item_revision(...)`; used by Submit and Publish in Task 3. Publishing a copy
deletes the shared draft as a draft publish does today.

- [ ] **Step 1: Write the failing tests:** publish, unpublish, a History revert and a repoint each raise
  the item's revision; a person-photo takedown does not; `stale_copy_refusal` answers the sentence after
  each of those and nothing before.
- [ ] **Step 2–4:** run (FAIL), implement (raise after each live write commits, in the draft domain),
  run with full ctest (PASS).
- [ ] **Step 5: Commit** `feat(drafts): every live change moves the item on`.

### Task 3: The editors save as you go

**Files:** Create `resources/js/working_copy.js` (debounce, the store request, pending/failed state, the
link wait). Modify `src/admin/draft_editor_frame.hpp/.cpp`, `src/admin/page_editor.cpp`,
`src/admin/draft_item_editor.hpp/.cpp`, `src/admin/event_editor.cpp` (raw fields),
`src/admin/album_draft_editor.cpp` (an album change is a store), `resources/js/form_dirty.js` (the reduced
"unstored or failed" guard for these editors), `src/widgets/site_shell` (require the script). Test
`tests/test_page_editor.cpp`, `tests/test_entity_editors.cpp`, `e2e/specs/page-drafts.spec.ts`,
`robot-drafts.spec.ts`, `sponsor-drafts.spec.ts`, `events*.spec.ts`, `a11y-states.spec.ts`.

**Interfaces — Consumes:** Tasks 1–2.

- [ ] **Step 1: Write the failing tests:** a store after typing stops and on a change; "All changes
  saved" (not a live region); a failed store reported, retried on "Try again" and on the next change;
  leaving with everything stored asks nothing, and with a store pending or failed asks the exact leave
  question; reopening restores the copy with the banner; Submit for review (renamed from Save draft)
  hands the copy over and ends it, refusing a stale copy with the sentence; Publish publishes the copy;
  Discard my changes… confirms and ends it; a second tab gets the other-tab sentence; a store after the
  sign-in ended retires the tab; an event's unreadable date kept as raw text, restored, and refusing
  Submit, Publish and Preview naming the field; without JavaScript every press stores the form first and an
  unchanged form creates no copy; type then Submit at once leaves no copy. New states in `a11y-states`.
- [ ] **Step 2–4:** run (FAIL), implement, run unit tests, full ctest and the four drafts specs (PASS).
- [ ] **Step 5: Commit** `feat(drafts): the drafted editors save as you go`.

### Task 4: Previews

**Files:** Modify `src/admin/draft_preview.cpp/.hpp`, `src/admin/admin_routes.hpp`, `src/admin/draft_worklists.cpp`,
the banner in `draft_editor_frame.cpp`. Test `tests/test_draft_preview.cpp`, `tests/test_admin_routes.cpp`,
`e2e/specs/drafts-visitor.spec.ts`, `page-drafts.spec.ts`, `a11y-states.spec.ts`, `no-sideways-scroll.spec.ts`.

- [ ] **Step 1: Write the failing tests:** `/admin/<kind>/<id>/preview` renders the viewer's own copy,
  else the draft, else live; `/admin/<kind>/<id>/preview/draft` always the shared draft (404 with none);
  `/preview/unsaved` is the 404; the drafts list and the editor's draft banner link `/preview/draft`; a
  drafter's withheld images as today in both.
- [ ] **Step 2–4:** run (FAIL), implement (retire the unsaved-preview bar and its `ntrUnsavedLeave`), run
  (PASS).
- [ ] **Step 5: Commit** `feat(drafts): preview your copy, review the draft`.

### Task 5: Retire what is left, and the docs

**Files:** `resources/js/form_dirty.js` and `src/widgets/dirty_form.hpp` (remove `keep_dirty`,
`mark_restored`, `render_dirty`, `exempt_from_leave` and the kept/restored/discard modes once no caller
remains), CLAUDE.md (the `form_dirty.js` hazard, the unsaved-copies hazard, the drafts paragraph),
`docs/future-work.md` (remove the entry), `docs/known-issues.md`. Test `tests/js/*`, the full e2e suite.

- [ ] **Step 1:** grep proves each removed helper has no caller; tests that pinned removed modes are
  removed with them, and the remaining guard's tests still pass for the other editors.
- [ ] **Step 2:** run full ctest and the full e2e suite. Expected: PASS.
- [ ] **Step 3: Commit** `refactor(drafts): retire the unsaved-copy modes, and the docs`.
