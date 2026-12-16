// Dragging a task board card onto another column
// (docs/superpowers/specs/2026-11-30-board-drag-design.md).
//
// A primary-button press on a card (mouse or pen) that then moves more than
// DRAG_THRESHOLD pixels lifts it: the card is outlined where it was
// (.is-drag-origin, a dashed outline, never faded), a copy follows the
// pointer (body > .board-drag-copy, aria-hidden and inert, every id
// stripped), and every column but the card's
// own is marked .is-drop-target, the one under the pointer .is-drop-over.
// Less movement than that was a click: the title, the "⋯" and the tooltips
// behave as they always have. Letting go over another column calls
// window.ntrBoardDrop(taskId, status), and the server moves the card through
// perform_move, announces it and focuses its "⋯" in place; letting go
// anywhere else, or within TOUCH_SLOP pixels of where the card lifted,
// Escape, the window losing focus or the page being hidden puts everything
// back and sends nothing, and so does a pointercancel for a mouse or pen drag
// or a touchcancel for a touch one.
//
// Only a board marked data-drag="on" (the viewer may move cards) is touched,
// and nothing happens until window.ntrBoardDrop exists: board_view defines it
// once the session runs scripts (src/tasks/board_view.cpp), never through a
// Wt JSlot (CLAUDE.md's JSlot hazard). Every listener is on the document, so
// a board Wt rebuilds needs nothing re-attached. The column labels and the
// "Drop in …" zones are drawn by CSS (_tasks.scss) from data attributes, so
// nothing is inserted into Wt's containers.
//
// Touch: a hold of HOLD_MS without moving more than TOUCH_SLOP pixels lifts
// the card (moving sooner is a scroll, and nothing lifts). Once lifted, the
// non-passive touchmove listener prevents the default, so the page stops
// scrolling under the finger, and the long press's contextmenu is prevented.
// Below 48rem ($bp-mobile) a lift also appends a drop bar to <body>
// (body > .board-drop-bar, aria-hidden, plain elements: a pointer target
// only, the keyboard paths being the menu and the Status select): the four
// columns' names, the card's own marked "(now)" and not a target, and "Drop
// here to cancel". While a card is lifted, a pointer within EDGE_BAND pixels
// of the top of the window, or of its bottom (the bar's top, on a phone),
// scrolls the window. A move is confirmed in a toast at the foot of the
// screen; a refused one is said in the board's summary, above the columns.
// After a drop on a phone that summary is watched, and a refusal it shows is
// repeated in a strip at the bottom of the screen (body > .board-drop-strip,
// never a pointer target) when the summary is out of sight; a new lift stops
// that watch and removes any strip, so no strip is ever drawn over a lifted
// card's bar.
//
// Nothing under the pointer is a target until it has moved more than
// TOUCH_SLOP pixels from where the card lifted: the bar appears under a
// finger held low on the screen, and a hold let go without moving is put
// down, never dropped on whatever the bar placed beneath it.
//
// The pieces: lift(card, x, y), moveTo(x, y), targetAt(x, y) returning
// {status, element} or null, finish(drop), and the `ended` flag that swallows
// the click following a drag. A drag follows only the pointer (drag.pointerId)
// or the touch (drag.touchId) that lifted it.
//
// No lift while a live tick is in flight (window.ntrLive.inFlight(),
// live_updates.js): its answer may redraw the card or its column under the
// drag, and the server cannot know a drag began after the tick was sent. A
// mouse or pen lift waits for the next move once the answer is in; a touch's
// hold is tried again every TICK_WAIT_MS. live_updates.js sends no new tick
// while a card is lifted.
(function () {
  var DRAG_THRESHOLD = 6;
  var HOLD_MS = 450;
  var TOUCH_SLOP = 8;
  var EDGE_BAND = 48;
  var EDGE_SPEED = 16;
  var STRIP_WAIT_MS = 2000;
  var TICK_WAIT_MS = 50;
  var STRIP_SHOW_MS = 4000;
  var PHONE = '(max-width: 48rem)';

  // The mouse or pen press that may become a drag: {card, x, y, pointerId}.
  var armed = null;
  // The touch that may become a drag: {card, id, x, y, timer}.
  var held = null;
  // The card lifted, while a drag is under way.
  var drag = null;
  // True between the end of a lift and the click that follows it.
  var ended = false;
  var endedTimer = 0;

  function boardOf(card) {
    var board = card.closest('.board');
    return board && board.getAttribute('data-drag') === 'on' ? board : null;
  }

  function markEnded() {
    ended = true;
    window.clearTimeout(endedTimer);
    // A click that never comes (the pointer let go outside the window, or
    // the drag was cancelled with no press to end) must not eat a later one.
    endedTimer = window.setTimeout(function () {
      ended = false;
    }, 500);
  }

  function columns(board) {
    return Array.prototype.slice.call(board.querySelectorAll('.board-column[data-status]'));
  }

  function isPhone() {
    return !!(window.matchMedia && window.matchMedia(PHONE).matches);
  }

  function addPart(parent, className, text) {
    var part = document.createElement('div');
    part.className = className;
    part.textContent = text;
    parent.appendChild(part);
    return part;
  }

  // The drop bar: a heading, the board's columns in its order (the card's own
  // marked "(now)" and not a target), and the cancel zone.
  function buildBar(board, own) {
    var bar = document.createElement('div');
    bar.className = 'board-drop-bar';
    bar.setAttribute('aria-hidden', 'true');
    addPart(bar, 'board-drop-bar-heading', 'Drop on a column to move it');
    columns(board).forEach(function (column) {
      var status = column.getAttribute('data-status');
      var label = column.getAttribute('data-drop-label') || status;
      var current = status === own;
      var target = addPart(
        bar,
        'board-drop-bar-target' + (current ? ' is-current' : ''),
        current ? label + ' (now)' : label
      );
      target.setAttribute('data-status', status);
    });
    addPart(bar, 'board-drop-bar-cancel', 'Drop here to cancel');
    document.body.appendChild(bar);
    return bar;
  }

  function lift(card, x, y, source) {
    var board = boardOf(card);
    if (!board) return false;
    var box = card.getBoundingClientRect();
    var copy = card.cloneNode(true);
    copy.removeAttribute('id');
    Array.prototype.forEach.call(copy.querySelectorAll('[id]'), function (el) {
      el.removeAttribute('id');
    });
    copy.setAttribute('aria-hidden', 'true');
    copy.setAttribute('inert', '');
    copy.className = 'board-drag-copy';
    copy.style.width = box.width + 'px';
    document.body.appendChild(copy);

    drag = {
      card: card,
      board: board,
      status: card.getAttribute('data-status'),
      taskId: card.getAttribute('data-task-id'),
      copy: copy,
      dx: x - box.left,
      dy: y - box.top,
      liftX: x,
      liftY: y,
      travelled: false,
      over: null,
      pointerId: source && source.pointerId,
      touchId: source && source.touchId,
      bar: isPhone() ? buildBar(board, card.getAttribute('data-status')) : null,
    };
    stopWatching();
    removeStrip();
    card.classList.add('is-drag-origin');
    columns(board).forEach(function (column) {
      if (column.getAttribute('data-status') !== drag.status) column.classList.add('is-drop-target');
    });
    document.documentElement.classList.add('board-drag-active');
    var selection = window.getSelection && window.getSelection();
    if (selection) selection.removeAllRanges();
    moveTo(x, y);
    scrollFrame = window.requestAnimationFrame(autoScroll);
    return true;
  }

  // How far to scroll the window this frame with the pointer at y: up to
  // EDGE_SPEED pixels, scaled by how deep it is in the band at the top of the
  // window or the one above its bottom (the bar's top edge, on a phone). The
  // bar itself is a target, not a band.
  function scrollStep(y) {
    if (y < EDGE_BAND) return -Math.ceil((EDGE_SPEED * Math.min(EDGE_BAND, EDGE_BAND - y)) / EDGE_BAND);
    var bottom = drag.bar ? drag.bar.getBoundingClientRect().top : window.innerHeight;
    if (y > bottom - EDGE_BAND && y < bottom) {
      return Math.ceil((EDGE_SPEED * (y - (bottom - EDGE_BAND))) / EDGE_BAND);
    }
    return 0;
  }

  var scrollFrame = 0;

  function autoScroll() {
    scrollFrame = 0;
    if (!drag) return;
    // A touch's events go to the element it began on: once Wt has replaced
    // the card, its touchend never reaches the document.
    if (drag.touchId !== undefined && !drag.card.isConnected) {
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

  // The column under (x, y) that would take the lifted card, or null: the
  // card's own column, anything outside its board and a board Wt has since
  // replaced are not targets.
  function targetAt(x, y) {
    if (!drag || !drag.board.isConnected || !drag.travelled) return null;
    var hit = document.elementFromPoint(x, y);
    if (drag.bar && hit && drag.bar.contains(hit)) {
      // The cancel zone, the "(now)" entry and the heading are no target.
      var entry = hit.closest('.board-drop-bar-target:not(.is-current)');
      return entry ? { status: entry.getAttribute('data-status'), element: entry } : null;
    }
    var column = hit && hit.closest ? hit.closest('.board-column[data-status]') : null;
    if (!column || column.closest('.board') !== drag.board) return null;
    var status = column.getAttribute('data-status');
    if (!status || status === drag.status) return null;
    return { status: status, element: column };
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
    var target = targetAt(x, y);
    var over = target ? target.element : null;
    if (over !== drag.over) {
      if (drag.over) drag.over.classList.remove('is-drop-over');
      if (over) over.classList.add('is-drop-over');
      drag.over = over;
    }
    drag.x = x;
    drag.y = y;
  }

  // Ends the drag. With `drop` true and a target under the pointer, the move
  // is sent and the card keeps its .is-drag-origin outline until the server's
  // rebuild replaces it; otherwise everything is put back.
  function finish(drop) {
    if (!drag) return;
    var target = drop ? targetAt(drag.x, drag.y) : null;
    var current = drag;
    drag = null;
    if (scrollFrame) window.cancelAnimationFrame(scrollFrame);
    scrollFrame = 0;
    if (current.copy.parentNode) current.copy.parentNode.removeChild(current.copy);
    if (current.bar && current.bar.parentNode) current.bar.parentNode.removeChild(current.bar);
    columns(current.board).forEach(function (column) {
      column.classList.remove('is-drop-target', 'is-drop-over');
    });
    document.documentElement.classList.remove('board-drag-active');
    markEnded();

    if (target && typeof window.ntrBoardDrop === 'function') {
      // A mouse press on the title focused it, and the rebuild is about to
      // remove it. Blurring it here does not stop Wt.js's focus fallback
      // (Wt.js keeps its last focus across a blur); what keeps the page in
      // place is the server's ui::focus_in_place in that same update, which
      // perform_move sends after every drop, moved or refused. The blur only
      // keeps a title the person is not looking at from showing a focus ring.
      var active = document.activeElement;
      if (active && active !== document.body && current.board.contains(active) && active.blur) active.blur();
      var region = current.bar ? current.board.querySelector(':scope > [role="alert"]') : null;
      var said = region && shown(region) ? region.textContent : null;
      window.ntrBoardDrop(current.taskId, target.status);
      if (current.bar) watchOutcome(said);
    } else {
      current.card.classList.remove('is-drag-origin');
    }
  }

  function cancel() {
    armed = null;
    disarmTouch();
    finish(false);
  }

  // ── The outcome on a phone ──────────────────────────────────────────────
  //
  // The board's summary sits above the columns, out of sight once a phone
  // user has scrolled down to drag. A refusal it shows is repeated in a strip
  // where the bar was when the summary cannot be seen; a move is a toast, at
  // the foot of the screen already. The summary is looked up afresh on every
  // change: a rebuild may have replaced it.
  var strip = null;
  var stripTimer = 0;
  // The pending watch for the last drop's sentence: {observer, giveUp}.
  var watching = null;

  function stopWatching() {
    if (!watching) return;
    watching.observer.disconnect();
    window.clearTimeout(watching.giveUp);
    watching = null;
  }

  function liveRegion() {
    return document.querySelector('.board > [role="alert"]');
  }

  // Wt hides the summary (display: none) while it has nothing to say.
  function shown(element) {
    return element.style.display !== 'none' && !element.hidden;
  }

  function removeStrip() {
    window.clearTimeout(stripTimer);
    if (strip && strip.parentNode) strip.parentNode.removeChild(strip);
    strip = null;
  }

  function showStrip(text) {
    removeStrip();
    strip = document.createElement('div');
    strip.className = 'board-drop-strip';
    strip.setAttribute('aria-hidden', 'true');
    strip.textContent = text;
    document.body.appendChild(strip);
    stripTimer = window.setTimeout(removeStrip, STRIP_SHOW_MS);
  }

  function watchOutcome(said) {
    stopWatching();
    if (typeof MutationObserver !== 'function') return;
    var observer = new MutationObserver(function (records) {
      var region = liveRegion();
      if (!region) return;
      var text = shown(region) ? region.textContent : '';
      var touched = records.some(function (record) {
        return region === record.target || region.contains(record.target);
      });
      if (!touched && text === said) return;
      if (!text || !text.trim()) return;
      stopWatching();
      // Belt and braces: a lift stops the watch, so no card is held here.
      if (drag) return;
      var box = region.getBoundingClientRect();
      if (box.bottom <= 0 || box.top >= window.innerHeight) showStrip(text);
    });
    observer.observe(document.body, { childList: true, subtree: true, characterData: true });
    watching = { observer: observer, giveUp: window.setTimeout(stopWatching, STRIP_WAIT_MS) };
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

  function tickInFlight() {
    return !!(window.ntrLive && typeof window.ntrLive.inFlight === 'function' && window.ntrLive.inFlight());
  }

  // `card` still on the page, else the card the board drew in its place (a
  // tick's redraw of the same task), else null.
  function current(card) {
    if (card.isConnected) return card;
    var id = card.getAttribute('data-task-id');
    var again = document.querySelector('li.board-card[data-task-id="' + id + '"][data-status]');
    return again && boardOf(again) ? again : null;
  }

  // The card a press on `node` may lift, or null.
  function liftableCard(node) {
    if (typeof window.ntrBoardDrop !== 'function') return null;
    var target = node && node.closest ? node : node && node.parentElement;
    if (!target) return null;
    var card = target.closest('li.board-card[data-task-id][data-status]');
    if (!card || !boardOf(card)) return null;
    if (target.closest('.card-move-slot, .card-move-menu, dialog[open]')) return null;
    return card;
  }

  document.addEventListener(
    'touchstart',
    function (event) {
      if (drag) finish(false);
      disarmTouch();
      if (event.touches.length !== 1) return;
      ended = false;
      window.clearTimeout(endedTimer);
      var card = liftableCard(event.target);
      if (!card) return;
      var touch = event.changedTouches[0];
      held = { card: card, id: touch.identifier, x: touch.clientX, y: touch.clientY };
      var hold = function () {
        var press = held;
        if (!press) return;
        if (tickInFlight()) {
          press.timer = window.setTimeout(hold, TICK_WAIT_MS);
          return;
        }
        held = null;
        var card = current(press.card);
        if (!card) return;
        if (!lift(card, press.x, press.y, { touchId: press.id })) return;
        if (navigator.vibrate) {
          try {
            navigator.vibrate(10);
          } catch (e) {
            // Refused without a user activation; the lift is what matters.
          }
        }
      };
      held.timer = window.setTimeout(hold, HOLD_MS);
    },
    { capture: true, passive: true }
  );

  // Non-passive, so a lifted card's moves can stop the page scrolling; the
  // default is prevented only while a card is lifted.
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

  // The long press's own menu, on a card about to lift or lifted.
  document.addEventListener(
    'contextmenu',
    function (event) {
      if (!held && !drag) return;
      var target = event.target && event.target.closest ? event.target : null;
      if (target && target.closest('li.board-card')) event.preventDefault();
    },
    true
  );

  // A pen hovering: see _tasks.scss's html.board-pen-near. Set by hover,
  // which a pen reports before it touches, because touch-action is settled
  // before the press; taken away by anything else that moves or touches.
  document.addEventListener(
    'pointerover',
    function (event) {
      document.documentElement.classList.toggle('board-pen-near', event.pointerType === 'pen');
    },
    true
  );

  document.addEventListener(
    'pointerdown',
    function (event) {
      if (drag) finish(false);
      ended = false;
      window.clearTimeout(endedTimer);
      armed = null;
      if (event.button !== 0 || !event.isPrimary || event.pointerType === 'touch') return;
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      var card = liftableCard(event.target);
      if (!card) return;
      armed = { card: card, x: event.clientX, y: event.clientY, pointerId: event.pointerId };
    },
    true
  );

  document.addEventListener('pointermove', function (event) {
    if (drag) {
      if (event.pointerId === drag.pointerId) moveTo(event.clientX, event.clientY);
      return;
    }
    if (!armed || event.pointerId !== armed.pointerId) return;
    var dx = event.clientX - armed.x;
    var dy = event.clientY - armed.y;
    if (dx * dx + dy * dy <= DRAG_THRESHOLD * DRAG_THRESHOLD) return;
    // Held until the tick's answer is in; the next move lifts. Past the
    // threshold it is a drag either way, so a release before then swallows
    // its click as a lift's would (pointerup).
    if (tickInFlight()) {
      armed.moved = true;
      return;
    }
    var card = current(armed.card);
    armed = null;
    if (!card) return;
    lift(card, event.clientX, event.clientY, { pointerId: event.pointerId });
  });

  document.addEventListener('pointerup', function (event) {
    if (armed && armed.moved && event.pointerId === armed.pointerId) markEnded();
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
      // Ours alone: no popup or menu underneath closes on this Escape.
      event.preventDefault();
      event.stopPropagation();
      cancel();
    },
    true
  );

  // The browser's own drag of the title link (or of a selection) would take
  // the pointer away from us.
  document.addEventListener('dragstart', function (event) {
    var target = event.target && event.target.closest ? event.target : event.target && event.target.parentElement;
    if (target && target.closest('li.board-card') && boardOf(target.closest('li.board-card'))) event.preventDefault();
  });

  // The click that follows a pointer-up which ended a lift: the title's quick
  // look, and in_session.js's data-in-place handling, never see it.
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
