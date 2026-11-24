# Dark Theme Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A dark palette with the same polish as the light one, everywhere, chosen per device from a Dark · Auto · Light switch in the footer that works with or without JavaScript.

**Architecture:** Every colour becomes a semantic role: a CSS custom property with a light value on `:root` and a dark value under `prefers-color-scheme` / `[data-theme='dark']`, both computed through `contrast.ensure-contrast`. A stateless `WResource` at `/theme/<choice>` sets a cookie and 303s back. The app writes `data-theme` on `<html>` at session start, and `theme.js` switches in place when scripting is on.

**Tech Stack:** C++23, Wt 4.15, Dart Sass, Node (contrast and lint gates), Catch2, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-11-24-dark-theme-design.md`

## Global Constraints

- Choices are exactly `dark`, `auto` and `light`, shown in the order **Dark · Auto · Light**, in a footer group labelled **Theme**. The current choice carries `aria-current="true"` and a non-colour visual mark.
- Cookie `northtown_theme`, values `dark` or `light` (`auto` deletes it), `Path=/`, `SameSite=Lax`, `Max-Age=31536000`, not `HttpOnly`, `Secure` when the connection is.
- `<html data-theme="dark|light">`, absent for Auto. An unknown or malformed cookie value is Auto.
- CSS emission:
  - light on `:root`;
  - dark under `@media (prefers-color-scheme: dark) { :root:not([data-theme='light']) }`;
  - dark again on `:root[data-theme='dark']`;
  - `color-scheme` matches each.
- Every contrast pair is declared, emitted and gated in both palettes: 4.5:1 normally, and 3:1 for names containing `large`, `ui` or `focus`.
- No hex, `rgb()`/`rgba()`/`hsl()` or named colour in `resources/scss/` outside `_variables.scss` and `_contrast.scss`. Allow-listed: forced-colours system keywords (`CanvasText`, `Canvas`, `LinkText`, `Highlight`, `ButtonText`, `ButtonFace`, `GrayText`), `transparent`, `currentColor`, `inherit`, and the QR's literal black and white under `.claim-qr`.
- The QR code stays literal black on white in both themes.
- `return` guard: percent-decode once, then accept only a value that starts with exactly one `/` and contains no `\` and no `://`. Otherwise use `/`. The query string is kept; there is no fragment.
- `theme` joins `paths::claimed_prefixes` (12 entries); CLAUDE.md's count and list are updated to match.
- Shared utilities (CLAUDE.md) apply: `ui::set_plain_text` and friends for text, `status_region` for outcomes, `text.hpp` for strings, and the icon helpers if any icon is used.
- The testing rules (CLAUDE.md) apply:
  - see each new test fail against the unfixed code;
  - `touch` restored files before rebuilding;
  - any control or state reached only by a click or a setting gets an `a11y-states.spec.ts` entry.

## Review Focus

1. **Windows high-contrast (forced colours) with `data-theme="dark"` set.** System colours win, and the switch's current choice is still distinguishable without colour. Test in Task 4.
2. **The focus ring on dark pages and dark surfaces** stays visible, at 3:1 or better against both. This is gated as the `focus` and `focus-surface` pairs in Task 2.
3. **A tampered cookie** (`DARK`, `dark;x`, `light ` with a trailing space, 4 KB of junk, empty) renders as Auto and never crashes or reflects the value. Test in Task 3.
4. **A scripted visitor who switches, then navigates inside the app** (Wt's in-session path change, no reload) keeps the theme, because nothing re-renders `<html>` and wipes the attribute. Test in Task 4.
5. **Auto while the device changes scheme with the page open** follows without a reload, and an explicit Dark or Light does not follow. Test in Task 2 (Auto) and Task 4 (explicit).

---

### Task 1: Colours become roles, light only, no visual change

**Files:**
- Modify: `resources/scss/_variables.scss` (role map and emission), every `resources/scss/_*.scss` that uses a palette value, and `resources/scss/northtown.scss`.
- Create: `tests/js/test_no_raw_colour.mjs`. Add a `ctest` entry `scss_no_raw_colour` in `tests/CMakeLists.txt` beside `contrast_css`.
- Create, uncommitted, in the plan workspace: a one-off `compare-css.mjs`.

**Interfaces:**
- Produces:
  - a Sass function `v.role($name)` that returns `var(--color-#{$name})`, erroring on an unknown name;
  - a map `$roles-light` from role name to colour;
  - `@mixin emit-roles($map)`, which writes `--color-<name>: <value>;` for each entry.

  Task 2 adds `$roles-dark` with **the same keys**. Role names cover:
  - page background, body text, muted text, link, link on surface, surface, raised surface (menus and popovers: today's `$white` on `_tasks.scss:204/631`), border, divider;
  - purple fill, text on purple, pale purple and text on it (the member area), footer background and text;
  - warning ink and tint, danger;
  - focus ring;
  - shadow (today's `rgba(0,0,0,.2)`) and grid line (today's `rgba(0,0,0,.08)`).

  The implementer names them and lists them in the report.

- [ ] **Step 1: Raw-colour gate test.** `test_no_raw_colour.mjs` scans every `resources/scss/_*.scss` except `_variables.scss` and `_contrast.scss`. It strips `//` and `/* */` comments, then fails, naming file and line, on:
  - `#[0-9a-f]{3,8}\b`;
  - `\b(rgba?|hsla?)\(`;
  - a CSS named colour used as a value (`white`, `black`, `red` … from a list; `white-space` is not a value).

  Allow-list as in Global Constraints. It must currently FAIL on `_tasks.scss:207,410,411,635` and on every `v.$white`/`v.$ink`/… use, because raw palette variables are banned outside `_variables.scss` too. Every `v.$<palette name>` reference counts as raw; `v.role(...)`, spacing, type and breakpoint variables are fine.
- [ ] **Step 2:** `ctest --test-dir build -R scss_no_raw_colour` → FAIL.
- [ ] **Step 3: Capture the baseline.** Copy `build/resources/css/northtown.css` to the workspace as `before.css`.
- [ ] **Step 4: Implement.**
  - Define `$roles-light` from today's values. The contrast-adjusted ones come from the existing `$pair-*` results.
  - Emit the roles on `:root` with `color-scheme: light`.
  - Replace every palette use in components with `v.role(...)`. Keep the `$pair-*` declarations and `emit-contrast-pairs` working unchanged.
- [ ] **Step 5: Prove no visual change.** `compare-css.mjs`:
  1. Parses `before.css` and the new CSS into (selector, property) → value.
  2. Resolves each `var(--color-x)` from the new `:root` declarations.
  3. Normalises colours to `rgb(r g b / a)`.
  4. Asserts every declaration is identical and none was added or lost.

  Run it and paste its output in the report.
- [ ] **Step 6:** `ctest` → all pass, including `scss_no_raw_colour` and `contrast_css`; `cd e2e && npm test` → all pass.
- [ ] **Step 7: Commit:** `refactor(css): colours are roles, so a second palette can swap them`.

### Task 2: The dark palette, its gate, and axe in both schemes

**Files:**
- Modify: `resources/scss/_variables.scss` (`$roles-dark`, dark pairs, emission), components only where dark needs a different *treatment* (elevation by surface tone or border instead of shadow), `tests/js/test_contrast.mjs`, `e2e/specs/a11y.spec.ts`, `e2e/specs/a11y-states.spec.ts`.
- Create: `e2e/specs/theme-auto.spec.ts`.

**Interfaces:**
- Consumes: Task 1's `$roles-light`, `emit-roles` and `v.role`.
- Produces: `$roles-dark`, with the same keys as `$roles-light` (a Sass `@error` if the key sets differ). Every `$pair-*` gets a `$pair-dark-*` twin, emitted as `--pair-dark-<name>-fg/bg`. New pairs in both palettes:
  - `focus`: ring on page background;
  - `focus-surface`: ring on surface;
  - `ui-border`: form-control border on background, 3:1.

- [ ] **Step 1: Failing tests.**
  - `test_contrast.mjs`: `EXPECTED_PAIRS` lists every light name and every `dark-` name, plus `focus`, `focus-surface` and `ui-border`. The threshold rule becomes 3:1 for names containing `large`, `ui` or `focus`.
  - `theme-auto.spec.ts`:
    - with `colorScheme: 'dark'`, `/` has `getComputedStyle(document.body).backgroundColor` equal to the resolved `--color-<page background>` dark value, and `color-scheme` is `dark`;
    - with `'light'`, the light value;
    - Review Focus 5: on one page, `page.emulateMedia({ colorScheme: 'dark' })` after load changes the body background without a reload.
  - The QR test, extended in `members.spec.ts` or new here: under dark, the claim QR's rendered rect fills compute to black and its background to white.
  - The a11y sweeps: wrap `a11y.spec.ts`'s route loop and `a11y-states.spec.ts`'s state loop in `for (const scheme of ['light', 'dark'] as const)` with `test.use({ colorScheme: scheme })` inside a `describe`, and put the scheme in each test title.
- [ ] **Step 2:** `ctest -R contrast_css` → FAIL (pairs missing). `npx playwright test theme-auto` → FAIL.
- [ ] **Step 3: Implement the dark palette.** Constraints from the spec:
  - not pure black; the surface is lifted from the page;
  - the brand purple is lighter for text and links;
  - the footer and member area are distinct from the page by tone or a border;
  - warning and danger keep their meaning;
  - dark shadow roles become a border or tone treatment.

  Emit as in Global Constraints. Put both palettes' values and measured ratios in a comment table, in the style of the existing palette comment.
- [ ] **Step 4:** `ctest` → pass; full e2e (now roughly twice the a11y tests) → pass. Fix every dark axe failure in the palette or in a component treatment, never with an exclusion.
- [ ] **Step 5: Commit:** `feat(css): a dark palette, held to the same contrast and axe gates as light`.

### Task 3: The server side — cookie, `/theme/` resource, `data-theme` at session start

**Files:**
- Create: `src/theme.hpp` (pure, no Wt), `src/theme_resource.hpp/.cpp`, `tests/test_theme.cpp`, and `e2e/specs/theme.spec.ts` (no-JavaScript cases).
- Modify:
  - `src/paths.hpp` (`theme_prefix = "/theme/"` and `claimed_prefixes` to 12);
  - `src/main.cpp` (`server.addResource` beside `attachment_prefix`);
  - `src/northtown_app.cpp` (read the cookie in the constructor);
  - `tests/CMakeLists.txt`;
  - `CLAUDE.md` (prefix count and list).

**Interfaces:**
- Produces in `src/theme.hpp`, namespace `theme`:
  - `enum class choice { dark, auto_, light };`
  - `std::optional<choice> parse_choice(std::string_view)`: exact lowercase `dark`/`auto`/`light`; anything else is `nullopt`.
  - `choice from_cookie(const std::string* raw)`: null or unparseable gives `auto_`.
  - `std::string_view attribute_value(choice)`: `"dark"`, `""` or `"light"`.
  - `std::string safe_return(std::string_view raw)`: the guard.
  - `inline constexpr std::string_view cookie_name = "northtown_theme";`
- Produces: `theme_resource`, a `Wt::WResource` handling `GET /theme/<choice>?return=…`.
  - Unknown choice: 404.
  - `dark`/`light`: sets the cookie (attributes per Global Constraints).
  - `auto`: expires it.
  - Then 303 to `safe_return(return)`.

- [ ] **Step 1: Failing unit tests** (`[theme]`):
  - `parse_choice`: accepts the three, and refuses `DARK`, `dark `, `""` and `dark;x`.
  - `from_cookie`: `nullptr`, `"DARK"`, `"dark;x"`, `"light "`, a 4096-char string and `""` → `auto_`; `"dark"` → `dark` (Review Focus 3).
  - `safe_return`:
    - kept as given: `/`, `/tasks`, `/tasks?filter=mine&x=1`, `/robots/ritter-critter-2022`;
    - → `/`: `""`, `//evil.org`, `/\evil.org`, `/%5Cevil.org`, `/%2F%2Fevil.org`, `/%2f/evil.org`, `https://evil.org`, `http:/evil.org`, `evil.org`, `/a://b`;
    - an invalid percent sequence such as `/%zz` → `/`.
  - `paths::claimed_prefixes` contains `/theme/`, and the seed loader refuses slug `theme` (extend the existing reserved-slug test).
- [ ] **Step 2:** build → FAIL.
- [ ] **Step 3: Implement.**
  - The resource sets `Set-Cookie` and `Location` on the `Http::Response` directly. `Secure` mirrors how `auth::make_session_cookie` decides it.
  - Constructor: when `from_cookie(env.getCookie(cookie_name))` is not `auto_`, `setHtmlAttribute("data-theme", …)`.
- [ ] **Step 4: Failing, then passing, e2e** (`theme.spec.ts`, no-JavaScript context via `markUnscripted` and `javaScriptEnabled: false`):
  - `GET /theme/dark?return=/sponsors` returns 303 with `Location: /sponsors` and the cookie;
  - following it, `/sponsors`'s **raw response HTML** (`page.request.get`, not the DOM) has `<html` … `data-theme="dark"`. This is the no-flash check;
  - `/theme/auto` clears it, and the next page has no `data-theme`;
  - `/theme/dark?return=//evil.org` → `Location: /`;
  - `/theme/purple` → 404;
  - a page requested with `Cookie: northtown_theme=<4 KB junk>` renders with no `data-theme` and status 200.
- [ ] **Step 5:** `ctest` and full e2e → pass.
- [ ] **Step 6: Commit:** `feat(theme): a cookie the server honours, and a /theme/ link that sets it`.

### Task 4: The footer switch and `theme.js`

**Files:**
- Create: `src/widgets/theme_switch.hpp/.cpp`, `resources/js/theme.js`, `tests/test_theme_switch.cpp`.
- Modify:
  - `src/widgets/site_shell.cpp` (footer);
  - `resources/scss/_layout.scss` (switch styles, using roles);
  - `e2e/specs/theme.spec.ts`;
  - `e2e/specs/a11y-states.spec.ts`.

**Interfaces:**
- Consumes: `theme::choice`, `theme::cookie_name`, and `theme::from_cookie` (Task 3).
- Produces:
  - `std::unique_ptr<Wt::WContainerWidget> ui::make_theme_switch(theme::choice current, const std::string& return_path)`. It renders a `<nav aria-label="Theme">` (or a labelled group) holding three plain `<a>` with `href="/theme/<c>?return=<urlencoded return_path>"`, text Dark, Auto and Light, and `data-theme-choice="<c>"`. The current one has `aria-current="true"`.
  - The links are **plain hrefs, not Wt internal-path anchors**, and they are rebuilt with the current internal path whenever it changes, so `return` stays true.

- [ ] **Step 1: Failing unit test** (`WTestEnvironment`):
  - the three links render in order Dark, Auto, Light;
  - each `href` is as above, with `return_path` `/tasks?x=1` percent-encoded;
  - only the current choice has `aria-current="true"`;
  - the link text is plain, not markup.
- [ ] **Step 2: Failing e2e** (scripted):
  - clicking Dark sets `<html data-theme="dark">` with **no navigation** (`page.on('framenavigated')` sees none);
  - the cookie is `dark`, and `aria-current` moves;
  - reload → still dark;
  - Auto removes the attribute, and Light sets `light`;
  - Review Focus 4: switch to Dark, then follow a site nav link (an in-session path change) → `data-theme` is still `dark`;
  - Review Focus 5 (explicit): with Light chosen, `emulateMedia({ colorScheme: 'dark' })` leaves the background light;
  - Review Focus 1: `emulateMedia({ forcedColors: 'active' })` with Dark chosen → the current link's computed `text-decoration` or `font-weight` differs from the others.

  Without JavaScript, each link round-trips to the same path with the right marker, extending Task 3's spec.
- [ ] **Step 3: Implement.**
  - `site_shell` builds the switch from the session's `theme::choice` and rebuilds it on `internalPathChanged`.
  - `theme.js` is loaded with `require()` like `nav.js`. It delegates clicks on `[data-theme-choice]`, calls `preventDefault()` and `stopPropagation()`, sets or removes `data-theme`, writes `document.cookie` with the Global Constraints attributes (`Secure` when `location.protocol === 'https:'`), and moves `aria-current`.
  - The current choice gets a visible non-colour mark (bold plus underline, or a check).
- [ ] **Step 4:** a11y-states entries:
  - "footer theme switch with Dark chosen" (`present: ['[data-theme-choice="dark"][aria-current="true"]']`);
  - the same for Light under a dark device scheme.
- [ ] **Step 5:** `ctest` and full e2e → pass.
- [ ] **Step 6: Commit:** `feat(theme): a Dark · Auto · Light switch in the footer, with and without JavaScript`.

### Task 5: Sponsor plaques and the polish pass

**Files:**
- Modify:
  - `src/widgets/sponsors_section.cpp` (class `sponsor-logo-plaque` on the logo wrapper);
  - `resources/scss/_sections.scss`;
  - any component whose dark rendering the pass finds wanting;
  - `docs/known-issues.md`;
  - `README.md` (the theme switch and cookie, briefly).

- [ ] **Step 1: Failing e2e:**
  - under dark, each sponsor logo's plaque computes the same background as under light;
  - the plaque's edge is a gradient or a soft shadow (it has a non-`none` `box-shadow`, or a `mask`/gradient background), not a hard border only.
- [ ] **Step 2: Implement the plaque.** It uses a fixed light role, `plaque`, which is the same in both palettes and is declared in both role maps with the same value.
- [ ] **Step 3: Polish pass.**
  - Screenshot every published route and every a11y-states state at 1280 and 320, dark and light, into the plan workspace.
  - Look at each one, then fix anything that reads as second-class in dark: cards without separation, invisible dividers, harsh pure-white boxes, unreadable disabled controls, tooltips without an edge.
  - List each fix in the report, with before and after screenshot paths.
- [ ] **Step 4: Docs.**
  - `docs/known-issues.md`: the cookie is not `HttpOnly` and why; Wt-built-in CSS is not themed; the `reload-is-new-session` dependency for the no-JavaScript round trip; the theme is per device.
  - CLAUDE.md "Shared utilities": a short paragraph on roles (`v.role`, both palettes, the raw-colour gate).
- [ ] **Step 5:** `ctest` and full e2e → pass, twice.
- [ ] **Step 6: Commit:** `feat(theme): sponsor logos on a fixed plaque; dark polish across every screen`.
