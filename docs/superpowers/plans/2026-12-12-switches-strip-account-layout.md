# Switches, the centered strip, My account's rows, Edit landing on the spot — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace on/off checkboxes and Yes/No + Allow/Remove with one switch control, center the Strip gallery with dimmed neighbours and edge arrows, lay My account's Signing in and Dates and times out as aligned grids with short button words, and make Needs attention Edit links land on the spot.

**Architecture:** `ui::form_switch` is a `ui::form_checkbox` with `role="switch"`, drawn by `_switch.scss`; every caller swaps its box for it. The strip keeps its track and `gallery_strip.js`, adding centering and an `.is-current` mark. My account's rows become one CSS grid. Worklist Edit links append an anchor from `editor_anchors.hpp`, which `scroll_to_use.js` already lands on.

**Tech Stack:** C++23, Wt 4.15, SCSS (roles + contrast pairs), plain JS, Catch2/ctest, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-12-switches-strip-account-layout-design.md`

## Global Constraints

- Every switch is a `ui::form_switch` (built on `ui::form_checkbox`, so without JavaScript an unposted switch reads off). Never a bare `Wt::WCheckBox`.
- Kept checkboxes: the photo questions' boxes (`people_editor.cpp`'s `add_question_box`) and the assignee picker's no-JavaScript list (`assignee_picker.cpp`). Nothing else constructs a `ui::form_checkbox` outside `form_switch`.
- The switch look (mockup B): a track with a knob that slides right when on; the knob shows ✓ when on, ✕ when off; never state by color alone. Screen readers: `role="switch"`, its `<label for>` the name.
- Wt 4.15 cannot create `<details>`, `<summary>`, `<del>` or `<dialog>` in an Ajax update; a rebuilt container is a new container.
- No `Wt::JSlot` for client-only behaviour; scripts are required by `site_shell`, delegate from the document.
- Colors only as roles (`v.role(...)`); every new text/edge-on-fill pair in `$contrast-pairs` in both palettes and in `tests/js/test_contrast.mjs`'s `LIGHT_PAIRS` (4.5:1 text, 3:1 for a `ui`/`large` pair).
- Buttons through `ui::add_button` / `ui::add_icon_button`; `tests/js/test_button_system.mjs` must stay green.
- Icons copied verbatim from `lucide-static@0.460.0`; `tests/test_icons.cpp` checks each drawing survives Wt's XHTML filter.
- American spelling in copy. Format changed lines with clang-format 21 (`git clang-format`).
- Build `cmake --build build -j8`. e2e on port 9120, one spec file at a time, never `--repeat-each`; an `a11y-states` `-g` run includes "provisions a coach, a task"; an `admin.spec.ts` `-g` run includes "provisions a coach and a mentor".
- No CLAUDE.md edits by implementers (the controller writes it).

## Review Focus

1. **A refused instant switch must flip back.** Permission removed by another coach, sign-in ended, or the person changed elsewhere: the switch shows its stored state again, the reason is in the status region, focus stays on the switch. (Task 4 tests.)
2. **No JavaScript.** Every converted form still saves an unticked switch as off (`javaScriptEnabled: false` e2e in Tasks 2 and 4); Manage without scripts still shows Allow / Remove.
3. **Event editor's parts.** All day / Has an end time / Ends on a later day still hide and clear their fields (`part_toggle.js`, `:has(:checked)`) after the switch swap. (Task 2 e2e.)
4. **Strip at its ends and with one photo.** First photo centered and Previous `aria-disabled`; a strip that does not scroll has no arrows and no dimming. (Task 5.)
5. **Two Change buttons are distinguishable** to a screen reader ("Change display name" vs "Change password"). (Task 6.)

---

### Task 1: `ui::form_switch`, its look, and the gate

**Files:**
- Create: `src/widgets/form_switch.hpp`, `src/widgets/form_switch.cpp`, `resources/scss/_switch.scss`, `tests/test_form_switch.cpp`, `tests/js/test_switch_system.mjs`
- Modify: `resources/scss/northtown.scss` (import), `resources/scss/_variables.scss` (roles + pairs), `tests/js/test_contrast.mjs`, `tests/CMakeLists.txt`, `CMakeLists.txt` (source list)

**Interfaces:**
- Produces:
  - `class ui::form_switch : public ui::form_checkbox` — `form_switch()`; sets `role="switch"` and class `form-switch` on construction.
  - `ui::form_switch* ui::add_switch(Wt::WContainerWidget* parent, const std::string& id, const std::string& label, bool on)` — appends a `div.switch-row` holding the `form_switch` (id `id`) and a `<label for=id>` with `label` as plain text; returns the switch.
  - CSS: `.form-switch` (the input, `appearance: none`), `.switch-row`; state from `:checked`, `:disabled`, `:focus-visible`.

- [ ] **Step 1: Failing unit tests** (`tests/test_form_switch.cpp`, `Wt::Test::WTestEnvironment`): `add_switch` gives an `<input type="checkbox">` with `role="switch"` and class `form-switch`, checked state as passed; the `<label>` has `for` equal to the id and the label text; with Ajax off, `setFormData` with no values reads off (as `form_checkbox`).
- [ ] **Step 2: Run** `cmake --build build -j8 --target test_form_switch && ./build/tests/test_form_switch` — Expected: fails to compile (no header).
- [ ] **Step 3: Implement** `form_switch` and `add_switch`; `_switch.scss` draws track (2px edge) and knob (`::before`), the knob's ✓ / ✕ as an inline SVG mask or content, transition on the knob unless `prefers-reduced-motion`. New roles `switch-off-edge`, `switch-on-fill`, `switch-knob`, `switch-knob-mark` in both palettes; pairs: off edge on surface (ui, 3:1), on fill on surface (ui), knob mark on knob (ui).
- [ ] **Step 4: Gate** `tests/js/test_switch_system.mjs` (ctest `switch_system`, registered like `button_system`): fails on `form_checkbox` named in any `src/` file except `form_checkbox.hpp`, `form_switch.{hpp,cpp}`, `people_editor.cpp` (only inside `add_question_box` and its uses) and `assignee_picker.cpp`; fails on `new Wt::WCheckBox` / `WCheckBox>(` anywhere but `form_checkbox.hpp`. Until Tasks 2–4 convert callers it lists them in a temporary allow-list with a comment `// Tasks 2-4 remove these`.
- [ ] **Step 5: Run** `ctest --test-dir build -R "form_switch|switch_system|contrast|scss_no_raw_colour|button_system"` — Expected: all pass.
- [ ] **Step 6: Commit** `feat(widgets): ui::form_switch, a checkbox drawn and announced as a switch`

### Task 2: Switches in forms

**Files:**
- Modify: `src/admin/event_editor.cpp` (~382, the three part boxes), `src/admin/placed_image_field.cpp` (`add_decorative_box`, ~24-45), `src/admin/placement_form.cpp`, `src/admin/documents_admin.cpp` (~504, ~518), `src/tasks/settings_view.cpp` (~632), `resources/scss/_admin.scss` / `_forms.scss` only where a selector names the old box, `tests/js/test_switch_system.mjs` (drop these from the allow-list)
- Test: `tests/test_event_editor.cpp`, `tests/test_placed_image_field.cpp` (or the test covering `add_decorative_box`), `tests/test_documents_admin.cpp`, `tests/test_settings_view.cpp`; e2e `e2e/specs/events.spec.ts` (or wherever All day is driven), `e2e/specs/documents-admin.spec.ts`

**Interfaces:**
- Consumes: `ui::add_switch` / `ui::form_switch` (Task 1).
- Produces: the same element ids as today (`#…-decorative`, `#documents-role-<role>`, `#documents-role-everyone`, `#tasks-settings-<field>`, the event part ids), now `role="switch"`.

- [ ] **Step 1: Failing tests**: each converted control has `role="switch"` and keeps its id, `data-part-clears` / `data-part-requires` / `aria-describedby`; a box that was a `form_checkbox` given text (the event parts, documents' roles) now has a separate `<label for>` with the same words.
- [ ] **Step 2: Run** the four unit test binaries — Expected: FAIL on `role`.
- [ ] **Step 3: Convert** each to `form_switch` (keep the variable types as `ui::form_switch*`); save paths, dirty tracking and refusals unchanged.
- [ ] **Step 4: Run** the unit binaries, `ctest -R switch_system`, and e2e one file at a time: the event editor's spec (All day hides and clears the times, with and without JavaScript), `documents-admin.spec.ts`, the Board settings spec, `admin.spec.ts -g "provisions a coach and a mentor|Decorative"` — Expected: PASS.
- [ ] **Step 5: Commit** `feat(admin): form choices are switches`

### Task 3: Switches that save as they change

**Files:**
- Modify: `src/widgets/members_section.cpp` (~1165, ~1175), `src/tasks/notifications_view.cpp` (~190), `tests/js/test_switch_system.mjs`
- Test: `tests/test_members_section.cpp` (or the test that drives the notification boxes), `tests/test_notifications_view.cpp`; e2e `members.spec.ts`, `notifications.spec.ts`

- [ ] **Step 1: Failing tests**: `#notifications-show-read` (existing id) and the two task-board notification controls have `role="switch"`; changing one with Ajax still saves at once and says nothing (no live-region text); without Ajax, the card's Save still saves an off switch as off.
- [ ] **Step 2: Run** — Expected: FAIL on `role`.
- [ ] **Step 3: Convert** to `form_switch`; nothing else changes.
- [ ] **Step 4: Run** unit tests, `members.spec.ts`, `notifications.spec.ts` — Expected: PASS.
- [ ] **Step 5: Commit** `feat(account): notification settings are switches`

### Task 4: Permissions and On the site

**Files:**
- Modify: `src/admin/account_manage.cpp` (~846-1030, the grant rows), `src/admin/people_editor.cpp` (~3268, the Publish / Unpublish button), `resources/scss/_admin.scss` (`.account-manage-*` grant row layout), `tests/js/test_switch_system.mjs` (allow-list now only the permanent entries)
- Test: `tests/test_account_manage.cpp`, `tests/test_people_editor.cpp`; e2e `accounts.spec.ts`, `admin.spec.ts` (people Publish), `a11y-states.spec.ts`

**Interfaces:**
- Produces: per grant, with JavaScript a switch `#<grant>-switch-<user id>` (grants: `attendance-editor`, `drafting`, `photos`, `name-self-service`, `task-creator` — use the existing id stems of the Allow/Remove buttons, `#…-<id>`, with `-switch` appended); without JavaScript the existing Yes/No text and Allow/Remove button, unchanged ids. Person: `#<kind>-on-site-<index>` switch with label "On the site"; without JavaScript the existing Publish/Unpublish button.

- [ ] **Step 1: Failing tests (Manage)**: with Ajax, each grant row has a switch named by the row's label ("Uploading photos" …), checked as stored, and no Allow/Remove button; flipping it calls the same `set_person_grant` path and writes the same `auth_event`; a refusal (account demoted, signed out, grant not holdable) leaves the switch at its stored state, `report()`s the existing sentence and keeps focus on the switch; uploading photos while drafting is on is checked and `disabled` with the text "Included with drafting"; flipping drafting redraws the block in a new container and the uploading switch follows. Without Ajax, the rows are exactly today's (existing tests unchanged).
- [ ] **Step 2: Failing tests (people)**: with Ajax the person's form has `#staff-on-site-0` checked for a published coach and no Publish button; flipping it off unpublishes (manifest `published == false`) and announces as Unpublish did; a stale person refuses as the button did and the switch is put back. Without Ajax, Publish/Unpublish unchanged.
- [ ] **Step 3: Run** — Expected: FAIL.
- [ ] **Step 4: Implement** both through `ui::scripted_slot` (switch for a scripted visitor, today's button pair otherwise); a switch's `changed()` runs the old button's handler with the switch's new state, and on refusal sets `setChecked(stored)`.
- [ ] **Step 5: e2e**: `accounts.spec.ts` (flip drafting on and off; uploading row follows; no-JavaScript Allow still works), people Publish tests in `admin.spec.ts` updated to the switch; `a11y-states.spec.ts` new state "Manage, a permission switch refused and put back" with `present: ['#…-switch-…', '#account-manage-summary']` (use the real summary id).
- [ ] **Step 6: Run** the unit binaries, `ctest -R switch_system`, each e2e file alone — Expected: PASS.
- [ ] **Step 7: Commit** `feat(admin): permissions and On the site are switches`

### Task 5: The centered Strip gallery

**Files:**
- Modify: `src/widgets/icons.hpp` (+ `chevron_left`, `chevron_right`), `src/widgets/gallery.cpp` (~200-230), `resources/js/gallery_strip.js`, `resources/scss/_sections.scss` (~253-400)
- Test: `tests/test_icons.cpp`, `tests/test_gallery.cpp` (or the gallery widget test), `tests/js/test_gallery_strip.mjs`, e2e `public.spec.ts` (the `/e2e-galleries` strip)

**Interfaces:**
- Produces: `ui::icon::chevron_left`, `ui::icon::chevron_right`; `window.ntrGalleryStrip.currentIndex(centres, middle)` → index of the photo whose centre is nearest `middle` (pure; ties go to the lower index).

- [ ] **Step 1: Failing tests**: `test_icons` covers the two new icons; the gallery test finds the strip's controls as two `.icon-button`s with `data-gallery-step` `-1` / `1`, accessible names "Previous photo in <name>" / "Next photo in <name>" (today's words: "Previous"/"Next" + hidden " photo in <name>"), tooltips "Previous photo" / "Next photo", Previous `aria-disabled="true"`; `test_gallery_strip.mjs` checks `currentIndex` (centres `[100, 400, 700]`, middle `390` → 1; middle `0` → 0; ties → lower).
- [ ] **Step 2: Run** `ctest -R "icons|gallery|js_gallery_strip"` — Expected: FAIL.
- [ ] **Step 3: Implement**: icons; buttons via `ui::add_icon_button(slot, icon, label, tooltip)` then `data-gallery-step`, `aria-controls`; controls positioned over the track's edges, vertically centered (`.gallery-controls` absolutely positioned in the gallery, the buttons at `left`/`right`). Track: `scroll-snap-align: center`, inline padding so the first and last photo can center. Script: after each scroll settles and on load, set `.is-current` on the nearest photo's `li` (only when the track overflows; remove it otherwise); a step scrolls the next/previous photo to center. CSS: `li:not(.is-current)` at `opacity: 0.4` and `transform: scale(0.9)` only inside `.gallery-track[data-centred]` (set by the script), transition 200ms, none under `prefers-reduced-motion`.
- [ ] **Step 4: e2e** in `public.spec.ts`: on `/e2e-galleries`'s strip, the first photo is `.is-current` and centered (its box centre within 2px of the track's), Next makes the second current; with `javaScriptEnabled: false` no `.is-current`, no controls. Add an `a11y-states` entry "a strip after Next" (`present: ['.gallery-track li.is-current:nth-child(2)']`).
- [ ] **Step 5: Run** the ctest set and `public.spec.ts`, `no-sideways-scroll.spec.ts`, the a11y-states entry — Expected: PASS.
- [ ] **Step 6: Commit** `feat(gallery): a strip centers its photo, dims its neighbours, and has edge arrows`

### Task 6: My account's rows

**Files:**
- Modify: `src/widgets/sign_in_methods.cpp` (`add_sign_in_rows`, ~207-330; `"Unlink Google"`/`"Remove password"` labels ~59-61), `src/widgets/members_section.cpp` (~877-935 the Signing in card; ~1336-1400 Dates and times), `resources/scss/_account.scss` (or the file holding `.signin-card`)
- Test: `tests/test_sign_in_methods.cpp`, `tests/test_members_section.cpp`; e2e `members.spec.ts`, `no-sideways-scroll.spec.ts`

**Interfaces:**
- Produces: `.signin-grid` (three columns: `.signin-label`, `.signin-value`, `.signin-actions`), rows in order Display name, Password, Google; `.prefs-grid` for Dates and times (two columns). Ids kept: `#signin-name`, `#change-name-open`, `#change-password-open`, `#change-password-link`, `#signin-google-status`, and every existing button/link id.

- [ ] **Step 1: Failing tests**: the card's rows read label "Display name" / value the name / button "Change" whose accessible name is "Change display name"; "Password" / "Set" (or "Not set" with the existing coach note) / "Change" named "Change password" and, only when `offer.remove_password()`, "Remove" named "Remove password"; "Google" / "Linked to <address>" or "Not linked" / "Link" named "Link Google sign-in" or "Remove" named "Remove Google sign-in". No-JavaScript links say the same short words with the same names. The unlink popup's question reads "Remove Google sign-in?" and its action "Remove Google sign-in" (my ruling of the spec's open wording: match the button). Dates and times: `Clock` and `Date order` labels each in `.prefs-grid` beside their select.
- [ ] **Step 2: Run** — Expected: FAIL.
- [ ] **Step 3: Implement** the grid (one container per row's three cells, `display: contents` rows or a flat grid); `.signin-actions` is `display: flex; gap: 0.5rem; flex-wrap: wrap`; below 48rem (`@container` on the card, or the media query the card already uses) the grid is two columns and `.signin-actions` is `grid-column: 2`. Short words through `ui::set_button_label(button, "Change", "display name")` etc.
- [ ] **Step 4: Run** the unit tests, `members.spec.ts` (update text/role lookups to the new names), `no-sideways-scroll.spec.ts`; add a check in `members.spec.ts` that the two Change buttons' left edges are equal at 1280px and at 390px.
- [ ] **Step 5: Commit** `feat(account): Signing in and Dates and times as aligned rows`

### Task 7: Edit lands on the spot

**Files:**
- Modify: `src/admin/needs_input.hpp/.cpp` (`needs_input_hit` + `anchor`), `src/admin/editor_anchors.hpp` (+ `page_details_anchor`), `src/admin/page_editor.cpp` (the Page details block's id), `src/admin/worklist_pages.cpp` (~71, ~119)
- Test: `tests/test_needs_input.cpp`, `tests/test_worklist_pages.cpp` (or the dashboard test covering those lists), `tests/test_page_editor.cpp`; e2e `admin.spec.ts` (`-g` Needs input / Missing descriptions)

**Interfaces:**
- Produces: `needs_input_hit::anchor` (`std::string`, empty for the editor's top); `inline constexpr std::string_view admin::page_details_anchor = "page-details";`

- [ ] **Step 1: Failing tests**: a marker in a page's title gives `anchor == "page-details"`; in section id 12's body, `"section-12"`; in a robot, sponsor or event, `""`; in a draft, the first marked section of the draft (`section-<id>` or `section-new-<n>`), else `page-details` for a page's details, else `""`. The page editor draws an element with id `page-details` around Page details. The Needs input list's Edit href ends `#section-12` for that hit; Missing descriptions' Edit href is `edit_path + "#" + use_anchor(ref)` (no `#` when `use_anchor` is empty).
- [ ] **Step 2: Run** — Expected: FAIL.
- [ ] **Step 3: Implement**: `add_hit` takes the anchor; the section loop passes `section_anchor(section.id)`; page details pass `page_details_anchor`; `needs_input_in_draft` gains a sibling returning the first marked place's anchor. Links: `ui::page_link(path)` with `"#" + anchor` appended to `ui::bookmark_url(path)` (as the attendance fragments do).
- [ ] **Step 4: e2e** in `admin.spec.ts`: from `/admin/worklists/needs-input`, Edit on a section's marker opens the editor with that section open and `.use-highlight` on it; from `/admin/worklists/descriptions`, Edit lands on the place.
- [ ] **Step 5: Run** unit tests and the e2e file with its provisioning test — Expected: PASS.
- [ ] **Step 6: Commit** `feat(admin): a worklist's Edit lands on the spot`

### Task 8: Gate tidy and the whole suite

- [ ] **Step 1:** `tests/js/test_switch_system.mjs` allow-list holds only the permanent entries; `ctest -R switch_system` passes.
- [ ] **Step 2:** `docs/known-issues.md`: a line under Popups / forms that a switch is a checkbox (forced-colors draws a checkbox), if that is how it renders under `forced-colors: active` — check in Chromium with `forcedColors: 'active'` and record what is seen.
- [ ] **Step 3:** Full `ctest --test-dir build` — Expected: all pass. (The controller runs the full e2e.)
- [ ] **Step 4: Commit** `chore: the switch gate's allow-list holds only the kept checkboxes`
