# Toasts, the strip's last photo, Export for Admins, documents and pages by drag — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Confirmations become toasts; the strip's last photo centers; Export is Admin-only; documents and pages reorder by drag and compact icon buttons; All / None replace Everyone; a draft's Edit anchor follows the viewer's copy.

**Architecture:** One toast area built by `site_shell` on every page (`src/widgets/toast.{hpp,cpp}`, `resources/js/toast.js`), fed by `status_region::announce`. Drags are configurations of `resources/js/drag_gesture.js`, which gains multi-list drops and an opt-in keyboard lift. Page order leaves the drafts payload and becomes a live list operation.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest, SCSS roles + contrast pairs, browser JS (node tests in `tests/js/`), Playwright e2e.

**Spec:** `docs/superpowers/specs/2026-12-13-toasts-drag-batch-design.md`

## Global Constraints

- Confirmation of an action taken → toast; anything the reader may consult (refusal, field error, summary, instructions) stays in place (`report`, `alert`, field errors unchanged).
- At most three toasts; a fourth removes the oldest at once; with more than one shown, older ones on a ~2 s timer; a single toast ~5 s; same text again restarts that toast; newest at the bottom.
- Toast: plain text + X icon button named "Dismiss notification", tooltip "Dismiss"; never takes focus; timer pauses on hover / focus inside; Escape inside dismisses it; X returns focus to where it was, else the page `h1` (`ui::focus_heading_in_place`), never `<body>`; no fade under reduced motion.
- One persistent polite live region (`role="status"`) in `#toasts`, built on the full render; toast elements are `aria-hidden` copies; the repeat-mark rule of `status_region` kept.
- Without JavaScript: toast drawn with the page, stays until the next navigation; X is a button whose post clears it.
- Test hooks: `#toasts`, `.toast`, `.toast-text`, `.toast-dismiss`.
- Export section only for `auth::role::admin`, re-checked at the press.
- Documents: grip `icon::grip_vertical` named "Move <title>" (scripts only); Move up / Move down icon buttons `icon::chevron_up` / `chevron_down` named "Move <title> up" / "Move <title> down", tooltips "Move up" / "Move down", stacked at the row's right; a document crosses headings at an end; disabled only at the very top / bottom. Stale drop: "This list changed since it was shown. Nothing was moved."
- All / None: a joined pair, equal widths, one shared border, `role="group"` labelled "Select roles", scripts only (`ui::scripted_slot`, no sentence); the Everyone switch and its script logic go.
- Pages list: line "Pages on the site appear in the main navigation in this order."; no Navigation order column; a row not in the nav says "Not in the menu" in State; a move renumbers `nav_order` 1…N live, one transaction, History "Reordered the pages", no item-revision raise; nav rebuilt at once.
- A drafter (draft_content, not administer_site) moves only Not-on-site pages; refusal for a page now live: "That page is on the site now; only a coach can move it."; the page's Publish confirmation says "It will appear in the menu after <previous menu label>" or "It will appear first in the menu".
- `nav_order` leaves the page editor, the working copy / draft payload and its base; Publish never writes it; a History revert keeps the current `nav_order`; `--export-content` and the seed loader keep it.
- Build `cmake --build build -j8` (never bare `-j`); never two builds/ctest at once; e2e one spec file at a time; admin.spec `-g` includes "provisions a coach and a mentor", a11y-states `-g` includes "provisions a coach, a task". **Never wait with `pgrep -f` loops** (they match themselves and never end): run in the foreground or wait on a PID you started. Leave no process running. clang-format 21 on changed C++. No `JSlot`; no bare `WCheckBox`; buttons through `ui::add_button` / icon helpers; colours via roles with pairs in both palettes; new post-action controls get `a11y-states` entries.

## Review Focus

1. A toast raised while a modal popup is open (Manage, the person popup, the quick look) is visible above it and its X works — Task 1 e2e "a toast shows above an open popup".
2. A screen that announced and then moved the focus (e.g. after Add) still ends with the focus where it did; the toast never steals it — Task 2 e2e on the people Add flow.
3. Dragging the last document of a heading to an empty heading, and a heading emptied by the move — Task 5 unit + e2e "a document dropped into an empty heading".
4. A drafter's forged move of a live page, and a page published by a coach between the drafter's render and their drop — Task 7 unit tests.
5. Three toasts at 390px wide cause no sideways scroll and do not cover the bottom bar's buttons permanently (they can be dismissed) — Task 1 `no-sideways-scroll` addition.

---

### Task 1: The toast area

**Files:**
- Create: `src/widgets/toast.hpp`, `src/widgets/toast.cpp`, `resources/js/toast.js`, `resources/scss/_toast.scss`, `tests/test_toast.cpp`, `tests/js/test_toast.mjs`
- Modify: `src/widgets/site_shell.cpp` (build the area beside `#leave-dialog`; require `toast.js`), `resources/scss/main.scss` (or the index importing partials), `resources/scss/_variables.scss` + `_contrast.scss` + `tests/js/test_contrast.mjs` (roles `toast-surface`, `toast-text`, `toast-border` and their pairs), `tests/CMakeLists.txt`, `e2e/specs/no-sideways-scroll.spec.ts`, `e2e/specs/a11y-states.spec.ts`, new `e2e/toasts.ts`

**Interfaces:**
- Produces: `void ui::toast(std::string_view message);` (finds the current app's toast area; a no-op when none, e.g. a unit test without `site_shell`); `class ui::toast_area : public Wt::WContainerWidget` with `void show_message(std::string_view)` and `void clear()`; `window.ntrToast = { show(text), limitAndTimers(list, now) /* pure */ }`; e2e helper `expectToast(page, text)` and `dismissToasts(page)` in `e2e/toasts.ts`.

- [ ] **Step 1: Failing tests.** `test_toast.cpp`: after `ui::toast("Saved.")` with Ajax the live region in `#toasts` holds "Saved." and a `.toast` with `.toast-text` "Saved." and a `.toast-dismiss` button named "Dismiss notification" exists; the same text twice still changes the live region (repeat mark); without Ajax, pressing `.toast-dismiss` removes the toast. `test_toast.mjs` (pure `limitAndTimers`): 4 toasts → oldest removed; 2 shown → older gets ~2000 ms, newest ~5000 ms; same text → restart, not added.
- [ ] **Step 2: Run** `ctest --test-dir build -R "toast"` — Expected: FAIL (missing).
- [ ] **Step 3: Implement.** The area is a `popover="manual"` container at bottom center shown with `showPopover()` by the script whenever it holds a toast (top layer, above a modal `<dialog>`); the live region is a sibling outside it, built on the full render. The server adds the toast element; `toast.js` runs the timers, pause, Escape and focus return, delegating from the document (`data-toast` hooks). Reduced motion: no transition.
- [ ] **Step 4: e2e** in a new `e2e/specs/toasts.spec.ts`: a toast appears and fades; hover pauses it; X dismisses and focus returns; three max; "a toast shows above an open popup" (open Manage, cause a confirmation inside it, the toast is visible and its X clickable); without JavaScript the toast stays and its X clears it. `no-sideways-scroll.spec.ts`: three toasts at 390 cause no sideways scroll. `a11y-states`: "three toasts shown" (`present: ['#toasts .toast:nth-child(3)']`), both palettes.
- [ ] **Step 5: Run** ctest set, `toasts.spec.ts`, `no-sideways-scroll.spec.ts`, the a11y-states entry — Expected: PASS.
- [ ] **Step 6: Commit** `feat(widgets): a toast area on every page`

### Task 2: Confirmations become toasts

**Files:**
- Modify: `src/widgets/status_region.hpp` (`announce` → `ui::toast`), `src/admin/notice_carrier.hpp` consumers (the landed notice becomes a toast), `resources/js/copy_link.js` + its server side ("Copied." → toast; the failure sentence stays in `#claim-link-copy-status`), every e2e spec asserting a confirmation in a screen's live region (use `expectToast`)
- Test: `tests/test_status_region.cpp` (or the nearest), `tests/test_members_section.cpp`, e2e specs touched

**Interfaces:**
- Consumes: `ui::toast` (Task 1).
- Produces: `status_region::announce(message)` no longer writes visible text in the screen; `status_region::attach`'s `with_live_region` stays for compatibility but the region is not drawn visibly (list in the commit message any screen that still needs an in-place region, expected none).

- [ ] **Step 1: Failing tests.** My account's task notification switch change: no text appears inside the Task board notifications card, and `ui::toast` received "Saved."; a `report()` after an announce still shows the summary in place and focuses it.
- [ ] **Step 2: Run** the unit tests — Expected: FAIL.
- [ ] **Step 3: Implement** the routing; drop a toast raised in the same event as `navigate_now` / a retired screen (only `notice_carrier` notices carry over, shown as a toast on landing). Update e2e assertions to `expectToast`.
- [ ] **Step 4: e2e:** people "Add coach" still ends with focus on the new row's Publish / switch, and the "Added …" message is a toast; My account's switch flip shows a toast and the switch does not move (its bounding box unchanged before and after).
- [ ] **Step 5: Run** full `ctest`, then every e2e spec file whose assertions changed, one at a time — Expected: PASS.
- [ ] **Step 6: Commit** `feat: confirmations are toasts`

### Task 3: The strip's last photo, and no first-photo jump

**Files:** Modify `resources/scss/_sections.scss` (~350-365), `resources/js/gallery_strip.js`, `src/widgets/gallery.cpp` (a server-drawn `data-strip` on the track), `e2e/specs/public.spec.ts`, `tests/js/test_gallery_strip.mjs`

- [ ] **Step 1: Failing e2e:** on `/e2e-galleries`' strip, after pressing Next to the end, the last photo is `.is-current`, its centre within 2px of the track's, Next `aria-disabled="true"`; on load (before any interaction) the first photo's box does not move between the first frame and 500 ms later.
- [ ] **Step 2: Run** `public.spec.ts` — Expected: FAIL.
- [ ] **Step 3: Implement:** replace the trailing `margin-inline-end` with something that extends the scrollable area (end padding on the list or a trailing spacer); key the centred layout on the server's attribute under `html[data-scripted]` so the script's first run changes nothing visible; the script keeps deciding overflow and `.is-current`.
- [ ] **Step 4: Run** `public.spec.ts`, `no-sideways-scroll.spec.ts`, `ctest -R js_gallery_strip` — Expected: PASS.
- [ ] **Step 5: Commit** `fix(gallery): the strip's last photo centers; the first does not jump`

### Task 4: Export for Admins

**Files:** Modify `src/admin/dashboard_view.cpp` (`add_export_section` callers ~480, ~559, and the export press), `tests/test_dashboard_view.cpp`, `e2e/specs/admin.spec.ts` (export tests sign in as the bootstrap admin)

- [ ] **Step 1: Failing tests:** a coach's overview has no `#dashboard-export`; an admin's has it; a forged export press from a coach session writes nothing.
- [ ] **Step 2: Run** — Expected: FAIL. **Step 3: Implement** (role read fresh at the press). **Step 4: Run** the unit test and admin.spec's export tests — Expected: PASS.
- [ ] **Step 5: Commit** `feat(admin): Export the site's text is for Admins`

### Task 5: Multi-list drag and keyboard lift; documents by drag

**Files:**
- Modify: `resources/js/drag_gesture.js` (multi-list slots; opt-in keyboard lift), `src/widgets/icons.hpp` (+ `grip_vertical`, `chevron_up`, `chevron_down`, Lucide 0.460.0 verbatim), `src/admin/documents_admin.cpp`, `src/documents/document_db.{hpp,cpp}` (move a document to (heading, index)), `resources/scss/_admin.scss`
- Create: `resources/js/documents_drag.js`
- Test: `tests/js/test_drag_gesture.mjs`, `tests/test_icons.cpp`, `tests/test_documents_admin.cpp`, `tests/test_document_db.cpp`, e2e `documents-admin.spec.ts`, `a11y-states.spec.ts`

**Interfaces:**
- Produces: `ntrDragGesture` option `lists: Element[]` (slots across lists; a drop reports `{list, index}`) and `keyboard: true` (Space / Enter lift on the handle, Up / Down move the bar across lists, Enter drop, Escape cancel, a polite announcement); `document_db::move_document(long long id, long long heading_id, int index) -> write_outcome`; `window.ntrDocumentsDrop(docId, headingId, index, build)` → a `JSignal` (constructor and `enableAjax()`); `documents_admin` build stamp over every heading's ids in order.

- [ ] **Step 1: Failing tests:** `test_drag_gesture.mjs` multi-list slot selection and keyboard moves across a list boundary (the three existing configurations' self-tests unchanged); `test_document_db`: move within a heading, to another heading, into an empty heading, renumbering both; `test_documents_admin`: the grip (scripts), stacked icon buttons with the exact names, Move up on a heading's first document moves it to the end of the heading above, disabled only at the very top / bottom, a stale build refused with the exact sentence, a press re-checking `administer_site`.
- [ ] **Step 2: Run** — Expected: FAIL.
- [ ] **Step 3: Implement**; an empty heading shows a drop zone while a drag is under way; the album, people and section drags keep their behaviour.
- [ ] **Step 4: e2e** `documents-admin.spec.ts`: drag within a heading, to another heading, "a document dropped into an empty heading", keyboard move; Move up across a heading; without JavaScript the buttons still post. `a11y-states`: "documents drag bar shown".
- [ ] **Step 5: Run** ctest set, `documents-admin.spec.ts`, and the album / people / section drag specs (`admin.spec.ts -g "drag"`, `page-drafts.spec.ts`) — Expected: PASS.
- [ ] **Step 6: Commit** `feat(documents): drag documents between headings; compact move buttons`

### Task 6: All and None

**Files:** Modify `src/widgets/button.{hpp,cpp}` (the joined pair), `resources/scss/_buttons.scss`, `tests/js/test_button_system.mjs` (the pair's class names allowed only in button.cpp / _buttons.scss), `src/admin/documents_admin.cpp` (`document_form`), `resources/js/document_form.js` (Everyone removed; All / None tick in the browser and mark the popup dirty); tests `tests/test_button.cpp` (or nearest), `tests/test_documents_admin.cpp`, e2e `documents-admin.spec.ts`

**Interfaces:** Produces `std::pair<Wt::WPushButton*, Wt::WPushButton*> ui::add_button_pair(Wt::WContainerWidget* parent, std::string_view group_label, std::string_view first, std::string_view second, std::string_view id_prefix)` → ids `<prefix>-first` / `-second` in a `role="group"` container named by `group_label`; for documents, prefix `documents-roles`, labels "All" / "None", group "Select roles".

- [ ] **Step 1: Failing tests:** the pair renders as one group with two equal buttons; no `#documents-role-everyone`; without Ajax no pair and no sentence; e2e: All ticks five, None unticks five, closing after None asks "Discard what you've entered?" when the boxes had been ticked; the two buttons' widths equal and they touch (the right edge of All equals the left edge of None, ±1px).
- [ ] **Step 2: Run** — FAIL. **Step 3: Implement.** **Step 4: Run** unit, `button_system`, `contrast`, `documents-admin.spec.ts` — PASS.
- [ ] **Step 5: Commit** `feat(documents): All and None in place of Everyone`

### Task 7: Pages by drag, order out of drafts

**Files:**
- Modify: `src/admin/page_editor.cpp` (list ~300-340; the editor's Navigation order field and its serialisation ~577, ~924, ~1015, ~1134), `src/admin/draft_checks.*` / `page_draft_base` (no `nav_order`), `src/admin/draft_publish.cpp` (page publish leaves `nav_order`; the confirmation's "It will appear …" line), `src/admin/entity_snapshot.cpp` / History revert path (keep current `nav_order`), `src/content/content_db.{hpp,cpp}` (`reorder_pages(std::vector<long long> ids_in_order) -> bool`), `resources/js/drag_gesture.js` configuration in a new `resources/js/pages_drag.js`
- Test: `tests/test_page_editor.cpp`, `tests/test_draft_publish.cpp`, `tests/test_content_db.cpp`, `tests/test_history*.cpp` (nearest revert test), e2e `page-drafts.spec.ts`, `admin.spec.ts`, `drafts-visitor.spec.ts`, `a11y-states.spec.ts`

**Interfaces:** Consumes Task 5's `lists` / `keyboard` options and icons. Produces `window.ntrPagesDrop(pageId, index, build)` → `JSignal`; `content_db::reorder_pages`.

- [ ] **Step 1: Failing tests:** the list shows the line, no "Navigation order" header, "Not in the menu" for a Not-on-site page; a coach's move renumbers 1…N in one transaction with History "Reordered the pages" and no `item_revision` change; a drafter sees handles / buttons only on Not-on-site rows; a drafter's forged move of a live page is refused with the exact sentence; a page published between the drafter's render and drop is refused; the editor has no Navigation order field; a working copy stored before and after a reorder is equal to its base (no "changed since"); an old payload holding `nav_order` is read and the value ignored; Publish leaves `nav_order` untouched; the publish confirmation says "It will appear in the menu after <label>" / "It will appear first in the menu"; a History revert keeps the current `nav_order`; a drafter still cannot delete a page and can still create one.
- [ ] **Step 2: Run** — FAIL. **Step 3: Implement.**
- [ ] **Step 4: e2e:** coach drags a page and the main nav order follows; keyboard move; a drafter moves their Not-on-site page, a live page has no handle; the coach's Publish question names the position; without JavaScript Move buttons post. `a11y-states`: "pages drag bar shown".
- [ ] **Step 5: Run** ctest, then `page-drafts.spec.ts`, `admin.spec.ts` (pages tests), `drafts-visitor.spec.ts`, `preview-copy.spec.ts`, a11y-states entry — PASS.
- [ ] **Step 6: Commit** `feat(pages): the Pages list sets the menu order`

### Task 8: The Edit anchor follows the viewer's copy, and tidy

**Files:** Modify `src/admin/needs_input.{hpp,cpp}` (`needs_input_anchor_in_draft` gains the viewer's copy), `src/admin/worklist_pages.cpp`; tests `tests/test_needs_input.cpp` (also drop the unused `frc` / `drafts` `(void)` lines), `tests/test_dashboard_view.cpp`

**Interfaces:** `std::string needs_input_anchor_for(const draft_entry& draft, const std::optional<unsaved_copy>& viewer_copy);` (copy first, else draft; falls back to `page-details`, else "").

- [ ] **Step 1: Failing test:** a draft with new section `new-1` marked, the viewer's copy numbering it `new-2` → the anchor is `section-new-2`; no copy → `section-new-1`; a copy with no marked section → `page-details` or "".
- [ ] **Step 2: Run** — FAIL. **Step 3: Implement** (counts and rows unchanged; a one-line comment on the unparseable-payload empty return). **Step 4: Run** unit tests and full `ctest` — PASS.
- [ ] **Step 5: Commit** `fix(admin): a draft's Edit link lands where the viewer's editor draws it`
