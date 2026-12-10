import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/working_copy.js: a drafted editor's store as the person goes.
// Loaded the way a browser loads it, into a context with a minimal document
// (its delegated listeners, the bar's status and Try again) and a clock the
// test advances by hand, so a store's round trip can be held open while the
// person changes another field.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/working_copy.js'), 'utf8');

function world() {
  let now = 0;
  let timers = [];
  let nextTimer = 1;
  const setTimeout = (fn, ms) => {
    const id = nextTimer++;
    timers.push({ id, at: now + ms, fn });
    return id;
  };
  const clearTimeout = (id) => {
    timers = timers.filter((t) => t.id !== id);
  };
  // Runs every timer due by `ms` from now, in order.
  const advance = (ms) => {
    const until = now + ms;
    for (;;) {
      timers.sort((a, b) => a.at - b.at);
      const due = timers.find((t) => t.at <= until);
      if (!due) break;
      timers = timers.filter((t) => t !== due);
      now = due.at;
      due.fn();
    }
    now = until;
  };

  const listeners = {};
  const form = { id: 'page-editor-form' };
  const status = {
    textContent: 'All changes saved',
    attrs: {
      'data-saving': 'Saving…',
      'data-saved': 'All changes saved',
      'data-failed': "Your last changes couldn't be saved. They're still on this page; we'll try again.",
      'data-stopped': "You're editing this in another tab or window. Reload this page to continue here.",
    },
    getAttribute(name) {
      return name in this.attrs ? this.attrs[name] : null;
    },
  };
  const retry = {
    hidden: true,
    getAttribute: () => form.id,
    setAttribute(name) {
      if (name === 'hidden') this.hidden = true;
    },
    removeAttribute(name) {
      if (name === 'hidden') this.hidden = false;
    },
  };
  const field = {
    closest(selector) {
      if (selector === '[data-working-copy]') return form;
      return null;
    },
  };
  const document = {
    addEventListener(type, fn) {
      (listeners[type] ||= []).push(fn);
    },
    querySelector(selector) {
      if (selector === `[data-working-status="${form.id}"]`) return status;
      if (selector === `[data-working-retry="${form.id}"]`) return retry;
      return null;
    },
  };
  // What the browser sent: each store's sequence number.
  const sent = [];
  const window = { ntrWorkingStore: { [form.id]: (seq) => sent.push(seq) } };
  vm.runInNewContext(source, { window, document, setTimeout, clearTimeout });
  const fire = (type) => (listeners[type] || []).forEach((fn) => fn({ type, target: field }));
  return { window, status, retry, sent, advance, fire, id: form.id };
}

const results = [];
function check(name, body) {
  body();
  results.push(name);
}

check('a change made while a store is on its way is sent once that store lands', () => {
  const w = world();
  const copy = w.window.ntrWorkingCopy;
  // The first change: sent at once.
  w.fire('change');
  w.advance(0);
  assert.deepEqual(w.sent, [1]);
  assert.equal(w.status.textContent, 'Saving…');
  // The second, while the first is on its way: waits.
  w.fire('change');
  w.advance(0);
  assert.deepEqual(w.sent, [1]);
  // The first lands: the second is sent, and the status still says so.
  copy.result(w.id, 1, 'stored');
  w.advance(0);
  assert.deepEqual(w.sent, [1, 2]);
  assert.equal(w.status.textContent, 'Saving…');
  assert.equal(copy.unsaved(w.id), true);
  // The second lands: all saved.
  copy.result(w.id, 2, 'stored');
  assert.equal(w.status.textContent, 'All changes saved');
  assert.equal(copy.unsaved(w.id), false);
});

check('Back while a store is on its way sends the waiting typing once it lands', () => {
  const w = world();
  const copy = w.window.ntrWorkingCopy;
  w.fire('change');
  w.advance(0);
  // Typed during the round trip, then Back (form_dirty.js flushes).
  w.fire('input');
  copy.flush(w.id);
  assert.deepEqual(w.sent, [1]);
  copy.result(w.id, 1, 'stored');
  w.advance(0);
  assert.deepEqual(w.sent, [1, 2]);
});

check('typing during a store that fails is tried again by itself, after the usual pause', () => {
  const w = world();
  const copy = w.window.ntrWorkingCopy;
  w.fire('change');
  w.advance(0);
  w.fire('change');
  // The second change's own timer runs while the first store is on its way,
  // and leaves it waiting: only the failed answer's retry can send it.
  w.advance(0);
  assert.deepEqual(w.sent, [1]);
  copy.result(w.id, 1, 'failed');
  assert.equal(w.retry.hidden, false);
  // Never at once, which a refusing database would answer as fast.
  w.advance(1999);
  assert.deepEqual(w.sent, [1]);
  w.advance(1);
  assert.deepEqual(w.sent, [1, 2]);
  copy.result(w.id, 2, 'stored');
  assert.equal(w.status.textContent, 'All changes saved');
  assert.equal(w.retry.hidden, true);
});

check('nothing changed during the store: nothing more is sent', () => {
  const w = world();
  const copy = w.window.ntrWorkingCopy;
  w.fire('change');
  w.advance(0);
  copy.result(w.id, 1, 'stored');
  w.advance(5000);
  assert.deepEqual(w.sent, [1]);
  assert.equal(w.status.textContent, 'All changes saved');
});

console.log(`working_copy.js: ${results.length} checks passed`);
