# Dark theme (project B) — design

The second of three projects from the partner's 2026-11-24 findings (A: quick fixes, merged;
B: this; C: media worklists and an asset picker).

## Intent

The light theme is too bright for some people in some light, and other people need a light
theme to read comfortably. Browsers expose a dark/light preference for this reason, and the
partner treats it as close to an accessibility feature. So the site gets a dark theme with the
**same polish as the light one, everywhere**. That covers the public pages, sign-in and
members, every admin screen and the whole task board, including their error, empty, draft,
warning and focus states. It is a second first-class palette, not an inversion filter.

A visitor chooses **Dark, Auto or Light** from a switch in the footer. **Auto is the default**
and follows the device's `prefers-color-scheme`. The choice is **per device (per browser)**: it
is not tied to an account and does not follow someone across devices. An account-level
preference may come later and is out of scope here.

## Goals

- Every screen and state readable and coherent in both themes. The same rules hold in each:
  4.5:1 body text (3:1 large text and UI), focus always visible, never colour alone.
- The switch **works without JavaScript**, as every other control on this site does.
- **No flash of the wrong theme**, either on first paint or on later navigations.
- The build's contrast gate and the axe sweeps cover **both** palettes, so a dark regression
  fails the build the way a light one does today.

## Non-goals

- A per-account theme setting (see Intent).
- More than two palettes (no high-contrast or sepia theme). Forced-colours mode keeps working
  as it does today; it is the OS's own high-contrast path.
- Print styles.
- Theming Wt's own built-in widget CSS beyond what this site already overrides.

## Anti-goals (would make this a failure even if it "works")

- **A dark theme that is visibly second-class**: a screen, state or control that only looks
  right in light, a contrast pair nobody checked, or a focus ring that disappears on dark.
- **A switch that vanishes or does nothing for a no-JavaScript visitor.**
- **The QR code inverting.** It must stay literal black on white in both themes (CLAUDE.md:
  a theme token inherited onto it inverts the code).
- **A visible flash of light before dark** (or the reverse) on a page load.
- **An open redirect.** The no-JavaScript switch returns the visitor to where they were, and
  must only ever return to a path on this site.

## Approaches considered (the switch)

- **A. Script-only switch remembered in the browser.** A small head script applies the saved
  choice before paint, and the footer controls are buttons. Without JavaScript the switch is
  hidden and the visitor gets Auto. This is the smallest change, but a no-JavaScript visitor
  cannot override their device setting.
- **B. A switch that works with or without JavaScript, remembered in a cookie. Chosen by the
  partner.** The three controls are real links. Without JavaScript, following one sets a
  cookie and returns the visitor to the same page, now in that theme. The server writes the
  current theme onto `<html>` in the page it sends, so even the first paint is right. With
  JavaScript, the same links switch instantly without a reload and update the cookie.

Chosen because the site treats no-JavaScript visitors as first-class (the upload instructions,
the password toggle and the nav all work without it), and a theme switch that silently
disappears for them would be the exception.

## Decided design

### Colours become roles

Every colour reference in `resources/scss/` is a fixed Sass value today: about 150 uses, mostly
of raw palette names (`$white`, `$ink`, `$purple-pale`, `$surface`, `$brand-purple`). These
become **semantic roles** (page background, body text, surface, link, border, muted text, focus
ring, on-purple text, warning, and so on). Each role is emitted as a CSS custom property with a
light value and a dark value. Components use the roles and never a raw palette colour.

- Both palettes are computed in Sass through the existing `contrast.ensure-contrast`, so a
  palette edit that breaks AA changes the emitted colour rather than shipping a failing one.
  That is the same guarantee light has today.
- Emission:
  - light on `:root`;
  - dark under `@media (prefers-color-scheme: dark)` for `:root:not([data-theme='light'])`;
  - dark again for `:root[data-theme='dark']`.

  Auto is the absence of `data-theme`. `color-scheme` is set to match, so native form
  controls and scrollbars follow.
- **The contrast gate** (`tests/js/test_contrast.mjs`, run by `ctest`) verifies **every
  declared pair in both palettes**. Its `EXPECTED_PAIRS` discipline (a vanished pair fails the
  gate) extends to the dark set.

### The dark palette

The exact colours are the builder's call, measured rather than eyeballed, within these
constraints:

- Not pure black. Use a dark neutral page background with a slightly lifted surface for cards
  and panels, so cards still read as cards.
- The brand purple stays recognisably the brand. On dark it is a **lighter** purple for text
  and links, which is the mirror of today's rule that body-size purple on white must be the
  darker `$brand-ink`.
- The footer and the header's member area are distinct from the page in both themes. The
  footer is already ink-dark in light, so in dark it needs its own separation, by tone or a
  border.
- Warning, danger, draft-banner and error states keep their meaning on dark, and are still
  never signalled by colour alone.

### The switch

- In the footer, labelled **Theme**, with three choices in the order **Dark · Auto · Light**.
  The current one is marked for assistive technology (`aria-current="true"`) and visibly. Each
  is a real link to `/theme/<dark|auto|light>?return=<current path>`.
- **Without JavaScript:** `/theme/<choice>` is answered by a stateless `Wt::WResource`
  mounted the way `/attachment/` is. *(Builder's call: no Wt session is created just to set a
  cookie.)* It does two things:
  1. It sets a long-lived cookie (`auto` clears it).
  2. It answers `303 See Other` to `return`.

  `theme` joins `paths::claimed_prefixes`, and the seed loader then refuses a page slugged
  `theme`.
- **`return` is the current path plus its query string.** *(Builder's call.)* Keeping the
  query keeps state such as a task-board filter across a switch. The fragment never reaches
  the server and is not carried. The guard is applied after percent-decoding, and accepts
  only a value that starts with exactly one `/` and contains no backslash and no `://`.
  Anything else, including a missing `return`, goes to `/`:
  - `//host`
  - `/\host`
  - `/%5Chost`
  - `/%2F%2Fhost`
  - `https:…`

  The guard is a pure function with unit tests. A `return` to a page that has since become a
  404, or that the visitor can no longer reach, is not special-cased: they get that page's
  ordinary response, exactly as if they had reloaded it.
- **The server applies the cookie when a session starts.** The app reads the cookie in its
  constructor and sets `data-theme` on `<html>` (`WApplication::setHtmlAttribute`) for `dark`
  or `light`, and leaves it off for Auto. An unknown cookie value is treated as Auto. The
  no-JavaScript round trip lands as a fresh full-page request, and `wt_config`'s
  `reload-is-new-session` is `true`, so it renders with the new value. *(Builder's call, and
  the builder confirms it with the e2e round-trip test below. If Wt ever reuses the session
  there, the fix is to re-read the cookie on each internal-path change.)*
- **With JavaScript:** the three links are plain anchors with real `href`s, **not** Wt
  internal-path anchors. A standalone script, `resources/js/theme.js`, loaded the way
  `nav.js` and `tooltip.js` are, intercepts their clicks with `preventDefault` and stops
  propagation, so Wt's own link handling never sees them and no server round trip happens.
  *(Builder's call.)* The script sets or removes `data-theme` on `<html>`, writes the same
  cookie, and updates the current marker. The cookie is therefore not `HttpOnly`. It holds no
  secret, only one of three words. `SameSite=Lax`, `Path=/`.

### Images and fixed-colour content

- **Sponsor logos sit on a fixed light plaque in both themes** (the partner's idea), so a logo
  with a transparent background always looks the way its owner designed it. The plaque's edge
  fades softly into the page rather than ending in a hard box, so it reads as a deliberate
  frame. In light the plaque is barely distinguishable from the page; that is fine.
- **The plaque is for sponsor logos only.** *(Builder's call.)* Every other image on the site
  (staff, alumni, robots, page photos, task attachments) is a photograph and is left as it is.
  If a later screen shows logos, it reuses the same class.
- **The QR code stays literal black on white** in both themes, on its own white quiet zone,
  with no inherited role colour.

### Literal colours, shadows and the no-raw-colour rule

Shadows and dividers become roles too. *(Builder's call.)* A dark shadow on a dark page is
invisible, so dark elevation comes from a lifted surface tone or a subtle border instead.
Four literal `rgb`/hex colours remain outside `_variables.scss` today, and they go the same
way. A **gate** enforces the rule: the contrast test (or a sibling `ctest`) fails on any hex,
`rgb()`/`rgba()` or named colour in `resources/scss/` outside the variables file. The QR code's
fixed black and white and the forced-colours system keywords (`CanvasText` and the like) are
allow-listed by name.

### Testing

- `ctest`: the contrast gate over both palettes.
- e2e: the axe route sweep (`a11y.spec.ts`) and the state registry (`a11y-states.spec.ts`)
  run in **both** colour schemes. Playwright's `colorScheme` emulation reaches Auto→dark, and
  a forced `data-theme` covers the override paths.
- e2e tests for the switch:
  - without JavaScript, each choice round-trips to the same page with the right
    `data-theme` and current marker;
  - with JavaScript, it switches without a navigation;
  - the choice survives a reload;
  - Auto follows an emulated scheme change;
  - the `return` guard refuses `//evil.org`, `https://evil.org` and `/\evil.org`.
- A no-flash check: a page loaded with the dark cookie has `data-theme="dark"` on `<html>` in
  the server's HTML itself, before any script runs.
- The QR code's pixels stay black on white under dark.
- **The roles refactor proves "no visual change" by the compiled CSS.** *(Builder's call; no
  screenshot baselines.)* Before the refactor, the computed light colour of every property is
  captured from `build/resources/css/northtown.css`. After it, with no `data-theme` and a light
  scheme, every resolved value must be identical. A small script does this and is run in that
  task. It is not kept as a permanent test.

## Left to the builder

- The dark palette values, the full role names, and how the Sass emits them, within the
  constraints above.
- The cookie's name and lifetime (long-lived, a year or so).
- The switch's exact visual form: three text links or a segmented control, as long as each is a
  real link and the current one is marked.
- How the plaque's fade is drawn.
- How the a11y specs are parametrised over the two schemes.
- How the work is split into tasks. **Suggested:** roles in light first, with no visual change
  (a refactor the existing gates prove); then the dark palette and gate; then the switch; then
  images and polish.
