import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/tooltip.js's pure half, window.ntrTooltipPlace: where a help
// button's pinned bubble goes up and down the viewport. Below the button when
// it fits, else above it when it fits there; when it fits neither, on the
// side with more room, held inside the viewport, with a max-height of the room
// left (the bubble then scrolls). The rest of the file is listeners; it is
// loaded with a document and a window that record nothing.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/tooltip.js'), 'utf8');
const window = { addEventListener() {} };
const document = { addEventListener() {} };
vm.runInNewContext(source, { window, document });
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

console.log(`tooltip_place: ${count} checks passed`);
