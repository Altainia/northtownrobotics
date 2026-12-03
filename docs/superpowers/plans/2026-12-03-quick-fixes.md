# Quick fixes Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Seven small admin and task-board fixes from the partner's 2026-12-03 list (group 1).

**Architecture:** Each fix is local to one screen: layout changes in Wt widgets and SCSS, two
outside-press closes (one server-tracked through `ui::outside_press`, one client-only in `nav.js`),
and the Photos tab's upload reset plus a multi-file in-browser preview in `upload_preview.js`.

**Tech Stack:** C++23, Wt 4.15, SCSS, vanilla JS, Catch2 (ctest), Playwright e2e.

**Spec:** `docs/superpowers/specs/2026-12-03-quick-fixes-design.md`

## Global Constraints

- Build with `cmake --build build -j8` (never bare `-j`); JS/SCSS changes also need `--target copy_resources`.
- After restoring a mutated file, `touch` it before rebuilding (CLAUDE.md "Testing traps").
- Every new test must fail when the code it covers is removed; confirm before trusting it.
- Buttons only through `ui::add_button` / family helpers (`src/widgets/button.hpp`); `tests/js/test_button_system.mjs` must stay green; no class added to a family control.
- Colours only through `v.role(...)`; no raw colour outside `_variables.scss` / `_contrast.scss`.
- Text through `src/widgets/ui_text.hpp` helpers; own-site links through `ui::page_link`.
- No `Wt::JSlot` for client-only behaviour.
- UI copy in American spelling.
- A new visible state gets an entry in `e2e/specs/a11y-states.spec.ts`; scans run in both palettes.
- A new signed-in layout must pass `e2e/specs/no-sideways-scroll.spec.ts` at 390 and 1280.

## Review Focus

1. Pressing the task page's "⋯" button while its menu is open closes it (not close-then-reopen); pressing a menu item still performs it.
2. Choosing files, then choosing again (or cancelling to an empty selection), replaces or clears the previews and revokes the old object URLs.
3. A chosen file the browser cannot draw (a corrupt image) shows its name and the fallback sentence, not a broken image.
4. The bell's "View all notifications" link is present when the panel says "You have no unread notifications."
5. At 390px the header card's Sign out wraps to its own line without sideways scroll.

---

### Task 1: Manage popup layout

**Files:**
- Modify: `src/admin/account_manage.cpp` (`add_permissions_heading` ~:35-45, the links row ~:600-700)
- Modify: `resources/scss/_admin.scss` (`.account-manage-permissions` ~:475, `.account-manage-links` ~:498)
- Test: `tests/test_account_manage.cpp`

**Interfaces:**
- Produces: in `.account-manage-links`, each control in its own child `div.account-manage-link-row`.

- [ ] **Step 1: Write the failing tests** in `tests/test_account_manage.cpp`:
  - `TEST_CASE("Manage puts the attendance record link and the claim link on separate rows")`: build Manage for a student (with a `view_attendance` viewer) and find `.attendance-record-link` and `new-claim-link-<id>`; assert their nearest `account-manage-link-row` ancestors are different widgets.
  - `TEST_CASE("Manage's Permissions heading carries the divider class")`: assert the `h3` "Permissions" has class `account-manage-permissions` and is a direct child of `.account-manage-controls` (unchanged) — the divider is SCSS; pin it in Step 3 by the SCSS rule below.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R account_manage` — expect the first to FAIL.
- [ ] **Step 3: Implement.** Wrap each links-row control (record link; claim control in any of its forms: button, page-mode anchor, or the own-account note) in `div.account-manage-link-row`. Change `.account-manage-links` to a column (`flex-direction: column; align-items: flex-start`). Give `.account-manage-permissions` `border-top: 1px solid v.role(divider)` and the same `padding-top` as `.account-manage-links`.
- [ ] **Step 4: Run** the ctest filter again and `cd e2e && npx playwright test accounts.spec.ts` — PASS.
- [ ] **Step 5: Commit** `fix(accounts): divider above Permissions; record and claim links on their own rows`.

### Task 2: Notifications — no "Saved.", and "View all notifications" in the bell

**Files:**
- Modify: `src/tasks/notifications_view.cpp` (`save_show_read` ~:504-518)
- Modify: `src/tasks/notification_badge.cpp` (panel build ~:340-395)
- Test: `tests/test_notifications_view.cpp`, `tests/test_notification_badge.cpp`, `e2e/specs/notifications.spec.ts`

**Interfaces:**
- Consumes: `tasks::notifications_root` (`tasks_routes.hpp:131`).
- Produces: anchor id `notifications-view-all`, text "View all notifications".

- [ ] **Step 1: Write the failing tests.**
  - `test_notifications_view.cpp`: `TEST_CASE("Toggling Show read notifications announces nothing")` — toggle the checkbox, assert the status region's text is empty and hidden; and `TEST_CASE("A failed show-read save is still reported")` (make the db write fail as existing tests do, or if none, assert `report` path by a closed db) — expect the report text non-empty.
  - `test_notification_badge.cpp`: `TEST_CASE("The bell panel links to all notifications")` — open the panel with zero rows; assert `#notifications-view-all` exists, text "View all notifications", href equals `ui::bookmark_url(std::string{tasks::notifications_root})`. Same assertion with one unread row.
- [ ] **Step 2: Run** `ctest --test-dir build -R 'notifications_view|notification_badge'` — FAIL.
- [ ] **Step 3: Implement.** Remove the `m_status.announce("Saved.")` call (keep the report on failure). Add the link as the panel's last child through `ui::page_link`, closing the panel on activation the same way a row link does.
- [ ] **Step 4: Run** ctest filter and `npx playwright test notifications.spec.ts` — PASS; update any e2e assertion that expected "Saved.".
- [ ] **Step 5: Commit** `fix(notifications): no Saved notice on Show read; bell links to all notifications`.

### Task 3: My account's Sign out apart; task attachment file before Alt text

**Files:**
- Modify: `src/widgets/members_section.cpp` (`build_header_card` ~:695-770), `resources/scss/_members.scss` (~:76-80)
- Modify: `src/tasks/comment_thread.cpp` (~:634-652)
- Test: `tests/test_members_section.cpp`, `tests/test_comment_thread.cpp`, `e2e/specs/members.spec.ts`

**Interfaces:**
- Produces: Sign out inside its own `div.account-sign-out-group`, a sibling of `.account-actions` within `.account-header`.

- [ ] **Step 1: Write the failing tests.**
  - `test_members_section.cpp`: `TEST_CASE("Sign out is not in the same group as Site admin")` — admin session; assert `.account-sign-out`'s parent has class `account-sign-out-group` and `.account-site-admin`'s parent is `.account-actions`.
  - `test_comment_thread.cpp`: `TEST_CASE("The attach form puts the file before Alt text")` — in the "Attach a file" fieldset, the `WFileUpload`'s label precedes the Alt text field in child order.
  - `members.spec.ts`: at 1280 wide, Sign out's left edge minus Site admin's right edge ≥ 96px; at 390 wide, Sign out's top ≥ Site admin's bottom, and the page does not scroll sideways.
- [ ] **Step 2: Run** the ctest filters — FAIL.
- [ ] **Step 3: Implement.** Move Sign out into `div.account-sign-out-group` with `margin-inline-start: auto`; let `.account-header` wrap so the group takes its own line below 48rem (`flex-basis: 100%` there). Reorder the attach fieldset so the file's label comes first.
- [ ] **Step 4: Run** ctest filters, `npx playwright test members.spec.ts tasks.spec.ts no-sideways-scroll.spec.ts` — PASS.
- [ ] **Step 5: Commit** `fix(account): Sign out apart from Site admin; attachment file before Alt text`.

### Task 4: Menus close on an outside press

**Files:**
- Modify: `src/tasks/task_header.cpp` (`toggle_more` ~:310, `close_more` ~:319, the menu ~:145-182), the `task_editor` header that declares its members
- Modify: `resources/js/nav.js`
- Test: `e2e/specs/tasks.spec.ts`, new `e2e/specs/nav-menu.spec.ts`

**Interfaces:**
- Consumes: `ui::outside_press(owner, signal_name, window_key)`, `arm(inside)`, `disarm()`, `pressed()` (`src/widgets/outside_press.hpp`).
- Produces: `task_editor::m_more_outside` with `window_key` `"ntTaskMoreOutside"`.

- [ ] **Step 1: Write the failing e2e tests.**
  - `tasks.spec.ts`: "the task page's More menu closes on a press outside" — open a task page (both after `page.goto` and inside the quick look), press `#task-more`, expect `#task-more-menu` visible, click the page heading area, expect it hidden and `#task-more` `aria-expanded="false"`. Second test: open, press `#task-more` again → hidden and stays hidden after 300ms. Third: open, press "Archive this task…" → the archive popup opens.
  - `nav-menu.spec.ts`: at 390 wide on `/`, press `#nav-toggle`, expect `#site-nav[data-open="true"]`; click the main content; expect `data-open="false"` and the toggle `aria-expanded="false"`; pressing a nav link inside still navigates.
- [ ] **Step 2: Run** `npx playwright test tasks.spec.ts nav-menu.spec.ts -g "outside|More menu"` — FAIL.
- [ ] **Step 3: Implement.** In the task page: arm `m_more_outside` on the menu's wrapper (button and list both inside) when `toggle_more` opens it; disarm in `close_more` and every other close route (toggle, Escape, item chosen, rebuild/destructor); `pressed()` calls `close_more`. In `nav.js`: a capture-phase `pointerdown` on `document` while `data-open="true"` that closes the menu when the target is outside both the toggle and the nav (focus stays where the press put it).
- [ ] **Step 4: Run** the same tests plus `task-quick-look.spec.ts` — PASS.
- [ ] **Step 5: Add** an `a11y-states.spec.ts` entry "task page More menu open" (present: `#task-more-menu`), run `npx playwright test a11y-states.spec.ts -g "More menu"` — PASS.
- [ ] **Step 6: Commit** `fix(menus): the task page's More menu and the phone menu close on an outside press`.

### Task 5: Photos tab — clear after upload, preview every chosen file

**Files:**
- Modify: `src/admin/photo_tray_view.cpp` (form ~:116-166, `handle_uploaded` ~:423-470)
- Modify: `resources/js/upload_preview.js`, `src/admin/upload_form.cpp` (~:151-175, only if the bind call changes)
- Modify: `resources/scss/` file holding the preview styles (find `-preview` rules)
- Test: `e2e/specs/photo-tray.spec.ts`, `e2e/specs/admin.spec.ts` or wherever the single-file preview is covered (grep `preview-fallback`)

**Interfaces:**
- Consumes: `ntrUploadPreview.bind(groupId, previewId)`.
- Produces: `bind` previews every file in `input.files`: one `figure.upload-preview-item` per file holding an `img` (object URL) and a `figcaption` with the file name; a file that fails to draw shows its name and the fallback sentence. Single-file callers render exactly as before for one file.

- [ ] **Step 1: Write the failing e2e tests** in `photo-tray.spec.ts`:
  - "choosing two photos previews both": `setInputFiles` with two fixtures; expect two `.upload-preview-item` with figcaptions equal to the file names and each `img` `naturalWidth > 0`.
  - "choosing again replaces the previews; an empty choice clears them": choose two, then one → one item; then `setInputFiles([])` → zero.
  - "a file that cannot be drawn shows its name and the fallback": a `.png`-named non-image buffer → its figcaption plus the fallback sentence, no visible broken image.
  - "Upload clears the file control": choose one, press Upload, wait for the success announcement; expect the file input's `files.length` to be 0 and the previews gone; press Upload again → no new tray row (row count unchanged).
- [ ] **Step 2: Run** `npx playwright test photo-tray.spec.ts -g "preview|clears"` — FAIL.
- [ ] **Step 3: Implement.** In `upload_preview.js` loop over `input.files`, revoke all previous object URLs on every change and on dialog close (as today). In `photo_tray_view.cpp`, bind the preview on the scripted form (a preview `div` with `role=status`, `aria-live=polite` built by the same helper `upload_form.cpp` uses — reuse it, do not copy it), and after `handle_uploaded` replace the `WFileUpload` with a fresh one (same id, `setMultiple(true)`, same filters, `hide_upload_iframe`) and clear the preview.
- [ ] **Step 4: Run** `photo-tray.spec.ts`, the single-file preview's spec, and `a11y-states.spec.ts` — PASS.
- [ ] **Step 5: Add** an `a11y-states.spec.ts` entry "photo tray with two previews" (present: two `.upload-preview-item`) and run it — PASS.
- [ ] **Step 6: Commit** `feat(photos): clear the file control after upload; preview every chosen photo`.

### Task 6: Full gate and docs

**Files:**
- Modify: `CLAUDE.md` only where a statement became false (e.g. `outside_press`'s list of `window_key`s, `upload_preview` multi-file); `docs/known-issues.md` if a limitation remains.

- [ ] **Step 1: Run** `cmake --build build -j8 && ctest --test-dir build -j8` — all pass.
- [ ] **Step 2: Run** `cd e2e && npm test` — all projects pass (report counts).
- [ ] **Step 3: Update** the CLAUDE.md lines named above.
- [ ] **Step 4: Commit** `docs: outside-press keys and multi-file upload preview`.
