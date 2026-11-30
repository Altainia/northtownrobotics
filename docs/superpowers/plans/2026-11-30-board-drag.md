# Board drag-and-drop Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Pick up a card on `/tasks` and drop it on another column (mouse, pen or touch; on phones also on a drop bar), reaching the existing `board_view::perform_move`.

**Architecture:** One delegated script, `resources/js/board_drag.js`, does all pointer work and draws only outside Wt's tree (the dragged copy, the phone bar, the phone outcome strip appended to `document.body`) or through classes and CSS on elements Wt built. A drop calls `window.ntrBoardDrop(taskId, status)`, which `board_view` defines from a `Wt::JSignal<std::string, std::string>`; the handler validates and calls `perform_move(task_id, destination, move_origin::drag)`, which refocuses the moved card's "⋯" with `ui::focus_in_place` (no scroll) instead of `setFocus`.

**Tech Stack:** C++23, Wt 4.15, Catch2 + `Wt::Test::WTestEnvironment`, plain ES5-style browser JS (match `in_session.js`), Sass, Playwright.

**Spec:** `docs/superpowers/specs/2026-11-30-board-drag-design.md` (read it first; this plan argues from it).

## Global Constraints

- The move menu, the no-JS "Move…" link and the task page's Status select are unchanged. A drag is pointer-only and additive.
- No new `task_db` call, permission check or announcement sentence: every drop goes through `perform_move`. Drops land at `target_index = 0` (top of the column).
- No `Wt::JSlot`; one delegated document listener set (CLAUDE.md JSlot hazard). Required from `site_shell` beside `in_session.js`.
- The script never inserts nodes into Wt-built containers. Drop zones are CSS `::before` on `.board-column`; the copy, the bar and the strip are children of `document.body`.
- `data-drag` on the board root only when the viewer holds `move_cards`. Cards carry `data-task-id`, `data-status`; columns carry `data-status`, `data-drop-label` (`status_label`).
- Breakpoint for the bar and the strip: `matchMedia('(max-width: 48rem)')` (`$bp-mobile`).
- Thresholds: mouse/pen lift after > 6px; touch lift after a 450ms hold moving ≤ 8px; auto-scroll band 48px.
- Colours are roles only (`scss_no_raw_colour`); any new text-on-fill combination is a contrast pair, the four-edit way (CLAUDE.md).
- Copy, exactly: "Drop in <label>" (CSS), bar heading "Drop on a column to move it", own column "<label> (now)", "Drop here to cancel". Settings line: "Drag a card to another column, or use ⋯ on it or Status on the task."
- After a drag the page does not scroll; focus goes to the moved card's "⋯" through `ui::focus_in_place`, never `setFocus`.
- Build with `cmake --build build -j8` (never a bare `-j`).

## Review Focus

1. **A drop while a request is still in flight / a second drag before the rebuild arrives** — the second drag must still reach the server with the card's then-rendered state; at worst it gets `perform_move`'s stale sentence, never a crash or a silent no-op. Test in Task 2 (drag two cards back to back without waiting).
2. **A card moved by someone else between render and drop** — today's "was not moved: someone else moved it to …" sentence, and on a phone it appears in the strip. Unit test in Task 1 (`drop_for_test` with a stale version); e2e strip text in Task 3.
3. **A press on the "⋯" button, its open menu, a tooltip group or inside an open dialog** — never lifts; "⋯" still opens its menu. Test in Task 2.
4. **The Ajax upgrade not yet done (plain first render) or the board left by navigation mid-drag** — the press is ordinary; no call to an undefined `ntrBoardDrop`, no orphaned copy or bar. Test in Task 2 (drag immediately after `page.goto`, before and after `waitForDomQuiet`; navigate away mid-drag and assert no `.board-drag-copy` remains).
5. **Filtered boards** (`/tasks/mine`, `/tasks/type/<id>`) — a drop moves the card and, when the filter hides it in its new place, it simply disappears with the same sentence. Test in Task 2 on `/tasks/unassigned`.

---

### Task 1: Server half — markup, the drop signal, focus without scroll

**Files:**
- Modify: `src/tasks/board_view.hpp`, `src/tasks/board_view.cpp` (`board_view` constructor, `build_column`, `build_card`, `rebuild`, `perform_move`)
- Test: `tests/test_board_view.cpp`

**Interfaces:**
- Produces (C++): `enum class move_origin { menu, drag };` in `board_view.hpp`; `void perform_move(long long task_id, status destination, move_origin origin = move_origin::menu);` `void on_drop(const std::string& task_id, const std::string& status);` (private) and public `void drop_for_test(const std::string& task_id, const std::string& status) { on_drop(task_id, status); }`. `Wt::JSignal<std::string, std::string> m_drop{this, "boardDrop"};` `void enableAjax() override;` and private `void define_drop_function();`.
- Produces (DOM, consumed by Task 2/3): board root `data-drag` (value `""`) when `m_permissions.move_cards`; `li.board-card[data-task-id][data-status]`; `section.board-column[data-status][data-drop-label]`; `window.ntrBoardDrop = function(taskId, status){…}` defined when the session runs scripts.

- [ ] **Step 1: Write the failing tests** in `tests/test_board_view.cpp`, using the existing fixtures (`temp_db`, `minimal_task`, `coach_permissions`, `fixed_actor`, `student_permissions`):
  - `TEST_CASE("a drop moves the card to the top of its new column and announces it")`: two tasks already in `in_progress`, one in `todo`; `board.drop_for_test(std::to_string(id), "in_progress")`; `CHECK(board.live_message() == "Chassis mount moved to In progress.")`; `CHECK(db.find_task(id)->task_status == tasks::status::in_progress)`; the moved task is first in `db.list_tasks(false)` filtered to `in_progress` ordered as the board orders.
  - `TEST_CASE("a drop with an unknown status, a non-numeric id or onto its own column does nothing")`: `drop_for_test(id, "sideways")`, `drop_for_test("abc", "done")`, `drop_for_test(id, "todo")` for a `todo` card: each leaves `live_message()` empty and the task's `version` unchanged.
  - `TEST_CASE("a stale drop gives the menu's sentence")`: move the task via `db.move_task(..., review, 0, version, 1)` behind the board's back, then `drop_for_test(id, "done")`; `CHECK(board.live_message() == "Chassis mount was not moved: someone else moved it to Review. The board has been updated.")`.
  - `TEST_CASE("a drop by a viewer no longer permitted is refused")`: mirror the existing "toggle tightened after render" case through `drop_for_test`; `CHECK(board.live_message() == "You are no longer permitted to move cards.")`.
  - `TEST_CASE("after a drop, focus goes to the moved card's move button without setFocus")`: after `drop_for_test`, `CHECK(board.focus_target_id() == board.move_button_id_for(id))` and `CHECK(app.focus().empty())` or equivalent proof that `setFocus` was not called (Wt's `WApplication::focus()` returns the id `setFocus` set; it must not equal the button id). The existing "moving a card announces the destination and restores focus" case keeps passing unchanged (the menu still uses `setFocus`).
  - `TEST_CASE("cards and columns carry the drag data, and the board says whether dragging is allowed")`: coach board: `board.attributeValue("data-drag")` is present (Wt returns the set value; check via the rendered attribute or a test accessor `bool drag_enabled_for_test() const`); each `.board-card` has `data-task-id` equal to its id and `data-status` equal to `to_string(status)`; each `.board-column` has `data-status` and `data-drop-label` equal to `status_label`. A board built with `allow_member_move_columns = false` for a student: no `data-drag`.
- [ ] **Step 2: Run, expect FAIL** (compile errors on `drop_for_test`):
  `cmake --build build -j8 --target test_board_view && ctest --test-dir build -R test_board_view --output-on-failure`
- [ ] **Step 3: Implement.**
  - `build_column`: `section->setAttributeValue("data-status", std::string{to_string(column)})`, `"data-drop-label"` = `status_label(column)`.
  - `build_card`: `item->setAttributeValue("data-task-id", std::to_string(task.id))`, `"data-status"`.
  - `rebuild`: set or remove `data-drag` on `this` from the current `m_permissions.move_cards` (permissions can change on a refusal-triggered rebuild; `perform_move` should also refresh `m_permissions = fresh` before rebuilding).
  - `define_drop_function()`: `Wt::WApplication::instance()->doJavaScript("window.ntrBoardDrop=function(t,s){" + m_drop.createCall({"t", "s"}) + "};")`. Call it from the constructor when `environment().ajax()` and from `enableAjax()` (call the base first). Connect `m_drop` to `on_drop`.
  - `on_drop`: parse the id with `std::from_chars` (reject partial parses), `status_from_string` the status; return silently on either failure, or when `m_rendered` has the id with the same status; otherwise `perform_move(id, *status, move_origin::drag)`.
  - `perform_move`: unchanged except the final focus block: `menu` keeps `setFocus(true)`; `drag` sets `m_focus_target_id` to the moved card's "⋯" id and calls `ui::focus_in_place({m_focus_target_id})` (`widgets/page_link.hpp`). When the card has no "⋯" (filter hides it), `drag` falls back to `ui::focus_in_place({live region id})` via `focus_elsewhere()`'s widget id.
- [ ] **Step 4: Run, expect PASS**, then delete the `on_drop` body and confirm the new drop tests fail; restore and `touch src/tasks/board_view.cpp` before rebuilding (CLAUDE.md testing traps).
- [ ] **Step 5: Commit** — `feat(tasks): the board takes a dropped card through perform_move`

### Task 2: The drag script and its styles — mouse and pen, columns only

**Files:**
- Create: `resources/js/board_drag.js`
- Modify: `src/widgets/site_shell.cpp` (require `/js/board_drag.js?v=` BUILD_VERSION after `in_session.js`, with a one-line comment), `resources/scss/_tasks.scss`
- Create: `e2e/specs/board-drag.spec.ts`; Modify: `e2e/playwright.config.ts` (its own bootstrap admin + coach, the `quickLook*` pattern: `dragAdminCredentials` `e2e-board-drag-admin`, `dragAdminClaimLinkFile`, `dragCoachCredentials` `e2e-board-drag-coach`, `dragCoachStateFile`, and the `--create-admin` line in the webServer command)

**Interfaces:**
- Consumes: Task 1's DOM attributes and `window.ntrBoardDrop`.
- Produces (DOM classes, consumed by Task 3 and the a11y states): `html.board-drag-active` while lifted; `li.board-card.is-drag-origin`; `section.board-column.is-drop-target`, `.is-drop-over`; `body > .board-drag-copy` (the copy). Internal script functions Task 3 extends: `lift(card, x, y)`, `moveTo(x, y)`, `targetAt(x, y)` returning `{status, element} | null`, `finish(drop)` (`drop` true sends, false cancels), `ended` flag for click swallowing.

- [ ] **Step 1: Write the failing e2e tests** in `e2e/specs/board-drag.spec.ts` (fixture describe as `task-quick-look.spec.ts` does; helpers `createTask`, `card`, `column` copied in the same shape; `mouseDrag(page, from: Locator, to: Locator)` = `hover` source centre, `mouse.down()`, `mouse.move` in 10 steps to the target centre, `mouse.up()`). Each test runs once after `gotoSettled` and once after reaching `/tasks` by an Ajax link (`test.describe` loop over `['page load', 'in-app link']`):
  - `'dragging a card onto another column moves it and announces it'`: card in To do → In progress column; mid-drag (before `mouse.up`) `expect(column(page,'In progress')).toHaveClass(/is-drop-over/)` and `expect(column(page,'To do')).not.toHaveClass(/is-drop-target/)`; after: card is the first `.board-card` in In progress; `.board > [role="status"]` has `"<title> moved to In progress."`.
  - `'a plain click on the title still opens the quick look'` and `'a drag that starts on the title does not'` (`#board-dialog` hidden after the drop).
  - `'Escape and a drop on the card's own column leave it where it was'` (no status text change, card still in To do, no `.board-drag-copy`, no `.is-drop-target`).
  - `'the page stays put and focus is on the moved card's ⋯'`: scroll the page 200px, `watchScroll`, drag, `letScrollSettle`, `expect(await furthestScroll(page)).toBeLessThan(2)`; `expect(page.locator(':focus')).toHaveAttribute('aria-label', /^Move /)` inside the moved card.
  - Review Focus 1, 3, 4, 5: two back-to-back drags without waiting both land; pressing "⋯" then moving 20px does not lift and the menu opens on click; a drag right after `page.goto` either lifts and moves or does nothing, never throws (`page.on('pageerror')` collects none); navigating away mid-drag leaves no `.board-drag-copy`; on `/tasks/unassigned` a dragged card moves and the sentence appears.
- [ ] **Step 2: Run, expect FAIL**: `cmake --build build -j8 && cd e2e && npx playwright test specs/board-drag.spec.ts --project=main`
- [ ] **Step 3: Implement `board_drag.js`** (an IIFE, header comment in `in_session.js`'s style naming the spec): `pointerdown` (primary, `pointerType !== 'touch'`, inside `.board[data-drag] li.board-card`, not inside `.card-move-slot`, `.card-move-menu`, `dialog[open]`, and only when `typeof window.ntrBoardDrop === 'function'`) arms; `pointermove` past 6px calls `lift`; `pointerup` calls `finish(targetAt(...) !== null)`; `keydown` Escape, `pointercancel`, `blur`, `visibilitychange` cancel. `dragstart` inside a card is prevented. Swallow the next `click` in the capture phase after a lift ended. `lift`: clone the card, strip every `id`, set `aria-hidden="true"`, `inert`, class `board-drag-copy`, position fixed at the pointer offset; add the origin, target and active classes. `targetAt`: `document.elementFromPoint`, then `closest('.board-column[data-status]')` within the same `.board`; null for the card's own status. `finish(true)`: blur `document.activeElement` if inside the board, call `window.ntrBoardDrop(card.dataset.taskId, status)`, tear down everything but `.is-drag-origin`. A `MutationObserver`-free teardown is enough here; the board rebuild removes the origin class.
- [ ] **Step 4: Styles in `_tasks.scss`** (a commented block after the board card rules): `.board-column { position: relative; }`; `.is-drop-target` outline `2px dashed v.role(brand)`, `outline-offset: -2px`, background `v.role(pale)`, text `v.role(member-text)` (the existing `pale` text pair); `.is-drop-target::before` absolutely over the heading (`inset-inline: v.$space-sm; top: v.$space-sm`), `content: "Drop in " attr(data-drop-label)`, raised fill, link text, dashed brand border, `min-height: 2.75rem`; `.is-drop-over` a solid outline; `.is-drag-origin` opacity 0.55 with a dashed `v.role(border)` outline; `.board-drag-copy` `position: fixed; pointer-events: none; z-index` above the header; shadow with `v.role(shadow)`; `transform: rotate(-2deg)` inside `@media (prefers-reduced-motion: no-preference)`; `html.board-drag-active` `user-select: none; cursor: grabbing`; `.board[data-drag] .card-title { -webkit-touch-callout: none; }`. Rebuild; `ctest --test-dir build -R "contrast_css|scss_no_raw_colour|button_system"` must pass. If `contrast_css` reports an unmeasured pair, add it the four-edit way.
- [ ] **Step 5: Run the spec, expect PASS**; then run `tasks.spec.ts` and `task-quick-look.spec.ts` (title clicks and the "⋯" menu must be unaffected).
- [ ] **Step 6: Commit** — `feat(tasks): drag a card between columns with a mouse`

### Task 3: Touch — the long press, the drop bar, auto-scroll, the outcome strip

**Files:**
- Modify: `resources/js/board_drag.js`, `resources/scss/_tasks.scss`, `e2e/specs/board-drag.spec.ts`

**Interfaces:**
- Consumes: Task 2's `lift`, `moveTo`, `targetAt`, `finish`.
- Produces (DOM): `body > .board-drop-bar[aria-hidden="true"]` holding `.board-drop-bar-heading`, `.board-drop-bar-target[data-status]` ×4 (own one also `.is-current`), `.board-drop-bar-cancel`; `body > .board-drop-strip[aria-hidden="true"]`.

- [ ] **Step 1: Write the failing e2e tests** in a `test.describe('on a phone')` with `test.use({ viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true })`. A helper `touchDrag(page, from, to, holdMs = 600)` sends `Input.dispatchTouchEvent` through `page.context().newCDPSession(page)` (`touchStart` at the source, wait `holdMs`, ten `touchMove`s to the target, `touchEnd`), which exercises the non-passive `touchmove`. Tests:
  - `'hold, then drop on a stacked column'` → moved, sentence.
  - `'hold, then drop on a bar entry'`: mid-drag `expect(page.locator('.board-drop-bar')).toBeVisible()`, the own column's entry has text `"To do (now)"`; drop on `.board-drop-bar-target[data-status="done"]` → moved to Done.
  - `'"Drop here to cancel" and the "(now)" entry move nothing'`.
  - `'a quick swipe scrolls and lifts nothing'`: `touchDrag(..., holdMs = 0)` vertical; `window.scrollY` changed, no `.board-drag-copy`, no status text.
  - `'holding a lifted card at the bottom edge scrolls the page'`: hold, move to y = bar top − 10, wait 500ms, `scrollY` increased.
  - `'after a bar drop while scrolled down, the strip shows the sentence and then goes'`: strip text equals the live region's; gone within 6s; `furthestScroll` < 2.
  - `'the bar never appears at 1280px'` (desktop mouse drag in the earlier describe: `.board-drop-bar` count 0).
- [ ] **Step 2: Run, expect FAIL.**
- [ ] **Step 3: Implement in `board_drag.js`.** Touch: `touchstart` (single touch, same card rules) starts a 450ms timer, cancelled by a move > 8px or `touchend`; on fire `lift` and `navigator.vibrate && navigator.vibrate(10)`. Register `touchmove` with `{ passive: false }` and `preventDefault()` only while lifted; `touchend` → `finish`; `touchcancel` cancels; `contextmenu` inside a card is prevented while armed or lifted. Bar: built on lift when `matchMedia('(max-width: 48rem)').matches`, labels from the board's columns' `data-drop-label`, removed in teardown; `targetAt` checks `.board-drop-bar-target:not(.is-current)` first, and `.board-drop-bar-cancel` / `.is-current` count as "no target". Auto-scroll: while lifted, a `requestAnimationFrame` loop scrolls `window` by up to 16px per frame, scaled by depth into the 48px band at the top of the viewport or above the bar's top (desktop: the viewport bottom), re-running `targetAt` each frame. Strip: after a phone drop, observe `.board > [role="status"]` for up to 2s; on its first text change, if its rect is outside the viewport, show the text in `.board-drop-strip` for 4s.
- [ ] **Step 4: Styles in `_tasks.scss`**: `.board-drop-bar` fixed to the bottom, `v.role(footer-bg)` / `v.role(footer-text)`, padding plus `env(safe-area-inset-bottom)`, a 2×2 grid of targets (`min-height: 3.25rem`, raised fill, link text, brand border), `.is-current` dashed and muted (it is not a target, so a muted colour on the ink fill needs its own contrast pair or uses `footer-text` with a dashed border; prefer the latter and add no pair), cancel outlined in `footer-text`; `.board-drop-strip` the same fill, fixed at the bottom. Re-run the three ctest gates.
- [ ] **Step 5: Run the spec, expect PASS.**
- [ ] **Step 6: Commit** — `feat(tasks): drag a card on a phone, with a drop bar`

### Task 4: Gates, copy and docs

**Files:**
- Modify: `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts` (or an assertion in `board-drag.spec.ts`, whichever fits that file's route list), `src/tasks/settings_view.cpp:48`, `tests/test_settings_view.cpp:234`, `e2e/specs/tasks.spec.ts:884`, `CLAUDE.md`, `docs/known-issues.md`, `docs/superpowers/specs/2026-08-17-team-ops-tasks-design.md`

- [ ] **Step 1: a11y states.** Two entries, session `coach`: `'the task board mid-drag (desktop)'` — reach: `/tasks`, a card of its own, `mouse.down` and move onto another column without releasing; present: `'.board-column.is-drop-target'`, `'.board-column.is-drop-over'`, `'.board-drag-copy'`, `'.board-card.is-drag-origin'`. `'the task board mid-drag, with the drop bar (phone)'` — 390×844, `hasTouch`, the CDP hold; present: `'.board-drop-bar'`, `'.board-drop-bar-target.is-current'`, `'.board-drop-bar-cancel'`. Both are released (`mouse.up` / `touchEnd` over "Drop here to cancel" or Escape) after the scan.
- [ ] **Step 2: Sideways scroll.** At 390px mid-drag (copy tilted, bar shown): `document.documentElement.scrollWidth <= innerWidth`.
- [ ] **Step 3: Copy.** Replace "Use ⋯ on any card, or Status on the task, to move it." with "Drag a card to another column, or use ⋯ on it or Status on the task." in the three files; run `test_settings_view`.
- [ ] **Step 4: Docs.** CLAUDE.md: a paragraph after the timeline paragraph (the drag, `board_drag.js`, `ntrBoardDrop`/`boardDrop`, the data attributes, `move_origin::drag` and `focus_in_place`, the bar and strip living in `document.body`). `docs/known-issues.md`: replace the "Drag-and-drop is deferred" entry (line ~1334) with what shipped and the hand check on a real iPhone (long press, callout, non-passive `touchmove`) because the suite runs Chromium only; also fix the line ~717 sentence that says moving is "not a pointer drag". The 2026-08-17 spec: one line under its drag amendment pointing to the 2026-11-30 spec.
- [ ] **Step 5: Full gates.** `ctest --test-dir build -j8` and `cd e2e && npm test`; both green.
- [ ] **Step 6: Commit** — `test(tasks): drag states in the axe sweep; docs for board drag`
