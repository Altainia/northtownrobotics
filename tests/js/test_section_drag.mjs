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
// nothing, album_drag.js first, as site_shell requires them.
const here = dirname(fileURLToPath(import.meta.url));
const read = (name) => readFileSync(resolve(here, `../../resources/js/${name}`), 'utf8');
const window = { addEventListener() {} };
const document = { addEventListener() {} };
const context = { window, document };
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

console.log(`section_drag: ${count} checks passed`);
