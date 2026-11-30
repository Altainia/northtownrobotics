# Northtown Robotics — Style Guide

This is the reference for the visual system used to rebuild `northtownrobotics.com` in
Wt. It documents what the code in `resources/scss/` actually does — not a design
aspiration — plus the accessibility rules the whole site is built to.

Source of truth for every number below:

- `resources/scss/_variables.scss` — the palette, spacing, type, and the derived
  contrast-safe pairs.
- `resources/scss/_contrast.scss` — `ensure-contrast()`, the function that derives those
  pairs at compile time.
- `tests/js/test_contrast.mjs` — the post-build gate that re-verifies the compiled CSS.
- `docs/superpowers/specs/2026-07-30-public-site-recreation-design.md` — the design spec
  this guide was commissioned from.

**Read this before the rest of the file.** This guide was written partway through
sub-project 1, when only `_contrast.scss`, `_variables.scss` and a minimal
`northtown.scss` existed. It was deliberately forward-looking: where a component's CSS or
markup did not exist yet, it said so and named the variable that component was expected to
draw on, rather than inventing class names not in the repository. **Everything it described
as pending has since shipped**, and each such note is now marked inline as historical rather
than deleted, because the *intent* it records is still the design and the notes explain why
a variable exists.

Shipped since: `_fonts.scss`, `_base.scss`, `_layout.scss`, `_forms.scss`, `_sections.scss`,
`_members.scss` and `_admin.scss`; `src/widgets/`; the self-hosted WOFF2 files in
`resources/fonts/`; the contact form; and the axe-core sweep. Treat any remaining
future-tense phrasing as a record of what was planned, not a statement about the tree.

Reference screenshots of the live site (`/`, mobile `/`, `/sponsors`) were captured to
`/tmp/ntr-shots/` while writing this guide, per the task brief. They are not committed —
the live site's gallery section contains student photographs, and this repository never
stores those.

## 1. Palette

Every color declared in `_variables.scss`, with its role and its measured WCAG 2.0
contrast ratio against white, `$surface` (`#f7f7f7`), and `$ink` (`#161616`). Ratios are
symmetric (contrast doesn't care which color is "foreground"); whether a given pairing
*passes* depends on which one is actually used as text and at what size — see §2 and §3.

All ratios below were computed with the node one-liner in the task brief and cross-checked
against the compiled `resources/css/northtown.css`; the exact output is in the task
report.

| Variable | Hex | Role | vs white | vs `$surface` | vs `$ink` |
|---|---|---|---|---|---|
| `$brand-purple` | `#957acc` | Surfaces, fills, borders, large display type | 3.54:1 | 3.30:1 | 5.11:1 |
| `$brand-ink` | `#8565c4` | Body-size purple text on light backgrounds | 4.51:1 | 4.21:1 | 4.01:1 |
| `$purple-tint` | `#ac98d8` | Non-text decorative use only | 2.55:1 | 2.38:1 | 7.10:1 |
| `$purple-pale` | `#ded7f0` | Text on dark (footer) surfaces | 1.39:1 | 1.30:1 | 13.00:1 |
| `$ink` | `#161616` | Body text; text on purple surfaces | 18.10:1 | 16.89:1 | — |
| `$surface` | `#f7f7f7` | Off-white section background | 1.07:1 | — | 16.89:1 |
| `$white` | `#ffffff` | Page background, card background | — | 1.07:1 | 18.10:1 |
| `$muted` | `#5e5e5e` | Secondary/caption text | 6.48:1 | 6.05:1 | 2.79:1 |

A ratio alone doesn't tell you whether a pairing is *used* anywhere — `$brand-ink` vs
`$ink` (4.01:1) is in the table because both are declared colors, not because purple
text is ever drawn on an ink background anywhere in the system. §2 and the "approved
pairings" table in §8 are the parts that describe actual usage.

### AA thresholds, for reference

WCAG 2.0 §1.4.3: normal text needs **4.5:1**; text that is at least 18pt (24px) regular
weight, or 14pt (18.67px) bold, needs only **3:1** ("large text"). Non-text UI components
(icon glyphs, control borders — not the text inside them) need 3:1 under §1.4.11, a WCAG
**2.1** success criterion — the ratio is the same 3:1 this guide uses elsewhere, but it was
introduced a version after the 2.0 text-contrast criteria cited alongside it here.
`_contrast.scss` encodes both thresholds exactly in px to avoid floating-point boundary
misses (`_required-ratio()`).

## 2. The purple rule

Stated plainly, because it governs every other decision in this document:

- **`#957acc` is a surface color.** Use it for fills, borders, and large display type.
  Never use it as body-size text.
- **Body-size purple text is `#8565c4`** (`$brand-ink`), not `#957acc`. Same hue, visually
  near-identical, and it clears AA where `#957acc` doesn't.
- **Text on a purple surface is `#161616`** (`$ink`), never white. This is the most
  visible departure from the live site, which uses white text on its purple hero and
  buttons — both non-compliant (3.54:1 against 4.5:1 required for body text).
- **`#ac98d8` (`$purple-tint`) is never used for text, at any size.** 2.55:1 fails even
  the 3:1 large-text/UI bar. It's decorative only — tints, hover washes, non-text
  accents.

### The `#8565c4`-on-surface caveat

This is the one that's easy to get wrong, because it was gotten wrong once already in
this project: **`#8565c4` clears AA on white at 4.51:1, but on `$surface` (`#f7f7f7`) it
drops to 4.21:1 and fails.** The two backgrounds look close enough by eye that reaching
for `$brand-ink` on an off-white section feels safe. It isn't.

`ensure-contrast()` catches this automatically for `$pair-link-surface` — it darkens the
text further until the pair clears 4.5:1 against `$surface`, which is why that one pair
compiles to `rgb(128.5697660849, 95.407737517, 193.8575098279)` in `northtown.css`
instead of a hex literal. Every other pair in the compiled CSS is untouched hex, because
every other pair already passed on the first check. **That `rgb()` value is the function
earning its keep, not a bug** — if you see it and go looking for what "broke," nothing
did.

The practical rule: **anyone hand-picking a purple for text on the off-white surface
must not reach for `#8565c4`.** Use the `$pair-link-surface` / `--pair-link-surface-fg`
variable, which is already the correct, adjusted color, or run the value you want through
`ensure-contrast()` yourself rather than trusting the hex you'd use on white.

## 3. What the gates do and do not guarantee

There are two automated contrast gates in this project (§8 has the mechanics). Both are
real and both are necessary, but neither is a compliance guarantee on its own, and it
matters to be precise about the boundary:

**What they prove:** every color pair *routed through `emit-contrast-pairs`* — the eight
named pairs in `_variables.scss` — meets its required WCAG ratio in the compiled CSS,
and stays proven every time the CSS is rebuilt. If a future palette edit would break one
of those eight pairs, the Sass build fails before anything ships, and if a value
nonetheless drifted somehow, `tests/js/test_contrast.mjs` fails the build after
compilation by independently re-measuring the CSS.

**What they do not prove:**

- **A raw hex written directly into a component rule is invisible to them.** If a widget
  author writes `color: #8565c4;` in a rule instead of `color: var(--pair-link-fg);` (or
  the Sass variable), that color never passes through `ensure-contrast()` and is never
  read by `test_contrast.mjs` — the gate has nothing to check, because nothing declared
  it as a pair. It can fail AA silently and both gates stay green.
- **A compliant pair applied to the wrong text size is invisible to them.** `$pair-large-purple`
  is compliant *because* it's only used at ≥24px — nothing stops a future edit from
  applying that same pair's color to a 14px caption, where the required ratio jumps from
  3:1 to 4.5:1 and the pair no longer clears it. The SCSS gate has no idea what size any
  given element renders at; it only checks declared colors against a size baked in at the
  Sass call site.

Closing those two gaps is **axe-core's job**, run across every route in the Playwright
e2e suite (built since this document was written, and running with no rule-tag filter).
axe-core inspects rendered DOM —
actual computed colors at actual computed sizes — so it catches exactly the cases the
SCSS-level gates structurally cannot.

**Don't read a green contrast gate as "the site is compliant."** It means "every declared
pair is internally consistent." Whether every visible piece of text actually uses one of
those pairs, at the size that pair was proven for, is what the e2e a11y suite exists to
answer.

## 4. Type

```scss
$font-heading: 'Titillium Web', system-ui, sans-serif;
$font-body:    'Open Sans', system-ui, sans-serif;

$size-body:  16px;
$size-large: 24px; // WCAG large-text threshold at regular weight
```

Titillium Web for headings, Open Sans for body — matching the live site's typography, per
the design spec's extraction. Two sizes are defined so far: `$size-body` (16px, the
default body/paragraph size and the baseline `ensure-contrast()` checks most pairs
against) and `$size-large` (24px), which is not an arbitrary display size — it's the
literal WCAG 2.0 §1.4.3 threshold at which regular-weight text only needs 3:1 instead of
4.5:1. `$pair-large-purple` is the one pair in the system that relies on that threshold;
using purple text (`$brand-purple`, not `$brand-ink`) below 24px would put it back under
the 4.5:1 bar it doesn't clear.

A fuller heading scale (h1–h6 sizes, line-heights, weights) belongs in `_base.scss`. *(As
written: "a later task's deliverable, does not exist yet". `_base.scss` has since shipped
and carries the scale — read it there rather than trusting numbers this guide never
stated.)*

Self-hosted WOFF2 files for both typefaces are committed to git under `resources/fonts/`,
per the design spec. *(As written: "planned but not present". They shipped —
`open-sans-variable.woff2`, `titillium-web-400.woff2`, `titillium-web-700.woff2`, with
their OFL licence files.)*

## 5. Spacing

```scss
$space-xs: 0.25rem; // 4px
$space-sm: 0.5rem;  // 8px
$space-md: 1rem;    // 16px
$space-lg: 2rem;    // 32px
$space-xl: 4rem;    // 64px
```

These five variables are the whole spacing scale. *(As written: "no component yet consumes
them". Seven partials do now — `_base`, `_layout`, `_sections`, `_forms`, `_members`,
`_admin` and `_variables` itself.)* Their intended roles, following the naming convention
and the scale's own proportions:

- **`$space-xs`** — tight, inline gaps: icon-to-label, between a form field and its
  helper/error text.
- **`$space-sm`** — gaps between closely related elements: stacked form fields, list
  items, card internals.
- **`$space-md`** — the default gap between ordinary block-level elements: paragraphs,
  a heading and the text under it.
- **`$space-lg`** — padding around a content region and gaps between distinct elements
  within a section (e.g. cards in a row).
- **`$space-xl`** — separation between major page sections (hero to welcome, welcome to
  about, etc.) and outer section padding.

This is the intended mapping, not a description of shipped CSS. *(As written: "verify
against `_layout.scss` once it exists".)* `_layout.scss` exists — verify against it, and
against `_sections.scss`, which took on much of the section-spacing role this section
anticipated.

## 6. Component patterns

*(As written: "none of the components below have CSS or Wt widget code in the repository
yet — no `src/widgets/` directory exists, and `_base.scss`/`_layout.scss` haven't been
added." All of that has shipped.)*

What follows is which contrast-pair variable each component is **required** to draw on,
derived from the purple rule (§2) and the live-site reference screenshots, plus what its
focus state must satisfy per the accessibility rules (§7). It was written as a
specification to build against and it still reads as one; names in `code font` are the
variables to wire up. Where a component now exists, the shipped partial is the authority on
its class names and this section is the authority on its colour pairs.

**Nav.** The live site's header is a purple surface with white nav text — non-compliant
per §2. If the rebuilt nav keeps a purple background, its link/label text must use
`--pair-on-purple-fg` (`$ink`), not white. Focus state: each nav link/button needs a
visible outline meeting the ≥3:1 focus-indicator rule against whatever surface it's on
when focused (§7) — the mobile nav disclosure additionally needs correct
`aria-expanded`/`aria-controls` and must be fully operable by keyboard, since it doesn't
exist as static markup once collapsed.

**Buttons.** The site has three kinds (`src/widgets/button.hpp`, `_buttons.scss`): *primary* (ink on a brand fill), *secondary* (raised fill, link text, brand outline) and *destructive* (red words and outline on the raised fill), plus a small size and the control families (chips, tabs, toggles, menu items), each defined once. The live site's solid purple buttons ("JOIN THE TEAM", "FIND OUT MORE",
"LEARN MORE" in the reference screenshots) use white label text on `#957acc` — the same
3.54:1 failure as the nav, since button labels are body-size text, not large text. A
solid purple button must use `--pair-on-purple-fg` / `--pair-on-purple-bg` (ink text on
purple fill). An outline/text-style button on a light background should use
`--pair-link-fg` (or `--pair-link-surface-fg` on `$surface` — see the §2 caveat) rather
than a raw purple hex. Focus state: a visible focus ring/outline distinguishable from the
button's own border at ≥3:1, not just a color shift (since color-only changes fail the
"not by color alone" rule for anything that also needs to work for non-color-perceiving
users — though that rule is stated in the spec specifically for form errors, the same
logic applies to focus).

**Hero.** The live homepage hero sets large white heading text on the purple gradient
background. At large-text size, white-on-`#957acc` numerically clears 3:1 (3.54:1), but
this project standardizes on ink-on-purple (`--pair-on-purple-fg`) for *all* text on
purple surfaces, hero heading included, and does not define a separate "large text on
purple" pair. Two reasons: it's the one purple-surface pairing `emit-contrast-pairs`
already proves at 5.11:1 regardless of size, and introducing a second white-on-purple
pair valid "only above 24px" would recreate exactly the sized-pair blind spot §3
describes — a later restyle that shrinks the heading would silently break it with no
gate to catch it.

**Cards** (About Us / FRC / FTC blocks, sponsor tiles). Card body text on a white card
uses `--pair-body-fg`/`--pair-body-bg`; on a `$surface`-tinted card, `--pair-body-surface-fg`.
Any "Find out more"-style button inside a card follows the Buttons rule above. Sponsor
logo tiles are images with required alt text (§7) rather than a contrast concern.

**Gallery.** The homepage "Sting-R in action!" strip is image content — no text-contrast
pairing applies to the images themselves. Any caption text follows `--pair-body-fg`/
`--pair-body-surface-fg` depending on the section background, and every image requires
alt text supplied through `Asset.alt_text`, which is `NOT NULL` at the schema level
(§7).

**Form fields.** *(As written: "contact form — not yet built; scoped for a later
milestone". It shipped in sub-project 1, and `e2e/specs/contact.spec.ts` exercises exactly
the label, `aria-describedby` and focus-on-failure behaviour this note specified as
pending. The sign-in, claim and admin editor forms follow the same rules.)* Labels use
`--pair-body-fg` or `--pair-body-surface-fg` depending on background. Per the design
spec's contact-form accessibility rules: every control gets a real `<label>` (not a
placeholder standing in for one), error text is associated via `aria-describedby` and
never conveyed by color alone, and the error summary receives focus on failed submission.
Focus state follows the same ≥3:1 visible-indicator rule as nav and buttons.

## 7. Accessibility rules

The full list, from the design spec, applying across all pages:

- Semantic landmarks: `<header>`, `<nav>`, `<main>`, `<footer>`.
- Exactly one `<h1>` per page; heading levels in order, no skipped levels.
- A skip-to-content link as the first focusable element on the page.
- Visible focus indicators at ≥3:1 contrast against adjacent colors.
- `prefers-reduced-motion` honored for any transition or animation.
- Mobile navigation disclosure fully operable by keyboard, with correct
  `aria-expanded` / `aria-controls`.
- Alt text guaranteed by schema: `Asset.alt_text` is `NOT NULL`, so content cannot enter
  the database without it — accessibility enforced structurally, not by editorial
  discipline.

## 8. How enforcement works

Three layers, each closing a gap the previous one can't see:

1. **`ensure-contrast()` at SCSS compile time** (`_contrast.scss`). Every pair declared in
   `_variables.scss` — `$pair-body`, `$pair-body-surface`, `$pair-muted`, `$pair-link`,
   `$pair-link-surface`, `$pair-on-purple`, `$pair-large-purple`, `$pair-footer` — is
   produced by calling `ensure-contrast($text-size, $bold, $text-color, $bg-color)`
   rather than writing the pair by hand. The function checks the actual ratio first; if
   it already passes, the colors pass through unchanged (hex in, hex out). If it doesn't,
   the function binary-searches the minimum lightness change (text first, background only
   if text alone can't reach the target) that clears the required ratio, preserving hue
   and saturation. This is a **build-time** gate: if a future palette edit makes a pair
   unreachable even at the extreme (pure white/black), `sass` still compiles — the
   function has a documented best-effort fallback — but every pair that *can* be fixed
   automatically is fixed automatically, and the derivation happens before anything is
   emitted, not as a post-hoc check.

2. **`tests/js/test_contrast.mjs` over the compiled CSS.** Registered as the `contrast_css`
   CTest target. This is independent verification, in a different language, against the
   actual build artifact (`resources/css/northtown.css`) rather than trusting Sass's own
   math: it re-parses the `--pair-*-fg`/`--pair-*-bg` custom properties (handling both hex
   and Sass's `rgb()` fractional-channel output — the form `--pair-link-surface-fg` is
   emitted in, per §2), recomputes each ratio from scratch, and asserts every pair in the
   hardcoded `EXPECTED_PAIRS` list is present, that the compiled CSS declares *exactly*
   that many pairs (so a silently-dropped pair can't shrink the checked set without
   failing), and that each ratio meets its threshold — 3:1 for any pair name containing
   `large`, 4.5:1 otherwise. It also carries two regression guards specific to this
   palette: white-on-`#957acc` must stay below 4.5:1 (the finding that motivated the
   whole system) and ink-on-`#957acc` must stay above it.

3. **axe-core across every route in the Playwright e2e suite.** Built since this document
   was written; it runs with no rule-tag filter, signed-in and admin states included.
   Closes the two gaps described in §3 that layers 1–2 structurally cannot: raw hex
   colors written outside the pair system, and a compliant pair applied at the wrong text
   size in actual rendered markup.

**The rule for anyone adding a new text/background combination:** it must be added to
`emit-contrast-pairs` in `_variables.scss` (as a new `ensure-contrast()`-derived pair) and
to `EXPECTED_PAIRS` in `tests/js/test_contrast.mjs`, or it is not covered by either SCSS
gate — only axe-core would have a chance of catching a problem with it, and only if it
happens to render on a route axe-core sweeps. *(As written: "once it exists". It exists;
see layer 3 above.)*
