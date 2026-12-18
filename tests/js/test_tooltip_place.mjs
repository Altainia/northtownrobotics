import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/tooltip.js's pure half, window.ntrTooltipPlace: where a help
// button's pinned bubble goes up and down the viewport. Below the button when
// it fits, else above it when it fits there; when it fits neither, on the
// side with more room, held inside the viewport, with a max-height of the room
// left (the bubble then scrolls), never less than a floor. Then its help
// button listeners, with a fake document: a press inside a pinned bubble
// keeps it open, and only the button itself toggles it.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/tooltip.js'), 'utf8');
const docListeners = {};
const listen = (store) => (type, fn) => {
  (store[type] = store[type] || []).push(fn);
};
const window = { addEventListener() {} };
const document = {
  addEventListener: listen(docListeners),
  querySelectorAll: () => [],
  documentElement: { clientWidth: 390, clientHeight: 390 },
};
const getComputedStyle = () => ({ display: 'block', lineHeight: '20px', fontSize: '16px' });
const setTimeout = (fn) => fn();
vm.runInNewContext(source, { window, document, getComputedStyle, setTimeout });
const t = window.ntrTooltipPlace;
assert.ok(t, 'tooltip.js defines window.ntrTooltipPlace');

let count = 0;
const check = (actual, expected, what) => {
  assert.deepEqual(JSON.parse(JSON.stringify(actual)), expected, what);
  count += 1;
};

// A button 20 px tall (top, bottom), a 390 px tall viewport, 8 px kept clear
// at each edge and a 4 px gap between the button and the bubble.
// Room below a button at 100–120: 390 - 8 - 124 = 258.
check(t.vertical(100, 120, 200, 390), { top: 124, maxHeight: null }, 'fits below');
// A button near the bottom: room below 390 - 8 - 364 = 18; above 340 - 4 - 8 = 328.
check(t.vertical(340, 360, 200, 390), { top: 136, maxHeight: null }, 'fits above');
// Too tall for either side of a button in the middle: the larger room, and
// the bubble's height held to it.
// Button 180–200: below 390 - 8 - 204 = 178; above 180 - 4 - 8 = 168.
check(t.vertical(180, 200, 500, 390), { top: 204, maxHeight: 178 }, 'neither: below has more room');
// Button 200–220: below 390 - 8 - 224 = 158; above 200 - 4 - 8 = 188.
check(t.vertical(200, 220, 500, 390), { top: 8, maxHeight: 188 }, 'neither: above has more room');
// A button partly off the bottom of the viewport: above, inside it.
check(t.vertical(380, 400, 500, 390), { top: 8, maxHeight: 368 }, 'button at the edge');
// Never a negative height, never above the top edge.
check(t.vertical(-50, -30, 900, 20), { top: 8, maxHeight: 4 }, 'a tiny viewport');

// The floor: three lines (60 px here), or the bubble's own height if less,
// however little room is left.
check(t.vertical(-50, -30, 900, 20, 60), { top: 8, maxHeight: 60 }, 'a tiny viewport: three lines');
check(t.vertical(-50, -30, 50, 20, 60), { top: 8, maxHeight: 50 }, 'a tiny viewport: a shorter bubble whole');
check(t.vertical(180, 200, 500, 390, 60), { top: 204, maxHeight: 178 }, 'room above the floor is the room');

// ── A pinned bubble's own presses ───────────────────────────────────────

const box = { left: 100, top: 100, right: 120, bottom: 120, width: 20, height: 20 };
const node = (props) => {
  const attrs = {};
  return {
    style: {},
    setAttribute: (n, v) => {
      attrs[n] = String(v);
    },
    getAttribute: (n) => (n in attrs ? attrs[n] : null),
    removeAttribute: (n) => {
      delete attrs[n];
    },
    addEventListener() {},
    removeEventListener() {},
    getBoundingClientRect: () => box,
    ...props,
  };
};
const tip = node({});
const words = node({});
const button = node({ querySelector: (sel) => (sel === '.icon-tooltip' ? tip : null) });
const outside = node({ closest: () => null });
button.closest = (sel) => (sel === '[data-help-button]' ? button : null);
button.contains = (n) => n === button || n === tip || n === words;
tip.closest = (sel) => (sel === '[data-help-button]' ? button : null);
tip.contains = (n) => n === tip || n === words;
words.closest = tip.closest;
const fire = (type, target) => (docListeners[type] || []).forEach((fn) => fn({ target }));
const expanded = () => button.getAttribute('aria-expanded');

fire('click', button);
check(expanded(), 'true', 'a press on the button pins its bubble');
fire('pointerdown', words);
fire('click', words);
check(expanded(), 'true', 'a press inside the bubble keeps it pinned');
fire('pointerdown', tip);
fire('click', tip);
check(expanded(), 'true', 'a press on the bubble itself keeps it pinned');
fire('pointerdown', button);
fire('click', button);
check(expanded(), 'false', 'the button pressed again closes it');
fire('click', button);
fire('pointerdown', outside);
check(expanded(), 'false', 'a press elsewhere closes it');

const placed = window.ntrTooltip && window.ntrTooltip.PLACED;
assert.ok(placed, 'tooltip.js defines window.ntrTooltip.PLACED');
const parts = placed.split(',').map((x) => x.trim());
// The two charts' tooltips are placed over their bars: Team by day's bars
// (.tooltip-link in .chart-frame) and the lettering chart's (.tooltip-holder
// in .lettering-chart-block).
assert.ok(parts.includes('.chart-frame .tooltip-link'), "Team by day's bar is placed over itself");
assert.ok(parts.includes('.lettering-chart-block .tooltip-holder'), "the lettering chart's bar is placed");
count += 2;
// And nothing else of that kind: the year calendar's squares are
// .tooltip-link too (in .cal-frame), and keep the stylesheet's placement.
// Every selector naming .tooltip-link or .tooltip-holder is scoped to a chart.
const shown = window.ntrTooltip.SHOWN;
assert.ok(shown, 'tooltip.js defines window.ntrTooltip.SHOWN');
const shownParts = shown.split(/,(?![^(]*\))/).map((x) => x.trim());
assert.ok(
  shownParts.includes('.chart-frame .tooltip-link:is(:hover, :focus-visible)'),
  "a shown Team by day bar's tooltip follows a scroll",
);
assert.ok(
  shownParts.includes('.lettering-chart-block .tooltip-holder:is(:hover, :focus-within)'),
  "a shown lettering bar's tooltip follows a scroll",
);
count += 2;
for (const [name, list] of [
  ['PLACED', parts],
  ['SHOWN', shownParts],
]) {
  for (const part of list) {
    if (/\.tooltip-link\b/.test(part)) {
      assert.ok(part.startsWith('.chart-frame '), `${name}: ${part} could match a calendar square`);
      count += 1;
    }
    if (/\.tooltip-holder\b/.test(part)) {
      assert.ok(part.startsWith('.lettering-chart-block '), `${name}: ${part} is not scoped to the chart`);
      count += 1;
    }
  }
}

console.log(`tooltip_place: ${count} checks passed`);
