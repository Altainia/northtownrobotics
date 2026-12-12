import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/album_drag.js's pure half, window.ntrAlbumDrag: the slot under
// the pointer, the 0-based index the lifted photo takes in the final list
// (the album editor spec's ruling 10: counted with the lifted photo taken
// out), and where the orange bar is drawn. The rest of the file is
// listeners; it is loaded here with a document and a window that record
// nothing.
const here = dirname(fileURLToPath(import.meta.url));
const read = (name) => readFileSync(resolve(here, `../../resources/js/${name}`), 'utf8');
const window = { addEventListener() {} };
const document = { addEventListener() {} };
// drag_gesture.js first, as site_shell requires them: slotAt and barBetween
// are its.
const context = { window, document };
vm.runInNewContext(read('drag_gesture.js'), context);
vm.runInNewContext(read('album_drag.js'), context);
const d = window.ntrAlbumDrag;
assert.ok(d, 'album_drag.js defines window.ntrAlbumDrag');

let count = 0;
const plain = (o) => (o === null ? null : JSON.parse(JSON.stringify(o)));

// A 4 by 2 grid of 100 by 80 tiles, 10 px apart: indexes 0-3 on the first
// row, 4-7 on the second.
const rects = [];
for (let i = 0; i < 8; i += 1) {
  const left = (i % 4) * 110;
  const top = Math.floor(i / 4) * 90;
  rects.push({ left, top, right: left + 100, bottom: top + 80 });
}
const centreY = (i) => (rects[i].top + rects[i].bottom) / 2;
const leftHalf = (i) => rects[i].left + 20;
const rightHalf = (i) => rects[i].right - 20;

// The slot: before the tile under the pointer in its left half, after it in
// its right half.
assert.equal(d.slotAt(rects, leftHalf(5), centreY(5)), 5);
assert.equal(d.slotAt(rects, rightHalf(5), centreY(5)), 6);
assert.equal(d.slotAt(rects, rightHalf(7), centreY(7)), 8);
count += 3;

// The pointer in the left half of the sixth tile (index 5) with the second
// (index 1) lifted: it goes before that tile, which is index 4 once the
// lifted one is taken out.
assert.equal(d.dropIndex(rects, leftHalf(5), centreY(5), 1), 4);
// The right half of the last tile: last.
assert.equal(d.dropIndex(rects, rightHalf(7), centreY(7), 1), 7);
// Before a tile earlier than the lifted one: that tile's index.
assert.equal(d.dropIndex(rects, leftHalf(0), centreY(0), 5), 0);
assert.equal(d.dropIndex(rects, rightHalf(2), centreY(2), 5), 3);
count += 4;

// Over the lifted tile itself, either half, or just after it: its own index.
assert.equal(d.dropIndex(rects, leftHalf(1), centreY(1), 1), 1);
assert.equal(d.dropIndex(rects, rightHalf(1), centreY(1), 1), 1);
assert.equal(d.dropIndex(rects, leftHalf(2), centreY(2), 1), 1);
count += 3;

// In the gap between two tiles of a row: the nearer tile's half.
assert.equal(d.slotAt(rects, 104, centreY(0)), 1);
assert.equal(d.slotAt(rects, 107, centreY(0)), 1);
count += 2;

// Outside every tile, beyond the slack: nothing.
assert.equal(d.dropIndex(rects, 2000, 2000, 1), null);
assert.equal(d.dropIndex(rects, 50, -100, 1), null);
assert.equal(d.slotAt([], 10, 10), null);
count += 3;

// The bar: before a tile, at its left edge less half the gap; after the last
// tile, at its right edge; as tall as the tile.
assert.deepEqual(plain(d.barBetween(rects, 5)), { x: 105, top: 90, height: 80 });
assert.deepEqual(plain(d.barBetween(rects, 0)), { x: -5, top: 0, height: 80 });
assert.deepEqual(plain(d.barBetween(rects, 8)), { x: 435, top: 90, height: 80 });
// The first slot of a row is drawn at the start of that row.
assert.deepEqual(plain(d.barBetween(rects, 4)), { x: -5, top: 90, height: 80 });
// ...unless the pointer is on the row above, past its last tile: then the bar
// is where the pointer is, after that tile.
assert.deepEqual(plain(d.barBetween(rects, 4, 40)), { x: 435, top: 0, height: 80 });
assert.deepEqual(plain(d.barBetween(rects, 4, 130)), { x: -5, top: 90, height: 80 });
// A pointer y changes nothing for a slot inside a row.
assert.deepEqual(plain(d.barBetween(rects, 5, 40)), { x: 105, top: 90, height: 80 });
assert.equal(d.barBetween(rects, 9), null);
assert.equal(d.barBetween([], 0), null);
count += 9;

// A slot that changes nothing (the lifted tile's own place, either side of
// it) draws no bar.
assert.equal(d.changes(1, 1), false);
assert.equal(d.changes(1, 2), false);
assert.equal(d.changes(1, 3), true);
assert.equal(d.changes(1, 0), true);
count += 4;

console.log(`album_drag: ${count} checks passed`);
