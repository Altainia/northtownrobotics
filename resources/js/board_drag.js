// Dragging a task board card onto another column
// (docs/superpowers/specs/2026-11-30-board-drag-design.md).
//
// A primary-button press on a card (mouse or pen) that then moves more than
// DRAG_THRESHOLD pixels lifts it: the card is faded where it was
// (.is-drag-origin), a copy follows the pointer (body > .board-drag-copy,
// aria-hidden and inert, every id stripped), and every column but the card's
// own is marked .is-drop-target, the one under the pointer .is-drop-over.
// Less movement than that was a click: the title, the "⋯" and the tooltips
// behave as they always have. Letting go over another column calls
// window.ntrBoardDrop(taskId, status), and the server moves the card through
// perform_move, announces it and focuses its "⋯" in place; letting go
// anywhere else, Escape, a pointercancel, the window losing focus or the page
// being hidden puts everything back and sends nothing.
//
// Only a board marked data-drag="on" (the viewer may move cards) is touched,
// and nothing happens until window.ntrBoardDrop exists: board_view defines it
// once the session runs scripts (src/tasks/board_view.cpp), never through a
// Wt JSlot (CLAUDE.md's JSlot hazard). Every listener is on the document, so
// a board Wt rebuilds needs nothing re-attached. The column labels and the
// "Drop in …" zones are drawn by CSS (_tasks.scss) from data attributes, so
// nothing is inserted into Wt's containers.
//
// The pieces touch (Task 3) builds on: lift(card, x, y), moveTo(x, y),
// targetAt(x, y) returning {status, element} or null, finish(drop), and the
// `ended` flag that swallows the click following a drag.
(function () {
  var DRAG_THRESHOLD = 6;

  // The press that may become a drag: {card, board, id, x, y}.
  var armed = null;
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

  function lift(card, x, y) {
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
      over: null,
    };
    card.classList.add('is-drag-origin');
    columns(board).forEach(function (column) {
      if (column.getAttribute('data-status') !== drag.status) column.classList.add('is-drop-target');
    });
    document.documentElement.classList.add('board-drag-active');
    var selection = window.getSelection && window.getSelection();
    if (selection) selection.removeAllRanges();
    moveTo(x, y);
    return true;
  }

  // The column under (x, y) that would take the lifted card, or null: the
  // card's own column, anything outside its board and a board Wt has since
  // replaced are not targets.
  function targetAt(x, y) {
    if (!drag || !drag.board.isConnected) return null;
    var hit = document.elementFromPoint(x, y);
    var column = hit && hit.closest ? hit.closest('.board-column[data-status]') : null;
    if (!column || column.closest('.board') !== drag.board) return null;
    var status = column.getAttribute('data-status');
    if (!status || status === drag.status) return null;
    return { status: status, element: column };
  }

  function moveTo(x, y) {
    if (!drag) return;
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
  // is sent and the card stays faded until the server's rebuild replaces it;
  // otherwise everything is put back.
  function finish(drop) {
    if (!drag) return;
    var target = drop ? targetAt(drag.x, drag.y) : null;
    var current = drag;
    drag = null;
    if (current.copy.parentNode) current.copy.parentNode.removeChild(current.copy);
    columns(current.board).forEach(function (column) {
      column.classList.remove('is-drop-target', 'is-drop-over');
    });
    document.documentElement.classList.remove('board-drag-active');
    markEnded();

    if (target && typeof window.ntrBoardDrop === 'function') {
      // A mouse press on the title focused it, and the rebuild is about to
      // remove it: Wt.js would then focus whatever it last saw focused, at
      // the top of the page, before the server's focus_in_place arrives.
      var active = document.activeElement;
      if (active && active !== document.body && current.board.contains(active) && active.blur) active.blur();
      window.ntrBoardDrop(current.taskId, target.status);
    } else {
      current.card.classList.remove('is-drag-origin');
    }
  }

  function cancel() {
    armed = null;
    finish(false);
  }

  document.addEventListener(
    'pointerdown',
    function (event) {
      if (drag) finish(false);
      ended = false;
      window.clearTimeout(endedTimer);
      armed = null;
      if (event.button !== 0 || !event.isPrimary || event.pointerType === 'touch') return;
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      if (typeof window.ntrBoardDrop !== 'function') return;
      var target = event.target && event.target.closest ? event.target : null;
      if (!target) return;
      var card = target.closest('li.board-card[data-task-id][data-status]');
      if (!card || !boardOf(card)) return;
      if (target.closest('.card-move-slot, .card-move-menu, dialog[open]')) return;
      armed = { card: card, x: event.clientX, y: event.clientY, pointerId: event.pointerId };
    },
    true
  );

  document.addEventListener('pointermove', function (event) {
    if (drag) {
      moveTo(event.clientX, event.clientY);
      return;
    }
    if (!armed || event.pointerId !== armed.pointerId) return;
    if (!armed.card.isConnected) {
      armed = null;
      return;
    }
    var dx = event.clientX - armed.x;
    var dy = event.clientY - armed.y;
    if (dx * dx + dy * dy <= DRAG_THRESHOLD * DRAG_THRESHOLD) return;
    var card = armed.card;
    armed = null;
    lift(card, event.clientX, event.clientY);
  });

  document.addEventListener('pointerup', function (event) {
    armed = null;
    if (!drag) return;
    moveTo(event.clientX, event.clientY);
    finish(true);
  });

  document.addEventListener('pointercancel', cancel);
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
