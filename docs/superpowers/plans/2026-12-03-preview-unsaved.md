# Previewing Unsaved Changes Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Preview shows unsaved typing without making a draft, by storing a private, persistent
"unsaved copy" per person per item that the preview renders and the editor restores.

**Architecture:** A new `unsaved_copy` table in the `draft` domain (its first migration) holds a
`draft_payload` plus the draft version it was based on. Each kind's draft checks become one free
function that both the editor and the preview call. The editor stores the copy on Preview and
restores it on open; a new preview mode renders the copy with its own bar (Back to editing, Save draft,
Publish…) and a leave guard.

**Tech Stack:** C++23, Wt 4.15 (Dbo/sqlite3), Catch2 (ctest), Playwright e2e.

**Spec:** `docs/superpowers/specs/2026-12-03-preview-unsaved-design.md` (over the drafts specs
`2026-12-01-content-drafts-design.md` and `2026-12-02-content-drafts-part-b-design.md`).

## Global Constraints

- Every hazard and shared utility in `CLAUDE.md` applies, especially: `db::open_domain` with the
  migration list and a `sqlite_master` guard for a new table; `admin::refresh_actor` first in every
  press; `image_source` composition for every preview (never `media_db` in a renderer);
  `withholding_images` for a drafter; `src/widgets/dirty_form.hpp` and `resources/js/form_dirty.js`
  as the only dirty/leave mechanism (no second listener, no `Wt::JSlot`); `ui::add_button`,
  `ui::page_link`, status_region report/announce; the frame's `ask` for confirmations.
- Copy (exact): "You're previewing unsaved changes.", "Back to editing", "Save draft", "Publish…",
  "You have unsaved changes from <date>. They're not in the draft yet.", "Discard them",
  "Discard what you've entered?". Dates through `src/display/date_format.hpp` / `ui::short_when`.
- The copy is private to its owner; never in History, `--export-content`, the drafts list or any
  other person's screen. No time limit; it ends only on Save draft, Publish, Discard them, or deletion
  of the item or the owner's account.
- Saving or publishing from a copy uses the copy's base draft version; a newer draft refuses as a stale
  save does today and keeps the copy and the typing.
- Without JavaScript every action works (Preview is a submit button).
- Applies to pages, robots, sponsors and events.
- Every press-only control into `a11y-states.spec.ts`; every new route into `no-sideways-scroll.spec.ts`;
  axe through `scanBothSchemes`. Build with `cmake --build build -j8`. Every new test must fail with
  its code removed. Commits end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. A copy whose base draft was saved or published by someone else since: Save draft and Publish from
   the editor or the preview are refused, typing kept, nothing newer overwritten — Tasks 3 and 4.
2. A drafter's copy names an image they may not see (typed key): the preview withholds it, and Save
   draft from the preview refuses it exactly as the editor would — Tasks 2 and 4.
3. The item is deleted, or the owner's account is deleted, while a copy exists: the copy is gone and
   no longer pins a tray photo — Task 1.
4. Reload, a second tab, and a server restart on the preview of a copy: it still renders the copy (the
   address names the item, the session names the owner) — Task 4.
5. Two people each with their own copy of the same item: each sees only theirs — Tasks 1 and 4.

---

### Task 1: The unsaved copy store

**Files:**
- Modify: `src/admin/draft_db.{hpp,cpp}` (map a second class in the `draft` domain; migration list)
- Modify: item/page delete paths (`draft_item_editor<Entry>::remove_item`, `page_editor.cpp`'s
  `remove_page`) and account deletion (`src/admin/account_manage.cpp`'s confirmed delete, or
  `auth::user_db::remove_user`'s caller) to discard copies
- Modify: the key-use readers (`draft_db::keys_in_use`, `tray_keys_in_use`, and
  `collect_draft_references` in `draft_worklists.cpp`) so a copy counts like a draft
- Test: `tests/test_draft_db.cpp`, `tests/test_media_worklist.cpp`

**Interfaces:**
- Produces (namespace `admin`):
  - `struct unsaved_copy { long long owner; entity_kind kind; long long entity_id; draft_payload payload; std::optional<int> base_version; Wt::WDateTime saved_at; };`
  - on `draft_db`: `std::optional<unsaved_copy> find_unsaved(long long owner, entity_kind, long long id);`
    `bool put_unsaved(long long owner, entity_kind, long long id, const draft_payload&, std::optional<int> base_version);` (upsert)
    `void discard_unsaved(long long owner, entity_kind, long long id);`
    `void discard_unsaved_for_item(entity_kind, long long id);`
    `void discard_unsaved_for_owner(long long owner);`
    `std::vector<unsaved_copy> all_unsaved();`
  - `std::set<std::string> image_keys_of(const unsaved_copy&)` beside `image_keys_of(const draft_entry&)`, sharing its rule.
- Migration: `draft` domain version 2, "Unsaved copies", creates table `unsaved_copy` (unique on
  owner + entity_kind + entity_id) guarded on `sqlite_master`; a fresh database gets it from
  `createTables()`.

- [ ] **Step 1: Failing tests:** `put_unsaved then find_unsaved returns the payload and base`;
  `put_unsaved twice keeps one row (upsert)`; `two owners keep separate copies`;
  `discard_unsaved_for_item and _for_owner remove only theirs`; `a draft domain at version 1 migrates
  to 2 and keeps its drafts`; `keys_in_use counts a tray photo placed only in a copy`;
  `the worklists count an image used only in a copy` (labelled as the owner's unsaved changes to that
  item, not as a draft).
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS); `ctest -R "draft|worklist|tray"`.
- [ ] **Step 5: Commit** `feat(drafts): a private, lasting unsaved copy per person per item`.

### Task 2: One draft check per kind

**Files:** `src/admin/page_editor.cpp`, `robot_editor.cpp`, `sponsor_editor.cpp`, `event_editor.cpp`,
`draft_item_editor.{hpp,cpp}`, `placed_image_field.{hpp,cpp}`; tests in `tests/test_entity_editors.cpp`,
`tests/test_page_editor.cpp` (or wherever each editor's checks are tested).

**Interfaces:**
- Produces, one per kind (namespace `admin`):
  `std::string page_draft_refusal(const render_context&, const page_snapshot&, const std::vector<placement>&, const page_draft_base&)`
  and `template<class Entry> std::string item_draft_refusal(const render_context&, const Entry&, const std::vector<placement>&, const item_draft_base<Entry>&)`
  (via `item_traits<Entry>`), returning "" or the exact sentence Save draft gives today (without the
  "The draft was not saved: " lead, which callers add). The `*_base` carries what the checks compare
  against (the live row and the draft's kept keys for the drafter rule).
- The editors' `valid(...)` call it and only add field-error marking around it; behaviour, sentences
  and ids unchanged.

- [ ] **Step 1:** run the editor unit tests and `page-drafts`, `robot-drafts`, `sponsor-drafts`,
  `event-drafts` specs — record counts (regression net).
- [ ] **Step 2: Failing tests:** for each kind, the free function refuses the same inputs the editor
  refuses (empty name/title, bad slug, drafter key not visible, tray photo without alt text) with the
  same words.
- [ ] **Step 3–4:** implement, run the new tests and the Step 1 net — PASS, same counts.
- [ ] **Step 5: Commit** `refactor(drafts): one draft check per kind, shared by editor and preview`.

### Task 3: The editor stores and restores the copy

**Files:** `src/admin/draft_editor_frame.{hpp,cpp}` (the bar's Preview), `draft_item_editor.{hpp,cpp}`,
`page_editor.cpp`; tests `tests/test_entity_editors.cpp`, `tests/test_draft_editor_frame.cpp`, e2e in
the four `*-drafts.spec.ts`.

**Interfaces:**
- Consumes: Task 1 store; Task 2 checks are NOT required to store a copy (a copy may hold anything typed).
- Produces: `std::string unsaved_preview_path(entity_kind, long long id /* or page slug */)` —
  the preview-of-copy address Task 4 serves: `/admin/<kind>/<id>/preview/unsaved`
  (`/admin/pages/<slug>/preview/unsaved` for pages).
- Behaviour:
  - Preview, with JavaScript: when the form is dirty, the press stores `put_unsaved(owner, kind, id,
    payload_of(form_state(), form_placements()), base = draft version or nullopt)` and navigates to
    `unsaved_preview_path`; when clean, it is today's link to the draft preview. Implement as a
    button whose dirty/clean behaviour follows `form_dirty.js` (`ui::follow_dirty_label` for the label
    if useful) and whose press asks the server whether anything differs (`form_differs`) — the server
    decides, not the browser.
  - Preview without JavaScript: a submit button; the server stores the copy when the posted form differs,
    else goes to the draft preview.
  - The Preview press is exempt from the leave question (it is not leaving the work).
  - On open, if `find_unsaved(owner, kind, id)` exists: fields load from the copy, the form starts dirty
    (`ui::mark_changed`), and a note under the banner reads "You have unsaved changes from <date>. They're
    not in the draft yet." with Save draft (the bar's), Preview, and "Discard them" (destructive, through
    the frame's `ask`: "Discard your unsaved changes? The draft is not affected.").
  - Save draft and Publish from the editor use the copy's base version when a copy was loaded; success
    discards the copy; a stale refusal keeps it.
  - Discard draft (the shared draft) does not touch any copy; Discard them does not touch the draft.

- [ ] **Step 1: Failing tests:** unit: `Preview with typed changes stores a copy and does not write the
  draft`; `opening the editor with a copy loads it and shows the note`; `Discard them removes the copy
  only`; `Save draft from a loaded copy whose base is stale is refused and keeps the copy`; `Save draft
  discards the copy`. e2e (robot and page at least): type, Preview → no "Discard what you've
  entered?" question; the drafts list does not gain the item; Back → typing still there and dirty.
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS) + the four `*-drafts.spec.ts`.
- [ ] **Step 5: Commit** `feat(drafts): Preview keeps unsaved typing as a private copy`.

### Task 4: The preview of a copy

**Files:** `src/admin/draft_preview.{hpp,cpp}`, `src/admin/admin_shell.cpp` (routes),
`src/admin/admin_routes.hpp` (`may_open`: drafters reach `/preview/unsaved` of what they may draft),
`resources/js/form_dirty.js` (an exempt link marker, e.g. `data-dirty-exempt`), new e2e
`e2e/specs/preview-unsaved.spec.ts`, `a11y-states.spec.ts`, `no-sideways-scroll.spec.ts`.

**Interfaces:**
- Consumes: Task 1 store, Task 2 checks, Task 3 `unsaved_preview_path`, the publish functions
  (`publish_page_draft`, `publish_*_draft`) and `describe_*` for the confirmation.
- Produces: `make_unsaved_preview(entity_kind, id-or-slug, const render_context&)`; when the viewer has
  no copy for the item, it shows the ordinary draft preview with a note "There are no unsaved changes to
  preview." (never a 404 for an item they may open).
- Behaviour:
  - Renders the public renderer over `draft_images` from the copy's payload (`withholding_images` for a
    drafter), as the draft preview does.
  - A bar at the top: "You're previewing unsaved changes." with Back to editing (a page link to the
    editor, marked exempt), Save draft, and Publish… (publisher only).
  - Save draft: re-check sign-in and `draft_write_refusal`; run the kind's Task 2 check on the copy;
    refusal → report "The draft was not saved: <sentence>" and keep the copy; else `drafts.save(...,
    expected = copy.base_version)`; stale → report today's stale sentence and keep the copy; success →
    discard the copy, announce, and redraw as the draft preview ("Saved as the draft.").
  - Publish…: the same as Save draft first, then the kind's publish confirmation (the frame's details)
    and publish; outcomes as the editor reports them.
  - The page carries a dirty form marker so `form_dirty.js` asks "Discard what you've entered?" for any
    way off except Back to editing and the browser's Back; confirming the question discards the copy
    (the server is told through the existing delegated mechanism — a `JSignal` defined like
    `window.ntrBoardDrop`, never a JSlot).

- [ ] **Step 1: Failing tests:** unit: `preview of a copy renders the copy, not the draft`; `a drafter's
  copy with a key they may not see is withheld`; `Save draft from the preview refuses what the editor
  refuses`; `Save draft from a stale copy is refused and keeps the copy`; `another person's copy is never
  shown`; `no copy → the draft preview with the note`. e2e `preview-unsaved.spec.ts`: type → Preview →
  bar shown, the typed text on the page; reload → still the copy; a header link asks first, and
  confirming leaves and the copy is gone (editor opens clean); Back to editing → typing restored;
  Save draft from the preview → bar says saved, drafts list gains it; coach Publish… from the
  preview → visitor sees it; without JavaScript the Preview button and the preview's Save draft work.
  a11y states: the preview bar, its Publish confirmation, the editor's unsaved-copy note and its Discard
  them confirmation.
- [ ] **Step 2–4:** run (FAIL), implement, run (PASS) + `page-drafts`, `drafts-visitor`, `a11y-states`
  (draft and preview states), `no-sideways-scroll`.
- [ ] **Step 5: Commit** `feat(drafts): preview unsaved changes, and save or publish them from there`.

### Task 5: Docs and the full gate

**Files:** `CLAUDE.md` (a paragraph on unsaved copies: store, privacy, lifetime, preview path, the
draft domain's first migration in the migrations paragraph, the shared draft checks in Shared
utilities), `docs/known-issues.md` (a copy pins its tray photos until its owner ends it; copies are
never shown to others, so a coach cannot clear a student's copy except by deleting the item or account),
`README.md` if it lists editor behaviour.

- [ ] **Step 1:** write the docs.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -j8` and `cd e2e && npm test`
  (all projects) — 100% and exit 0; name any flaky test.
- [ ] **Step 3: Commit** `docs: previewing unsaved changes`.
