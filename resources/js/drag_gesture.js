// The drag gesture shared by album_drag.js (an album photo), people_drag.js
// (a person's card), section_drag.js (a page section's bar),
// documents_drag.js (a team document's row), pages_drag.js, sponsors_drag.js
// and document_headings_drag.js (a documents heading), each of which is a
// configuration of it, registered with window.ntrDragGesture.register.
// board_drag.js keeps its own copy (it has a phone drop bar and columns).
//
// A primary-button press (mouse or pen) on something a kind may lift that then
// moves more than DRAG_THRESHOLD pixels lifts it, and so does a touch held
// HOLD_MS without moving more than TOUCH_SLOP pixels (moving sooner is a
// scroll). The lifted item is outlined where it was (.is-drag-origin), a copy
// follows the pointer (body > .<name>-drag-copy, aria-hidden and inert, or in
// the popup holding the press for an inDialog kind, below), and an orange bar
// (body > .<name>-drop-bar, likewise) stands where it will land, while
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
//   drop(described, from, to, list), the report: `to` is the place taken in
//                          `list` (the lifted item's own list for a kind of
//                          one list);
//
//   and, for a kind whose items may move between lists (documents_drag.js):
//   find's answer also holds `lists`, every list a drop may land in, in page
//                          order, the lifted item's among them;
//   zone(list),            the element whose box takes a drop into `list`
//                          while it holds no item (null for none);
//   barAt's fourth argument is that zone's box, for a list with no item.
//   A drop in another list reports the slot itself as `to` (nothing taken
//   out there).
//
//   and, for a kind lifted from the keyboard as well (keyboard: true): Space
//   or Enter on what find accepts lifts it, Up and Down move the bar one place
//   (across the end of a list into the next, through an empty one too), Enter
//   or Space drops, Escape cancels and Tab puts it back, each said in a polite
//   live region (body > #drag-status, made by this script; inside the popup
//   for an inDialog kind lifted there):
//   label(origin),         the item's name, for those sentences;
//   listLabel(list),       a list's name, for those sentences.
//
//   and, for a kind whose lists may stand in a modal popup (inDialog: true;
//   checklist.js, in the task quick look): a press inside an open <dialog>
//   lifts it, which every other kind refuses (its copy and bar would be drawn
//   in document.body, under the modal top layer, and the page there is
//   inert). The copy, the bar and the live region are then drawn inside the
//   innermost open <dialog> holding the press, as mention_suggest.js draws
//   its list, and the edge scroll scrolls that dialog. Escape during such a
//   drag cancels the drag alone: it is taken in the document's capture
//   phase, before dialog.js's own listener on the dialog sees it.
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

  // Whether (x, y) is within SLACK pixels of box r, and how far: -1 beyond.
  function distanceTo(r, x, y) {
    var dx = x < r.left ? r.left - x : x > r.right ? x - r.right : 0;
    var dy = y < r.top ? r.top - y : y > r.bottom ? y - r.bottom : 0;
    return Math.max(dx, dy);
  }

  // The slot under (x, y) across several lists: `groups` holds each list's
  // {rects, zone} (its items' boxes in order, and for a list with no item
  // the box of its drop zone, else null). The list is the one with an item
  // (or, empty, a zone) nearest the pointer within SLACK pixels; the slot is
  // `slotAt`'s in it (0 in an empty one). {list, slot}, or null.
  function slotAcross(groups, x, y, slotAt) {
    var best = -1;
    var bestDistance = Infinity;
    for (var i = 0; i < groups.length; i += 1) {
      var g = groups[i];
      var targets = g.rects.length ? g.rects : g.zone ? [g.zone] : [];
      for (var j = 0; j < targets.length; j += 1) {
        var d = distanceTo(targets[j], x, y);
        if (d < bestDistance) {
          best = i;
          bestDistance = d;
        }
      }
    }
    if (best < 0 || bestDistance > SLACK) return null;
    if (!groups[best].rects.length) return { list: best, slot: 0 };
    var slot = slotAt(groups[best].rects, x, y);
    return slot === null || slot === undefined ? null : { list: best, slot: slot };
  }

  // The place {list, index} a drop at `target` ({list, slot}, as slotAcross
  // answers) gives the item lifted from place `from` of list `fromList`: in
  // its own list finalIndex's (null where it would stay), in another the slot
  // itself.
  function placeAcross(fromList, from, target) {
    if (!target) return null;
    if (target.list !== fromList) return { list: target.list, index: target.slot };
    var to = finalIndex(from, target.slot);
    return to === null ? null : { list: target.list, index: to };
  }

  // One keyboard step from `place` ({list, index}) in direction `dir` (-1 up,
  // +1 down), over lists holding `counts` items each (the lifted item not
  // counted in its own): a list of n items has the places 0…n, the end of one
  // list is followed by the start of the next, and the very first and very
  // last places stay.
  function keyStep(counts, place, dir) {
    if (dir < 0) {
      if (place.index > 0) return { list: place.list, index: place.index - 1 };
      if (place.list > 0) return { list: place.list - 1, index: counts[place.list - 1] };
      return place;
    }
    if (place.index < counts[place.list]) return { list: place.list, index: place.index + 1 };
    if (place.list < counts.length - 1) return { list: place.list + 1, index: 0 };
    return place;
  }

  // Whether `kind` may lift from a press whose innermost open <dialog> is
  // `dialog` (null for none): outside a popup always, inside one only a kind
  // marked inDialog.
  function mayLiftIn(kind, dialog) {
    return !dialog || kind.inDialog === true;
  }

  // The insertion slot (as slotAt counts, the lifted item in its list) where
  // the bar for keyboard place `index` stands: in the lifted item's own list,
  // past it for a place after it.
  function slotOfPlace(own, from, index) {
    return own && index > from ? index + 1 : index;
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
    slotAcross: slotAcross,
    placeAcross: placeAcross,
    keyStep: keyStep,
    slotOfPlace: slotOfPlace,
    mayLiftIn: mayLiftIn,
    releaseWatch: releaseWatch,
    stripCopy: stripCopy,
    register: function (kind) {
      kinds.push(kind);
    },
  };

  // ── The gesture ─────────────────────────────────────────────────────────

  // The mouse or pen press that may become a drag: {kind, origin, list, lists, x, y, pointerId}.
  var armed = null;
  // The touch that may become a drag: {kind, origin, list, lists, id, x, y, timer}.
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

  // What a press on `node` may lift: {kind, origin, list, lists, host}, or
  // null. `host` is the innermost open <dialog> holding the press (null for
  // none), where the copy and the bar are drawn.
  function liftable(node) {
    var target = elementOf(node);
    if (!target) return null;
    var dialog = target.closest('dialog[open]') || null;
    for (var i = 0; i < kinds.length; i += 1) {
      var kind = kinds[i];
      if (!mayLiftIn(kind, dialog) || !kind.ready()) continue;
      var found = kind.find(target);
      if (found) return { kind: kind, origin: found.origin, list: found.list, lists: found.lists, host: dialog };
    }
    return null;
  }

  // Where a drag's copy, bar and live region are drawn.
  function parentFor(host) {
    return host && host.isConnected ? host : document.body;
  }

  // Lifts `press`'s origin ({kind, origin, list}, as liftable found it).
  // A keyboard lift (source.keyboard) makes no copy: nothing follows a
  // pointer.
  function lift(press, x, y, source) {
    var kind = press.kind;
    var origin = press.origin;
    var list = press.list;
    if (!list.isConnected) return false;
    var lists = press.lists && press.lists.length ? press.lists : [list];
    var fromList = lists.indexOf(list);
    if (fromList < 0) return false;
    var from = kind.items(list).indexOf(kind.itemOf(origin));
    if (from < 0) return false;
    var keyboard = !!(source && source.keyboard);
    var copy = null;
    var box = null;
    if (!keyboard) {
      var made = kind.copy(origin);
      if (!made) return false;
      box = made.box.getBoundingClientRect();
      copy = made.node;
      copy.setAttribute('aria-hidden', 'true');
      copy.setAttribute('inert', '');
      copy.classList.add(kind.name + '-drag-copy');
      copy.style.width = box.width + 'px';
      if (kind.copyHeight) copy.style.height = box.height + 'px';
      parentFor(press.host).appendChild(copy);
    }

    var bar = document.createElement('div');
    bar.className = kind.name + '-drop-bar';
    bar.setAttribute('aria-hidden', 'true');
    bar.hidden = true;
    parentFor(press.host).appendChild(bar);

    drag = {
      kind: kind,
      origin: origin,
      list: list,
      lists: lists,
      fromList: fromList,
      described: kind.describe(origin, list, from),
      from: from,
      copy: copy,
      bar: bar,
      host: press.host || null,
      dx: box ? x - box.left : 0,
      dy: box ? y - box.top : 0,
      liftX: x,
      liftY: y,
      travelled: false,
      slot: null,
      pointerId: source && source.pointerId,
      touchId: source && source.touchId,
      keyboard: keyboard,
      place: { list: fromList, index: from },
    };
    if (drag.host && drag.host.addEventListener) {
      // The popup closing mid-drag (nothing closes the quick look on its own
      // today, but a drop measured against a hidden list would send a move
      // nobody saw): put back, nothing sent.
      drag.hostClosed = function () {
        if (!drag || drag.hostClosed !== closed) return;
        var host = drag.host;
        cancel();
        // The live region back in the page, where a closed popup's is not read.
        var region = document.getElementById('drag-status');
        if (region && host.contains(region)) document.body.appendChild(region);
      };
      var closed = drag.hostClosed;
      drag.host.addEventListener('close', closed);
    }
    origin.classList.add('is-drag-origin');
    document.documentElement.classList.add(kind.name + '-drag-active');
    var selection = window.getSelection && window.getSelection();
    if (selection) selection.removeAllRanges();
    if (keyboard) return true;
    moveTo(x, y);
    scrollFrame = window.requestAnimationFrame(autoScroll);
    return true;
  }

  function autoScroll() {
    scrollFrame = 0;
    if (!drag || drag.keyboard) return;
    // A touch's events go to the element it began on: once Wt has replaced
    // the item, its touchend never reaches the document.
    if (drag.touchId !== undefined && !drag.origin.isConnected) {
      cancel();
      return;
    }
    if (drag.host) {
      // In a popup the dialog itself scrolls, not the page under it.
      var frame = drag.host.getBoundingClientRect();
      var inner = scrollStep(drag.y - frame.top, frame.height);
      if (inner) {
        var was = drag.host.scrollTop;
        drag.host.scrollTop = was + inner;
        if (drag.host.scrollTop !== was) moveTo(drag.x, drag.y);
      }
    } else {
      var step = scrollStep(drag.y, window.innerHeight);
      if (step) {
        var before = window.scrollY;
        window.scrollBy(0, step);
        if (window.scrollY !== before) moveTo(drag.x, drag.y);
      }
    }
    scrollFrame = window.requestAnimationFrame(autoScroll);
  }

  function zoneBox(list) {
    var zone = drag.kind.zone ? drag.kind.zone(list) : null;
    if (!zone) return null;
    var b = zone.getBoundingClientRect();
    return { left: b.left, top: b.top, right: b.right, bottom: b.bottom };
  }

  // Where a drop would land, {list (an index into drag.lists), slot}, or
  // null: nothing until the pointer has travelled, nothing over a list Wt has
  // since replaced, nothing outside the lists, nothing where the item would
  // stay where it is.
  function slotNow(x, y) {
    if (!drag || !drag.list.isConnected || !drag.travelled) return null;
    if (drag.lists.length === 1) {
      var slot = drag.kind.slotAt(boxes(drag.kind.items(drag.list)), x, y);
      return finalIndex(drag.from, slot) === null ? null : { list: 0, slot: slot };
    }
    var groups = drag.lists.map(function (l) {
      return { rects: l.isConnected ? boxes(drag.kind.items(l)) : [], zone: l.isConnected ? zoneBox(l) : null };
    });
    var target = slotAcross(groups, x, y, drag.kind.slotAt);
    return placeAcross(drag.fromList, drag.from, target) === null ? null : target;
  }

  // The bar at `target` ({list, slot}), or hidden for null.
  function showBar(target) {
    var list = target ? drag.lists[target.list] : null;
    var at = null;
    if (list) {
      var rects = boxes(drag.kind.items(list));
      at = drag.kind.barAt(rects, target.slot, drag.y, rects.length ? null : zoneBox(list));
    }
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

  function moveTo(x, y) {
    if (!drag) return;
    if (!drag.travelled) drag.travelled = beyond(drag.liftX, drag.liftY, x, y, TOUCH_SLOP);
    drag.copy.style.left = x - drag.dx + 'px';
    drag.copy.style.top = y - drag.dy + 'px';
    drag.x = x;
    drag.y = y;
    drag.slot = slotNow(x, y);
    showBar(drag.slot);
  }

  // Where the drop now would land, {list (an element), index}, or null.
  function placeNow() {
    if (!drag) return null;
    if (drag.host && !drag.host.open) return null;
    var place;
    if (drag.keyboard) {
      place = drag.place;
      if (place.list === drag.fromList && place.index === drag.from) return null;
    } else {
      place = placeAcross(drag.fromList, drag.from, slotNow(drag.x, drag.y));
      if (!place) return null;
    }
    var list = drag.lists[place.list];
    return list && list.isConnected ? { list: list, index: place.index } : null;
  }

  // Ends the drag. With `drop` true and a slot under the pointer, the move
  // is sent and the item keeps its outline until the server's rebuild
  // replaces it (or its answer takes the outline away); otherwise
  // everything is put back. `released` says the pointer is up: else the
  // click its later release makes is waited for.
  // A keyboard drag waits for no release and swallows no click: its keys
  // made none.
  function finish(drop, released) {
    if (!drag) return;
    var target = drop ? placeNow() : null;
    var current = drag;
    drag = null;
    if (scrollFrame) window.cancelAnimationFrame(scrollFrame);
    scrollFrame = 0;
    if (current.copy && current.copy.parentNode) current.copy.parentNode.removeChild(current.copy);
    if (current.bar.parentNode) current.bar.parentNode.removeChild(current.bar);
    if (current.hostClosed) current.host.removeEventListener('close', current.hostClosed);
    document.documentElement.classList.remove(current.kind.name + '-drag-active');
    if (current.keyboard) {
      // Nothing to wait for.
    } else if (released) {
      markEnded();
    } else {
      release.wait({ pointerId: current.pointerId, touchId: current.touchId });
    }

    if (target !== null && current.kind.ready()) {
      // The server focuses the moved item in place in the same update; a
      // focus left in the old list would only show a ring on what goes.
      var active = document.activeElement;
      if (active && active !== document.body && current.list.contains(active) && active.blur) active.blur();
      current.kind.drop(current.described, current.from, target.index, target.list);
    } else {
      current.origin.classList.remove('is-drag-origin');
      if (current.keyboard) say(current.kind.label(current.origin) + ' put back.', current.host);
    }
  }

  function cancel() {
    armed = null;
    disarmTouch();
    finish(false, false);
  }

  // ── The keyboard ────────────────────────────────────────────────────────

  var statusTimer = 0;

  // Says `words` in the polite live region #drag-status, in document.body or
  // inside `host`, the popup holding the drag, when there is one (the page
  // under a modal popup is inert, and not read), made empty the first time and filled
  // on a later tick (a region that arrives holding its words is often not
  // read).
  function say(words, host) {
    var region = document.getElementById('drag-status');
    var parent = parentFor(host);
    if (!region) {
      region = document.createElement('div');
      region.id = 'drag-status';
      region.className = 'visually-hidden';
      region.setAttribute('aria-live', 'polite');
    }
    if (region.parentNode !== parent) parent.appendChild(region);
    window.clearTimeout(statusTimer);
    region.textContent = '';
    statusTimer = window.setTimeout(function () {
      region.textContent = words;
    }, 60);
  }

  // The items each of the drag's lists holds, the lifted one not counted in
  // its own.
  function placeCounts() {
    return drag.lists.map(function (l, i) {
      var n = l.isConnected ? drag.kind.items(l).length : 0;
      return i === drag.fromList ? n - 1 : n;
    });
  }

  function keyMove(dir) {
    var counts = placeCounts();
    var next = keyStep(counts, drag.place, dir);
    if (next === drag.place) return;
    drag.place = next;
    var list = drag.lists[next.list];
    var own = next.list === drag.fromList;
    var items = drag.kind.items(list);
    var shown = items[slotOfPlace(own, drag.from, next.index)] || items[items.length - 1];
    if (!shown && drag.kind.zone) shown = drag.kind.zone(list);
    if (shown && shown.scrollIntoView) shown.scrollIntoView({ block: 'nearest' });
    var stays = own && next.index === drag.from;
    showBar(stays ? null : { list: next.list, slot: slotOfPlace(own, drag.from, next.index) });
    var where =
      'Position ' + (next.index + 1) + ' of ' + (counts[next.list] + 1) + ' in ' + drag.kind.listLabel(list) + '.';
    say(stays ? where + ' Where it was.' : where, drag.host);
  }

  function keyLift(found) {
    if (!lift(found, 0, 0, { keyboard: true })) return;
    say(
      'Lifted ' +
        found.kind.label(found.origin) +
        '. Up and Down arrows move it, Enter drops it, Escape puts it back.',
      found.host
    );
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
        lists: found.lists,
        host: found.host,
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
        lists: found.lists,
        host: found.host,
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
      if (drag && drag.keyboard) {
        if (event.key === 'Tab') {
          cancel();
          return;
        }
        var key = event.key;
        if (key !== 'Escape' && key !== 'Enter' && key !== ' ' && key !== 'ArrowUp' && key !== 'ArrowDown') return;
        // Ours alone: no scroll, no press, nothing underneath closing.
        event.preventDefault();
        event.stopPropagation();
        if (key === 'Escape') cancel();
        else if (key === 'ArrowUp') keyMove(-1);
        else if (key === 'ArrowDown') keyMove(1);
        else finish(true, true);
        return;
      }
      if (!drag && (event.key === ' ' || event.key === 'Enter')) {
        if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey || event.repeat) return;
        var found = liftable(event.target);
        if (!found || !found.kind.keyboard) return;
        event.preventDefault();
        event.stopPropagation();
        freshPress();
        keyLift(found);
        return;
      }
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
