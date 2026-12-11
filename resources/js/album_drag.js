// Dragging an album photo to a new place in its album
// (docs/superpowers/specs/2026-12-11-media-library-album-editor-design.md).
//
// The gesture is board_drag.js's, copied rather than shared (the plan's
// ruling 12: that script is shipped and hand-checked on a real phone): a
// primary-button press on a tile (mouse or pen) that then moves more than
// DRAG_THRESHOLD pixels lifts it, and so does a touch held HOLD_MS without
// moving more than TOUCH_SLOP pixels (moving sooner is a scroll). The lifted
// tile is outlined where it was (.is-drag-origin), a copy follows the pointer
// (body > .album-drag-copy, aria-hidden and inert, every id stripped), and an
// orange bar (body > .album-drop-bar) stands between the tiles where the
// photo will land. Letting go calls window.ntrAlbumDrop(editorId, key,
// newIndex), newIndex being the 0-based place the photo takes in the final
// list, counted over every tile (a drafter's withheld ones included) with
// the lifted one taken out; the server stores the move, redraws the grid,
// focuses the moved tile in place and says where it went. Letting go where
// the bar is not shown (outside the grid, or where nothing would change),
// within TOUCH_SLOP pixels of the lift, Escape, the window losing focus, the
// page being hidden, a pointercancel for a mouse or pen drag or a
// touchcancel for a touch one puts everything back and sends nothing.
//
// Only a grid marked data-drag="on" (the viewer may change the album) is
// touched, only a tile carrying data-album-key can be lifted (a withheld
// photo has none), and nothing happens until window.ntrAlbumDrop exists:
// album_drop_bridge defines it once the session runs scripts
// (src/admin/album_draft_editor.cpp), never through a Wt JSlot. Every
// listener is on the document, so a grid Wt rebuilds needs nothing
// re-attached. No phone drop bar: a photo moves within one grid, which a
// finger can reach, and the popup's buttons are the other way.
(function () {
  var DRAG_THRESHOLD = 6;
  var HOLD_MS = 450;
  var TOUCH_SLOP = 8;
  var EDGE_BAND = 48;
  var EDGE_SPEED = 16;
  // How far outside a tile (a gap between two) still counts as over it.
  var SLACK = 12;

  // ── The pure half (tests/js/test_album_drag.mjs) ───────────────────────

  // The insertion slot under (x, y) among `rects` (the tiles' boxes in
  // order, {left, top, right, bottom}): i before tile i, n after the last;
  // the left half of a tile is before it, the right half after. A point in
  // a gap counts for the nearest tile within SLACK pixels; null beyond.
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

  // Whether a drop at `slot` moves the tile lifted from `from`: its own
  // place, either side of it, is no move.
  function changes(from, slot) {
    return slot !== from && slot !== from + 1;
  }

  // The 0-based index the lifted tile takes with the drop at (x, y), or
  // null when nothing is under it.
  function dropIndex(rects, x, y, from) {
    var slot = slotAt(rects, x, y);
    if (slot === null) return null;
    return slot > from ? slot - 1 : slot;
  }

  // Where the bar for `slot` is drawn: {x, top, height}, x halfway into the
  // gap before tile `slot` (or after the last tile), as tall as that tile;
  // after the tile before it instead when `slot` starts a row and the
  // pointer's `y` is still on the row above; null for a slot outside the list.
  function barBetween(rects, slot, y) {
    var n = rects.length;
    if (n === 0 || slot < 0 || slot > n) return null;
    var gap = 0;
    if (n > 1 && rects[1].top === rects[0].top) gap = rects[1].left - rects[0].right;
    var before = slot > 0 && slot < n ? rects[slot - 1] : null;
    if (before && before.top !== rects[slot].top && typeof y === 'number' && y < before.bottom + SLACK) {
      // The first slot of a row, with the pointer still on the row above:
      // drawn after that row's last tile, where the pointer is.
      return { x: before.right + gap / 2, top: before.top, height: before.bottom - before.top };
    }
    if (slot === n) {
      var last = rects[n - 1];
      return { x: last.right + gap / 2, top: last.top, height: last.bottom - last.top };
    }
    var r = rects[slot];
    return { x: r.left - gap / 2, top: r.top, height: r.bottom - r.top };
  }

  window.ntrAlbumDrag = { slotAt: slotAt, changes: changes, dropIndex: dropIndex, barBetween: barBetween };

  // ── The gesture ─────────────────────────────────────────────────────────

  // The mouse or pen press that may become a drag: {tile, x, y, pointerId}.
  var armed = null;
  // The touch that may become a drag: {tile, id, x, y, timer}.
  var held = null;
  // The tile lifted, while a drag is under way.
  var drag = null;
  // True between the end of a lift and the click that follows it.
  var ended = false;
  var endedTimer = 0;
  var scrollFrame = 0;

  function gridOf(tile) {
    var grid = tile.closest('[data-album-editor]');
    return grid && grid.getAttribute('data-drag') === 'on' ? grid : null;
  }

  // The grid's list items, in order: every tile, withheld ones included.
  function items(grid) {
    return Array.prototype.slice.call(grid.querySelectorAll('ul.album-grid > li'));
  }

  function boxes(list) {
    return list.map(function (li) {
      var b = li.getBoundingClientRect();
      return { left: b.left, top: b.top, right: b.right, bottom: b.bottom };
    });
  }

  function markEnded() {
    ended = true;
    window.clearTimeout(endedTimer);
    // A click that never comes must not eat a later one.
    endedTimer = window.setTimeout(function () {
      ended = false;
    }, 500);
  }

  function lift(tile, x, y, source) {
    var grid = gridOf(tile);
    if (!grid) return false;
    var li = tile.closest('li');
    var list = items(grid);
    var from = list.indexOf(li);
    if (from < 0) return false;
    var box = tile.getBoundingClientRect();
    var copy = tile.cloneNode(true);
    copy.removeAttribute('id');
    Array.prototype.forEach.call(copy.querySelectorAll('[id]'), function (el) {
      el.removeAttribute('id');
    });
    copy.setAttribute('aria-hidden', 'true');
    copy.setAttribute('inert', '');
    copy.classList.add('album-drag-copy');
    copy.style.width = box.width + 'px';
    document.body.appendChild(copy);

    var bar = document.createElement('div');
    bar.className = 'album-drop-bar';
    bar.setAttribute('aria-hidden', 'true');
    bar.hidden = true;
    document.body.appendChild(bar);

    drag = {
      tile: tile,
      grid: grid,
      editor: grid.getAttribute('data-album-editor'),
      key: tile.getAttribute('data-album-key'),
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
    tile.classList.add('is-drag-origin');
    document.documentElement.classList.add('album-drag-active');
    var selection = window.getSelection && window.getSelection();
    if (selection) selection.removeAllRanges();
    moveTo(x, y);
    scrollFrame = window.requestAnimationFrame(autoScroll);
    return true;
  }

  function scrollStep(y) {
    if (y < EDGE_BAND) return -Math.ceil((EDGE_SPEED * Math.min(EDGE_BAND, EDGE_BAND - y)) / EDGE_BAND);
    var bottom = window.innerHeight;
    if (y > bottom - EDGE_BAND) return Math.ceil((EDGE_SPEED * Math.min(EDGE_BAND, y - (bottom - EDGE_BAND))) / EDGE_BAND);
    return 0;
  }

  function autoScroll() {
    scrollFrame = 0;
    if (!drag) return;
    // A touch's events go to the element it began on: once Wt has replaced
    // the tile, its touchend never reaches the document.
    if (drag.touchId !== undefined && !drag.tile.isConnected) {
      cancel();
      return;
    }
    var step = scrollStep(drag.y);
    if (step) {
      var before = window.scrollY;
      window.scrollBy(0, step);
      if (window.scrollY !== before) moveTo(drag.x, drag.y);
    }
    scrollFrame = window.requestAnimationFrame(autoScroll);
  }

  // The slot the drop would take, or null: nothing until the pointer has
  // travelled, nothing over a grid Wt has since replaced, nothing where the
  // photo would stay where it is.
  function slotNow(x, y) {
    if (!drag || !drag.grid.isConnected || !drag.travelled) return null;
    var slot = slotAt(boxes(items(drag.grid)), x, y);
    return slot !== null && changes(drag.from, slot) ? slot : null;
  }

  function moveTo(x, y) {
    if (!drag) return;
    if (!drag.travelled) {
      var fromX = x - drag.liftX;
      var fromY = y - drag.liftY;
      drag.travelled = fromX * fromX + fromY * fromY > TOUCH_SLOP * TOUCH_SLOP;
    }
    drag.copy.style.left = x - drag.dx + 'px';
    drag.copy.style.top = y - drag.dy + 'px';
    drag.x = x;
    drag.y = y;
    drag.slot = slotNow(x, y);
    var at = drag.slot === null ? null : barBetween(boxes(items(drag.grid)), drag.slot, drag.y);
    if (!at) {
      drag.bar.hidden = true;
      return;
    }
    drag.bar.hidden = false;
    drag.bar.style.left = at.x + 'px';
    drag.bar.style.top = at.top + 'px';
    drag.bar.style.height = at.height + 'px';
  }

  // Ends the drag. With `drop` true and a slot under the pointer, the move
  // is sent and the tile keeps its outline until the server's rebuild
  // replaces it; otherwise everything is put back.
  function finish(drop) {
    if (!drag) return;
    var slot = drop ? slotNow(drag.x, drag.y) : null;
    var current = drag;
    drag = null;
    if (scrollFrame) window.cancelAnimationFrame(scrollFrame);
    scrollFrame = 0;
    if (current.copy.parentNode) current.copy.parentNode.removeChild(current.copy);
    if (current.bar.parentNode) current.bar.parentNode.removeChild(current.bar);
    document.documentElement.classList.remove('album-drag-active');
    markEnded();

    if (slot !== null && typeof window.ntrAlbumDrop === 'function') {
      // The server focuses the moved tile in place in the same update; a
      // focus left on the old tile would only show a ring on what goes.
      var active = document.activeElement;
      if (active && active !== document.body && current.grid.contains(active) && active.blur) active.blur();
      window.ntrAlbumDrop(current.editor, current.key, slot > current.from ? slot - 1 : slot);
    } else {
      current.tile.classList.remove('is-drag-origin');
    }
  }

  function cancel() {
    armed = null;
    disarmTouch();
    finish(false);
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

  // The tile a press on `node` may lift, or null.
  function liftableTile(node) {
    if (typeof window.ntrAlbumDrop !== 'function') return null;
    var target = node && node.closest ? node : node && node.parentElement;
    if (!target) return null;
    if (target.closest('dialog[open]')) return null;
    var tile = target.closest('ul.album-grid > li > [data-album-key]');
    if (!tile || !gridOf(tile)) return null;
    return tile;
  }

  document.addEventListener(
    'touchstart',
    function (event) {
      if (drag) finish(false);
      disarmTouch();
      if (event.touches.length !== 1) return;
      ended = false;
      window.clearTimeout(endedTimer);
      var tile = liftableTile(event.target);
      if (!tile) return;
      var touch = event.changedTouches[0];
      held = { tile: tile, id: touch.identifier, x: touch.clientX, y: touch.clientY };
      held.timer = window.setTimeout(function () {
        var press = held;
        held = null;
        if (!press || !press.tile.isConnected) return;
        if (!lift(press.tile, press.x, press.y, { touchId: press.id })) return;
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

  // Non-passive, so a lifted tile's moves can stop the page scrolling; the
  // default is prevented only while a tile is lifted.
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
      var dx = touch.clientX - held.x;
      var dy = touch.clientY - held.y;
      if (dx * dx + dy * dy > TOUCH_SLOP * TOUCH_SLOP) disarmTouch();
    },
    { capture: true, passive: false }
  );

  document.addEventListener(
    'touchend',
    function (event) {
      if (held && touchById(event.changedTouches, held.id)) disarmTouch();
      if (!drag || drag.touchId === undefined) return;
      var lifted = touchById(event.changedTouches, drag.touchId);
      if (!lifted) return;
      // No click after it: the tile would open its popup.
      if (event.cancelable) event.preventDefault();
      moveTo(lifted.clientX, lifted.clientY);
      finish(true);
    },
    true
  );

  document.addEventListener(
    'touchcancel',
    function () {
      if (held || (drag && drag.touchId !== undefined)) cancel();
    },
    true
  );

  // The long press's own menu, on a tile about to lift or lifted.
  document.addEventListener(
    'contextmenu',
    function (event) {
      if (!held && !drag) return;
      var target = event.target && event.target.closest ? event.target : null;
      if (target && target.closest('ul.album-grid > li')) event.preventDefault();
    },
    true
  );

  // ── Mouse and pen ───────────────────────────────────────────────────────

  document.addEventListener(
    'pointerdown',
    function (event) {
      if (drag) finish(false);
      ended = false;
      window.clearTimeout(endedTimer);
      armed = null;
      if (event.button !== 0 || !event.isPrimary || event.pointerType === 'touch') return;
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      var tile = liftableTile(event.target);
      if (!tile) return;
      armed = { tile: tile, x: event.clientX, y: event.clientY, pointerId: event.pointerId };
    },
    true
  );

  document.addEventListener('pointermove', function (event) {
    if (drag) {
      if (event.pointerId === drag.pointerId) moveTo(event.clientX, event.clientY);
      return;
    }
    if (!armed || event.pointerId !== armed.pointerId) return;
    if (!armed.tile.isConnected) {
      armed = null;
      return;
    }
    var dx = event.clientX - armed.x;
    var dy = event.clientY - armed.y;
    if (dx * dx + dy * dy <= DRAG_THRESHOLD * DRAG_THRESHOLD) return;
    var tile = armed.tile;
    armed = null;
    lift(tile, event.clientX, event.clientY, { pointerId: event.pointerId });
  });

  document.addEventListener('pointerup', function (event) {
    armed = null;
    if (!drag || event.pointerId !== drag.pointerId) return;
    moveTo(event.clientX, event.clientY);
    finish(true);
  });

  // A touch's pointer is cancelled whenever the browser takes the gesture
  // for a scroll; a touch drag ends on touchcancel instead.
  document.addEventListener('pointercancel', function (event) {
    if (armed && event.pointerId === armed.pointerId) armed = null;
    if (drag && event.pointerId === drag.pointerId) cancel();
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

  // The browser's own drag of the tile's picture would take the pointer.
  document.addEventListener('dragstart', function (event) {
    var target = event.target && event.target.closest ? event.target : event.target && event.target.parentElement;
    var tile = target ? target.closest('ul.album-grid > li > [data-album-key]') : null;
    if (tile && gridOf(tile)) event.preventDefault();
  });

  // The click that follows a pointer-up which ended a lift: the tile's popup
  // never opens for it.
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
