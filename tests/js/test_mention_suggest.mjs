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
// The part after the cursor is in `end` and in the query: the query is the
// word the @ starts, wherever the cursor is in it. So an @ typed before an
// existing name filters by that name.
assert.deepEqual(plain(m.atWord('@Alex and', 3)), { start: 0, end: 5, query: 'Alex' });
assert.deepEqual(plain(m.atWord('hi @Alex', 4)), { start: 3, end: 8, query: 'Alex' });
assert.deepEqual(plain(m.atWord('hi @Alex Smith, see', 4)), { start: 3, end: 8, query: 'Alex' });
count += 3;
// Trailing punctuation ends the query (no name is matched with it), and the
// cursor after it is still in the word.
assert.deepEqual(plain(m.atWord('Thanks @Al.', 10)), { start: 7, end: 11, query: 'Al' });
assert.deepEqual(plain(m.atWord('Thanks @Al.', 11)), { start: 7, end: 11, query: 'Al' });
assert.deepEqual(plain(m.atWord('(@Al)', 3)), { start: 1, end: 5, query: 'Al' });
// Punctuation inside the word stays in the query.
assert.deepEqual(plain(m.atWord("@O'Br", 5)), { start: 0, end: 5, query: "O'Br" });
count += 4;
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
// Spaces in a name are ignored too: the query may run the words together.
assert.deepEqual(list(m.matches(['Alex Steele', 'Alex Smith', 'Steele Alex'], 'alexst')), ['Alex Steele']);
assert.deepEqual(list(m.matches(['Alex Steele', 'Ann Lee'], 'ALEXSTEELE')), ['Alex Steele']);
assert.deepEqual(list(m.matches(['Mary Jo Kim'], 'maryjok')), ['Mary Jo Kim']);
// ...from the name's start only, and a word match still counts.
assert.deepEqual(list(m.matches(['Bo Alex Steele'], 'alexst')), []);
assert.deepEqual(list(m.matches(['Bo Alex Steele'], 'alex')), ['Bo Alex Steele']);
// A run-together match is a match at the name's start: it ranks first.
assert.deepEqual(list(m.matches(['Zed Alexsto', 'Alex Stone'], 'alexst')), ['Alex Stone', 'Zed Alexsto']);
count += 6;

// At most 8.
const many = Array.from({ length: 12 }, (_, i) => 'Sam ' + String.fromCharCode(65 + i));
assert.equal(m.matches(many, 'sam').length, 8);
assert.deepEqual(list(m.matches(many, 'sam')), many.slice(0, 8));
count += 2;

// replace: from the @, through the longest following text that matches the
// start of the chosen name (case-insensitively, spaces in the name skippable),
// and no further; that span always ends where a word of the text ends. A space
// follows the name unless whitespace or punctuation already does, and the
// cursor goes after the name (and after a whitespace that follows it).
const at = (value, cursor) => m.atWord(value, cursor);
// Typed at the end: "@Name " and the cursor after the space.
assert.deepEqual(plain(m.replace('@Al', at('@Al', 3), 'Alex Smith')), { value: '@Alex Smith ', cursor: 12 });
// An @ typed before the name already there: nothing doubled.
assert.deepEqual(plain(m.replace('@Alex Smith', at('@Alex Smith', 1), 'Alex Smith')), {
  value: '@Alex Smith ',
  cursor: 12,
});
assert.deepEqual(plain(m.replace('hi @Alex Smith, see', at('hi @Alex Smith, see', 4), 'Alex Smith')), {
  value: 'hi @Alex Smith, see',
  cursor: 14,
});
assert.deepEqual(plain(m.replace('hi @alex smith now', at('hi @alex smith now', 4), 'Alex Smith')), {
  value: 'hi @Alex Smith now',
  cursor: 15,
});
// Editing just after a leading @ in a whole mention: the same.
assert.deepEqual(plain(m.replace('@Alex Smith x', at('@Alex Smith x', 3), 'Alex Smith')), {
  value: '@Alex Smith x',
  cursor: 12,
});
// Trailing punctuation is kept, and no space is put before it.
assert.deepEqual(plain(m.replace('Thanks @Al.', at('Thanks @Al.', 10), 'Alex Smith')), {
  value: 'Thanks @Alex Smith.',
  cursor: 18,
});
assert.deepEqual(plain(m.replace('(@Al)', at('(@Al)', 3), 'Alex Smith')), { value: '(@Alex Smith)', cursor: 12 });
// A longer name in the text: the span stops at the last word boundary of the
// text inside the match ("Alex"), so "Smithers" is kept whole, never cut to "ers".
assert.deepEqual(plain(m.replace('@Alex Smithers', at('@Alex Smithers', 3), 'Alex Smith')), {
  value: '@Alex Smith Smithers',
  cursor: 12,
});
// A run-together query is replaced by the name with its spaces.
assert.deepEqual(plain(m.replace('cc @alexst', at('cc @alexst', 10), 'Alex Steele')), {
  value: 'cc @Alex Steele ',
  cursor: 16,
});
// A query that found the name by a later word ("Smi" for "Alex Smith") is
// itself what is replaced, through the end of its word less punctuation.
assert.deepEqual(plain(m.replace('@Smi', at('@Smi', 4), 'Alex Smith')), { value: '@Alex Smith ', cursor: 12 });
assert.deepEqual(plain(m.replace('hi @smith, ok', at('hi @smith, ok', 6), 'Alex Smith')), {
  value: 'hi @Alex Smith, ok',
  cursor: 14,
});
count += 2;
// Nothing in the text matches the name: inserted before it, nothing lost.
assert.deepEqual(plain(m.replace('@Bob', at('@Bob', 1), 'Alex Smith')), { value: '@Alex Smith Bob', cursor: 12 });
count += 10;

// Tab: it chooses only when something has been typed after the @.
assert.equal(m.tabChooses({ query: 'Al' }), true);
assert.equal(m.tabChooses({ query: '' }), false);
count += 2;

console.log(`mention_suggest: ${count} checks passed`);
