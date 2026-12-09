import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/gallery_strip.js: a gallery strip's Previous and Next move it
// by one photo. Its pure part, window.ntrGalleryStrip.target, says where the
// track scrolls to from where it is, given where each photo starts; atStart
// and atEnd say which of the two has nothing to move to.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/gallery_strip.js'), 'utf8');

const window = {};
const document = { addEventListener() {}, querySelectorAll() { return []; }, documentElement: {} };
vm.runInNewContext(source, { window, document, MutationObserver: class { observe() {} } });
const strip = window.ntrGalleryStrip;
assert.ok(strip, 'gallery_strip.js defines window.ntrGalleryStrip');

// Four photos starting at 0, 300, 700 and 900; the track shows 500, so it
// scrolls 0 to 600 (1100 wide).
const starts = [0, 300, 700, 900];
const max = 600;

// Next: the first photo starting past where the track is.
assert.equal(strip.target(starts, 0, 1, max), 300);
assert.equal(strip.target(starts, 300, 1, max), 600); // 700, held to the end
assert.equal(strip.target(starts, 150, 1, max), 300);
// Previous: the last photo starting before it.
assert.equal(strip.target(starts, 600, -1, max), 300);
assert.equal(strip.target(starts, 300, -1, max), 0);
assert.equal(strip.target(starts, 150, -1, max), 0);
// Nothing past either end: stays where it is.
assert.equal(strip.target(starts, 600, 1, max), 600);
assert.equal(strip.target(starts, 0, -1, max), 0);
// A position a pixel off a photo's start (snap rounding) counts as on it.
assert.equal(strip.target(starts, 299.5, 1, max), 600);
assert.equal(strip.target(starts, 300.5, -1, max), 0);

assert.equal(strip.atStart(0), true);
assert.equal(strip.atStart(1.5), false);
assert.equal(strip.atEnd(599.5, max), true);
assert.equal(strip.atEnd(500, max), false);

console.log('gallery_strip: all assertions passed');
