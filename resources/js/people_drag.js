// Dragging a person's card to a new place in its grid on /admin/media/people
// (docs/superpowers/specs/2026-12-11-people-cards-used-in-design.md, §2).
//
// The gesture is album_drag.js's, copied rather than shared (the people
// plan's ruling 12, as that file copied board_drag.js's), and only its pure
// geometry is shared: window.ntrAlbumDrag.slotAt and barBetween, read when a
// card is lifted (album_drag.js is required first). A primary-button press on
// a card (mouse or pen) that then moves more than DRAG_THRESHOLD pixels lifts
// it, and so does a touch held HOLD_MS without moving more than TOUCH_SLOP
// pixels (moving sooner is a scroll). The lifted card is outlined where it
// was (.is-drag-origin), a copy follows the pointer (body > .people-drag-copy,
// aria-hidden and inert, every id stripped), and an orange bar
// (body > .people-drop-bar) stands between the cards where the person will
// land. Letting go calls window.ntrPeopleDrop(gridId, from, to, build): the grid's
// id, the lifted card's place in it (its data-person-index) and the 0-based
// place it takes, counted with the lifted card taken out, and the build the
// grid was drawn in (data-people-build); the server checks
// the grid is still as it drew it, stores the move, redraws, focuses the
// moved card in place and says where it went. Letting go where the bar is
// not shown (outside the card's own grid, or where nothing would change),
// within TOUCH_SLOP pixels of the lift, Escape, the window losing focus, the
// page being hidden, a pointercancel for a mouse or pen drag or a touchcancel
// for a touch one puts everything back and sends nothing.
//
// Only a grid marked data-drag="on" (two or more cards, with scripts) is
// touched, and a drag never leaves its grid: an alumnus cannot change year
// by dragging, because each year is a grid of its own. Nothing happens until
// window.ntrPeopleDrop exists: people_drop_bridge defines it once the
// session runs scripts (src/admin/people_cards.cpp), never through a Wt
// JSlot. Every listener is on the document, so a grid Wt rebuilds needs
// nothing re-attached.
(function () {
  var DRAG_THRESHOLD = 6;
  var HOLD_MS = 450;
  var TOUCH_SLOP = 8;
  var EDGE_BAND = 48;
  var EDGE_SPEED = 16;

  // ── The pure half (tests/js/test_people_drag.mjs) ──────────────────────

  // The 0-based place the card lifted from `from` takes with a drop at the
  // insertion slot `slot` (i before card i), counted with the card taken
  // out; null when nothing is under the pointer or the card would stay
  // where it is.
  function finalIndex(from, slot) {
    if (slot === null || slot === undefined) return null;
    var to = slot > from ? slot - 1 : slot;
    return to === from ? null : to;
  }

  window.ntrPeopleDrag = { finalIndex: finalIndex };

  function geometry() {
    return window.ntrAlbumDrag || null;
  }

  // ── The gesture ─────────────────────────────────────────────────────────

  // The mouse or pen press that may become a drag: {tile, x, y, pointerId}.
  // (A "tile" here is a person's card.)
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
    var grid = tile.closest('ul.people-grid[data-people-grid]');
    return grid && grid.getAttribute('data-drag') === 'on' ? grid : null;
  }

  // The grid's list items, in order.
  function items(grid) {
    return Array.prototype.slice.call(grid.children).filter(function (li) {
      return li.tagName === 'LI';
    });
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
    if (!grid || !geometry()) return false;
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
    copy.classList.add('people-drag-copy');
    copy.style.width = box.width + 'px';
    copy.style.height = box.height + 'px';
    document.body.appendChild(copy);

    var bar = document.createElement('div');
    bar.className = 'people-drop-bar';
    bar.setAttribute('aria-hidden', 'true');
    bar.hidden = true;
    document.body.appendChild(bar);

    drag = {
      tile: tile,
      grid: grid,
      gridId: grid.getAttribute('data-people-grid'),
      build: Number(grid.getAttribute('data-people-build')) || 0,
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
    document.documentElement.classList.add('people-drag-active');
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
  // travelled, nothing over a grid Wt has since replaced, nothing outside
  // the card's own grid, nothing where the card would stay where it is.
  function slotNow(x, y) {
    if (!drag || !drag.grid.isConnected || !drag.travelled) return null;
    var slot = geometry().slotAt(boxes(items(drag.grid)), x, y);
    return finalIndex(drag.from, slot) === null ? null : slot;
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
    var at = drag.slot === null ? null : geometry().barBetween(boxes(items(drag.grid)), drag.slot, drag.y);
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
    document.documentElement.classList.remove('people-drag-active');
    markEnded();

    var to = slot === null ? null : finalIndex(current.from, slot);
    if (to !== null && typeof window.ntrPeopleDrop === 'function') {
      // The server focuses the moved card in place in the same update; a
      // focus left on the old card would only show a ring on what goes.
      var active = document.activeElement;
      if (active && active !== document.body && current.grid.contains(active) && active.blur) active.blur();
      window.ntrPeopleDrop(current.gridId, current.from, to, current.build);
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
    if (typeof window.ntrPeopleDrop !== 'function') return null;
    var target = node && node.closest ? node : node && node.parentElement;
    if (!target) return null;
    if (target.closest('dialog[open]')) return null;
    var tile = target.closest('ul.people-grid > li > [data-person-index]');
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
      // No click after it: the card would open its popup.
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
      if (target && target.closest('ul.people-grid > li')) event.preventDefault();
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
    var tile = target ? target.closest('ul.people-grid > li > [data-person-index]') : null;
    if (tile && gridOf(tile)) event.preventDefault();
  });

  // The click that follows a pointer-up which ended a lift: the card's popup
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
