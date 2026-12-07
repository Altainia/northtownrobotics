import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/md_editor.js's pure text transforms, window.ntrMd: each takes
// the field as {value, start, end} (the selection) and answers the field as
// it should be after the press, with the new selection. The rest of the file
// is listeners; it is loaded here with a document that records nothing.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/md_editor.js'), 'utf8');
const window = {};
const document = { addEventListener() {} };
vm.runInNewContext(source, { window, document });
const md = window.ntrMd;
assert.ok(md, 'md_editor.js defines window.ntrMd');

let count = 0;
const state = (value, start, end = start) => ({ value, start, end });
// A plain object, so deepEqual does not trip on the vm context's prototype.
const plain = (s) => ({ value: s.value, start: s.start, end: s.end });

// wrap: around the selection, which stays selected inside the markers.
assert.deepEqual(plain(md.wrap(state('a bold word', 2, 6), '**')), state('a **bold** word', 4, 8));
// No selection: the markers, with the cursor between them.
assert.deepEqual(plain(md.wrap(state('ab', 1), '**')), state('a****b', 3));
assert.deepEqual(plain(md.wrap(state('', 0), '*')), state('**', 1));
assert.deepEqual(plain(md.wrap(state('x', 0, 1), '`')), state('`x`', 1, 2));
count += 4;

// The buttons' markers. Italic is `*`, never `_`: an underscore inside a word
// is not emphasis in Markdown, so `un_believ_able` would stay as typed.
assert.equal(md.markers.bold, '**');
assert.equal(md.markers.italic, '*');
assert.equal(md.markers.code, '`');
assert.deepEqual(plain(md.wrap(state('unbelievable', 2, 8), md.markers.italic)), state('un*believ*able', 3, 9));
count += 4;

// toggleLinePrefix: added to the start of every selected line.
assert.deepEqual(plain(md.toggleLinePrefix(state('one\ntwo', 0, 7), '- ')), state('- one\n- two', 0, 11));
// The cursor alone: its own line, the cursor kept where it was in the text.
assert.deepEqual(plain(md.toggleLinePrefix(state('one\ntwo', 5), '> ')), state('one\n> two', 7));
// Removed when every selected line already has it.
assert.deepEqual(plain(md.toggleLinePrefix(state('- one\n- two', 0, 11), '- ')), state('one\ntwo', 0, 7));
// Added to all when only some have it (no line gets it twice).
assert.deepEqual(plain(md.toggleLinePrefix(state('- one\ntwo', 0, 9), '- ')), state('- one\n- two', 0, 11));
// Heading: a third-level one, and pressed again it goes.
assert.deepEqual(plain(md.toggleLinePrefix(state('Title', 0), '### ')), state('### Title', 4));
assert.deepEqual(plain(md.toggleLinePrefix(state('### Title', 6), '### ')), state('Title', 2));
// A numbered list numbers its lines, and any number counts as having it.
assert.deepEqual(plain(md.toggleLinePrefix(state('a\nb\nc', 0, 5), '1. ')), state('1. a\n2. b\n3. c', 0, 14));
assert.deepEqual(plain(md.toggleLinePrefix(state('1. a\n2. b', 0, 9), '1. ')), state('a\nb', 0, 3));
// A selection ending at the very start of a line leaves that line alone.
assert.deepEqual(plain(md.toggleLinePrefix(state('one\ntwo', 0, 4), '- ')), state('- one\ntwo', 0, 5));
// Blank lines inside a selection are neither marked nor counted.
assert.deepEqual(plain(md.toggleLinePrefix(state('a\n\nb', 0, 4), '> ')), state('> a\n\n> b', 0, 8));
// Only the lines of the selection, not the ones around it.
assert.deepEqual(plain(md.toggleLinePrefix(state('x\ny\nz', 2, 3), '- ')), state('x\n- y\nz', 2, 5));
count += 11;

// insertLink: over the selection or at the cursor, the cursor after it.
assert.deepEqual(plain(md.insertLink(state('see here', 4, 8), 't', 'https://x')), state('see [t](https://x)', 18));
assert.deepEqual(plain(md.insertLink(state('ab', 1), 't', 'https://x')), state('a[t](https://x)b', 15));
// Empty text: the address is the text.
assert.deepEqual(plain(md.insertLink(state('', 0), '', 'https://x')), state('[https://x](https://x)', 22));
assert.deepEqual(plain(md.insertLink(state('', 0), '   ', '/robots')), state('[/robots](/robots)', 18));
// Brackets in the text cannot end the link early.
assert.equal(md.insertLink(state('', 0), 'a]b', 'https://x').value, '[a\\]b](https://x)');
// An address with a space or a parenthesis is written in angle brackets.
assert.equal(md.insertLink(state('', 0), 't', '/a page (1)').value, '[t](</a page (1)>)');
count += 6;

// validAddress: a web address, an email, or a page on this site.
for (const ok of ['https://example.org', 'http://example.org/x', 'HTTPS://EXAMPLE.ORG', 'mailto:team@example.org', '/x', '/', '  https://x  ']) {
  assert.equal(md.validAddress(ok), true, ok);
  ++count;
}
for (const bad of ['javascript:alert(1)', 'JavaScript:alert(1)', 'x', '//evil', '/\\evil', '', '   ', 'https://', 'mailto:', 'data:text/html,x', 'ftp://x', 'example.org']) {
  assert.equal(md.validAddress(bad), false, bad);
  ++count;
}

console.log(`md_editor: ${count} checks passed`);
