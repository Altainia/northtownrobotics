import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/scroll_to_use.js's pure half, window.ntrScrollToUse: which
// element a "Used in" link's fragment names. The rest of the file is
// listeners; it is loaded here with a location that has no fragment, so it
// does nothing.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/scroll_to_use.js'), 'utf8');
const window = { addEventListener() {}, location: { hash: '' } };
const document = { addEventListener() {}, getElementById() { return null; } };
vm.runInNewContext(source, { window, document, location: window.location });
const s = window.ntrScrollToUse;
assert.ok(s, 'scroll_to_use.js defines window.ntrScrollToUse');

let count = 0;
const is = (hash, expected) => {
  assert.equal(s.targetId(hash), expected, `targetId(${JSON.stringify(hash)})`);
  count += 1;
};

is('#section-12', 'section-12');
is('#page-details', 'page-details');
is('#section-new-3', 'section-new-3');
is('#staff-card-0', 'staff-card-0');
is('#alumni-card-7', 'alumni-card-7');
is('#robot-hero-image', 'robot-hero-image');
is('#robot_gallery', 'robot_gallery');
is('', null);
is('#', null);
is('#/admin', null);
is('#a b', null);
is('#<img>', null);
is('#9x', null);
is('#-x', null);
is('section-12', null);
is(undefined, null);
is(null, null);

// The closed <details> opened before the scroll.
const node = (tagName, open, children = [], attributes = []) => {
  const n = { tagName, open, children, parentElement: null, hasAttribute: (a) => attributes.includes(a) };
  for (const c of children) c.parentElement = n;
  return n;
};
// Made in the script's own realm: read into this one.
const names = (list) => Array.from(list, (n) => n.name);
// A section's wrapper, its one child a closed <details>: that is opened.
{
  const details = node('DETAILS', false);
  details.name = 'section';
  const wrapper = node('DIV', false, [details], ['data-section-index']);
  assert.deepEqual(names(s.closedDetails(wrapper)), ['section']);
  details.open = true;
  assert.equal(s.closedDetails(wrapper).length, 0);
  count += 2;
}
// A spot inside closed <details>, nested: every one holding it.
{
  const spot = node('DIV', false);
  const inner = node('DETAILS', false, [node('SUMMARY', false), spot]);
  inner.name = 'inner';
  const outer = node('DETAILS', false, [inner]);
  outer.name = 'outer';
  node('BODY', false, [outer]);
  assert.deepEqual(names(s.closedDetails(spot)), ['inner', 'outer']);
  outer.open = true;
  assert.deepEqual(names(s.closedDetails(spot)), ['inner']);
  count += 2;
}
// An element that only happens to hold one closed <details> is not a
// section: nothing is opened for it.
{
  const holder = node('DIV', false, [node('DETAILS', false)]);
  node('MAIN', false, [holder]);
  assert.equal(s.closedDetails(holder).length, 0);
  count += 1;
}
// Nothing closed around a plain element, or one with several children.
{
  const el = node('DIV', false, [node('DETAILS', false), node('P', false)]);
  node('MAIN', false, [el]);
  assert.equal(s.closedDetails(el).length, 0);
  count += 1;
}

console.log(`scroll_to_use: ${count} checks passed`);
