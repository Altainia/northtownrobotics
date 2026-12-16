import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/live_updates.js: the tick a signed-in tab sends its own Wt
// session (window.ntrLiveTick) on the period <html data-live-period> names,
// only while the tab is visible and never stacking (spec
// 2026-12-15-dynamic-updates-design.md, "The tick"). Pure parts first, then
// the script itself over fake timers, a fake page and a fake XMLHttpRequest.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/live_updates.js'), 'utf8');

// One fresh page per scenario: the script installs its listeners and its
// XMLHttpRequest wrapper when it runs.
function page({ period = '5000', visible = true, upgraded = true } = {}) {
  let now = 1000000;
  let timers = [];
  let nextId = 1;
  const listeners = {};
  const observers = [];
  const attributes = {};
  if (period !== null) attributes['data-live-period'] = period;
  const html = {
    className: '',
    getAttribute(name) {
      return Object.prototype.hasOwnProperty.call(attributes, name) ? attributes[name] : null;
    },
  };
  const document = {
    documentElement: html,
    visibilityState: visible ? 'visible' : 'hidden',
    addEventListener(type, fn) {
      (listeners[type] = listeners[type] || []).push(fn);
    },
  };
  class FakeXHR {
    constructor() {
      this.handlers = {};
    }
    addEventListener(type, fn) {
      (this.handlers[type] = this.handlers[type] || []).push(fn);
    }
    removeEventListener(type, fn) {
      this.handlers[type] = (this.handlers[type] || []).filter((f) => f !== fn);
    }
    send() {}
    finish() {
      for (const fn of [...(this.handlers.loadend || [])]) fn({});
    }
  }
  const window = { XMLHttpRequest: FakeXHR };
  let ticks = 0;
  if (upgraded) {
    window.ntrLiveTick = () => {
      ticks += 1;
    };
  }
  const context = {
    window,
    document,
    XMLHttpRequest: FakeXHR,
    MutationObserver: class {
      constructor(fn) {
        this.fn = fn;
        observers.push(this);
      }
      observe() {}
    },
    Date: { now: () => now },
    setTimeout(fn, ms) {
      const id = nextId++;
      timers.push({ id, at: now + Math.max(0, ms || 0), fn });
      return id;
    },
    clearTimeout(id) {
      timers = timers.filter((t) => t.id !== id);
    },
  };
  vm.runInNewContext(source, context);
  return {
    live: window.ntrLive,
    window,
    html,
    get ticks() {
      return ticks;
    },
    get timerCount() {
      return timers.length;
    },
    // Runs every timer due within `ms`, in time order, the clock following.
    advance(ms) {
      const end = now + ms;
      for (;;) {
        timers.sort((a, b) => a.at - b.at || a.id - b.id);
        const t = timers[0];
        if (!t || t.at > end) break;
        timers.shift();
        now = t.at;
        t.fn();
      }
      now = end;
    },
    setVisible(v) {
      document.visibilityState = v ? 'visible' : 'hidden';
      for (const fn of listeners.visibilitychange || []) fn({});
    },
    setPeriod(value) {
      if (value === null) delete attributes['data-live-period'];
      else attributes['data-live-period'] = value;
      for (const o of observers) o.fn([{ type: 'attributes', attributeName: 'data-live-period' }]);
    },
    xhr() {
      const request = new window.XMLHttpRequest();
      request.send('x');
      return request;
    },
    upgrade() {
      window.ntrLiveTick = () => {
        ticks += 1;
      };
    },
  };
}

// --- the pure parts --------------------------------------------------------

{
  const { live } = page();
  assert.ok(live, 'live_updates.js defines window.ntrLive');
  const go = { visible: true, inFlight: false, pending: false, dragging: false, due: true };
  assert.equal(live.shouldTick(go), true);
  assert.equal(live.shouldTick({ ...go, visible: false }), false, 'no tick while hidden');
  assert.equal(live.shouldTick({ ...go, inFlight: true }), false, 'no tick while one is in flight');
  assert.equal(live.shouldTick({ ...go, pending: true }), false, "no tick while one of the tab's own requests is pending");
  assert.equal(live.shouldTick({ ...go, dragging: true }), false, 'no tick while a drag is in progress');
  assert.equal(live.shouldTick({ ...go, due: false }), false, 'no tick before it is due');

  assert.equal(live.nextDelay(5000, 0), 5000);
  assert.equal(live.nextDelay(5000, 2000), 3000);
  // Review Focus 2: shown again after an hour, the tick is due at once.
  assert.equal(live.nextDelay(5000, 3600000), 0);
  assert.equal(live.nextDelay(60000, 3600000), 0);
  assert.equal(live.nextDelay(0, 10), null, 'a period of 0 schedules nothing');

  assert.equal(live.readPeriod({ getAttribute: () => '5000' }), 5000);
  assert.equal(live.readPeriod({ getAttribute: () => '60000' }), 60000);
  assert.equal(live.readPeriod({ getAttribute: () => '0' }), 0);
  assert.equal(live.readPeriod({ getAttribute: () => null }), 0, 'no attribute: no tick');
  assert.equal(live.readPeriod({ getAttribute: () => 'soon' }), 0);
  assert.equal(live.readPeriod({ getAttribute: () => '-5' }), 0);

  assert.equal(live.isDragging({ className: '' }), false);
  assert.equal(live.isDragging({ className: 'board-drag-active' }), true, "the board's own drag");
  assert.equal(live.isDragging({ className: 'x album-drag-active y' }), true, 'any drag_gesture.js drag');
  assert.equal(live.isDragging({ className: 'documents-drag-active' }), true);
  assert.equal(live.isDragging({ className: 'board-drag-activex' }), false);
}

// --- the script on a page ---------------------------------------------------

// One tick per period, and the server's answer lets the next one go.
{
  const p = page({ period: '5000' });
  p.advance(4999);
  assert.equal(p.ticks, 0, 'not before the period');
  p.advance(1);
  assert.equal(p.ticks, 1, 'one tick at the period');
  p.live.done();
  p.advance(5000);
  assert.equal(p.ticks, 2);
}

// A tick in flight holds the next one back (skipped, not queued: one tick
// follows its answer, never a burst).
{
  const p = page({ period: '5000' });
  p.advance(5000);
  assert.equal(p.ticks, 1);
  p.advance(20000);
  assert.equal(p.ticks, 1, 'no second tick while the first is in flight');
  p.live.done();
  p.advance(1000);
  assert.equal(p.ticks, 2, 'the next tick follows the answer, once');
  p.advance(1000);
  assert.equal(p.ticks, 2);
}

// Whether a tick's answer is still to come: board_drag.js lifts no card
// until it is in. A lost answer stops counting after a while.
{
  const p = page({ period: '5000' });
  assert.equal(p.live.inFlight(), false, 'nothing sent yet');
  p.advance(5000);
  assert.equal(p.ticks, 1);
  assert.equal(p.live.inFlight(), true, 'the tick is in flight');
  p.live.done();
  assert.equal(p.live.inFlight(), false, 'its answer came');
  p.advance(5000);
  assert.equal(p.live.inFlight(), true);
  p.setVisible(false);
  p.advance(30000);
  assert.equal(p.live.inFlight(), false, 'a lost answer stops holding a lift');
}

// A tick whose answer never comes (a lost response) stops holding the next
// one back after a while, so the tab does not fall silent for good.
{
  const p = page({ period: '5000' });
  p.advance(5000);
  assert.equal(p.ticks, 1);
  p.advance(60000);
  assert.ok(p.ticks >= 2, 'a lost answer is given up on');
}

// Review Focus 1: a press of the tab's own in flight (any Wt request) holds
// the tick back until it has finished.
{
  const p = page({ period: '5000' });
  const press = p.xhr();
  p.advance(30000);
  assert.equal(p.ticks, 0, "no tick while the tab's own request is pending");
  press.finish();
  p.advance(1000);
  assert.equal(p.ticks, 1, 'the tick goes once the request has finished');
}

// A drag in progress holds the tick back.
{
  const p = page({ period: '5000' });
  p.html.className = 'board-drag-active';
  p.advance(20000);
  assert.equal(p.ticks, 0, 'no tick during a board drag');
  p.html.className = '';
  p.advance(1000);
  assert.equal(p.ticks, 1);
  p.live.done();
  p.html.className = 'section-drag-active';
  p.advance(20000);
  assert.equal(p.ticks, 1, 'no tick during a drag_gesture.js drag');
}

// Review Focus 2: a hidden tab does not tick; shown again after an hour, it
// ticks once at once, then on its period.
{
  const p = page({ period: '5000', visible: false });
  p.advance(3600000);
  assert.equal(p.ticks, 0, 'a hidden tab does not tick');
  p.setVisible(true);
  p.advance(0);
  assert.equal(p.ticks, 1, 'one tick when shown, past its due time');
  p.live.done();
  p.advance(4999);
  assert.equal(p.ticks, 1, 'not a burst');
  p.advance(1);
  assert.equal(p.ticks, 2);
}

// Hidden part-way through a period, and shown again before it is due: no
// tick at the show, only at the period's end.
{
  const p = page({ period: '60000' });
  p.advance(10000);
  p.setVisible(false);
  p.advance(20000);
  assert.equal(p.ticks, 0);
  p.setVisible(true);
  p.advance(0);
  assert.equal(p.ticks, 0, 'shown before it is due: no tick yet');
  p.advance(29999);
  assert.equal(p.ticks, 0);
  p.advance(1);
  assert.equal(p.ticks, 1);
}

// Hidden while waiting: the timer is dropped, nothing ticks in the dark.
{
  const p = page({ period: '5000' });
  p.setVisible(false);
  assert.equal(p.timerCount, 0, 'a hidden tab holds no timer');
  p.advance(60000);
  assert.equal(p.ticks, 0);
}

// No period, or 0: the script waits for one; a navigation that sets one
// starts it, and one that sets 0 stops it.
{
  const p = page({ period: null });
  p.advance(120000);
  assert.equal(p.ticks, 0, 'no attribute: no tick');
  assert.equal(p.timerCount, 0);
  p.setPeriod('5000');
  p.advance(4999);
  assert.equal(p.ticks, 0, 'a period that starts counts from when it was set');
  p.advance(1);
  assert.equal(p.ticks, 1);
  p.live.done();
  p.setPeriod('0');
  assert.equal(p.timerCount, 0, 'a period of 0 stops the tick');
  p.advance(120000);
  assert.equal(p.ticks, 1);
}

// A period changed mid-wait (the board opened from another page) counts from
// the change: the navigation has just drawn the page, so the board does not
// tick a moment after it opens.
{
  const p = page({ period: '60000' });
  p.advance(10000);
  p.setPeriod('5000');
  p.advance(4999);
  assert.equal(p.ticks, 0, 'no tick right after the navigation that changed the period');
  p.advance(1);
  assert.equal(p.ticks, 1, 'one period after the change');
  p.live.done();
  // And back to a minute: counted from that change too.
  p.advance(3000);
  p.setPeriod('60000');
  p.advance(59999);
  assert.equal(p.ticks, 1);
  p.advance(1);
  assert.equal(p.ticks, 2);
}

// Before the page has upgraded to Ajax there is no ntrLiveTick yet: nothing
// is sent, nothing throws, and the tick goes once it is defined.
{
  const p = page({ period: '5000', upgraded: false });
  p.advance(10000);
  assert.equal(p.ticks, 0);
  p.upgrade();
  p.advance(1000);
  assert.equal(p.ticks, 1);
}

console.log('live_updates.js: ok');
