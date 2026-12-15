import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/toast.js: the toasts shown at the foot of the page. Its pure
// part, window.ntrToast.limitAndTimers(list, now), takes the toasts shown,
// oldest first, each its words and when it was (re)started, and says which
// leave at once and how long each that stays has left.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/toast.js'), 'utf8');

const window = { addEventListener() {} };
const document = {
  addEventListener() {},
  getElementById() {
    return null;
  },
  querySelectorAll() {
    return [];
  },
  documentElement: {},
  readyState: 'complete',
};
vm.runInNewContext(source, { window, document, MutationObserver: class { observe() {} } });
const toast = window.ntrToast;
assert.ok(toast, 'toast.js defines window.ntrToast');
assert.equal(typeof toast.show, 'function', 'ntrToast.show is defined');
const { SINGLE_MS, OLDER_MS } = toast;
// Its answer is built in the script's own realm; compared as plain data here.
const limitAndTimers = (list, now) => JSON.parse(JSON.stringify(toast.limitAndTimers(list, now)));
assert.equal(SINGLE_MS, 5000);
assert.equal(OLDER_MS, 2000);

// One toast: the whole five seconds, less what it has already run.
{
  const r = limitAndTimers([{ text: 'Saved.', at: 1000 }], 1000);
  assert.deepEqual(r.remove, []);
  assert.deepEqual(r.timers, { 0: 5000 });
  const later = limitAndTimers([{ text: 'Saved.', at: 1000 }], 2500);
  assert.deepEqual(later.timers, { 0: 3500 });
}

// Two shown: the older on the short timer, the newest on the long one.
{
  const r = limitAndTimers(
    [
      { text: 'One.', at: 0 },
      { text: 'Two.', at: 1000 },
    ],
    1000,
  );
  assert.deepEqual(r.remove, []);
  assert.equal(r.timers[0], 2000);
  assert.equal(r.timers[1], 5000);
  // An older one with less than two seconds left keeps what it has.
  const r2 = limitAndTimers(
    [
      { text: 'One.', at: 0 },
      { text: 'Two.', at: 4000 },
    ],
    4000,
  );
  assert.equal(r2.timers[0], 1000);
  assert.equal(r2.timers[1], 5000);
}

// Four: the oldest leaves at once.
{
  const r = limitAndTimers(
    [
      { text: 'One.', at: 0 },
      { text: 'Two.', at: 10 },
      { text: 'Three.', at: 20 },
      { text: 'Four.', at: 30 },
    ],
    30,
  );
  assert.deepEqual(r.remove, [0]);
  assert.deepEqual(Object.keys(r.timers).map(Number), [1, 2, 3]);
  assert.equal(r.timers[3], 5000);
  assert.equal(r.timers[1], 2000);
}

// The same words again: the earlier copy goes, the newest restarts; nothing is added.
{
  const r = limitAndTimers(
    [
      { text: 'Saved.', at: 0 },
      { text: 'Saved.', at: 3000 },
    ],
    3000,
  );
  assert.deepEqual(r.remove, [0]);
  assert.deepEqual(r.timers, { 1: 5000 });
  // A repeat among others counts as one toast toward the three.
  const r2 = limitAndTimers(
    [
      { text: 'One.', at: 0 },
      { text: 'Saved.', at: 10 },
      { text: 'Two.', at: 20 },
      { text: 'Saved.', at: 30 },
    ],
    30,
  );
  assert.deepEqual(r2.remove, [1]);
  assert.deepEqual(Object.keys(r2.timers).map(Number), [0, 2, 3]);
}

// A repeat mark (a trailing no-break space) is the same words.
{
  const r = limitAndTimers(
    [
      { text: 'Saved.', at: 0 },
      { text: 'Saved. ', at: 10 },
    ],
    10,
  );
  assert.deepEqual(r.remove, [0]);
}

// Nothing shown: nothing to do.
assert.deepEqual(limitAndTimers([], 0), { remove: [], timers: {} });

// ntrToast.note(id): a status note is emptied at once (kept drawn by
// is-note-pending) and its words written again after the response settles.
{
  const timers = [];
  const classes = new Set();
  const el = {
    textContent: 'Removed from the SVG: a link.',
    classList: {
      add: (c) => classes.add(c),
      remove: (c) => classes.delete(c),
    },
  };
  const win = { addEventListener() {} };
  const doc = {
    addEventListener() {},
    getElementById: (id) => (id === 'n-note' ? el : null),
    querySelectorAll: () => [],
    documentElement: {},
    readyState: 'complete',
  };
  vm.runInNewContext(source, {
    window: win,
    document: doc,
    MutationObserver: class { observe() {} },
    setTimeout: (fn) => timers.push(fn),
  });
  const run = () => {
    while (timers.length) timers.shift()();
  };

  win.ntrToast.note('n-note');
  assert.equal(el.textContent, '', 'emptied at once');
  assert.ok(classes.has('is-note-pending'), 'still drawn while empty');
  run();
  assert.equal(el.textContent, 'Removed from the SVG: a link.', 'the same words again');
  assert.ok(!classes.has('is-note-pending'));

  // Words Wt writes meanwhile are never overwritten.
  win.ntrToast.note('n-note');
  el.textContent = 'Something newer.';
  run();
  assert.equal(el.textContent, 'Something newer.');

  // A later call replaces an earlier one: only its words are written.
  el.textContent = 'First.';
  win.ntrToast.note('n-note');
  el.textContent = 'Second.';
  win.ntrToast.note('n-note');
  run();
  assert.equal(el.textContent, 'Second.');

  // A note the server empties during its pending window stays empty:
  // unnote() ends the turn, so the old words never come back behind Wt's back.
  el.textContent = 'Kept.';
  win.ntrToast.note('n-note');
  el.textContent = '';
  win.ntrToast.unnote('n-note');
  assert.ok(!classes.has('is-note-pending'), 'unnote takes the pending class away');
  run();
  assert.equal(el.textContent, '', 'an emptied note stays empty');
  win.ntrToast.unnote('missing');

  // An empty note, or none on the page: nothing to do.
  el.textContent = '';
  win.ntrToast.note('n-note');
  assert.equal(timers.length, 0);
  win.ntrToast.note('missing');
  assert.equal(timers.length, 0);

  // Reachable with no modal popup open, or inside the innermost one.
  const inside = {};
  const dialog = { contains: (x) => x === inside };
  assert.equal(win.ntrToast.noteReachable(el, null), true);
  assert.equal(win.ntrToast.noteReachable(inside, dialog), true);
  assert.equal(win.ntrToast.noteReachable(el, dialog), false);
}

console.log('toast.js: limit and timers ok');
