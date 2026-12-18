import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import assert from 'node:assert/strict';

const here = dirname(fileURLToPath(import.meta.url));
// The compiled stylesheet, or another given as the first argument (a test of
// this gate against an older build).
const cssPath = process.argv[2] ?? resolve(here, '../../resources/css/northtown.css');

// Every pair the stylesheet is required to declare. Without this list a pair
// that vanished from the CSS would simply not be checked, and the gate would
// report success over a shrinking set — the exact failure this file exists to
// prevent.
//
// Both palettes: every light pair has a `dark-` twin, emitted as
// --pair-dark-<name>-fg/bg. Listing the dark set as a derivation of the light
// one is deliberate — a pair added to light without its dark twin fails here,
// because the twin is then expected and absent.
const LIGHT_PAIRS = [
  'body',
  'body-surface',
  'muted',
  'link',
  'link-surface',
  'on-purple',
  'large-purple',
  'footer',
  'member-area',
  'warning',
  // The destructive color on the page, on a surface and on a card (a task
  // card's "Overdue · <date>"); the holding-up badge.
  'danger',
  'danger-surface',
  'danger-raised',
  'holding-up',
  // The page editor's state pills: Live, Not on site, Draft.
  'pill-live',
  'pill-off',
  'pill-draft',
  // A lettering standing of Met: white words on its solid green.
  'standing-met',
  // The changes view's runs: removed words on their red tint, added on green.
  'diff-removed',
  'diff-added',
  // The timeline's today column: its "Today" header and the task names over
  // it on a phone, and the focus ring of those names.
  'timeline-today',
  'focus-timeline-today',
  // Body text on that tint: a schedule's row for today.
  'body-timeline-today',
  'body-inbox-new',
  'link-inbox-new',
  'focus-inbox-new',
  'ui-inbox-new-unhandled',
  // A highlighted document's fill (/documents' Highlighted section, the
  // Documents link, the Documents tab's pill): text, muted lines, links and
  // their focus ring on it, and the brand dot before an unseen title.
  'body-highlight',
  'muted-highlight',
  'link-highlight',
  'focus-highlight',
  'ui-brand-highlight',
  // A button on a warning panel (the quick look's note, a drafted editor's
  // confirmation without JavaScript): a secondary's outline in the panel's own
  // ink, a primary's border, a destructive's outline, and the focus ring.
  'ui-warning-edge',
  'ui-border-warning',
  'ui-danger-warning',
  'focus-warning',
  // Text drawn on the raised fill (fields, task cards, popovers, the Menu
  // button), and body text inherited onto the pale fill (.task-archived-notice).
  'body-raised',
  'muted-raised',
  'link-raised',
  'body-pale',
  // Secondary text on a surface card (.alumni-year, .alumni-role).
  'muted-surface',
  // The focus ring against every fill it is drawn on: the page, a surface,
  // a raised fill (links inside the notification panel and task cards), the
  // member area's band, the header (the home link, the nav links and the
  // Menu button, whose ring is header-text, not the global one), and the
  // footer (the theme switch, whose ring is footer-text: the global ring
  // is ink in light, 1:1 on the ink footer).
  'focus',
  'focus-surface',
  'focus-raised',
  'focus-member',
  'focus-header',
  'focus-footer',
  'focus-site-footer',
  // The header's and the page footer's text, and where each meets the page:
  // the header's bottom rule against the page, and the footer's top edge
  // (its own ink fill against the page in light, a rule against the
  // footer's fill in dark).
  'header',
  'ui-header-edge',
  'site-footer',
  'ui-footer-edge',
  // A form control's border against the page (WCAG 1.4.11, non-text).
  'ui-border',
  // ...and a plain .button's border against its own surface fill.
  'ui-border-surface',
  // ...and against the raised fill (fields, the Menu button, the move menu,
  // the notification panel, .archive-reason).
  'ui-border-raised',
  // ...and against the header's own fill: the Menu button's border and the
  // member area's leading edge.
  'ui-border-header',
  // The brand outline of .button-secondary and the board's muted "⋯" icon
  // button on their raised fill.
  'ui-brand-raised',
  // The student record's calendar squares against the page: steps 2 to 4 by
  // their fill (step 2 also the here-now outline), a forgotten sign-out by
  // its stripe, a future day by its dashed edge, and every square too pale
  // to stand alone by cal-square-border.
  'ui-cal-step-2',
  'ui-cal-step-3',
  'ui-cal-step-4',
  'ui-cal-forgot',
  'ui-cal-future',
  'ui-cal-square-border',
  // Team by day's chart against the page: each bar shade by its fill, the
  // gridlines, and the axis line.
  'ui-chart-bar',
  'ui-chart-bar-weekend',
  'ui-chart-grid',
  'ui-chart-axis',
  // The lettering card on the surface fill: its bars, a meeting that needs a
  // sign-out's dashed outline, the running line and the threshold.
  'ui-chart-bar-surface',
  'ui-cal-forgot-surface',
  'ui-lettering-running-surface',
  'ui-lettering-threshold-surface',
  // The album editor's drop bar against the page.
  'ui-album-drop',
  // A "Used in" landing's outline against the page and a surface fill.
  'ui-use-highlight',
  'ui-use-highlight-surface',
  // A board card another tab just changed: its outline on the column's surface.
  'ui-board-updated-surface',
  // An account row another tab just changed: its outline on the page.
  'ui-account-updated',
  // The switch: its off edge and on fill against the surface, its mark on its knob.
  'ui-switch-off-edge',
  'ui-switch-on-fill',
  'ui-switch-mark',
  'ui-switch-knob',
  // A toast: its words and X on its fill, its edge on the page and on a popup.
  'toast',
  'ui-toast-border',
  'ui-toast-border-raised',
];
const EXPECTED_PAIRS = [...LIGHT_PAIRS, ...LIGHT_PAIRS.map((name) => `dark-${name}`)];

// 3:1 for large text, UI components and focus indicators; 4.5:1 for all else.
// Matched by whole hyphen-separated word, not substring, so a future name that
// merely contains the letters (a "guide" pair, say) does not quietly get the
// weaker threshold.
const RELAXED_WORDS = ['large', 'ui', 'focus'];
function requiredRatio(name) {
  return name.split('-').some((word) => RELAXED_WORDS.includes(word)) ? 3 : 4.5;
}

// Sass emits an untouched colour as hex, but any colour ensure-contrast had to
// adjust comes out as rgb(). Those adjusted colours are precisely the ones that
// were failing and needed correcting, so a hex-only parser is blind exactly
// where it matters most. (They once had fractional channels, which a browser
// rounds when it paints: a pair measured here at 4.5:1 drew at 4.48:1. The
// loop below refuses a fractional channel, so what is measured is what is
// drawn.)
function parseColor(text) {
  const value = text.trim();

  const hex = value.match(/^#([0-9a-fA-F]{6})$/);
  if (hex) {
    return [0, 2, 4].map((i) => parseInt(hex[1].slice(i, i + 2), 16));
  }

  const rgb = value.match(/^rgba?\(\s*([\d.]+)[\s,]+([\d.]+)[\s,]+([\d.]+)/);
  if (rgb) {
    return [Number(rgb[1]), Number(rgb[2]), Number(rgb[3])];
  }

  // Never skip what we cannot read — an unparseable colour is a gate failure.
  throw new Error(`contrast gate cannot parse colour: ${JSON.stringify(value)}`);
}

// The sRGB transfer function's breakpoint. This file used to say 0.03928 while
// _contrast.scss said 0.04045 — the two implementations of the same rule
// disagreeing, which docs/known-issues.md recorded as inert-but-worth-fixing.
//
// 0.04045 is the sRGB specification's actual value; 0.03928 is the number
// printed in WCAG 2.0's relative-luminance text, a known erratum that many
// implementations still carry. They are now the same number here and in the
// SCSS, and the assertion further down proves the choice never mattered for
// 8-bit colour anyway — which is a stronger statement than "inert today", and
// the reason this was safe to change without re-deriving the palette.
const SRGB_BREAKPOINT = 0.04045;

function linearise(c) {
  return c <= SRGB_BREAKPOINT ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
}

function luminance(color) {
  const [r, g, b] = parseColor(color)
    .map((c) => c / 255)
    .map(linearise);
  return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

function ratio(fg, bg) {
  const [hi, lo] = [luminance(fg), luminance(bg)].sort((a, b) => b - a);
  return (hi + 0.05) / (lo + 0.05);
}

const css = readFileSync(cssPath, 'utf8');

// Pairs are emitted as --pair-<name>-fg / --pair-<name>-bg on :root.
const declarations = new Map();
for (const match of css.matchAll(/--pair-([a-z0-9-]+)-(fg|bg):\s*([^;]+);/g)) {
  const [, name, role, color] = match;
  if (!declarations.has(name)) declarations.set(name, {});
  declarations.get(name)[role] = color.trim().toLowerCase();
}

for (const name of EXPECTED_PAIRS) {
  assert.ok(
    declarations.has(name),
    `pair '${name}' is absent from the compiled CSS — either it was removed from ` +
      `emit-contrast-pairs, or it is being emitted in a form this gate cannot see`,
  );
}
assert.equal(
  declarations.size,
  EXPECTED_PAIRS.length,
  `compiled CSS declares ${declarations.size} pairs but EXPECTED_PAIRS lists ` +
    `${EXPECTED_PAIRS.length}; add new pairs to EXPECTED_PAIRS so they are covered`,
);

let checked = 0;
for (const [name, pair] of declarations) {
  assert.ok(pair.fg, `pair '${name}' is missing --pair-${name}-fg`);
  assert.ok(pair.bg, `pair '${name}' is missing --pair-${name}-bg`);

  // Whole channels only: a browser rounds a fraction, and the rounded colour
  // is the one a reader sees (_contrast.scss's _round).
  for (const [part, color] of [
    ['fg', pair.fg],
    ['bg', pair.bg],
  ]) {
    assert.ok(
      parseColor(color).every(Number.isInteger),
      `pair '${name}': --pair-${name}-${part} ${color} has a fractional channel, which a browser rounds`,
    );
  }

  const required = requiredRatio(name);
  const actual = ratio(pair.fg, pair.bg);

  assert.ok(
    actual >= required,
    `pair '${name}': ${pair.fg} on ${pair.bg} is ${actual.toFixed(2)}:1, needs ${required}:1`,
  );
  checked += 1;
}

// The calendar's no-visit and under-an-hour squares carry the same edge, so
// their fills alone tell an absence from a short visit. Not a pair (neither
// is drawn on the other), but a step a glance must see: 1.5:1 or more, in
// every palette block the stylesheet emits (light :root, dark twice).
{
  const values = (role) =>
    [...css.matchAll(new RegExp(`--color-${role}:\\s*([^;]+);`, 'g'))].map((m) => m[1].trim().toLowerCase());
  const none = values('cal-none');
  const step1 = values('cal-step-1');
  assert.ok(none.length >= 2 && none.length === step1.length, 'cal-none / cal-step-1 not emitted per palette');
  none.forEach((n, i) => {
    const actual = ratio(n, step1[i]);
    assert.ok(
      actual >= 1.5,
      `calendar: no visit ${n} and under 1 h ${step1[i]} are ${actual.toFixed(2)}:1 apart, need 1.5:1`,
    );
  });
}

// Guard the specific finding that motivated this gate: white on the brand
// purple is 3.54:1 and must never be used for body text.
assert.ok(
  ratio('#ffffff', '#957acc') < 4.5,
  'brand purple assumption changed — re-derive the palette in docs/style-guide.md',
);
assert.ok(ratio('#161616', '#957acc') >= 4.5, 'ink on brand purple must pass AA');
assert.ok(ratio('#8565c4', '#ffffff') >= 4.5, 'brand-ink on white must pass AA');

// The two breakpoints this gate and _contrast.scss used to disagree on select
// the same branch for every 8-bit channel value there is: the interval between
// them spans 10.0164 to 10.3148 in channel units, and contains no integer. So
// the disagreement could never have changed a single computed ratio.
//
// Asserted rather than merely written down, because the useful direction is
// the future one: if either constant is ever changed to a value that DOES
// divide the 0..255 range differently, this fails immediately instead of
// silently shifting every contrast decision the palette rests on.
for (let c = 0; c <= 255; c += 1) {
  const channel = c / 255;
  assert.equal(
    channel <= 0.03928,
    channel <= SRGB_BREAKPOINT,
    `the sRGB breakpoint choice now changes the result for channel ${c} — ` +
      're-derive the palette before changing it',
  );
}

console.log(`contrast gate: ${checked} pairs checked, all pass`);
