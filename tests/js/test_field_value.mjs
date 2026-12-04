import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/field_value.js: what a field holds, and whether it differs
// from the value it held when it was first touched. dialog.js (a popup's
// work) and form_dirty.js (an editor's unsaved typing) both ask it, so a box,
// a select or a file input counts the same in a popup as in an editor.
// Loaded the way a browser loads it, into a context with only `window`.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/field_value.js'), 'utf8');
const window = {};
vm.runInNewContext(source, { window });
const fv = window.ntrFieldValue;
assert.ok(fv, 'field_value.js defines window.ntrFieldValue');

// Just enough of an element for the module: it reads tagName, type, value,
// checked and a select's options, nothing else.
const input = (type, value = '', checked = false) => ({ tagName: 'INPUT', type, value, checked });
const textarea = (value = '') => ({ tagName: 'TEXTAREA', value });
const select = (values, chosen) => ({
  tagName: 'SELECT',
  options: values.map((value, i) => ({ value, selected: chosen.includes(i) })),
});
const button = () => ({ tagName: 'BUTTON', type: 'button' });

const results = [];
function check(name, body) {
  body();
  results.push(name);
}

check('controls with a value', () => {
  for (const type of ['text', 'search', 'email', 'date', 'number', 'url', 'checkbox', 'radio', 'file', '']) {
    assert.equal(fv.hasValue(input(type)), true, `input type="${type}"`);
  }
  for (const type of ['button', 'submit', 'reset', 'image', 'hidden', 'BUTTON', 'Hidden']) {
    assert.equal(fv.hasValue(input(type)), false, `input type="${type}"`);
  }
  assert.equal(fv.hasValue(textarea()), true);
  assert.equal(fv.hasValue(select(['a'], [0])), true);
  assert.equal(fv.hasValue(button()), false);
});

check('what each holds', () => {
  assert.equal(fv.valueOf(input('text', 'Hello')), 'Hello');
  assert.equal(fv.valueOf(textarea('Body')), 'Body');
  assert.equal(fv.valueOf(input('file', 'C:\\fakepath\\a.png')), 'C:\\fakepath\\a.png');
  // A box or a radio is its tick, never its value attribute (always "on").
  assert.equal(fv.valueOf(input('checkbox', 'on', true)), '1');
  assert.equal(fv.valueOf(input('checkbox', 'on', false)), '0');
  assert.equal(fv.valueOf(input('RADIO', 'on', true)), '1');
  // A select is every chosen option by position and value: two options
  // with one value are still two choices, and a multiple select is all of
  // its choices.
  assert.equal(fv.valueOf(select(['a', 'a'], [0])), '0:a');
  assert.notEqual(fv.valueOf(select(['a', 'a'], [0])), fv.valueOf(select(['a', 'a'], [1])));
  assert.equal(fv.valueOf(select(['a', 'b', 'c'], [0, 2])), '0:a\n2:c');
});

check('a change undone is no change', () => {
  const base = fv.baselines('ntrTest');
  const title = input('text', 'Loaded');
  const box = input('checkbox', 'on', false);
  const type = select(['a', 'b'], [0]);
  const fields = [title, box, type];
  // Nothing touched yet: no baseline, so nothing differs, whatever the
  // server writes in.
  title.value = 'Written by the server';
  assert.equal(base.differs(fields), false);
  base.take(fields);
  assert.equal(base.differs(fields), false);

  title.value = 'Typed';
  assert.equal(base.differs(fields), true);
  title.value = 'Written by the server';
  assert.equal(base.differs(fields), false);

  box.checked = true;
  assert.equal(base.differs(fields), true);
  box.checked = false;
  assert.equal(base.differs(fields), false);

  type.options[0].selected = false;
  type.options[1].selected = true;
  assert.equal(base.differs(fields), true);
  type.options[1].selected = false;
  type.options[0].selected = true;
  assert.equal(base.differs(fields), false);
});

check('a baseline is taken once, until forgotten', () => {
  const base = fv.baselines('ntrTest');
  const title = input('text', 'First');
  base.take([title]);
  title.value = 'Second';
  base.take([title]);
  assert.equal(base.differs([title]), true, 'a second take keeps the first baseline');
  base.forget([title]);
  assert.equal(base.has(title), false);
  assert.equal(base.differs([title]), false);
  base.take([title]);
  assert.equal(base.differs([title]), false, 'after a forget, what it holds now is the baseline');
});

check('edited with no touch first: unknown, so changed until forgotten', () => {
  const base = fv.baselines('ntrTest');
  const title = input('text', 'Autofilled');
  base.unknown(title);
  assert.equal(base.differs([title]), true);
  base.take([title]);
  assert.equal(base.differs([title]), true, 'a later take does not replace the unknown');
  title.value = '';
  assert.equal(base.differs([title]), true);
  base.forget([title]);
  assert.equal(base.differs([title]), false);
  // unknown() never overwrites a baseline already taken.
  base.take([title]);
  base.unknown(title);
  assert.equal(base.differs([title]), false);
});

check('each caller keeps its own baselines', () => {
  const popup = fv.baselines('ntrA');
  const editor = fv.baselines('ntrB');
  const title = input('text', 'One');
  popup.take([title]);
  title.value = 'Two';
  editor.take([title]);
  assert.equal(popup.differs([title]), true);
  assert.equal(editor.differs([title]), false);
  editor.forget([title]);
  assert.equal(popup.has(title), true, "one caller's forget leaves the other's baseline");
});

check('a focus the browser moves while a popup opens or closes is not a touch', () => {
  const focus = { type: 'focusin' };
  const press = { type: 'pointerdown' };
  const key = { type: 'keydown' };
  assert.equal(fv.isTouch(focus), true);
  let inside = null;
  const answer = fv.quietly(() => {
    inside = [fv.isTouch(focus), fv.isTouch(press), fv.isTouch(key)];
    // Nested: still quiet until the outer call ends.
    fv.quietly(() => {});
    inside.push(fv.isTouch(focus));
    return 'closed';
  });
  assert.equal(answer, 'closed', "quietly answers what its function answers");
  assert.deepEqual(inside, [false, true, true, false]);
  assert.equal(fv.isTouch(focus), true, 'a focus afterwards is a touch again');
  // A close that throws does not leave every later focus ignored.
  assert.throws(() =>
    fv.quietly(() => {
      throw new Error('closed already');
    }),
  );
  assert.equal(fv.isTouch(focus), true);
});

console.log(`field_value: ${results.length} checks passed`);
