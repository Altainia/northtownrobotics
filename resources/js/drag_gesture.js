// The drag gesture shared by album_drag.js (an album photo), people_drag.js
// (a person's card) and section_drag.js (a page section's bar), each of which
// is a configuration of it, registered with window.ntrDragGesture.register.
// board_drag.js keeps its own copy (it has a phone drop bar and columns).
//
// A primary-button press (mouse or pen) on something a kind may lift that then
// moves more than DRAG_THRESHOLD pixels lifts it, and so does a touch held
// HOLD_MS without moving more than TOUCH_SLOP pixels (moving sooner is a
// scroll). The lifted item is outlined where it was (.is-drag-origin), a copy
// follows the pointer (body > .<name>-drag-copy, aria-hidden and inert), and an
// orange bar (body > .<name>-drop-bar) stands where it will land, while
// html.<name>-drag-active is set. Letting go where the bar is shown hands the
// kind's `drop` the 0-based place the item takes, counted with it taken out;
// letting go anywhere else (outside its own list, or where nothing would
// change), within TOUCH_SLOP pixels of the lift, Escape, the window losing
// focus, the page being hidden, a pointercancel for a mouse or pen drag or a
// touchcancel for a touch one puts everything back and sends nothing.
//
// The click that ends a lift is swallowed, so a drag never opens what it
// lifted: after a drop at once, and after a lift cancelled with the pointer
// still down at that same pointer's release, however late (no timer). A
// pointercancel or touchcancel of that pointer, or the next press, forgets the
// wait, and another pointer's release never ends it.
//
// Nothing is held past its gesture: the press, the hold and the drag keep their
// elements only until they end, and a kind's configuration holds none. A
// window function left from a screen that is gone (ntrAlbumDrop and the rest)
// is reached only through a list still on the page. Every listener is on the
// document, so a list Wt rebuilds needs nothing re-attached, and nothing is a
// Wt JSlot: each kind's report goes through a window function its server
// bridge defines once the session runs scripts.
//
// A kind is {
//   name,                  the class prefix (album, people, section);
//   ready(),               whether its window function exists yet;
//   find(element),         {origin, list} for a press on element, or null:
//                          origin is what is outlined and copied, list the
//                          element whose items are counted;
//   items(list),           the list's items, in order;
//   itemOf(origin),        the item origin is in;
//   copy(origin),          {node, box}: the copy's element (ids stripped) and
//                          the box it is sized and placed from;
//   copyHeight,            whether the copy takes the box's height too;
//   slotAt(rects, x, y),   the insertion slot under the pointer, or null;
//   barAt(rects, slot, y), the bar's {left, top, width or height}, or null;
//   menuSelector,          where the long press's own menu is refused;
//   describe(origin, list, from), what the drop reports, read at the lift;
//   drop(described, from, to), the report.
// }
(function () {
  if (window.ntrDragGesture) return;

  var DRAG_THRESHOLD = 6;
  var HOLD_MS = 450;
  var TOUCH_SLOP = 8;
  var EDGE_BAND = 48;
  var EDGE_SPEED = 16;
  // How far outside an item (a gap between two) still counts as over it.
  var SLACK = 12;
  // How long the click after a released lift is waited for.
  var CLICK_WAIT_MS = 500;

  // ── The pure half (tests/js/test_drag_gesture.mjs) ─────────────────────

  // Whether (x, y) is further than `limit` pixels from (x0, y0): a press
  // moving beyond DRAG_THRESHOLD lifts, a hold moving beyond TOUCH_SLOP is a
  // scroll, and a lift is travelled beyond TOUCH_SLOP.
  function beyond(x0, y0, x, y, limit) {
    var dx = x - x0;
    var dy = y - y0;
    return dx * dx + dy * dy > limit * limit;
  }

  // How far the page scrolls in one frame with the pointer at `y` in a
  // viewport `height` tall: up near the top, down near the bottom, else 0.
  function scrollStep(y, height) {
    if (y < EDGE_BAND) return -Math.ceil((EDGE_SPEED * Math.min(EDGE_BAND, EDGE_BAND - y)) / EDGE_BAND);
    if (y > height - EDGE_BAND) return Math.ceil((EDGE_SPEED * Math.min(EDGE_BAND, y - (height - EDGE_BAND))) / EDGE_BAND);
    return 0;
  }

  // The insertion slot under (x, y) among `rects` (the items' boxes in
  // order, {left, top, right, bottom}): i before item i, n after the last;
  // the left half of an item is before it, the right half after. A point in
  // a gap counts for the nearest item within SLACK pixels; null beyond.
  function slotAt(rects, x, y) {
    var best = -1;
    var bestDistance = Infinity;
    for (var i = 0; i < rects.length; i += 1) {
      var r = rects[i];
      var dx = x < r.left ? r.left - x : x > r.right ? x - r.right : 0;
      var dy = y < r.top ? r.top - y : y > r.bottom ? y - r.bottom : 0;
      var distance = Math.max(dx, dy);
      if (distance < bestDistance) {
        best = i;
        bestDistance = distance;
      }
    }
    if (best < 0 || bestDistance > SLACK) return null;
    var hit = rects[best];
    return x < (hit.left + hit.right) / 2 ? best : best + 1;
  }

  // Where the bar for `slot` is drawn: {x, top, height}, x halfway into the
  // gap before item `slot` (or after the last item), as tall as that item;
  // after the item before it instead when `slot` starts a row and the
  // pointer's `y` is still on the row above; null for a slot outside the list.
  function barBetween(rects, slot, y) {
    var n = rects.length;
    if (n === 0 || slot < 0 || slot > n) return null;
    var gap = 0;
    if (n > 1 && rects[1].top === rects[0].top) gap = rects[1].left - rects[0].right;
    var before = slot > 0 && slot < n ? rects[slot - 1] : null;
    if (before && before.top !== rects[slot].top && typeof y === 'number' && y < before.bottom + SLACK) {
      // The first slot of a row, with the pointer still on the row above:
      // drawn after that row's last item, where the pointer is.
      return { x: before.right + gap / 2, top: before.top, height: before.bottom - before.top };
    }
    if (slot === n) {
      var last = rects[n - 1];
      return { x: last.right + gap / 2, top: last.top, height: last.bottom - last.top };
    }
    var r = rects[slot];
    return { x: r.left - gap / 2, top: r.top, height: r.bottom - r.top };
  }

  // The 0-based place the item lifted from `from` takes with a drop at the
  // insertion slot `slot` (i before item i), counted with the item taken
  // out; null when nothing is under the pointer or it would stay where it is.
  function finalIndex(from, slot) {
    if (slot === null || slot === undefined) return null;
    var to = slot > from ? slot - 1 : slot;
    return to === from ? null : to;
  }

  // The wait for the release of a lift cancelled with its pointer still
  // down. `wait(source)` starts it for {pointerId} or {touchId}; each of the
  // others answers whether that event ended it: only the same pointer's or
  // touch's release or cancel does.
  function releaseWatch() {
    var waiting = null;
    function matches(key, id) {
      return waiting !== null && waiting[key] !== undefined && waiting[key] === id;
    }
    return {
      wait: function (source) {
        waiting = { pointerId: source && source.pointerId, touchId: source && source.touchId };
      },
      clear: function () {
        waiting = null;
      },
      waiting: function () {
        return waiting !== null;
      },
      pointerUp: function (id) {
        if (!matches('pointerId', id)) return false;
        waiting = null;
        return true;
      },
      pointerCancel: function (id) {
        if (!matches('pointerId', id)) return false;
        waiting = null;
        return true;
      },
      touchEnd: function (ids) {
        for (var i = 0; i < ids.length; i += 1) {
          if (matches('touchId', ids[i])) {
            waiting = null;
            return true;
          }
        }
        return false;
      },
      touchCancel: function (ids) {
        return this.touchEnd(ids);
      },
    };
  }

  // A copy of `element` to follow the pointer: deep, with every id taken off.
  function stripCopy(element) {
    var copy = element.cloneNode(true);
    copy.removeAttribute('id');
    Array.prototype.forEach.call(copy.querySelectorAll('[id]'), function (el) {
      el.removeAttribute('id');
    });
    return copy;
  }

  function boxes(list) {
    return list.map(function (el) {
      var b = el.getBoundingClientRect();
      return { left: b.left, top: b.top, right: b.right, bottom: b.bottom };
    });
  }

  var kinds = [];

  window.ntrDragGesture = {
    DRAG_THRESHOLD: DRAG_THRESHOLD,
    HOLD_MS: HOLD_MS,
    TOUCH_SLOP: TOUCH_SLOP,
    beyond: beyond,
    scrollStep: scrollStep,
    slotAt: slotAt,
    barBetween: barBetween,
    finalIndex: finalIndex,
    releaseWatch: releaseWatch,
    stripCopy: stripCopy,
    register: function (kind) {
      kinds.push(kind);
    },
  };

  // ── The gesture ─────────────────────────────────────────────────────────

  // The mouse or pen press that may become a drag: {kind, origin, list, x, y, pointerId}.
  var armed = null;
  // The touch that may become a drag: {kind, origin, list, id, x, y, timer}.
  var held = null;
  // The item lifted, while a drag is under way.
  var drag = null;
  // True between the end of a released lift and the click that follows it.
  var ended = false;
  var endedTimer = 0;
  var release = releaseWatch();
  var scrollFrame = 0;

  function markEnded() {
    ended = true;
    window.clearTimeout(endedTimer);
    // A click that never comes must not eat a later one.
    endedTimer = window.setTimeout(function () {
      ended = false;
    }, CLICK_WAIT_MS);
  }

  // A new press: whatever the last one left waiting is forgotten.
  function freshPress() {
    ended = false;
    release.clear();
    window.clearTimeout(endedTimer);
  }

  function elementOf(node) {
    return node && node.closest ? node : node && node.parentElement;
  }

  // What a press on `node` may lift: {kind, origin, list}, or null.
  function liftable(node) {
    var target = elementOf(node);
    if (!target) return null;
    if (target.closest('dialog[open]')) return null;
    for (var i = 0; i < kinds.length; i += 1) {
      var kind = kinds[i];
      if (!kind.ready()) continue;
      var found = kind.find(target);
      if (found) return { kind: kind, origin: found.origin, list: found.list };
    }
    return null;
  }

  // Lifts `press`'s origin ({kind, origin, list}, as liftable found it).
  function lift(press, x, y, source) {
    var kind = press.kind;
    var origin = press.origin;
    var list = press.list;
    if (!list.isConnected) return false;
    var from = kind.items(list).indexOf(kind.itemOf(origin));
    if (from < 0) return false;
    var made = kind.copy(origin);
    if (!made) return false;
    var box = made.box.getBoundingClientRect();
    var copy = made.node;
    copy.setAttribute('aria-hidden', 'true');
    copy.setAttribute('inert', '');
    copy.classList.add(kind.name + '-drag-copy');
    copy.style.width = box.width + 'px';
    if (kind.copyHeight) copy.style.height = box.height + 'px';
    document.body.appendChild(copy);

    var bar = document.createElement('div');
    bar.className = kind.name + '-drop-bar';
    bar.setAttribute('aria-hidden', 'true');
    bar.hidden = true;
    document.body.appendChild(bar);

    drag = {
      kind: kind,
      origin: origin,
      list: list,
      described: kind.describe(origin, list, from),
      from: from,
      copy: copy,
      bar: bar,
      dx: x - box.left,
      dy: y - box.top,
      liftX: x,
      liftY: y,
      travelled: false,
      slot: null,
      pointerId: source && source.pointerId,
      touchId: source && source.touchId,
    };
    origin.classList.add('is-drag-origin');
    document.documentElement.classList.add(kind.name + '-drag-active');
    var selection = window.getSelection && window.getSelection();
    if (selection) selection.removeAllRanges();
    moveTo(x, y);
    scrollFrame = window.requestAnimationFrame(autoScroll);
    return true;
  }

  function autoScroll() {
    scrollFrame = 0;
    if (!drag) return;
    // A touch's events go to the element it began on: once Wt has replaced
    // the item, its touchend never reaches the document.
    if (drag.touchId !== undefined && !drag.origin.isConnected) {
      cancel();
      return;
    }
    var step = scrollStep(drag.y, window.innerHeight);
    if (step) {
      var before = window.scrollY;
      window.scrollBy(0, step);
      if (window.scrollY !== before) moveTo(drag.x, drag.y);
    }
    scrollFrame = window.requestAnimationFrame(autoScroll);
  }

  // The slot the drop would take, or null: nothing until the pointer has
  // travelled, nothing over a list Wt has since replaced, nothing outside
  // the list, nothing where the item would stay where it is.
  function slotNow(x, y) {
    if (!drag || !drag.list.isConnected || !drag.travelled) return null;
    var slot = drag.kind.slotAt(boxes(drag.kind.items(drag.list)), x, y);
    return finalIndex(drag.from, slot) === null ? null : slot;
  }

  function moveTo(x, y) {
    if (!drag) return;
    if (!drag.travelled) drag.travelled = beyond(drag.liftX, drag.liftY, x, y, TOUCH_SLOP);
    drag.copy.style.left = x - drag.dx + 'px';
    drag.copy.style.top = y - drag.dy + 'px';
    drag.x = x;
    drag.y = y;
    drag.slot = slotNow(x, y);
    var at = drag.slot === null ? null : drag.kind.barAt(boxes(drag.kind.items(drag.list)), drag.slot, drag.y);
    if (!at) {
      drag.bar.hidden = true;
      return;
    }
    drag.bar.hidden = false;
    drag.bar.style.left = at.left + 'px';
    drag.bar.style.top = at.top + 'px';
    if (at.width !== undefined) drag.bar.style.width = at.width + 'px';
    if (at.height !== undefined) drag.bar.style.height = at.height + 'px';
  }

  // Ends the drag. With `drop` true and a slot under the pointer, the move
  // is sent and the item keeps its outline until the server's rebuild
  // replaces it (or its answer takes the outline away); otherwise
  // everything is put back. `released` says the pointer is up: else the
  // click its later release makes is waited for.
  function finish(drop, released) {
    if (!drag) return;
    var slot = drop ? slotNow(drag.x, drag.y) : null;
    var current = drag;
    drag = null;
    if (scrollFrame) window.cancelAnimationFrame(scrollFrame);
    scrollFrame = 0;
    if (current.copy.parentNode) current.copy.parentNode.removeChild(current.copy);
    if (current.bar.parentNode) current.bar.parentNode.removeChild(current.bar);
    document.documentElement.classList.remove(current.kind.name + '-drag-active');
    if (released) {
      markEnded();
    } else {
      release.wait({ pointerId: current.pointerId, touchId: current.touchId });
    }

    var to = slot === null ? null : finalIndex(current.from, slot);
    if (to !== null && current.kind.ready()) {
      // The server focuses the moved item in place in the same update; a
      // focus left in the old list would only show a ring on what goes.
      var active = document.activeElement;
      if (active && active !== document.body && current.list.contains(active) && active.blur) active.blur();
      current.kind.drop(current.described, current.from, to);
    } else {
      current.origin.classList.remove('is-drag-origin');
    }
  }

  function cancel() {
    armed = null;
    disarmTouch();
    finish(false, false);
  }

  // ── Touch ───────────────────────────────────────────────────────────────

  function disarmTouch() {
    if (held) window.clearTimeout(held.timer);
    held = null;
  }

  function touchById(list, id) {
    for (var i = 0; i < list.length; i += 1) {
      if (list[i].identifier === id) return list[i];
    }
    return null;
  }

  function touchIds(list) {
    var ids = [];
    for (var i = 0; i < list.length; i += 1) ids.push(list[i].identifier);
    return ids;
  }

  document.addEventListener(
    'touchstart',
    function (event) {
      if (drag) finish(false, true);
      disarmTouch();
      if (event.touches.length !== 1) return;
      freshPress();
      var found = liftable(event.target);
      if (!found) return;
      var touch = event.changedTouches[0];
      held = {
        kind: found.kind,
        origin: found.origin,
        list: found.list,
        id: touch.identifier,
        x: touch.clientX,
        y: touch.clientY,
      };
      held.timer = window.setTimeout(function () {
        var press = held;
        held = null;
        if (!press || !press.origin.isConnected) return;
        if (!lift(press, press.x, press.y, { touchId: press.id })) return;
        if (navigator.vibrate) {
          try {
            navigator.vibrate(10);
          } catch (e) {
            // Refused without a user activation; the lift is what matters.
          }
        }
      }, HOLD_MS);
    },
    { capture: true, passive: true }
  );

  // Non-passive, so a lifted item's moves can stop the page scrolling; the
  // default is prevented only while an item is lifted.
  document.addEventListener(
    'touchmove',
    function (event) {
      if (drag && drag.touchId !== undefined) {
        var moved = touchById(event.changedTouches, drag.touchId);
        if (event.cancelable) event.preventDefault();
        if (moved) moveTo(moved.clientX, moved.clientY);
        return;
      }
      if (!held) return;
      var touch = touchById(event.changedTouches, held.id);
      if (!touch) return;
      if (beyond(held.x, held.y, touch.clientX, touch.clientY, TOUCH_SLOP)) disarmTouch();
    },
    { capture: true, passive: false }
  );

  document.addEventListener(
    'touchend',
    function (event) {
      if (release.touchEnd(touchIds(event.changedTouches))) {
        // The release of a cancelled lift: no click after it.
        if (event.cancelable) event.preventDefault();
        markEnded();
      }
      if (held && touchById(event.changedTouches, held.id)) disarmTouch();
      if (!drag || drag.touchId === undefined) return;
      var lifted = touchById(event.changedTouches, drag.touchId);
      if (!lifted) return;
      // No click after it: the item would open (or close).
      if (event.cancelable) event.preventDefault();
      moveTo(lifted.clientX, lifted.clientY);
      finish(true, true);
    },
    true
  );

  document.addEventListener(
    'touchcancel',
    function (event) {
      release.touchCancel(touchIds(event.changedTouches));
      if (held || (drag && drag.touchId !== undefined)) {
        // No release follows a cancelled touch: nothing is waited for.
        cancel();
        release.clear();
      }
    },
    true
  );

  // The long press's own menu, on an item about to lift or lifted.
  document.addEventListener(
    'contextmenu',
    function (event) {
      var kind = held ? held.kind : drag ? drag.kind : null;
      if (!kind) return;
      var target = event.target && event.target.closest ? event.target : null;
      if (target && target.closest(kind.menuSelector)) event.preventDefault();
    },
    true
  );

  // ── Mouse and pen ───────────────────────────────────────────────────────

  document.addEventListener(
    'pointerdown',
    function (event) {
      if (drag) finish(false, true);
      freshPress();
      armed = null;
      if (event.button !== 0 || !event.isPrimary || event.pointerType === 'touch') return;
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      var found = liftable(event.target);
      if (!found) return;
      armed = {
        kind: found.kind,
        origin: found.origin,
        list: found.list,
        x: event.clientX,
        y: event.clientY,
        pointerId: event.pointerId,
      };
    },
    true
  );

  document.addEventListener('pointermove', function (event) {
    if (drag) {
      if (event.pointerId === drag.pointerId) moveTo(event.clientX, event.clientY);
      return;
    }
    if (!armed || event.pointerId !== armed.pointerId) return;
    if (!armed.origin.isConnected) {
      armed = null;
      return;
    }
    if (!beyond(armed.x, armed.y, event.clientX, event.clientY, DRAG_THRESHOLD)) return;
    var press = armed;
    armed = null;
    lift(press, event.clientX, event.clientY, { pointerId: event.pointerId });
  });

  document.addEventListener('pointerup', function (event) {
    armed = null;
    if (!drag && release.pointerUp(event.pointerId)) {
      // The release of a cancelled lift: the click it makes is swallowed.
      markEnded();
      return;
    }
    if (!drag || event.pointerId !== drag.pointerId) return;
    moveTo(event.clientX, event.clientY);
    finish(true, true);
  });

  // A touch's pointer is cancelled whenever the browser takes the gesture
  // for a scroll; a touch drag ends on touchcancel instead.
  document.addEventListener('pointercancel', function (event) {
    release.pointerCancel(event.pointerId);
    if (armed && event.pointerId === armed.pointerId) armed = null;
    if (drag && event.pointerId === drag.pointerId) {
      // No release follows a cancelled pointer: nothing is waited for.
      cancel();
      release.clear();
    }
  });
  window.addEventListener('blur', cancel);
  document.addEventListener('visibilitychange', function () {
    if (document.hidden) cancel();
  });
  document.addEventListener(
    'keydown',
    function (event) {
      if (event.key !== 'Escape' || !drag) return;
      // Ours alone: nothing underneath closes on this Escape.
      event.preventDefault();
      event.stopPropagation();
      cancel();
    },
    true
  );

  // The browser's own drag of an item's picture or words would take the
  // pointer.
  document.addEventListener('dragstart', function (event) {
    var target = elementOf(event.target);
    if (!target) return;
    for (var i = 0; i < kinds.length; i += 1) {
      if (kinds[i].find(target)) {
        event.preventDefault();
        return;
      }
    }
  });

  // The click that follows a release which ended a lift: what was lifted
  // never opens (or closes) for it.
  window.addEventListener(
    'click',
    function (event) {
      if (!ended) return;
      ended = false;
      window.clearTimeout(endedTimer);
      event.preventDefault();
      event.stopImmediatePropagation();
    },
    true
  );
})();
