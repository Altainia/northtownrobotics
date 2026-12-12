import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import v8 from 'node:v8';
import assert from 'node:assert/strict';

// resources/js/drag_gesture.js, the gesture album_drag.js, people_drag.js and
// section_drag.js configure: its pure half (window.ntrDragGesture's
// thresholds, scroll step, final place and the wait for a cancelled lift's
// release), then its listeners driven with a fake document and a fake kind,
// for the click a lift swallows and the two gaps the shared code closed: a
// pointercancel ends the wait for a cancelled lift's release (and another
// pointer's release never ends it), and nothing (the gesture, a kind,
// section_drag.js's toggle memory) holds an element once its gesture is over.
v8.setFlagsFromString('--expose-gc');
const gc = vm.runInNewContext('gc');

const here = dirname(fileURLToPath(import.meta.url));
const read = (name) => readFileSync(resolve(here, `../../resources/js/${name}`), 'utf8');

let count = 0;
const check = (actual, expected, what) => {
  assert.deepEqual(actual === undefined ? actual : JSON.parse(JSON.stringify(actual)), expected, what);
  count += 1;
};

// ── A fake page ─────────────────────────────────────────────────────────

const classList = () => {
  const set = new Set();
  return {
    add: (c) => set.add(c),
    remove: (c) => set.delete(c),
    contains: (c) => set.has(c),
  };
};
const element = (props = {}) => {
  const attrs = {};
  return Object.assign(
    {
      classList: classList(),
      style: {},
      isConnected: true,
      parentNode: null,
      setAttribute: (n, v) => {
        attrs[n] = String(v);
      },
      getAttribute: (n) => (n in attrs ? attrs[n] : null),
      hasAttribute: (n) => n in attrs,
      removeAttribute: (n) => {
        delete attrs[n];
      },
      closest: () => null,
      contains: () => false,
      querySelectorAll: () => [],
      cloneNode() {
        return element();
      },
    },
    props
  );
};

const docListeners = {};
const winListeners = {};
const timers = new Map();
let nextTimer = 1;
const body = element({
  appendChild(node) {
    node.parentNode = body;
  },
  removeChild(node) {
    node.parentNode = null;
  },
});
const document = {
  addEventListener(type, fn) {
    (docListeners[type] = docListeners[type] || []).push(fn);
  },
  body,
  documentElement: element(),
  createElement: () => element(),
  getElementById: () => null,
  activeElement: null,
  hidden: false,
};
const window = {
  addEventListener(type, fn) {
    (winListeners[type] = winListeners[type] || []).push(fn);
  },
  setTimeout(fn) {
    const id = nextTimer++;
    timers.set(id, fn);
    return id;
  },
  clearTimeout(id) {
    timers.delete(id);
  },
  requestAnimationFrame: () => 0,
  cancelAnimationFrame() {},
  innerHeight: 800,
  scrollY: 0,
};
class HTMLDetailsElement {}
const context = { window, document, navigator: {}, HTMLDetailsElement, WeakMap };
vm.runInNewContext(read('drag_gesture.js'), context);
vm.runInNewContext(read('album_drag.js'), context);
vm.runInNewContext(read('section_drag.js'), context);
const g = window.ntrDragGesture;
assert.ok(g, 'drag_gesture.js defines window.ntrDragGesture');

// ── The pure half ───────────────────────────────────────────────────────

check([g.DRAG_THRESHOLD, g.HOLD_MS, g.TOUCH_SLOP], [6, 450, 8], 'the thresholds');

// beyond: strictly further than the limit.
check(g.beyond(0, 0, 6, 0, g.DRAG_THRESHOLD), false, 'a press moved 6 px has not lifted');
check(g.beyond(0, 0, 5, 4, g.DRAG_THRESHOLD), true, 'a press moved 6.4 px lifts');
check(g.beyond(10, 10, 18, 10, g.TOUCH_SLOP), false, 'a hold moved 8 px still holds');
check(g.beyond(10, 10, 16, 16, g.TOUCH_SLOP), true, 'a hold moved 8.5 px is a scroll');

// scrollStep: up in the top 48 px, down in the bottom 48, at most 16.
check(g.scrollStep(24, 800), -8, 'halfway into the top band');
check(g.scrollStep(-20, 800), -16, 'above the window: full speed');
check(g.scrollStep(48, 800), 0, 'the top band\'s edge');
check(g.scrollStep(400, 800), 0, 'the middle');
check(g.scrollStep(776, 800), 8, 'halfway into the bottom band');
check(g.scrollStep(900, 800), 16, 'below the window: full speed');

// The geometry album_drag.js exports is this module's.
check(window.ntrAlbumDrag.slotAt === g.slotAt, true, 'ntrAlbumDrag.slotAt is the module\'s');
check(window.ntrAlbumDrag.barBetween === g.barBetween, true, 'ntrAlbumDrag.barBetween is the module\'s');

// finalIndex.
check(g.finalIndex(1, 1), null, 'before itself');
check(g.finalIndex(1, 2), null, 'after itself');
check(g.finalIndex(0, 3), 2, 'later: one less');
check(g.finalIndex(3, 0), 0, 'earlier: the slot');
check(g.finalIndex(0, null), null, 'nothing under the pointer');

// releaseWatch: only the same pointer's release or cancel ends the wait.
{
  const w = g.releaseWatch();
  check(w.waiting(), false, 'nothing waited for at first');
  w.wait({ pointerId: 1 });
  check(w.pointerUp(2), false, 'another pointer\'s release does not end it');
  check(w.waiting(), true, 'still waiting');
  check(w.pointerCancel(2), false, 'another pointer\'s cancel does not end it');
  check(w.pointerCancel(1), true, 'its own cancel ends it');
  check(w.waiting(), false, 'not waiting after the cancel');
  check(w.pointerUp(1), false, 'a release after the cancel is not the lift\'s');
  w.wait({ pointerId: 1 });
  check(w.pointerUp(1), true, 'its own release ends it');
  check(w.waiting(), false, 'not waiting after the release');
  w.wait({ touchId: 5 });
  check(w.pointerUp(5), false, 'a pointer with the touch\'s number is not the touch');
  check(w.touchEnd([3]), false, 'another touch\'s end does not end it');
  check(w.touchEnd([3, 5]), true, 'its own touch\'s end does');
  w.wait({ touchId: 5 });
  check(w.touchCancel([5]), true, 'its own touch\'s cancel does');
  w.wait({ pointerId: 1 });
  w.clear();
  check(w.waiting(), false, 'clear ends it');
}

// ── The listeners, with a fake kind ─────────────────────────────────────

const dropped = [];
let kindList = null;
g.register({
  name: 'fake',
  ready: () => true,
  find: (target) => (target.isFakeItem && kindList ? { origin: target, list: kindList } : null),
  items: (list) => list.items,
  itemOf: (origin) => origin,
  copy: (origin) => ({ node: element(), box: origin }),
  copyHeight: false,
  slotAt: g.slotAt,
  barAt: (rects, slot, y) => {
    const at = g.barBetween(rects, slot, y);
    return at ? { left: at.x, top: at.top, height: at.height } : null;
  },
  menuSelector: '.fake',
  describe: () => ({}),
  drop: (described, from, to) => dropped.push([from, to]),
});

// Three items in a row, 100 by 80, 10 px apart.
const makeList = () => {
  const list = element({ items: [] });
  for (let i = 0; i < 3; i += 1) {
    const r = { left: i * 110, top: 0, right: i * 110 + 100, bottom: 80 };
    list.items.push(
      element({ isFakeItem: true, getBoundingClientRect: () => ({ ...r, width: 100, height: 80 }) })
    );
  }
  return list;
};

const event = (props) => ({
  prevented: false,
  preventDefault() {
    this.prevented = true;
  },
  stopPropagation() {},
  stopImmediatePropagation() {},
  ...props,
});
const fireDoc = (type, props) => {
  const e = event(props);
  (docListeners[type] || []).forEach((fn) => fn(e));
  return e;
};
const click = () => {
  const e = event({});
  (winListeners.click || []).forEach((fn) => fn(e));
  return e.prevented;
};
const pointer = (pointerId, x, y, target) => ({
  pointerId,
  clientX: x,
  clientY: y,
  target,
  button: 0,
  isPrimary: true,
  pointerType: 'mouse',
});
// A press on the first item, lifted by a move of 10 px (the lift is where
// the pointer travels from), then moved to the right half of the third.
const pressAndLift = (list) => {
  fireDoc('pointerdown', pointer(1, 50, 40, list.items[0]));
  fireDoc('pointermove', pointer(1, 60, 40, list.items[0]));
  fireDoc('pointermove', pointer(1, 300, 40, list.items[0]));
};

kindList = makeList();
pressAndLift(kindList);
check(kindList.items[0].classList.contains('is-drag-origin'), true, 'a press moved past 6 px lifts');
fireDoc('pointerup', pointer(1, 300, 40));
check(dropped, [[0, 2]], 'letting go after the third item drops the first last');
check(click(), true, 'the click after the drop is swallowed');
check(click(), false, 'the next one is not');

// A lift cancelled with Escape, the pointer still down: its release's click
// is swallowed, with no timer to run out.
pressAndLift(kindList);
fireDoc('keydown', { key: 'Escape' });
check(dropped.length, 1, 'Escape sends nothing');
check(click(), false, 'nothing swallowed before the release');
fireDoc('pointerup', pointer(1, 300, 40));
check(click(), true, 'the release\'s click is swallowed');

// Another pointer's release does not end the wait; the lift's own does.
pressAndLift(kindList);
fireDoc('keydown', { key: 'Escape' });
fireDoc('pointerup', pointer(2, 10, 10));
check(click(), false, 'a second pointer\'s release and click are its own');
fireDoc('pointerup', pointer(1, 300, 40));
check(click(), true, 'the lift\'s own release is still awaited');

// After a pointercancel, nothing is awaited: a stray release cannot take a
// later click.
pressAndLift(kindList);
fireDoc('keydown', { key: 'Escape' });
fireDoc('pointercancel', { pointerId: 1 });
fireDoc('pointerup', pointer(2, 10, 10));
check(click(), false, 'a click after the cancelled pointer is not swallowed');
fireDoc('pointerup', pointer(1, 10, 10));
check(click(), false, 'nor after a late release of the cancelled pointer');

// A pointercancel during the drag itself: put back, nothing waited for.
pressAndLift(kindList);
fireDoc('pointercancel', { pointerId: 1 });
check(kindList.items[0].classList.contains('is-drag-origin'), false, 'put back');
fireDoc('pointerup', pointer(1, 10, 10));
check(click(), false, 'no click swallowed after a pointercancel');
check(dropped.length, 1, 'still only the one drop');

// A touchcancel during a touch drag: put back, nothing waited for, so a
// later touch given the same number (two fingers down, so no fresh press)
// keeps its click.
{
  const touch = (identifier, x, y) => ({ identifier, clientX: x, clientY: y });
  const t = touch(0, 50, 40);
  fireDoc('touchstart', { touches: [t], changedTouches: [t], target: kindList.items[0] });
  const hold = [...timers.keys()].pop();
  timers.get(hold)();
  timers.delete(hold);
  check(kindList.items[0].classList.contains('is-drag-origin'), true, 'a long press lifts');
  fireDoc('touchcancel', { changedTouches: [t] });
  check(kindList.items[0].classList.contains('is-drag-origin'), false, 'a touchcancel puts it back');
  const a = touch(0, 10, 10);
  const b = touch(1, 20, 20);
  fireDoc('touchstart', { touches: [a, b], changedTouches: [b], target: element() });
  const ended = fireDoc('touchend', { changedTouches: [a], cancelable: true });
  check(ended.prevented, false, 'a later touch with the cancelled one\'s number is its own');
  check(click(), false, 'and its click is not swallowed');
  check(dropped.length, 1, 'a touchcancel drops nothing');
}

// ── Nothing held once the gesture is over ───────────────────────────────

const collected = new Set();
const registry = new FinalizationRegistry((name) => collected.add(name));
const waitFor = async (names) => {
  for (let i = 0; i < 20 && !names.every((n) => collected.has(n)); i += 1) {
    gc();
    await new Promise((r) => setTimeout(r, 10));
  }
  return names.every((n) => collected.has(n));
};

window.ntrSectionToggle = () => {};
(() => {
  // A list dragged in, dropped, then removed by a rebuild.
  const list = makeList();
  kindList = list;
  pressAndLift(list);
  fireDoc('pointerup', pointer(1, 300, 40));
  click();
  kindList = null;
  registry.register(list, 'dragged list');
  registry.register(list.items[0], 'dragged item');

  // A section toggled, then removed by a rebuild (section_drag.js's memory of
  // what it reported). ntrSectionToggle is defined outside this scope: a
  // closure made here would share its context, details included.
  const attrs = { 'data-section-index': '0', 'data-section-open': '0' };
  const wrapper = {
    id: 'section-9',
    hasAttribute: (n) => n in attrs,
    getAttribute: (n) => (n in attrs ? attrs[n] : null),
  };
  const details = Object.assign(new HTMLDetailsElement(), { parentElement: wrapper, open: true });
  (docListeners.toggle || []).forEach((fn) => fn({ target: details }));
  registry.register(details, 'toggled section');
})();
check(await waitFor(['dragged list', 'dragged item']), true, 'a dropped list is not held');
check(await waitFor(['toggled section']), true, 'a reported section is not held');

console.log(`drag_gesture: ${count} checks passed`);
