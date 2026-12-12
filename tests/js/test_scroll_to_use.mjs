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

console.log(`scroll_to_use: ${count} checks passed`);
