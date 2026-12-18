import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/section_drag.js's pure half, window.ntrSectionDrag: the place
// a dropped section takes, the slot and bar over a one-column list (through
// album_drag.js's geometry, given each box with its axes swapped), and what
// a section's bar says for its Heading field. The rest of both files is
// listeners; they are loaded with a document and a window that record
// nothing, drag_gesture.js and album_drag.js first, as site_shell requires
// them.
const here = dirname(fileURLToPath(import.meta.url));
const read = (name) => readFileSync(resolve(here, `../../resources/js/${name}`), 'utf8');
const window = { addEventListener() {} };
// The document's listeners, by type, so the toggle and change listeners can
// be driven with fake elements below.
const listeners = {};
const byId = {};
const document = {
  addEventListener(type, fn) {
    (listeners[type] = listeners[type] || []).push(fn);
  },
  getElementById: (id) => byId[id] || null,
};
class HTMLDetailsElement {}
const context = { window, document, HTMLDetailsElement };
vm.runInNewContext(read('drag_gesture.js'), context);
vm.runInNewContext(read('album_drag.js'), context);
vm.runInNewContext(read('section_drag.js'), context);
const d = window.ntrSectionDrag;
const g = window.ntrAlbumDrag;
assert.ok(d, 'section_drag.js defines window.ntrSectionDrag');
assert.ok(g, 'album_drag.js defines window.ntrAlbumDrag');

let count = 0;
// Values made in the script's own realm, compared by what they hold.
const check = (actual, expected, what) => {
  assert.deepEqual(actual === undefined ? actual : JSON.parse(JSON.stringify(actual)), expected, what);
  count += 1;
};

// The final place, as people_drag.js's.
check(d.finalIndex(0, 0), null, 'before itself');
check(d.finalIndex(0, 1), null, 'after itself');
check(d.finalIndex(0, 3), 2, 'to the end of three');
check(d.finalIndex(2, 0), 0, 'to the top');
check(d.finalIndex(1, null), null, 'nothing under the pointer');

// Three sections in one column, 100 px wide at x 10, 40 px tall, 16 px apart.
const rects = [0, 1, 2].map((i) => ({ left: 10, right: 110, top: 100 + i * 56, bottom: 140 + i * 56 }));
// The top half of a section is before it, the bottom half after it,
// wherever across it the pointer is.
check(d.slotIn(g, rects, 20, 105), 0, 'top half of the first');
check(d.slotIn(g, rects, 100, 135), 1, 'bottom half of the first');
check(d.slotIn(g, rects, 60, 160), 1, 'top half of the second');
check(d.slotIn(g, rects, 60, 245), 3, 'bottom half of the last');
// In the gap between two: the nearer one's half.
check(d.slotIn(g, rects, 60, 145), 1, 'in the gap below the first');
// Far outside the list: nothing.
check(d.slotIn(g, rects, 400, 120), null, 'beside the list');
check(d.slotIn(g, rects, 60, 400), null, 'below the list');

// The bar lies across the list, halfway into the gap above the slot's
// section, or below the last.
check(d.barAt(g, rects, 0), { left: 10, top: 92, width: 100 }, 'bar at the top');
check(d.barAt(g, rects, 1), { left: 10, top: 148, width: 100 }, 'bar between the first two');
check(d.barAt(g, rects, 3), { left: 10, top: 260, width: 100 }, 'bar below the last');
check(d.barAt(g, rects, 4), null, 'no bar outside the list');

// The bar's words.
check(d.summaryText('  Our robots ', 'Text (no heading)'), 'Our robots', 'the heading, trimmed');
check(d.summaryText('   ', 'Text (no heading)'), 'Text (no heading)', 'blank: the type');
check(d.summaryText('', null), '', 'nothing to say');

// A type change's words (admin::section_untitled, section_summary_suffix).
check(d.untitledText('Gallery'), 'Gallery (no heading)', 'the untitled words');
check(d.suffixText(', Text, section 2 of 3', 'Gallery'), ', Gallery, section 2 of 3', 'the suffix names the type');
check(
  d.suffixText(', Unrecognized section, section 1 of 1', 'Text'),
  ', Text, section 1 of 1',
  'an unrecognized type replaced'
);
check(d.suffixText('', 'Text'), '', 'no suffix: left alone');

// A toggle is news only when it changes what was last reported, else what
// the server drew.
check(d.toggleIsNews(undefined, 1, 1), false, 'drawn open, arriving open');
check(d.toggleIsNews(undefined, 0, 1), true, 'drawn closed, opened');
check(d.toggleIsNews(1, 0, 1), false, 'reported open already');
check(d.toggleIsNews(1, 1, 0), true, 'closed after being reported open');
check(d.toggleIsNews(undefined, null, 1), true, 'nothing drawn said: reported');

// The toggle listener itself: what reaches window.ntrSectionToggle.
const reported = [];
window.ntrSectionToggle = (id, open) => reported.push([id, open]);
const fire = (type, target) => listeners[type].forEach((fn) => fn({ target }));
const wrapper = (id, drawnOpen) => {
  const attrs = { 'data-section-index': '0', 'data-section-open': drawnOpen };
  return {
    id,
    hasAttribute: (n) => n in attrs,
    getAttribute: (n) => (n in attrs ? attrs[n] : null),
    setAttribute: (n, v) => {
      attrs[n] = String(v);
    },
  };
};
const details = (parent, open) => Object.assign(new HTMLDetailsElement(), { parentElement: parent, open });

// A rebuild draws section-1 open: its toggle on arrival is not reported.
const w1 = wrapper('section-1', '1');
const d1 = details(w1, true);
fire('toggle', d1);
check(reported, [], 'a section drawn open is not reported back');
// Closed by the person: reported; opened again: reported.
d1.open = false;
fire('toggle', d1);
d1.open = true;
fire('toggle', d1);
check(reported, [['section-1', 0], ['section-1', 1]], 'the person\'s closes and opens are reported');
// The next rebuild draws it open again (the server heard): nothing.
const d1b = details(wrapper('section-1', '1'), true);
fire('toggle', d1b);
check(reported.length, 2, 'the redrawn open section is not reported');
// A section drawn closed that the person opens is reported.
const d2 = details(wrapper('section-2', '0'), true);
fire('toggle', d2);
check(reported[2], ['section-2', 1], 'a closed section opened is reported');

// The same listener reports a heading's fold on /admin/documents to
// window.ntrHeadingToggle, never to ntrSectionToggle, holding a toggle made
// before that function exists until window.ntrToggleFlush.
const fold = (id, drawnOpen) => {
  const attrs = { 'data-documents-fold': '', 'data-documents-fold-open': drawnOpen };
  return {
    id,
    hasAttribute: (n) => n in attrs,
    getAttribute: (n) => (n in attrs ? attrs[n] : null),
  };
};
const headingReports = [];
const h1 = details(fold('documents-heading-fold-7', '1'), true);
fire('toggle', h1);
h1.open = false;
fire('toggle', h1);
check(headingReports, [], 'nothing sent before ntrHeadingToggle exists');
window.ntrHeadingToggle = (id, open) => headingReports.push([id, open]);
window.ntrToggleFlush();
check(headingReports, [['documents-heading-fold-7', 0]], 'the held fold is sent by ntrToggleFlush');
window.ntrToggleFlush();
check(headingReports.length, 1, 'and sent once');
h1.open = true;
fire('toggle', h1);
check(headingReports[1], ['documents-heading-fold-7', 1], 'an opening is sent at once');
check(reported.length, 3, 'no heading reaches ntrSectionToggle');
check(window.ntrSectionFlush === window.ntrToggleFlush, true, 'ntrSectionFlush is the same flush');
// And a schedule page's folds (At risk, each month) to
// window.ntrScheduleFoldToggle, held the same way until it exists.
const scheduleFold = (id, drawnOpen) => {
  const attrs = { 'data-schedule-fold': '', 'data-schedule-fold-open': drawnOpen };
  return {
    id,
    hasAttribute: (n) => n in attrs,
    getAttribute: (n) => (n in attrs ? attrs[n] : null),
  };
};
const scheduleReports = [];
const m1 = details(scheduleFold('attendance-meetings-2026-11-fold', '0'), true);
fire('toggle', m1);
check(scheduleReports, [], 'nothing sent before ntrScheduleFoldToggle exists');
window.ntrScheduleFoldToggle = (id, open) => scheduleReports.push([id, open]);
window.ntrToggleFlush();
check(scheduleReports, [['attendance-meetings-2026-11-fold', 1]], 'a month opened reaches ntrScheduleFoldToggle');
const risk = details(scheduleFold('attendance-at-risk-fold', '1'), true);
fire('toggle', risk);
check(scheduleReports.length, 1, 'At risk drawn open is not reported back');
risk.open = false;
fire('toggle', risk);
check(scheduleReports[1], ['attendance-at-risk-fold', 0], 'At risk closed is reported');
check(headingReports.length + reported.length, 5, 'no schedule fold reaches the other two');

// A <details> whose parent is neither kind is not reported.
const stray = details({ id: 'x', hasAttribute: () => false, getAttribute: () => null }, true);
fire('toggle', stray);
check(headingReports.length + reported.length, 5, 'a stray details is not reported');

// A Type change: the suffix and the untitled words follow the label.
const typeWrapper = (() => {
  const w = wrapper('section-3', '1');
  const words = { classList: { contains: () => false }, textContent: 'Text (no heading)' };
  const suffix = { classList: { contains: (c) => c === 'visually-hidden' }, textContent: ', Text, section 2 of 3' };
  const summary = { children: [words, suffix], querySelector: () => suffix };
  w.querySelector = () => summary;
  w.words = words;
  w.suffix = suffix;
  return w;
})();
const select = {
  id: 'section-3-type',
  selectedIndex: 2,
  options: [{ text: 'Text' }, { text: 'Hero' }, { text: 'Gallery' }],
  closest: () => typeWrapper,
};
byId['section-3-heading'] = { value: '   ' };
fire('change', select);
check(typeWrapper.suffix.textContent, ', Gallery, section 2 of 3', 'the suffix says the new type');
check(typeWrapper.words.textContent, 'Gallery (no heading)', 'a blank heading\'s words say the new type');
check(typeWrapper.getAttribute('data-section-untitled'), 'Gallery (no heading)', 'the untitled words follow');
// With a heading typed, the bar keeps it.
byId['section-3-heading'] = { value: 'Photos' };
select.selectedIndex = 1;
fire('change', select);
check(typeWrapper.words.textContent, 'Photos', 'a heading stays the bar\'s words');
check(typeWrapper.suffix.textContent, ', Hero, section 2 of 3', 'the suffix still follows');
// The first option of an unrecognized section says what the server says.
typeWrapper.setAttribute('data-section-unrecognized', 'Unrecognized section');
select.options[0] = { text: 'Keep unrecognized type (x)' };
select.selectedIndex = 0;
delete byId['section-3-heading'];
fire('change', select);
check(typeWrapper.words.textContent, 'Unrecognized section (no heading)', 'kept unrecognized type');

console.log(`section_drag: ${count} checks passed`);
