# Member UX Fixes Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Fix the seven test-drive findings, building a shared icon system first so every new icon goes through one set of accessibility rules.

**Architecture:** A header-only icon catalogue plus three `ui::` helpers (decorative icon, icon button, icon link) rendered as filtered-XHTML inline SVG, with one stylesheet and one small script for the tooltip. The header gains a member area that `site_shell` always creates and `northtown_app` fills at sign-in and empties at sign-out; the notification badge moves into it.

**Tech Stack:** C++23, Wt 4.15, Catch2 + `Wt::Test::WTestEnvironment`, Dart Sass, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-11-23-member-ux-fixes-design.md`

## Global Constraints

- Icons are rendered through `WText` in `TextFormat::XHTML`, never `UnsafeXHTML`.
- Icon drawings are Lucide's, copied verbatim from `lucide-static@0.460.0` (`https://unpkg.com/lucide-static@0.460.0/icons/<name>.svg`), names `mail`, `eye`, `eye-off`, `bell`; the ISC licence text and that version go in a comment at the top of `icons.hpp`.
- Every icon `<svg>`: `aria-hidden="true"`, `focusable="false"`, `stroke="currentColor"`, `fill="none"`, `viewBox="0 0 24 24"`.
- No `title` attribute on any icon control; the tooltip is CSS, shown on `:hover` and `:focus-visible`, dismissed by Escape without moving focus.
- Accessible names (exact): "Show password" / "Hide password"; "Email <name>"; the bell's existing sentences "Notifications, N unread" / "Notifications, no unread notifications".
- Copy (exact): "No email address" (accounts list); "No email address on this account." (account panel).
- The member area is `<nav aria-label="Member">`, outside `#site-nav`, visible at every width.
- New colours come from `resources/scss/_variables.scss` and must pass the compiled-CSS contrast gate in `ctest`.
- Every interaction-only state gets an `e2e/specs/a11y-states.spec.ts` entry (CLAUDE.md, "Testing").
- Per CLAUDE.md: delete the code a new test covers and confirm it fails before trusting it; `touch` a restored file before rebuilding.

## Review Focus

1. **Signing out and back in as someone else in the same tab** — the member area and bell must show the second person's links and count, never the first's. Test in Task 6.
2. **A student (task board, no admin)** — sees "Tasks" but not "Admin"; a signed-out visitor sees an empty member area with no landmark announced. Test in Task 6.
3. **A very long email address in the envelope's tooltip on a narrow screen** — the tooltip wraps inside the viewport rather than running off it. Test in Task 2 (CSS rule asserted on computed style at 320px wide in e2e).
4. **No JavaScript** — member links are plain anchors and still work; the password field still has no toggle (unchanged); the bell's outside-click close is simply absent, Escape and the toggle still close it. Test in Task 6 (no-JS sign-in shows the member links).
5. **Windows high-contrast (`forced-colors: active`)** — the tooltip keeps a visible border and icons stay visible. CSS rule in Task 1; checked by e2e emulation in Task 8.

---

### Task 1: The icon system

**Files:**
- Create: `src/widgets/icons.hpp`, `resources/scss/_icons.scss`, `resources/js/tooltip.js`, `tests/test_icons.cpp`
- Modify: `resources/scss/northtown.scss` (add `@use 'icons'`), `tests/CMakeLists.txt`, `CLAUDE.md` (shared-utilities section: add `icons.hpp`; "Six headers" becomes seven)

**Interfaces:**
- Produces:
  - `namespace ui { enum class icon { envelope, eye, eye_off, bell }; }`
  - `std::string_view ui::icon_svg(icon)` — the full `<svg>…</svg>` markup with the Global Constraints attributes.
  - `Wt::WText* ui::add_icon(Wt::WContainerWidget* parent, icon)` — decorative, class `icon`.
  - `Wt::WPushButton* ui::add_icon_button(Wt::WContainerWidget* parent, icon, const std::string& label)` — class `icon-button`; contains the icon, a `<span class="visually-hidden">label</span>`, and `<span class="icon-tooltip" aria-hidden="true">label</span>`; requires `/js/tooltip.js` once.
  - `void ui::set_icon_button_label(Wt::WPushButton*, const std::string& label)` — updates both spans (used by the password toggle).
  - `Wt::WAnchor* ui::add_icon_link(Wt::WContainerWidget* parent, Wt::WLink link, icon, const std::string& label, const std::string& tooltip)` — class `icon-link`; same structure, tooltip text may differ from the name.

- [ ] **Step 1: Write the failing tests** in `tests/test_icons.cpp` (`[icons]`):
  - "every icon survives Wt's XHTML filter": for each enumerator, `WText` with `TextFormat::XHTML` set to `icon_svg(i)`; render; `CHECK` the output contains `viewBox="0 0 24 24"`, `aria-hidden="true"`, `stroke="currentColor"`, and every `d="…"` value present in the source string (extract with a regex over the source, assert each appears in the output).
  - "an icon button has a name, a tooltip and no title": render `add_icon_button(&c, icon::eye, "Show password")`; `CHECK` `<button`, `type="button"`, `class="visually-hidden">Show password<`, `class="icon-tooltip" aria-hidden="true">Show password<`, and no `title=`.
  - "set_icon_button_label changes both the name and the tooltip": call with "Hide password"; neither span still says "Show password".
  - "an icon link's tooltip can differ from its name": `add_icon_link(&c, Wt::WLink{"mailto:a@b.org"}, icon::envelope, "Email Ann", "a@b.org")` renders `href="mailto:a@b.org"`, hidden name "Email Ann", tooltip "a@b.org".
- [ ] **Step 2:** `cmake --build build --target test_icons && ./build/tests/test_icons` → FAIL (does not compile: header missing).
- [ ] **Step 3: Implement `icons.hpp`** (header-only, like `ui_text.hpp`; use `ui::set_plain_text` for both spans). Fetch the four SVGs from the pinned URLs; keep only the child elements, wrap in one `<svg>` carrying the constrained attributes. **If the filter test fails on any attribute**, stop and build the SVG as Wt widgets instead (`WWebWidget` with `setHtmlTagName("svg")` children), recording why in the header.
- [ ] **Step 4: Implement `_icons.scss`**: `.icon` 1.25rem square; `.icon-button`/`.icon-link` inline-flex, 44×44px minimum hit area (WCAG 2.5.8 needs 24; 44 matches the site's buttons); `.visually-hidden` is the existing rule in `_base.scss:69`, reused; `.icon-tooltip` hidden by default, shown on `:hover`/`:focus-visible` of its parent unless the parent has `data-tooltip-dismissed`, positioned below, `max-width: min(20rem, calc(100vw - 2rem))`, `overflow-wrap: anywhere`; `@media (forced-colors: active)` gives the tooltip `border: 1px solid CanvasText`.
- [ ] **Step 5: Implement `tooltip.js`**: one document `keydown` listener — on Escape, set `data-tooltip-dismissed` on the focused or hovered `.icon-button`/`.icon-link`; remove it on that element's `blur` or `mouseleave`. No server round trip.
- [ ] **Step 6:** run `test_icons` → PASS; `ctest --test-dir build` → all pass (contrast gate included). Mutation-check: drop `aria-hidden` from one icon → the filter test fails.
- [ ] **Step 7: Commit** — `feat(widgets): an icon system — one catalogue, three helpers, one tooltip`.

### Task 2: Coach emails become envelope icon links (item 1)

**Files:** Modify `src/widgets/staff_section.cpp:52-57`; Test `tests/test_staff_section.cpp`; `e2e/specs/a11y-states.spec.ts`
**Interfaces:** Consumes `ui::add_icon_link`, `ui::icon::envelope`.

- [ ] **Step 1: Failing test** "a staff email is an envelope link named for the person": a staff entry `{name: "Ann Lee", email: "a.very.long.address@nkcschools.org"}` renders an `<a class="… icon-link staff-email" href="mailto:a.very.long.address@nkcschools.org">` whose hidden name is "Email Ann Lee", whose tooltip is the address, and with **no** visible text node containing the address outside the tooltip span.
- [ ] **Step 2:** run → FAIL.
- [ ] **Step 3:** replace the `WAnchor` with `ui::add_icon_link(card, Wt::WLink{"mailto:" + email}, icon::envelope, "Email " + name, email)`, keeping class `staff-email`.
- [ ] **Step 4:** run → PASS.
- [ ] **Step 5: a11y-states entry** "/frc with a staff email's tooltip showing": `reach` focuses the first `.staff-email`; `present: ['.staff-email:focus-visible .icon-tooltip']`. Plus a Review-Focus-3 check in the same file's plain test: at viewport 320×640, the focused tooltip's bounding box lies within `0..320` horizontally.
- [ ] **Step 6: Commit** — `fix(widgets): coach emails are envelope links, so a long address cannot overflow`.

### Task 3: The password toggle becomes an eye icon (item 2)

**Files:** Modify `src/widgets/form_field.cpp` (`password_toggle_slot::build`), `resources/scss/_forms.scss` (replace `.password-toggle` rule); Test `tests/test_form_field.cpp`; `e2e/specs/a11y-states.spec.ts` (update the existing shown-password entry)
**Interfaces:** Consumes `ui::add_icon_button`, `ui::set_icon_button_label`, `icon::eye`, `icon::eye_off`.

- [ ] **Step 1: Update tests**: the toggle test now finds `pw-toggle` as an `icon-button`; its hidden name is "Show password" and it contains `icon_svg(icon::eye)`'s `d` values; after one click the name is "Hide password" and it contains `eye_off`'s; still `type="button"`, still `aria-controls="pw"`, still absent without Ajax.
- [ ] **Step 2:** run → FAIL.
- [ ] **Step 3:** build the toggle with `add_icon_button`; on click swap the icon (replace the icon `WText`'s text with the other `icon_svg`) and call `set_icon_button_label`. CSS: the `.field` group holding a password becomes `position: relative`; the toggle sits absolutely at the input's right edge, vertically centred; the input gets `padding-right` equal to the toggle width.
- [ ] **Step 4:** run → PASS; mutation-check the icon swap.
- [ ] **Step 5:** update the a11y-states entry's `present` to `'#signin-password-toggle .icon-tooltip'` reachable on focus, plus the existing `type="text"` check.
- [ ] **Step 6: Commit** — `feat(widgets): the password toggle is an eye icon inside the field`.

### Task 4: Focus starts in Username, and "No email address" (items 3 and 6)

**Files:** Modify `src/widgets/members_section.cpp` (sign-in form build; line ~834 copy), `src/widgets/user_admin_widget.cpp:267`; Test `tests/test_members_section.cpp`, `tests/test_user_admin_widget.cpp:242`

- [ ] **Step 1: Failing tests**: "the signed-out gate puts focus in the username field" — after building the gate signed out, `find_by_id(widget, "signin-username")` has `hasFocus()`; "the accounts list says No email address" — replaces the `"No address"` check with `"No email address"` and asserts `"No address<"` is absent; same for the account panel's "No email address on this account."
- [ ] **Step 2:** run → FAIL.
- [ ] **Step 3:** `username.control->setFocus(true)` after the form is built (sign-in form only, not claim or reset); change both strings.
- [ ] **Step 4:** run → PASS; grep `e2e/` for "No address" and update any hit.
- [ ] **Step 5: Commit** — `fix(members): focus starts in Username; "No email address" says what it means`.

### Task 5: The header's member area (structure only)

**Files:** Modify `src/widgets/site_shell.hpp/.cpp` (replace the `header_extra` constructor parameter), `resources/scss/_layout.scss`; Test `tests/test_site_shell.cpp`
**Interfaces:**
- Produces: `site_shell(std::vector<nav_item> items)`; `Wt::WContainerWidget* site_shell::member_area()` — a `<nav aria-label="Member" class="member-area">` placed after `#site-nav`; empty and `hidden` until something is added; `void site_shell::show_member_area(bool)`.

- [ ] **Step 1: Failing tests**: the member area exists, is a `nav` with `aria-label="Member"`, is not inside `#site-nav`, and renders `hidden` while empty.
- [ ] **Step 2:** run → FAIL.
- [ ] **Step 3:** implement; CSS: the member area gets a lighter tint from the palette, rounded, with a 2px vertical divider on its inline-start edge; in the `max-width: 48rem` block it stays visible beside `.nav-toggle` (not inside the collapsible menu).
- [ ] **Step 4:** run → PASS; `ctest` (contrast gate) → PASS.
- [ ] **Step 5: Commit** — `feat(shell): a member area in the header, set apart from the public menu`.

### Task 6: Member links and the bell, built at sign-in (items 4 and 5)

**Files:** Modify `src/northtown_app.hpp/.cpp` (lines 139-158 badge construction; `on_signed_in` ~351; `forget_session` ~318), `src/tasks/notification_badge.cpp` (toggle becomes an icon button); Test `tests/test_notification_badge.cpp`, `e2e/specs/members.spec.ts`, `e2e/specs/tasks.spec.ts:1283,1312`
**Interfaces:**
- Consumes: `site_shell::member_area()`, `show_member_area(bool)`, `ui::add_icon_button`, `icon::bell`.
- Produces: `void northtown_app::populate_member_area()` — clears the area, then adds "Tasks" (`/tasks`, when `can(use_task_board)`), "Admin" (`/admin`, when `can(administer_site)` — the exact check `try_admin_path` uses), and the badge (when `session_wants_notification_badge`), each as an internal-path `WAnchor`; shows the area iff it is non-empty. Called from the constructor, `on_signed_in`, and `forget_session`.

- [ ] **Step 1: Failing unit test** (`test_notification_badge`): the toggle is an `icon-button` containing the bell's `d` values; its hidden name is the existing sentence; a visible `<span class="notification-count" aria-hidden="true">3</span>` appears only when unread > 0.
- [ ] **Step 2: Failing e2e tests** (`members.spec.ts`): "signing in shows the bell and member links without a reload" — sign in, then without navigating `expect('#notification-toggle').toBeVisible()` and `getByRole('navigation', {name: 'Member'}).getByRole('link', {name: 'Tasks'})` visible, `'Admin'` visible for the admin. "a student sees Tasks but not Admin" (Review Focus 2). "signing out and in as another member shows that member's area" — sign in as admin, sign out, sign in as a student in the same tab: no "Admin" link (Review Focus 1). "sign-in without JavaScript shows the member links" (Review Focus 4).
- [ ] **Step 3: Update `tasks.spec.ts:1283,1312`** to assert the accessible name — `expect(toggle).toHaveAccessibleName(/^Notifications, \d+ unread$/)` and `toHaveAccessibleName('Notifications, no unread notifications')` — since the visible numeral now sits beside the sentence. Same intent, the name rather than the text node.
- [ ] **Step 4:** run → FAIL.
- [ ] **Step 5:** implement `populate_member_area`; keep `m_notification_badge` / `m_notification_badge_owner_id` semantics (the owner check in `handle_path` stays); badge toggle via `add_icon_button` with the count span.
- [ ] **Step 6:** run unit + the three e2e files → PASS. Mutation-check: drop the `populate_member_area()` call from `on_signed_in` → "without a reload" fails.
- [ ] **Step 7: Commit** — `fix(shell): the bell and member links appear at sign-in, not after a reload`.

### Task 7: The notifications panel closes on an outside click (item 7)

**Files:** Modify `src/tasks/notification_badge.hpp/.cpp`; Test `e2e/specs/tasks.spec.ts` (next to "opens, closes on Escape, and returns focus")
**Interfaces:** Produces `Wt::JSignal<> m_outside_click{this, "outsideClick"}` connected to `collapse()` (not `close_panel()`: focus does not move).

- [ ] **Step 1: Failing e2e test** "the notification panel closes when you click elsewhere, and focus stays where you clicked": open the panel, click `main` heading, expect `#notification-panel` hidden, `#notification-toggle[aria-expanded="false"]`, and the toggle NOT focused.
- [ ] **Step 2:** run → FAIL.
- [ ] **Step 3:** when the panel opens, `doJavaScript` installs a one-shot `pointerdown` listener on `document` that ignores events inside `jsRef()` and otherwise emits `outsideClick`; remove it when the panel closes by any route.
- [ ] **Step 4:** run → PASS; the existing Escape test still passes.
- [ ] **Step 5: Commit** — `fix(tasks): the notifications panel closes on a click outside it`.

### Task 8: Accessibility states and the full gates

**Files:** `e2e/specs/a11y-states.spec.ts`, `docs/known-issues.md` (only if something is deferred)

- [ ] **Step 1:** add states: "the header's member area, signed in as a coach" (`present: ['nav[aria-label="Member"] a[href="/tasks"]', '#notification-toggle .icon-tooltip']` after focusing the toggle); "a page in forced-colors mode with an icon tooltip showing" (`page.emulateMedia({ forcedColors: 'active' })`, focus an icon button; Review Focus 5).
- [ ] **Step 2:** `ctest --test-dir build` → all pass; `cd e2e && npm test` → all pass, twice.
- [ ] **Step 3:** rebuild the Docker image and restart the test-drive container so the partner can try it.
- [ ] **Step 4: Commit** — `test(a11y): states for the member area, icon tooltips and forced colours`.
