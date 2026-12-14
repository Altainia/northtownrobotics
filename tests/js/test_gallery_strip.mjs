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

// A centred strip's ends are its first and last photo's snap positions,
// whatever room an engine leaves past them (one counts the track's end
// padding in its scrollable area, another does not): with the last photo
// centred at 600 and 4 px more scroll in the track, the strip is at its end.
assert.equal(strip.atEnd(600, 604, 600), true);
assert.equal(strip.atEnd(600, 604), false);
// The snap positions come from rounded layout boxes: within 2 px counts.
assert.equal(strip.atEnd(598.5, 604, 600), true);
assert.equal(strip.atEnd(500, 604, 600), false);
// The last snap past the scroll's end (an engine with less room) is held to it.
assert.equal(strip.atEnd(596, 596, 600), true);
assert.equal(strip.atStart(3, 3), true);
assert.equal(strip.atStart(1.5, 0), true);
assert.equal(strip.atStart(300, 0), false);
// Next from a centred last photo goes nowhere, so it never looks live there.
assert.equal(strip.target([0, 300, 600], 600, 1, 604), 600);
// A start 1.5 px off (rounded layout boxes) is the photo already shown.
assert.equal(strip.target([0, 301.5, 600], 300, 1, 604), 600);

// A track scrolls only when its content is wider than its box by more than
// the slack; only then is it a region and a tab stop.
assert.equal(strip.overflows(1100, 500), true);
assert.equal(strip.overflows(500, 500), false);
assert.equal(strip.overflows(500.5, 500), false);
assert.equal(strip.overflows(502, 500), true);

// The page's MutationObserver reacts only to an update that adds or removes
// a strip or its buttons, or something holding one; text, other elements and
// anything else Wt draws are not this script's.
const element = (matches, holds = false) => ({
  nodeType: 1,
  matches: () => matches,
  querySelector: () => (holds ? {} : null),
});
const text = { nodeType: 3 };
assert.equal(strip.touchesStrips([]), false);
assert.equal(strip.touchesStrips([text, element(false)]), false);
assert.equal(strip.touchesStrips([text, element(true)]), true);
assert.equal(strip.touchesStrips([element(false, true)]), true);

// currentIndex: the photo whose centre is nearest the middle; ties go lower.
assert.equal(strip.currentIndex([100, 400, 700], 390), 1);
assert.equal(strip.currentIndex([100, 400, 700], 0), 0);
assert.equal(strip.currentIndex([100, 400, 700], 5000), 2);
assert.equal(strip.currentIndex([100, 300], 200), 0);
assert.equal(strip.currentIndex([], 200), -1);

// scrolls(): measured from layout boxes, never from drawn rects, which carry
// the neighbours' scale(0.9) once the strip is centred. Three 340px photos
// with 0 gap span 1020 in a 1000px track (20 over, past the 1px slack); drawn,
// the two outer ones are 306 wide and the span is 986, under 1000, which would
// flip centring off and on.
const photo = (left, width, scaled) => ({
  offsetLeft: left,
  offsetWidth: width,
  getBoundingClientRect() {
    const drawn = scaled ? width * 0.9 : width;
    const at = scaled ? left + (width - drawn) / 2 : left;
    return { left: at, right: at + drawn, width: drawn };
  },
});
const track = (items, clientWidth) => ({
  clientWidth,
  querySelectorAll: () => items,
  getBoundingClientRect: () => ({ left: 0, right: clientWidth, width: clientWidth }),
});
const band = track([photo(0, 340, true), photo(340, 340, false), photo(680, 340, true)], 1000);
assert.equal(strip.scrolls(band), true);
assert.equal(strip.scrolls(track([photo(0, 300, false), photo(300, 300, false)], 1000)), false);

// markCurrent(): a track that scrolls is centred (data-centred) and one whose
// photos fit is marked data-fits, which turns off a Strip's centring that the
// stylesheet starts from the server's data-strip before this script runs.
const attributed = (items, clientWidth) => {
  const attrs = new Map([['data-strip', 'strip']]);
  return Object.assign(track(items, clientWidth), {
    scrollLeft: 0,
    setAttribute: (name, value) => attrs.set(name, value),
    removeAttribute: (name) => attrs.delete(name),
    hasAttribute: (name) => attrs.has(name),
  });
};
const classed = (p) => {
  const set = new Set();
  return Object.assign(p, { classList: { add: (c) => set.add(c), remove: (c) => set.delete(c), contains: (c) => set.has(c) } });
};
const wide = attributed([classed(photo(0, 340, false)), classed(photo(340, 340, false)), classed(photo(680, 340, false))], 1000);
strip.markCurrent(wide);
assert.equal(wide.hasAttribute('data-centred'), true);
assert.equal(wide.hasAttribute('data-fits'), false);
const narrow = attributed([classed(photo(0, 300, false)), classed(photo(300, 300, false))], 1000);
strip.markCurrent(narrow);
assert.equal(narrow.hasAttribute('data-centred'), false);
assert.equal(narrow.hasAttribute('data-fits'), true);
assert.equal(narrow.querySelectorAll()[0].classList.contains('is-current'), false);

// snapsOf(): each photo's snap position (its centre less half the track),
// from layout boxes, never drawn rects: a scaled neighbour keeps its place.
const snapping = track([photo(4, 300, true), photo(320, 340, false), photo(676, 200, true)], 1000);
assert.deepEqual([...strip.snapsOf(snapping)], [154 - 500, 490 - 500, 776 - 500]);

console.log('gallery_strip: all assertions passed');

