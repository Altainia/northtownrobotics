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
const appended = [];
const body = element({
  appendChild(node) {
    node.parentNode = body;
    appended.push(node);
  },
  removeChild(node) {
    node.parentNode = null;
    appended.splice(appended.indexOf(node), 1);
  },
});
const document = {
  addEventListener(type, fn) {
    (docListeners[type] = docListeners[type] || []).push(fn);
  },
  body,
  documentElement: element(),
  createElement: () => element(),
  getElementById: (id) => appended.find((n) => n.id === id) || null,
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
vm.runInNewContext(read('documents_drag.js'), context);
vm.runInNewContext(read('document_headings_drag.js'), context);
const g = window.ntrDragGesture;
assert.ok(g, 'drag_gesture.js defines window.ntrDragGesture');
assert.equal(window.ntrHeadingsDrag, true, 'document_headings_drag.js registers after documents_drag.js');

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

// slotAcross: the list whose item (or, empty, whose zone) is nearest the
// pointer within 12 px, and the slot in it; nothing further away.
{
  // Three lists one above the other: two items side by side, then an empty
  // list with a drop zone, then one item.
  const groups = [
    {
      rects: [
        { left: 0, top: 0, right: 100, bottom: 40 },
        { left: 110, top: 0, right: 210, bottom: 40 },
      ],
      zone: null,
    },
    { rects: [], zone: { left: 0, top: 60, right: 210, bottom: 90 } },
    { rects: [{ left: 0, top: 110, right: 100, bottom: 150 }], zone: null },
  ];
  check(g.slotAcross(groups, 150, 20, g.slotAt), { list: 0, slot: 1 }, 'the left half of the second item');
  check(g.slotAcross(groups, 180, 20, g.slotAt), { list: 0, slot: 2 }, 'the right half of the second item');
  check(g.slotAcross(groups, 50, 75, g.slotAt), { list: 1, slot: 0 }, 'an empty list\'s zone');
  check(g.slotAcross(groups, 80, 140, g.slotAt), { list: 2, slot: 1 }, 'the last list\'s item');
  check(g.slotAcross(groups, 50, 100, g.slotAt), { list: 1, slot: 0 }, 'a gap counts for the nearest within 12 px');
  check(g.slotAcross(groups, 500, 500, g.slotAt), null, 'nowhere near a list');
  check(g.slotAcross([{ rects: [], zone: null }], 0, 0, g.slotAt), null, 'an empty list without a zone');
}

// placeAcross: in its own list finalIndex's place, in another the slot.
check(g.placeAcross(0, 1, { list: 0, slot: 1 }), null, 'its own place');
check(g.placeAcross(0, 0, { list: 0, slot: 2 }), { list: 0, index: 1 }, 'later in its own list');
check(g.placeAcross(0, 1, { list: 2, slot: 0 }), { list: 2, index: 0 }, 'the start of another list');
check(g.placeAcross(0, 1, { list: 1, slot: 3 }), { list: 1, index: 3 }, 'the end of another list');
check(g.placeAcross(0, 1, null), null, 'nothing under the pointer');

// keyStep: one place at a time, across the end of a list into the next
// (through an empty one), and no further than the very first or last place.
{
  // The lifted item's list holds one other; then an empty list; then two.
  const counts = [1, 0, 2];
  check(g.keyStep(counts, { list: 0, index: 0 }, 1), { list: 0, index: 1 }, 'down within its list');
  check(g.keyStep(counts, { list: 0, index: 1 }, 1), { list: 1, index: 0 }, 'down into the empty list');
  check(g.keyStep(counts, { list: 1, index: 0 }, 1), { list: 2, index: 0 }, 'down to the next list\'s start');
  check(g.keyStep(counts, { list: 2, index: 2 }, 1), { list: 2, index: 2 }, 'the very last place stays');
  check(g.keyStep(counts, { list: 2, index: 0 }, -1), { list: 1, index: 0 }, 'up into the empty list');
  check(g.keyStep(counts, { list: 1, index: 0 }, -1), { list: 0, index: 1 }, 'up to the end of the list above');
  check(g.keyStep(counts, { list: 0, index: 0 }, -1), { list: 0, index: 0 }, 'the very first place stays');
}

// slotOfPlace: in its own list a place after the item is one slot further.
check(g.slotOfPlace(true, 1, 0), 0, 'before the item');
check(g.slotOfPlace(true, 1, 1), 1, 'where it was');
check(g.slotOfPlace(true, 1, 2), 3, 'after the next item');
check(g.slotOfPlace(false, 1, 2), 2, 'another list: the slot');

// documents_drag.js's geometry: rows in a column, the top or bottom half of a
// row before or after it, and an empty heading's bar across its zone.
{
  const d = window.ntrDocumentsDrag;
  const rows = [
    { left: 0, top: 0, right: 300, bottom: 40 },
    { left: 0, top: 44, right: 300, bottom: 84 },
  ];
  check(d.slotAt(rows, 100, 10), 0, 'the top half of the first row');
  check(d.slotAt(rows, 100, 70), 2, 'the bottom half of the last row');
  check(d.barAt(rows, 1), { left: 0, top: 42, width: 300 }, 'between the rows');
  check(d.barAt([], 0, 0, { left: 10, top: 100, right: 210, bottom: 140 }), { left: 10, top: 120, width: 200 },
    'across an empty heading\'s zone');
  check(d.barAt([], 0, 0, null), null, 'no zone, no bar');
  check(d.buildFor('5,6', '7', false), '5,6|7', 'a drop to another heading sends both lists');
  check(d.buildFor('5,6', '5,6', true), '5,6', 'a drop within its heading sends its one list');
  check(d.buildFor('5', '', false), '5|', 'an empty target heading\'s list is empty');
  // A folded heading shows only its bar, so it takes no drop.
  const heading = (open) => ({ querySelector: () => (open === null ? null : { open }) });
  check(d.takesDrop(heading(true)), true, 'an open heading takes a drop');
  check(d.takesDrop(heading(false)), false, 'a folded heading takes none');
  check(d.takesDrop(heading(null)), true, 'a heading drawn with no fold takes one');
}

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

// ── Several lists, and the keyboard ────────────────────────────────────

const multiDropped = [];
let multiLists = null;
g.register({
  name: 'multi',
  keyboard: true,
  ready: () => true,
  find: (target) => {
    if (!target.isMultiItem || !multiLists) return null;
    const list = multiLists.find((l) => l.items.includes(target));
    return { origin: target, list, lists: multiLists };
  },
  items: (list) => list.items,
  itemOf: (origin) => origin,
  copy: (origin) => ({ node: element(), box: origin }),
  copyHeight: false,
  slotAt: g.slotAt,
  zone: (list) => list.zoneElement,
  barAt: (rects, slot, y, zone) => {
    if (!rects.length) return zone ? { left: zone.left, top: zone.top, width: zone.right - zone.left } : null;
    const at = g.barBetween(rects, slot, y);
    return at ? { left: at.x, top: at.top, height: at.height } : null;
  },
  menuSelector: '.multi',
  label: (origin) => origin.name,
  listLabel: (list) => list.name,
  describe: (origin) => ({ name: origin.name }),
  drop: (described, from, to, list) => multiDropped.push([described.name, from, to, list.name]),
});

// List A: two items in a row at the top; list B: empty, its zone below; list
// C: one item below that.
const box = (r) => () => ({ ...r, width: r.right - r.left, height: r.bottom - r.top });
const multiItem = (name, r) => element({ isMultiItem: true, name, getBoundingClientRect: box(r) });
const makeLists = () => {
  const a = element({
    name: 'A',
    items: [
      multiItem('a1', { left: 0, top: 0, right: 100, bottom: 40 }),
      multiItem('a2', { left: 110, top: 0, right: 210, bottom: 40 }),
    ],
    zoneElement: null,
  });
  const b = element({
    name: 'B',
    items: [],
    zoneElement: element({ getBoundingClientRect: box({ left: 0, top: 60, right: 210, bottom: 90 }) }),
  });
  const c = element({
    name: 'C',
    items: [multiItem('c1', { left: 0, top: 110, right: 100, bottom: 150 })],
    zoneElement: null,
  });
  return [a, b, c];
};
const flushTimers = () => {
  for (const [id, fn] of [...timers]) {
    timers.delete(id);
    fn();
  }
};
const status = () => (document.getElementById('drag-status') || {}).textContent;

// A pointer drag from list A into the empty list B.
multiLists = makeLists();
fireDoc('pointerdown', pointer(1, 50, 20, multiLists[0].items[0]));
fireDoc('pointermove', pointer(1, 60, 20, multiLists[0].items[0]));
fireDoc('pointermove', pointer(1, 50, 75, multiLists[0].items[0]));
fireDoc('pointerup', pointer(1, 50, 75));
check(multiDropped, [['a1', 0, 0, 'B']], 'a drop into an empty list\'s zone');
click();

// To the end of list C.
multiLists = makeLists();
fireDoc('pointerdown', pointer(1, 50, 20, multiLists[0].items[0]));
fireDoc('pointermove', pointer(1, 60, 20, multiLists[0].items[0]));
fireDoc('pointermove', pointer(1, 80, 140, multiLists[0].items[0]));
fireDoc('pointerup', pointer(1, 80, 140));
check(multiDropped[1], ['a1', 0, 1, 'C'], 'a drop after another list\'s last item');
click();

// Within its own list, the place counted with it taken out.
multiLists = makeLists();
fireDoc('pointerdown', pointer(1, 50, 20, multiLists[0].items[0]));
fireDoc('pointermove', pointer(1, 60, 20, multiLists[0].items[0]));
fireDoc('pointermove', pointer(1, 190, 20, multiLists[0].items[0]));
fireDoc('pointerup', pointer(1, 190, 20));
check(multiDropped[2], ['a1', 0, 1, 'A'], 'a drop later in its own list');
click();
check(multiDropped.length, 3, 'three drops');

// The keyboard: Space lifts, Down crosses into the next lists, Enter drops.
{
  multiLists = makeLists();
  const keydown = (key, target) => fireDoc('keydown', { key, target });
  const lifted = keydown(' ', multiLists[0].items[1]);
  check(lifted.prevented, true, 'Space on a keyboard kind\'s item is taken');
  check(multiLists[0].items[1].classList.contains('is-drag-origin'), true, 'Space lifts');
  flushTimers();
  check(status(), 'Lifted a2. Up and Down arrows move it, Enter drops it, Escape puts it back.', 'the lift is said');
  check(keydown('ArrowDown', multiLists[0].items[1]).prevented, true, 'Down is taken');
  flushTimers();
  check(status(), 'Position 1 of 1 in B.', 'the end of A is followed by the empty list B');
  keydown('ArrowDown', multiLists[0].items[1]);
  keydown('ArrowDown', multiLists[0].items[1]);
  flushTimers();
  check(status(), 'Position 2 of 2 in C.', 'then the start of C, then its end');
  keydown('ArrowDown', multiLists[0].items[1]);
  flushTimers();
  check(status(), 'Position 2 of 2 in C.', 'the very last place stays');
  keydown('ArrowUp', multiLists[0].items[1]);
  keydown('Enter', multiLists[0].items[1]);
  check(multiDropped[3], ['a2', 1, 0, 'C'], 'Enter drops at the start of C');
  check(click(), false, 'no click is swallowed after a keyboard drop');

  // Up to its own place, then Enter: put back, nothing sent.
  multiLists = makeLists();
  keydown('Enter', multiLists[0].items[1]);
  keydown('ArrowDown', multiLists[0].items[1]);
  keydown('ArrowUp', multiLists[0].items[1]);
  flushTimers();
  check(status(), 'Position 2 of 2 in A. Where it was.', 'back where it was');
  keydown('Enter', multiLists[0].items[1]);
  check(multiDropped.length, 4, 'a drop where it was sends nothing');
  check(multiLists[0].items[1].classList.contains('is-drag-origin'), false, 'and is put back');

  // Escape puts it back.
  keydown(' ', multiLists[0].items[0]);
  keydown('ArrowUp', multiLists[0].items[0]);
  keydown('ArrowDown', multiLists[0].items[0]);
  const escaped = keydown('Escape', multiLists[0].items[0]);
  check(escaped.prevented, true, 'Escape is taken');
  flushTimers();
  check(status(), 'a1 put back.', 'Escape is said');
  check(multiDropped.length, 4, 'Escape sends nothing');

  // A kind not marked keyboard is never lifted from the keyboard.
  kindList = makeList();
  const plain = keydown(' ', kindList.items[0]);
  check(plain.prevented, false, 'Space on a pointer-only kind is left alone');
  check(kindList.items[0].classList.contains('is-drag-origin'), false, 'and lifts nothing');
  multiLists = null;
}

// ── A popup: only a kind marked inDialog lifts there ───────────────────

check(g.mayLiftIn({}, null), true, 'any kind lifts outside a popup');
check(g.mayLiftIn({}, element()), false, 'an unmarked kind refuses a press inside an open dialog');
check(g.mayLiftIn({ inDialog: true }, element()), true, 'an inDialog kind lifts inside one');
{
  // An open <dialog> holding the list: what the dialog holds is drawn there.
  const inside = [];
  const dialogListeners = {};
  const dialog = element({
    open: true,
    addEventListener(type, fn) {
      (dialogListeners[type] = dialogListeners[type] || []).push(fn);
    },
    removeEventListener(type, fn) {
      dialogListeners[type] = (dialogListeners[type] || []).filter((f) => f !== fn);
    },
    scrollTop: 0,
    getBoundingClientRect: () => ({ left: 0, top: 0, right: 600, bottom: 400, width: 600, height: 400 }),
    appendChild(node) {
      node.parentNode = dialog;
      inside.push(node);
    },
    removeChild(node) {
      node.parentNode = null;
      inside.splice(inside.indexOf(node), 1);
    },
  });
  const inDialogItem = (props) => element({ ...props, closest: (sel) => (sel === 'dialog[open]' ? dialog : null) });

  // The fake kind (not inDialog) refuses the press: nothing lifts.
  const refused = makeList();
  refused.items = refused.items.map((item) =>
    inDialogItem({ isFakeItem: true, getBoundingClientRect: item.getBoundingClientRect })
  );
  kindList = refused;
  const before = appended.length;
  pressAndLift(refused);
  check(refused.items[0].classList.contains('is-drag-origin'), false, 'an unmarked kind lifts nothing in a popup');
  check(appended.length, before, 'and draws nothing in the page');
  fireDoc('pointerup', pointer(1, 300, 40));
  check(click(), false, 'and swallows no click');
  kindList = null;

  // A kind marked inDialog lifts, its copy and bar inside the dialog.
  const boxedDropped = [];
  let boxedList = null;
  g.register({
    name: 'boxed',
    inDialog: true,
    keyboard: true,
    ready: () => true,
    find: (target) => (target.isBoxedItem && boxedList ? { origin: target, list: boxedList } : null),
    items: (list) => list.items,
    itemOf: (origin) => origin,
    copy: (origin) => ({ node: element(), box: origin }),
    copyHeight: false,
    slotAt: g.slotAt,
    barAt: (rects, slot, y) => {
      const at = g.barBetween(rects, slot, y);
      return at ? { left: at.x, top: at.top, height: at.height } : null;
    },
    menuSelector: '.boxed',
    label: () => 'item',
    listLabel: () => 'the list',
    describe: () => ({}),
    drop: (described, from, to) => boxedDropped.push([from, to]),
  });
  boxedList = makeList();
  boxedList.items = boxedList.items.map((item) =>
    inDialogItem({ isBoxedItem: true, getBoundingClientRect: item.getBoundingClientRect })
  );
  const pageBefore = appended.length;
  pressAndLift(boxedList);
  check(boxedList.items[0].classList.contains('is-drag-origin'), true, 'an inDialog kind lifts in a popup');
  check(
    inside.map((n) => (n.classList.contains('boxed-drag-copy') ? 'boxed-drag-copy' : n.className)),
    ['boxed-drag-copy', 'boxed-drop-bar'],
    'its copy and bar are drawn inside the dialog'
  );
  check(appended.length, pageBefore, 'and nothing in document.body');
  // Escape during it: taken (so dialog.js never sees a close request), the
  // drag put back.
  const escaped = fireDoc('keydown', { key: 'Escape' });
  check(escaped.prevented, true, 'Escape during a popup drag is the drag\'s');
  check(boxedList.items[0].classList.contains('is-drag-origin'), false, 'and puts it back');
  check(inside.length, 0, 'the copy and bar leave the dialog');
  fireDoc('pointerup', pointer(1, 300, 40));
  click();

  // A drop inside the dialog is reported as anywhere else.
  pressAndLift(boxedList);
  fireDoc('pointerup', pointer(1, 300, 40));
  click();
  check(boxedDropped, [[0, 2]], 'a drop in a popup is reported');
  check((dialogListeners.close || []).length, 0, 'a drag over leaves no close listener on the dialog');

  // The popup closing mid-drag: put back, nothing sent, nothing left in it.
  pressAndLift(boxedList);
  check((dialogListeners.close || []).length, 1, 'a popup drag listens for its dialog closing');
  dialog.open = false;
  (dialogListeners.close || []).slice().forEach((fn) => fn({}));
  check(boxedList.items[0].classList.contains('is-drag-origin'), false, 'a closed popup puts the drag back');
  check(inside.length, 0, 'and takes its copy and bar away');
  check((dialogListeners.close || []).length, 0, 'and its listener');
  fireDoc('pointerup', pointer(1, 300, 40));
  click();
  check(boxedDropped.length, 1, 'and sends nothing');
  dialog.open = true;

  // Near the popup's bottom edge the popup scrolls (autoScroll's drag.host
  // branch), never the page under it.
  {
    let frame = null;
    const raf = window.requestAnimationFrame;
    window.requestAnimationFrame = (fn) => {
      frame = fn;
      return 1;
    };
    window.scrollBy = (x, y) => {
      window.scrollY += y;
    };
    dialog.scrollTop = 0;
    pressAndLift(boxedList);
    fireDoc('pointermove', pointer(1, 300, 390, boxedList.items[0]));
    check(typeof frame, 'function', 'a lift asks for a frame to scroll in');
    frame();
    check(dialog.scrollTop > 0, true, 'a pointer near the popup\'s bottom edge scrolls the popup');
    check(window.scrollY, 0, 'and never the page');
    const after = dialog.scrollTop;
    fireDoc('pointermove', pointer(1, 300, 200, boxedList.items[0]));
    frame();
    check(dialog.scrollTop, after, 'away from its edges the popup stays put');
    fireDoc('keydown', { key: 'Escape' });
    fireDoc('pointerup', pointer(1, 300, 200));
    click();
    window.requestAnimationFrame = raf;
    delete window.scrollBy;
    dialog.scrollTop = 0;
  }

  // The keyboard's live region is said inside the dialog too.
  fireDoc('keydown', { key: ' ', target: boxedList.items[1] });
  flushTimers();
  const region = inside.find((n) => n.id === 'drag-status');
  check(region ? region.textContent : null, 'Lifted item. Up and Down arrows move it, Enter drops it, Escape puts it back.',
    'a keyboard lift is said inside the dialog');
  fireDoc('keydown', { key: 'Escape', target: boxedList.items[1] });
  flushTimers();
  check(region.textContent, 'item put back.', 'and its put back too');
  boxedList = null;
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
