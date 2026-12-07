import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/mention_suggest.js's pure half, window.ntrMention: where the
// "@ word" around the cursor is, which names it suggests, and what choosing
// one makes of the field. The rest of the file is listeners; it is loaded
// here with a document and a window that record nothing.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/mention_suggest.js'), 'utf8');
const window = { addEventListener() {} };
const document = { addEventListener() {} };
vm.runInNewContext(source, { window, document });
const m = window.ntrMention;
assert.ok(m, 'mention_suggest.js defines window.ntrMention');

let count = 0;
// A plain object (or null), so deepEqual does not trip on the vm context's prototype.
const plain = (o) => (o === null ? null : JSON.parse(JSON.stringify(o)));
const list = (a) => Array.from(a);

// atWord: an @ at the start of the text.
assert.deepEqual(plain(m.atWord('@Al', 3)), { start: 0, end: 3, query: 'Al' });
// After a space, a newline or punctuation.
assert.deepEqual(plain(m.atWord('hi @Al', 6)), { start: 3, end: 6, query: 'Al' });
assert.deepEqual(plain(m.atWord('hi\n@Al', 6)), { start: 3, end: 6, query: 'Al' });
assert.deepEqual(plain(m.atWord('(@Al', 4)), { start: 1, end: 4, query: 'Al' });
assert.deepEqual(plain(m.atWord('thanks,@Al', 10)), { start: 7, end: 10, query: 'Al' });
count += 5;
// Never after a letter or digit: an email address is not a mention.
assert.equal(m.atWord('sam@example.com', 15), null);
assert.equal(m.atWord('sam@ex', 6), null);
assert.equal(m.atWord('2@Al', 4), null);
assert.equal(m.atWord('é@Al', 4), null);
count += 4;
// The part after the cursor is in `end`, but not in the query.
assert.deepEqual(plain(m.atWord('@Alex and', 3)), { start: 0, end: 5, query: 'Al' });
assert.deepEqual(plain(m.atWord('hi @Alex', 4)), { start: 3, end: 8, query: '' });
count += 2;
// The @ alone opens it, with an empty query.
assert.deepEqual(plain(m.atWord('hi @', 4)), { start: 3, end: 4, query: '' });
count += 1;
// The word ends at whitespace: a cursor past a space is not in it.
assert.equal(m.atWord('@Al ', 4), null);
assert.equal(m.atWord('@Al x', 5), null);
assert.equal(m.atWord('no at here', 5), null);
assert.equal(m.atWord('', 0), null);
// The cursor before the @ is not inside the word.
assert.equal(m.atWord('hi @Al', 3), null);
count += 5;

// matches: case-insensitive.
const names = ['Alex Smith', 'Alex Smithers', 'Sal Alvarez', 'Ben Okoro', 'alice Nguyen'];
assert.deepEqual(list(m.matches(names, 'al')), ['Alex Smith', 'alice Nguyen', 'Alex Smithers', 'Sal Alvarez']);
assert.deepEqual(list(m.matches(names, 'BEN')), ['Ben Okoro']);
count += 2;
// Any word of a name, from its start only.
assert.deepEqual(list(m.matches(names, 'oko')), ['Ben Okoro']);
assert.deepEqual(list(m.matches(names, 'kor')), []);
assert.deepEqual(list(m.matches(names, 'smithe')), ['Alex Smithers']);
count += 3;
// Ranked: a match at the name's start first, then the shortest, then alphabetical.
assert.deepEqual(list(m.matches(['Zed Al', 'Alan Bo', 'Al Bo', 'Bo Alder'], 'al')), ['Al Bo', 'Alan Bo', 'Zed Al', 'Bo Alder']);
assert.deepEqual(list(m.matches(['Bea', 'Abe', 'Cal'], '')), ['Abe', 'Bea', 'Cal']);
count += 2;
// At most 8.
const many = Array.from({ length: 12 }, (_, i) => 'Sam ' + String.fromCharCode(65 + i));
assert.equal(m.matches(many, 'sam').length, 8);
assert.deepEqual(list(m.matches(many, 'sam')), many.slice(0, 8));
count += 2;

// replace: the whole @ word, the part after the cursor too, becomes the name
// and one space, with the cursor after that space.
assert.deepEqual(plain(m.replace('@Al', { start: 0, end: 3 }, 'Alex Smith')), { value: '@Alex Smith ', cursor: 12 });
assert.deepEqual(plain(m.replace('hi @Alxx there', { start: 3, end: 8 }, 'Alex Smith')), {
  value: 'hi @Alex Smith  there',
  cursor: 15,
});
count += 2;

console.log(`mention_suggest: ${count} checks passed`);
