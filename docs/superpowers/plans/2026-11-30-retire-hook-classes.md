# Retire the Old Class Names Beside the Button Families — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remove the 17 old per-screen class names that sit beside a button family class, with no visible change, and make the button gate refuse them coming back.

**Architecture:** A new button-gate rule fails on any class added to a family-built control, with a shrinking allow-list of the 17 names so every task ends green. Each task then clears one screen's names: delete the C++ class line, move its SCSS rule to an id or a structural selector, move its e2e selectors to an id, role or scoped family class, and drop it from the allow-list. A computed-style snapshot taken before and after proves nothing moved.

**Tech Stack:** C++20 / Wt 4.15, SCSS, Node (the gate), Playwright.

**Spec:** `docs/superpowers/specs/2026-11-30-retire-hook-classes-design.md`

## Global Constraints

- Nothing renders differently: every affected element's computed style is identical before and after, at 390 and 1280, light theme.
- No family class (`filter-chip`, `menu-item`, `add-link-button`, `option-button`, `tile-button`, `tab-button*`, `toggle-button*`, `text-button*`, `icon-button*`) in any stylesheet but `_buttons.scss` — the gate's part 3 already fails it.
- No new class on a family element; no `data-test` / `data-hook` attribute. Adding an `id` is allowed.
- Ids that equal an old class name (`#notification-toggle`, `#task-details-toggle`, `#accounts-chip-*`, `#picker-tile-*`, `#board-add-*`, `#signin-password-toggle`) stay.
- E2e selector preference: id (or `[id^="…"]` for per-row ids) → `getByRole(…, { name })` → family class inside its container. A selector must match exactly what it matched before.
- Out of scope: the ~26 hooks on plain-kind buttons, `task-editor-blocker-remove` among them.
- Build with `cmake --build build -j8`, never bare `-j`. `touch` a restored source file before rebuilding.

## Review Focus

1. **No-JavaScript variants.** `board-add`'s link and `tasks-settings-delete`'s form button set the old class with `setStyleClass` *before* `style_as_family`; removing the line must not drop the family class. Each owning task asserts the family class is still on the no-JS element (existing no-JS tests in `tasks.spec.ts`, checked for `.add-link-button` / `.text-button-danger`).
2. **Phone-only rules.** `.task-details-toggle` and `.nav-toggle` change `display` only under `$bp-mobile`; a selector that matches at 1280 but not 390 passes every desktop test. Covered by the 390 snapshot.
3. **`[hidden]` on the menu button.** `.nav-toggle:not([hidden])` is load-bearing (comment in `_layout.scss`); the rewritten selector keeps `:not([hidden])`. Covered by `routes.spec.ts`'s no-JS menu check, run in Task 5.
4. **Two picker grids.** `.picker-tile` styles both the Choose tab's tiles and the unlisted files' tiles (`image_picker.cpp:262` and `:351`); the snapshot includes one of each.
5. **The gate's variable window.** `collectHooks` matches a variable name within 12 lines; a reused name (`button`) near a family call may be flagged wrongly. If the new rule flags a class that is not one of the 17, investigate before allow-listing it.

---

### Task 1: Baseline snapshot and the gate rule

**Files:**
- Create (never committed): `e2e/specs/style-snapshot.tmp.spec.ts`
- Modify: `tests/js/test_button_system.mjs`

**Interfaces:**
- Produces: `PENDING_FAMILY_HOOKS` — a `Set` of the 17 names in `test_button_system.mjs`; each later task deletes its names from it. Produces `/tmp/claude-1000/-home-altainia-code-northtownrobotics/a981f19a-3117-46d7-b6fb-f24afff910f5/scratchpad/style-before.json`.

- [ ] **Step 1: Write the snapshot spec.** One test per viewport (390×844, 1280×800), light scheme. It visits each state, and for each element records `getComputedStyle(el)` (every property, plus `::after` for the details toggle) keyed `"<state>@<width>/<name>"`, then writes the whole map to the path in `STYLE_SNAPSHOT_OUT`. Every selector below must work both before and after the change, so none uses an old class:

  | State (session) | Elements |
  |---|---|
  | `/admin/accounts` (accounts admin) | `#accounts-chip-all`, `#accounts-chip-coach` |
  | `/tasks` (tasks admin, ≥1 card) | `#board-add-todo`, first `.board-filters a`, first `.card-move-slot > button`; then that button clicked: first `.card-move-menu li > *` |
  | `/tasks/<id>` | `#task-details-toggle`, the "⋯" menu opened via `openTaskMenu`: its archive item `#archive-toggle`; description tabs (`.task-description-tabs` children); an assignee chip's remove button; type "a" in the assignee field: first `.assignee-matches li > button` |
  | `/tasks/timeline` | first `.timeline-controls a` chip |
  | `/tasks/settings` | first type row's Delete… (`[id^="tasks-settings-delete"]` or the row's `text-button` — look up the id) |
  | page editor's image picker (cms admin) | first `[id^="picker-tab"]`, `#picker-tile-0`, `#picker-unlisted-0` when present |
  | `/members` signed out | `#signin-password-toggle` and its `.icon-tooltip` |
  | any signed-in page | `#notification-toggle` |
  | `/` | the header's Menu button (`.site-header > button`) |

  Container class names above are from the source (`board_view.cpp`, `timeline_view.cpp`, `task_editor.cpp`, `settings_view.cpp`); confirm each in the source before relying on it. Use the existing helpers (`gotoSettled`, `clickSettled`, `openTaskMenu`, credentials from `playwright.config.ts`).

- [ ] **Step 2: Capture the baseline**

  Run: `cd e2e && STYLE_SNAPSHOT_OUT=/tmp/claude-1000/-home-altainia-code-northtownrobotics/a981f19a-3117-46d7-b6fb-f24afff910f5/scratchpad/style-before.json npx playwright test style-snapshot.tmp --project=main`
  Expected: PASS, and the JSON holds an entry for every element in the table at both widths (count them).

- [ ] **Step 3: Add the gate rule.** In `collectHooks`, a variable assigned from `add_family_button|add_menu_item|add_icon_button|add_container_button`, or passed to `style_as_family|style_as_filter_chip|mute_icon_button`, that receives a class (literal, traced parameter, or chained) is a failure — `"<file>:<line> class \"<name>\" on a family control; select it by id, role or container"` — unless the name is in `PENDING_FAMILY_HOOKS`. Also fail when a name in `PENDING_FAMILY_HOOKS` is no longer found on any family control (`"… is gone; delete it from PENDING_FAMILY_HOOKS"`), so the list cannot go stale. `add_button` / `make_button` / `style_as_button` (kinds) and `add_icon_link` stay exempt.

- [ ] **Step 4: Prove it bites.** Remove `card-move` from `PENDING_FAMILY_HOOKS`.
  Run: `node tests/js/test_button_system.mjs`
  Expected: FAIL naming `src/tasks/board_view.cpp` and `card-move`. Put it back; run again; expected PASS. If any name outside the 17 is flagged, stop and see Review Focus 5.

- [ ] **Step 5: Commit** (the snapshot spec stays untracked)

  ```bash
  git add tests/js/test_button_system.mjs
  git commit -m "test(buttons): the gate refuses a class on a family control, 17 names pending"
  ```

### Task 2: The task board

Names: `board-filter-chip`, `board-add`, `card-move`, `card-move-choice`.

**Files:** `src/tasks/board_view.cpp` (lines ~338, 494, 503, 659, 677), `resources/scss/_tasks.scss` (`.board-add` ~192, `.card-move` ~378, comments ~118, ~409), `e2e/specs/tasks.spec.ts`, `e2e/specs/a11y-states.spec.ts`, `tests/js/test_button_system.mjs`.

**Interfaces:** Consumes `PENDING_FAMILY_HOOKS` (Task 1).

- [ ] **Step 1: Move the e2e selectors first** (they pass against old and new markup alike): `.board-filter-chip` (7) → the chip's role and name or `.board-filters a`; `.card-move` (14) → `getByRole('button', { name: 'Move <title>' })` where the title is known, else `.card-move-slot > button`; `.card-move-choice` (4) → `.card-move-menu` items by role/name; `.board-add` (3) → `#board-add-<status>`. In the existing no-JS "+ Add" test, assert the link has class `add-link-button`.
- [ ] **Step 2: Run** `cd e2e && npx playwright test tasks.spec a11y-states.spec --project=main`. Expected: PASS.
- [ ] **Step 3: Delete the four class lines in `board_view.cpp`** (for the no-JS link at ~503, delete the `setStyleClass("board-add")` line only; `style_as_family` after it still sets the family class). Rewrite `.board-add` as `.board-add-slot > *` and `.card-move` as `.card-move-slot > button`; update the two comments. Delete the four names from `PENDING_FAMILY_HOOKS`.
- [ ] **Step 4: Verify.** `cmake --build build -j8 && ctest --test-dir build -R 'button_system|contrast|scss'` → PASS; `cd e2e && npx playwright test tasks.spec a11y-states.spec --project=main` → PASS; `STYLE_SNAPSHOT_OUT=…/style-after.json npx playwright test style-snapshot.tmp --project=main` then a JSON diff against `style-before.json` limited to the board's keys → no difference.
- [ ] **Step 5: Commit** `refactor(board): the board's family controls carry only their family class`.

### Task 3: The task page, settings and timeline

Names: `task-more-choice`, `task-description-tab`, `task-details-toggle`, `tasks-settings-delete`, `assignee-match`, `assignee-chip-remove`, `timeline-chip`.

**Files:** `src/tasks/task_header.cpp:161`, `task_editor.cpp:290`, `task_details_panel.cpp:73`, `settings_view.cpp:667,675`, `assignee_picker.cpp:197,235`, `timeline_view.cpp:225,239` (the `"timeline-chip"` argument to `add_view_link`; drop the parameter if nothing else passes one), `resources/scss/_tasks.scss` (`.task-details-toggle` block ~683–708, `.assignee-chip:not(:has(...))` ~859, `.assignee-match` ~931, comments ~645, ~1106, ~1529), `e2e/specs/tasks.spec.ts`, `tests/js/test_button_system.mjs`.

- [ ] **Step 1: e2e.** `.assignee-match` (1) → `.assignee-matches li > button` or its role and name. In the no-JS settings delete test, assert the button has class `text-button-danger` (check the exact family class in `button.cpp`).
- [ ] **Step 2: Run** `cd e2e && npx playwright test tasks.spec timeline --project=main`. Expected: PASS.
- [ ] **Step 3: Delete the class lines; for `settings_view.cpp:675`, delete the `setStyleClass` and keep `style_as_family`.** SCSS: `.task-details-toggle` → `#task-details-toggle` (all four rules, keeping `::after` and `[aria-expanded='true']`); `.assignee-chip:not(:has(.assignee-chip-remove))` → `.assignee-chip:not(:has(button))`; `.assignee-match` → `.assignee-matches > li > button`. Delete the seven names from `PENDING_FAMILY_HOOKS`.
- [ ] **Step 4: Verify** as Task 2 Step 4, against the task page, settings and timeline keys, at 390 and 1280.
- [ ] **Step 5: Commit** `refactor(tasks): the task page's, settings' and timeline's family controls carry only their family class`.

### Task 4: Accounts and the image picker

Names: `accounts-chip`, `picker-tab`, `picker-tile`.

**Files:** `src/admin/accounts_view.cpp:247` (it is a `setStyleClass` *before* `style_as_filter_chip`; delete it), `src/admin/image_picker.cpp:34,264,353`, `resources/scss/_admin.scss` (`.accounts-chip` ~349), `resources/scss/_picker.scss` (`.picker-tile` ~44, comments ~21, ~102), `_buttons.scss:260` comment, `e2e/specs/admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`, `tests/js/test_button_system.mjs`.

- [ ] **Step 1: e2e.** `.picker-tile` (16) → `[id^="picker-tile-"]`, `[id^="picker-unlisted-"]`, or `.picker-grid > li > button` where both kinds are meant (read each use).
- [ ] **Step 2: Run** `cd e2e && npx playwright test admin.spec a11y-states.spec accounts.spec --project=main`. Expected: PASS.
- [ ] **Step 3: Delete the four class lines.** SCSS: `.accounts-chip` → `.accounts-chips a`; `.picker-tile` → `.picker-grid > li > button`; update the comments. Delete the three names from `PENDING_FAMILY_HOOKS`.
- [ ] **Step 4: Verify** as Task 2 Step 4, against the accounts and picker keys.
- [ ] **Step 5: Commit** `refactor(admin): role chips and picker tabs and tiles carry only their family class`.

### Task 5: The menu button, the password eye and the bell

Names: `nav-toggle`, `password-toggle`, `notification-toggle`.

**Files:** `src/widgets/site_shell.cpp:48` (replace the class with `toggle->setId("nav-toggle")`), `resources/js/nav.js:18` (`document.getElementById('nav-toggle')`), `src/widgets/form_field.cpp:101`, `src/tasks/notification_badge.cpp:77`, `resources/scss/_layout.scss` (`.nav-toggle` ~113, ~197), `_forms.scss` (`.password-toggle .icon-tooltip` ~218), `_tasks.scss` (`.notification-badge .notification-toggle` ~1780), `e2e/specs/theme-auto.spec.ts`, `e2e/specs/routes.spec.ts`, `tests/js/test_button_system.mjs`.

- [ ] **Step 1: e2e.** `.nav-toggle` (2) → `#nav-toggle`. These fail until Step 3; that is the failing test.
- [ ] **Step 2: Run** `cd e2e && npx playwright test theme-auto routes --project=main`. Expected: FAIL (no `#nav-toggle`).
- [ ] **Step 3: Implement.** SCSS: `.nav-toggle` → `#nav-toggle`, keeping `:not([hidden])`; `.password-toggle .icon-tooltip` → `.password-toggle-slot .icon-tooltip`; `.notification-badge .notification-toggle` → `#notification-toggle`. Delete the three names from `PENDING_FAMILY_HOOKS`, which is now empty: delete the set and its exemption, leaving the rule unconditional.
- [ ] **Step 4: Verify.** Build, ctest as Task 2; `npx playwright test theme-auto routes members notifications --project=main` → PASS; snapshot diff for the menu, password and bell keys → no difference.
- [ ] **Step 5: Commit** `refactor(widgets): the menu button, password eye and bell carry only their family class`.

### Task 6: Docs and the full run

**Files:** `docs/future-work.md` (delete the "Retire the old control class names kept as hooks" entry), `CLAUDE.md` (button paragraph: replace "A caller's own class (`accounts-chip`, an e2e hook) survives, because the helpers add classes and never replace them." with: a family control carries no class of its own — the gate fails one — and is found by its id, its role and name, or its container; a plain-kind button may still carry a hook class), `e2e/specs/style-snapshot.tmp.spec.ts` (delete).

- [ ] **Step 1: Full snapshot diff.** Run the snapshot to `style-after.json`; diff the whole file against `style-before.json`. Expected: identical.
- [ ] **Step 2: Full gates.** `ctest --test-dir build` → all PASS; `cd e2e && npm test` → all PASS (both projects).
- [ ] **Step 3: Confirm nothing is left.** `grep -rnwE 'accounts-chip|board-filter-chip|timeline-chip|card-move-choice|task-more-choice|picker-tab|task-description-tab|picker-tile|tasks-settings-delete|assignee-match|board-add|card-move|assignee-chip-remove|password-toggle|nav-toggle|notification-toggle|task-details-toggle' src resources e2e/specs` — every hit is an id, an id prefix, or a different class (`card-move-menu`, `card-move-slot`, `board-add-slot`, `password-toggle-slot`, `accounts-chips`); no class use remains.
- [ ] **Step 4: Edit the docs, delete the snapshot spec, commit** `docs: the old class names beside the button families are retired`.
