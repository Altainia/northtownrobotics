import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/people_drag.js's pure half, window.ntrPeopleDrag: the 0-based
// place a dropped card takes in its grid, counted with the lifted card taken
// out, or null when the drop leaves it where it was. The geometry (the slot
// under the pointer, the bar) is album_drag.js's, tested there. The rest of
// the file is listeners; it is loaded with a document and a window that
// record nothing.
const here = dirname(fileURLToPath(import.meta.url));
const read = (name) => readFileSync(resolve(here, `../../resources/js/${name}`), 'utf8');
const window = { addEventListener() {} };
const document = { addEventListener() {} };
// drag_gesture.js first, as site_shell requires them.
const context = { window, document };
vm.runInNewContext(read('drag_gesture.js'), context);
vm.runInNewContext(read('people_drag.js'), context);
const d = window.ntrPeopleDrag;
assert.ok(d, 'people_drag.js defines window.ntrPeopleDrag');

let count = 0;
const check = (from, slot, expected) => {
  assert.equal(d.finalIndex(from, slot), expected, `finalIndex(${from}, ${slot})`);
  count += 1;
};

// Slots are gaps: slot i is before card i, n after the last.
// Before or after itself is no move.
check(0, 0, null);
check(0, 1, null);
check(2, 2, null);
check(2, 3, null);
// Later: the card taken out shifts the slot down by one.
check(0, 3, 2);
check(0, 2, 1);
check(1, 5, 4);
// Earlier: the slot is the place.
check(2, 0, 0);
check(3, 1, 1);
// Nothing under the pointer.
check(1, null, null);

console.log(`people_drag: ${count} checks passed`);
