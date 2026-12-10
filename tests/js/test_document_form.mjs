import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/document_form.js: the Documents form's Title taken from the
// chosen file's name (less its last extension), and the Everyone box. Its pure
// part is window.ntrDocumentForm.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/document_form.js'), 'utf8');

const window = {};
const document = { addEventListener() {}, querySelectorAll() { return []; }, documentElement: {} };
vm.runInNewContext(source, { window, document, MutationObserver: class { observe() {} } });
const form = window.ntrDocumentForm;
assert.ok(form, 'document_form.js defines window.ntrDocumentForm');

assert.equal(form.titleFrom('Permission slip.pdf'), 'Permission slip');
assert.equal(form.titleFrom('archive.tar.gz'), 'archive.tar');
assert.equal(form.titleFrom('README'), 'README');
assert.equal(form.titleFrom('.hidden'), '.hidden');
assert.equal(form.titleFrom('  spaced name .pdf '), 'spaced name');
assert.equal(form.titleFrom('trailing.'), 'trailing.');
assert.equal(form.titleFrom(''), '');
console.log('document_form ok');
