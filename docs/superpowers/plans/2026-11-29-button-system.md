# One Button System — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every button on the site is one of three kinds, primary, secondary or destructive, optionally small, plus a few named control families. Each is defined once, set through one C++ helper, and held in place by build gates. A deliberate change to a kind's class then reaches every button of that kind.

**Architecture:**
- `src/widgets/button.{hpp,cpp}` is the only code that writes a kind or family class, or constructs a `WPushButton` (icon buttons stay in `icons.hpp`).
- `resources/scss/_buttons.scss` is the only stylesheet that names those classes. One `button-base` mixin holds what every button-like control shares.
- A Node gate under `ctest` fails the build when either rule is broken.

**Tech Stack:** C++23 and Wt 4.15, Sass, Catch2 with `Wt::Test`, a Node gate (like `tests/js/test_no_raw_colour.mjs`), Playwright with axe.

**Spec:** `docs/superpowers/specs/2026-11-29-button-system-design.md`

## Global Constraints

- Build with `cmake --build build -j8`, never a bare `-j`.
- Run unit tests with `ctest --test-dir build -j8`. Run e2e with `cd e2e && npm test`, which covers both projects and both palettes.
- **No visual change beyond the spec's list.** The allowed changes:
  - Plain `.button` takes `.button-secondary`'s look: raised fill, `link` text, brand outline.
  - Every delete, remove or revoke button (and the button opening its confirmation) is `destructive`.
  - `button-small` is today's small sizing (`padding: 2px v.$space-sm; font-size: 0.875rem`).

  Anything else that turns up is listed in the final message.
- **Families keep their own shapes** (border width and color, radius, padding). `button-base` holds only: `font: inherit`, `cursor: pointer`, `max-width: 100%`, `white-space: normal`, `min-height: 24px`, and the disabled treatment (`cursor: not-allowed; opacity: 0.6` unless an existing rule says otherwise; keep any existing one). The focus ring stays the global `:focus-visible` rule in `_base.scss`.
- **Kinds are not re-decided.** A button keeps its current kind; plain becomes secondary. Only a plain delete, remove or revoke that isn't destructive yet is re-kinded. A primary that looks questionable is listed in the final message, not changed.
- **No raw colours.** Roles only (`scss_no_raw_colour`). A new text-on-fill combination needs a contrast pair in both palettes (CLAUDE.md, `_variables.scss`).
- **ids, labels, `type`, `formnovalidate`, `aria-*` and handlers are unchanged** on every migrated button.
- Each test is confirmed to fail before it is trusted (CLAUDE.md). `touch` a source file after restoring it.
- American spelling. Commit messages end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **A layout class that is also an e2e hook** (`accounts-chip`: 36 e2e references; `board-filter-chip`, `card-move-choice`, `tasks-settings-delete`, `task-editor-blocker-remove`) must stay on its element when a family class takes over its look. The e2e suite is the test (Tasks 3–6 run it).
2. **A button inside a popup (raised fill) or on a column's surface fill** must still pass contrast in dark mode now that plain buttons are secondary. Pinned by `contrast_css` and both axe sweeps in Task 2's and Task 7's runs.
3. **A call site that added its own class after the kind** (`"button button-secondary account-manage-button"`) must keep that class. The helper uses `addStyleClass`. Pinned in Task 1's test "a caller's class survives".
4. **A button built before a page load upgrades to Ajax** must keep its classes on the upgrade. The helper sets classes at construction exactly as the old code did. The e2e `page.goto` paths cover this.
5. **The gate must not flag what it should not.** Examples: the string `"button"` used as an HTML `type` value, or as a `role`, or as a tag name in `setHtmlTagName("button")`. Pinned in Task 7's planted-violation step, which also plants each allowed use.

---

### Task 1: The button helper

**Files:**
- Create: `src/widgets/button.hpp` and `src/widgets/button.cpp`
- Modify: `CMakeLists.txt` (add `button.cpp` to the app's sources) and `tests/CMakeLists.txt` (new `test_button` target, Wt and Wt::Test, sources `button.cpp`)
- Test: `tests/test_button.cpp`

**Interfaces:**
- Produces (namespace `ui`):
  - `enum class button_kind { primary, secondary, destructive };`
  - `enum class button_size { normal, small };`
  - `Wt::WPushButton* add_button(Wt::WContainerWidget* parent, std::string_view label, button_kind kind, std::string_view id = {}, button_size size = button_size::normal);`
  - `std::unique_ptr<Wt::WPushButton> make_button(std::string_view label, button_kind kind, std::string_view id = {}, button_size size = button_size::normal);`
  - `void style_as_button(Wt::WInteractWidget* widget, button_kind kind, button_size size = button_size::normal);` for a `WAnchor` drawn as a button, or a button built elsewhere.
  - `void set_button_kind(Wt::WInteractWidget* widget, button_kind kind);` removes the other kinds' classes and adds this one.
  - `std::string_view button_classes(button_kind kind, button_size size = button_size::normal);` returns `"button button-primary"` and so on, with `" button-small"` when small. It is used only inside `button.cpp`, but exposed for the test.
- Rules:
  - The label goes through `ui::set_plain_text`.
  - An empty id sets none.
  - Classes are added with `addStyleClass`, so a caller's class added before or after survives.

- [ ] **Step 1: Write the failing tests** (`[button]`):
  - **"each kind writes its two classes":** `button_classes(primary) == "button button-primary"`, and likewise for secondary and destructive. `button_classes(secondary, small) == "button button-secondary button-small"`.
  - **"add_button sets the label, the id and the kind":** a button with label "Save" and id "save" has `text() == "Save"`, `id() == "save"`, `hasStyleClass("button")` and `hasStyleClass("button-primary")`. It does not have `button-secondary`.
  - **"a caller's class survives" (Review Focus 3):**
    - `addStyleClass("account-manage-button")` after `add_button` keeps both.
    - `style_as_button` on an anchor that already has class `account-site-admin` keeps it.
  - **"set_button_kind swaps the kind and nothing else":** secondary plus a custom class, then `set_button_kind(primary)`: has `button-primary`, not `button-secondary`, still has `button` and the custom class.
  - **"a label is text, never markup":** label `"<b>x</b>"` gives `textFormat() == Wt::TextFormat::Plain`.
- [ ] **Step 2: Build and run `ctest --test-dir build -R "\[button\]|kind|add_button|label is text"`.** Expect a compile failure (no header).
- [ ] **Step 3: Implement the five functions** in `button.hpp` / `button.cpp`.
- [ ] **Step 4: Run the tests again.** Expect PASS.
- [ ] **Step 5: Commit** with the message `feat(widgets): one helper for every button's kind`.

### Task 2: `_buttons.scss`: the kinds, the size, and the base

**Files:**
- Create: `resources/scss/_buttons.scss`
- Modify:
  - `resources/scss/northtown.scss`: `@use 'buttons'` after `forms`.
  - `resources/scss/_forms.scss`: move `.button`, `a.button…`, `.button-primary` and `.button-destructive` (lines ~193–275) out.
  - `resources/scss/_members.scss:114-122`: move `.button-secondary` out.
  - `resources/scss/_tasks.scss`: replace the `.activity-action` and `.tasks-settings-edit` sizing with `.button-small`. Delete their padding and font-size declarations; any layout declarations stay.
- Test: `ctest --test-dir build -R "contrast|scss"`, plus the e2e axe sweeps.

**Interfaces:**
- Produces:
  - The mixin `@mixin button-base` in `_buttons.scss`, holding exactly the Global Constraints list.
  - `.button` = `@include button-base` plus the shape: today's `padding: v.$space-sm v.$space-lg; border: 2px solid; border-radius: 4px`.
  - `.button-primary`, `.button-secondary` (today's secondary colours), `.button-destructive` and `.button-small`.
  - Plain `.button` no longer sets colours of its own: every button carries a kind from Task 3 on.
- **Until Tasks 3–5 finish**, a plain `.button` with no kind would lose its colours. So in this task `.button` keeps the secondary colours as its default, and `.button-secondary` repeats them. Task 7 removes the default, once the gate proves every button has a kind. Record this in the ledger.

- [ ] **Step 1: Move the rules, add `.button-small` and `button-base`,** and make `.button`'s default colours the secondary ones (`raised` fill, `link` text, `brand` border).
- [ ] **Step 2: Build** (the CSS compiles in the build). Run `ctest --test-dir build -R "contrast|scss"` and expect PASS. If a pair fails, add it in both palettes as CLAUDE.md describes (role maps, `$pair-*` and `$contrast-pairs`, `LIGHT_PAIRS` in `tests/js/test_contrast.mjs`).
- [ ] **Step 3: Check that no stylesheet outside `_buttons.scss` sets** padding, border, background, colour or font on `.button`, `.button-*`, `.activity-action` or `.tasks-settings-edit`. Run `grep -nE "\.button(-[a-z]+)?\b" resources/scss/*.scss | grep -v _buttons.scss`; it should print only comments.
- [ ] **Step 4: Run `cd e2e && npx playwright test specs/a11y.spec.ts specs/a11y-states.spec.ts --project main`.** Expect PASS: axe colour-contrast in both palettes, now with Cancel, Revert and the rest in the secondary look.
- [ ] **Step 5: Commit** with the message `style(buttons): one stylesheet for the button kinds; plain buttons take the secondary look`.

### Task 3: Migrate `src/admin/`

**Files:** every `src/admin/*.cpp` that constructs a `WPushButton` or writes a `button…` class. From the inventory:
- page_editor (8), people_editor (6), image_picker (4), media_editor (4), terminals_view (4)
- accounts_view, attachment_review, dashboard_view, event_editor, robot_editor and sponsor_editor (3 each)
- inbox_view (2)
- account_manage, history_view, media_review and upload_form (1 each)

**Interfaces:**
- Consumes: `ui::add_button` / `make_button` / `style_as_button` / `set_button_kind` (Task 1).
- Rules:
  - **Delete the local helpers:** `account_manage.cpp:40` `add_button`, `dashboard_view.cpp:898` `add_step_button`, `image_picker.cpp:85` `add_step_button` and `media_review.cpp:30`. Their callers use `ui::add_button` and set `type="button"` themselves, or through a two-line local wrapper that calls `ui::add_button` and then sets the attribute.
  - **Kinds:**
    - `"button"` becomes `secondary`.
    - `"button button-X"` becomes `X`.
    - `primary ? "button button-primary" : "button"` becomes `primary ? button_kind::primary : button_kind::secondary`.
  - **Extra classes** (`account-manage-button`, `picker-open`, `remove-credential`, `account-site-admin`, `new-claim-link`…) are kept with `addStyleClass`.
  - **`terminals_view.cpp`'s `terminal-revoke` becomes `destructive`.** It is the one known misclassification.
  - **Anchors drawn as buttons** (`account-manage`, `account-site-admin`, `new-claim-link`, the no-JavaScript confirm pages' links) use `ui::style_as_button`.

- [ ] **Step 1: Migrate the directory.**
- [ ] **Step 2: Confirm nothing is missed.** Run `grep -rnE '"button( |")|button-(primary|secondary|destructive)|WPushButton>' src/admin`. Expect only `#include` lines and `type`/`role` values (`"button"` as an attribute value is allowed).
- [ ] **Step 3: Build, then run `ctest --test-dir build -j8`.** Expect PASS. Unit tests that check a class (`hasStyleClass("button-primary")`) still pass because the classes are the same strings.
- [ ] **Step 4: Run `cd e2e && npx playwright test specs/admin.spec.ts specs/accounts.spec.ts --project main`.** Expect PASS.
- [ ] **Step 5: Commit** with the message `refactor(admin): every admin button through ui::add_button`.

### Task 4: Migrate `src/tasks/`

**Files:**
- comment_thread (8), settings_view (8), task_editor (5)
- board_view, notifications_view and task_details_panel (4 each)
- task_header (3), archive_form (2)
- assignee_picker, new_task_form and timeline_view (1 each)

Same rules as Task 3.
- **Delete** `new_task_form.cpp:64`'s local `add_button`; its callers keep `formnovalidate`.
- `activity-action` becomes `secondary` + `small`, keeping `activity-action` as a layout class. `activity-delete` becomes `destructive` + `small`.
- `tasks-settings-edit` becomes `secondary` + `small`.
- `notification-mark` becomes `secondary`.
- **Family controls** (`card-move-choice`, `task-more-choice`, `task-description-tab`, `task-details-toggle`, `tasks-settings-delete`, `task-editor-blocker-remove`, `board-add`, `assignee-match`) are **left for Task 6**. Don't touch them here.

- [ ] **Step 1: Migrate.**
- [ ] **Step 2: Run the Task 3 grep over `src/tasks`.** Expect only the family controls listed above.
- [ ] **Step 3: Build and run `ctest --test-dir build -j8`.** Expect PASS.
- [ ] **Step 4: Run `cd e2e && npx playwright test specs/tasks.spec.ts specs/task-board.spec.ts specs/notifications.spec.ts specs/timeline.spec.ts --project main`.** (Use `ls e2e/specs | grep -i task` for the exact names.) Expect PASS.
- [ ] **Step 5: Commit** with the message `refactor(tasks): every task-board button through ui::add_button`.

### Task 5: Migrate `src/widgets/`, `src/attendance/` and `src/pages/`

**Files:**
- members_section (8), change_password_form (2), contact_form_section (1), modal_dialog (1)
- student_record_view (2), attendance_frame (1), correct_day (1)
- claim_page (1)

`site_shell.cpp`'s `nav-toggle` and `icons.hpp` are families (Task 6). Same rules as Task 3.
- **`modal_dialog.cpp:76`'s `add_strip_button`:** "Keep editing" stays `primary`; "Discard" becomes `secondary`. It keeps its id, `type` and `data-dialog-action`.
- **Delete `correct_day.cpp:82`'s local `add_button`**; its callers keep `formnovalidate`.
- `account-sign-out` and `change-password-open` keep their layout classes.

- [ ] **Step 1: Migrate.**
- [ ] **Step 2: Run the Task 3 grep over the three directories.** Expect only `site_shell.cpp`'s toggle and `icons.hpp`.
- [ ] **Step 3: Build and run `ctest --test-dir build -j8`.** Expect PASS.
- [ ] **Step 4: Run `cd e2e && npm test`.** Expect PASS: the full suite, now that every kind is migrated.
- [ ] **Step 5: Commit** with the message `refactor(widgets): every remaining button through ui::add_button`.

### Task 6: The families

**Files:**
- `_buttons.scss`, plus every partial that styles a family today: `_admin.scss`, `_tasks.scss`, `_picker.scss`, `_layout.scss`, `_icons.scss`
- `src/widgets/button.{hpp,cpp}`
- The families' call sites: board_view, timeline_view, accounts_view, task_header, image_picker, task_editor, task_details_panel, settings_view, assignee_picker, site_shell
- Test: `tests/test_button.cpp`

**Interfaces:**
- Produces, in `ui`:
  - `void style_as_filter_chip(Wt::WAnchor* anchor, bool current);` adds `filter-chip`, and `is-current` when current.
  - `Wt::WPushButton* add_menu_item(Wt::WContainerWidget* parent, std::string_view label, std::string_view id = {});` adds `menu-item`.
  - `void style_as_menu_item(Wt::WAnchor* anchor);`
  - `Wt::WPushButton* add_family_button(Wt::WContainerWidget* parent, std::string_view label, button_family family, std::string_view id = {});` with `enum class button_family { tab, toggle, text, add_link, option };` for the single-site families.

The families. Each is defined once in `_buttons.scss`, with `@include button-base` and its shape **as today**:

| Family class | Replaces the look of | Built by |
|---|---|---|
| `filter-chip` (+ `is-current`) | `board-filter-chip`, `timeline-chip`, `accounts-chip` (identical rules today) | `style_as_filter_chip` |
| `menu-item` | `card-move-choice`, `task-more-choice` (identical; `a.task-more-choice`'s flex stays as `a.menu-item`) | `add_menu_item`, `style_as_menu_item` |
| `tab-button` | `picker-tab` (bottom bar) and `task-description-tab` (top-rounded): two modifiers, `tab-button-underline` and `tab-button-folder`, each the old rule | `add_family_button(tab)` plus `addStyleClass` of the modifier |
| `toggle-button` | `nav-toggle` (keeps its header outline as `toggle-button-header`), `task-details-toggle` | `add_family_button(toggle)` |
| `text-button` (+ `text-button-danger`) | `tasks-settings-delete` | `add_family_button(text)` + modifier |
| `add-link-button` | `board-add` | `add_family_button(add_link)` |
| `option-button` | `assignee-match` | `add_family_button(option)` |
| `icon-button` | `_icons.scss`'s `.icon-button` rules, moved; `.card-move`'s look becomes `.icon-button-muted` | `ui::add_icon_button` (unchanged, `icons.hpp`) |

- **The old class names stay on their elements as layout hooks and e2e selectors (Review Focus 1).** Their look declarations (padding, border, background, colour, font, radius, min-height, cursor, text-decoration) are deleted from the old partials. Layout declarations (margin, display inside a grid, position) stay in the component partial under the **old** class name, never the family name.
- **`task-editor-blocker-remove`** is unstyled today, with the browser's own look. It removes a blocker, so it becomes `ui::add_button(..., destructive, id, small)`, keeping its class. This is a visible change; list it in the final message.
- **Excluded, because they are not buttons:**
  - `settings-type-chip` and `assignee-chip`: tags. The latter holds a remove button, which is an icon button.
  - `tasks-settings-toggle`, `notifications-toggle`, `inbox-view-toggle`: checkbox rows and links.

  Leave them and say so in the final message.

- [ ] **Step 1: Write the failing tests:**
  - `style_as_filter_chip(anchor, true)` adds `filter-chip` and `is-current`. With `false`, there is no `is-current`, and an existing `accounts-chip` class survives.
  - `add_menu_item` gives a button with `menu-item`.
  - `add_family_button(parent, "Add", button_family::add_link)` gives `add-link-button`. Each enum value maps to its class.
- [ ] **Step 2: Run `ctest --test-dir build -R "filter_chip|menu_item|family"`.** Expect FAIL.
- [ ] **Step 3: Implement the helpers. Move and merge the CSS. Update the call sites.**
- [ ] **Step 4: Build and run `ctest --test-dir build -j8`.** Expect PASS. Run `ctest -R "contrast|scss"` and expect PASS.
- [ ] **Step 5: Run `cd e2e && npm test`.** Expect PASS.
- [ ] **Step 6: Commit** with the message `style(buttons): the control families, each defined once`.

### Task 7: The gates, and the end of the plain default

**Files:**
- Create: `tests/js/test_button_system.mjs`, registered in `tests/CMakeLists.txt` next to `scss_no_raw_colour` as `button_system`
- Modify: `resources/scss/_buttons.scss`: `.button` loses the default colours Task 2 kept
- Docs: `CLAUDE.md`, `docs/future-work.md`, `docs/style-guide.md`

**Interfaces:**
- Consumes: the class names and allowed files from Tasks 1–6.

The gate, in three parts:
1. **Classes in C++.** Every C++ string literal in `src/**/*.{cpp,hpp}` is split on spaces into tokens. Any token in `{button, button-primary, button-secondary, button-destructive, button-small}` fails, and so does any family class (`filter-chip`, `is-current` excepted, `menu-item`, `tab-button*`, `toggle-button*`, `text-button*`, `add-link-button`, `option-button`, `icon-button*`), **outside `src/widgets/button.cpp`** (and `src/widgets/icons.hpp` for `icon-button*`). The exceptions, for literals that are not class strings (Review Focus 5):
   - a literal exactly `"button"` that is the second argument of `setAttributeValue("type", …)` or `setAttributeValue("role", …)`;
   - the argument of `setHtmlTagName(…)`.

   Match these on the same line. Keep any allow-list as a short array, each entry commented.
2. **Construction.** `WPushButton>(`, `WPushButton>()`, `make_unique<Wt::WPushButton>` and `new Wt::WPushButton` may appear only in `button.cpp` and `icons.hpp`.
3. **Stylesheet.** A selector (comments stripped) naming `.button`, `.button-*` or a family class appears only in `_buttons.scss`. Reuse `test_no_raw_colour.mjs`'s comment stripper; copy it into the new file, since two Node gate scripts sharing a helper module is not worth a module.

- [ ] **Step 1: Write `test_button_system.mjs` and register it.**
- [ ] **Step 2: Prove each part fails and each exception holds.** Plant, one at a time:
  - `setStyleClass("button button-primary")` in `src/admin/history_view.cpp`
  - `addNew<Wt::WPushButton>()` in the same file
  - `.button-primary { margin: 0; }` in `_tasks.scss`

  Run `ctest --test-dir build -R button_system --output-on-failure` after each, and expect FAIL naming the file and line. Then plant `setAttributeValue("type", "button")` and `setHtmlTagName("button")` and expect PASS. Revert each plant.
- [ ] **Step 3: Remove `.button`'s default colours.** Each kind now sets its own. Build and run `ctest --test-dir build -j8`; expect PASS, including `button_system`.
- [ ] **Step 4: Update the docs.**
  - `CLAUDE.md`: replace the `.button-destructive` shared-utilities entry with one for `src/widgets/button.hpp` and `_buttons.scss`. It covers the kinds, `button-small`, the families table in brief, "a new button goes through `ui::add_button`", and the gate's name. Update the header count.
  - `docs/future-work.md`: remove the button-system bullet, and its section if that leaves it empty. Keep the "Retire the old control class names kept as hooks" entry, which this work creates, not ships.
  - `docs/style-guide.md`'s Buttons section: name the three kinds.
- [ ] **Step 5: Run `cd e2e && npm test`.** Expect PASS.
- [ ] **Step 6: Commit** with the message `test(buttons): the button system's build gate`.
