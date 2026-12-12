// A page's sections in the page editor, each a <details> whose summary is its
// bar (docs/superpowers/specs/2026-12-11-help-photo-questions-section-
// accordion-design.md, §3): dragging a bar to reorder, every open and close
// reported to the server, and the bar's words following the Heading field.
//
// Dragging. The gesture is people_drag.js's (album_drag.js's), copied rather
// than shared, as those copied board_drag.js's; only the pure geometry is
// shared: window.ntrAlbumDrag.slotAt and barBetween (album_drag.js is
// required first), given each section's box with its axes swapped, so that a
// one-column list reads as one row and "before or after" is the top or bottom
// half of a section. A primary-button press on a section's summary (mouse or
// pen) that then moves more than DRAG_THRESHOLD pixels lifts it, and so does a
// touch held HOLD_MS without moving more than TOUCH_SLOP pixels (moving sooner
// is a scroll). The lifted section is outlined where it was (.is-drag-origin),
// a copy of its bar follows the pointer (body > .section-drag-copy,
// aria-hidden and inert), and an orange bar (body > .section-drop-bar) lies
// across the list where it will land. Letting go calls
// window.ntrSectionDrop(from, to, build): the lifted section's place in the
// list (its data-section-index), the 0-based place it takes, counted with it
// taken out, and the build the list was drawn in (data-section-build); the
// server refuses a drop from an older build, stores the move in the working
// copy, redraws, focuses the moved section's summary and says where it went.
// Letting go where the bar is not shown (outside the list, or where nothing
// would change), within TOUCH_SLOP pixels of the lift, Escape, the window
// losing focus, the page being hidden, a pointercancel for a mouse or pen drag
// or a touchcancel for a touch one puts everything back and sends nothing. The
// click that ends a lift is swallowed, so a drag never opens or closes the
// section: after a drop at once, after a cancel with the pointer still down
// at that pointer's release, however late.
//
// Only a section marked data-drag="on" (two or more sections, with scripts,
// and the viewer may draft) is touched, and nothing happens until
// window.ntrSectionDrop exists: section_list_bridge defines it once the
// session runs scripts (src/admin/section_list.cpp), never through a Wt
// JSlot.
//
// Open and closed. Every section's toggle event is reported through
// window.ntrSectionToggle(wrapperId, open), so the server's next rebuild draws
// the same sections open; only a change from what was last reported, or from
// what the server drew (data-section-open), is reported. One listener for the
// document, in the capture phase (toggle does not bubble): here, in a script
// site_shell requires, so a page reload of a live session keeps it.
//
// The bar's words. Typing in a section's Heading field (#<wrapper id>-heading)
// puts its trimmed value in the summary, else the wrapper's
// data-section-untitled ("Text (no heading)"). Changing the Type select
// (#<wrapper id>-type) puts the new type in the visually hidden ", Text,
// section 1 of 3" after it and in data-section-untitled.
//
// Every listener is on the document, so a list Wt rebuilds needs nothing
// re-attached.
(function () {
  if (window.ntrSectionDrag) return;

  var DRAG_THRESHOLD = 6;
  var HOLD_MS = 450;
  var TOUCH_SLOP = 8;
  var EDGE_BAND = 48;
  var EDGE_SPEED = 16;

  // ── The pure half (tests/js/test_section_drag.mjs) ─────────────────────

  // The 0-based place the section lifted from `from` takes with a drop at
  // the insertion slot `slot` (i before section i), counted with the section
  // taken out; null when nothing is under the pointer or it would stay
  // where it is.
  function finalIndex(from, slot) {
    if (slot === null || slot === undefined) return null;
    var to = slot > from ? slot - 1 : slot;
    return to === from ? null : to;
  }

  // A box with its axes swapped: a column read as a row.
  function flip(r) {
    return { left: r.top, top: r.left, right: r.bottom, bottom: r.right };
  }

  // The insertion slot under (x, y) among the sections' boxes, in order, or
  // null: album_drag.js's slotAt over the swapped boxes.
  function slotIn(geometry, rects, x, y) {
    return geometry.slotAt(rects.map(flip), y, x);
  }

  // Where the bar for `slot` lies: {left, top, width}, across the gap above
  // section `slot` (below the last for slot n); null outside the list.
  function barAt(geometry, rects, slot) {
    var at = geometry.barBetween(rects.map(flip), slot);
    return at ? { left: at.top, top: at.x, width: at.height } : null;
  }

  // What a section's bar says for a Heading field holding `value`.
  function summaryText(value, untitled) {
    var heading = String(value || '').trim();
    return heading || untitled || '';
  }

  // What a bar with no heading says for a section of the type `label`
  // (admin::section_untitled).
  function untitledText(label) {
    return label + ' (no heading)';
  }

  // The hidden suffix ", Text, section 1 of 3" with its type now `label`
  // (admin::section_summary_suffix); a suffix of another shape is left.
  function suffixText(suffix, label) {
    var found = /, (section \d+ of \d+)$/.exec(String(suffix || ''));
    return found ? ', ' + label + ', ' + found[1] : suffix;
  }

  // Whether a section's toggle to `open` is news to the server: it differs
  // from what was last reported for that <details> (`last`, undefined for
  // one not reported yet), else from what the server drew (`drawn`, null
  // when it did not say).
  function toggleIsNews(last, drawn, open) {
    var known = last === undefined ? drawn : last;
    return open !== known;
  }

  window.ntrSectionDrag = {
    finalIndex: finalIndex,
    slotIn: slotIn,
    barAt: barAt,
    summaryText: summaryText,
    untitledText: untitledText,
    suffixText: suffixText,
    toggleIsNews: toggleIsNews,
  };

  function geometry() {
    return window.ntrAlbumDrag || null;
  }

  // ── Open and closed ────────────────────────────────────────────────────

  // Opens and closes made before window.ntrSectionToggle existed (a Used in
  // landing, scroll_to_use.js, on the page's first, plain render), by wrapper
  // id, the last state each reached. section_list_bridge calls
  // window.ntrSectionFlush once it has defined ntrSectionToggle.
  var pending = {};

  function report(id, open) {
    if (typeof window.ntrSectionToggle === 'function') {
      window.ntrSectionToggle(id, open);
    } else {
      pending[id] = open;
    }
  }

  window.ntrSectionFlush = function () {
    if (typeof window.ntrSectionToggle !== 'function') return;
    var held = pending;
    pending = {};
    Object.keys(held).forEach(function (id) {
      window.ntrSectionToggle(id, held[id]);
    });
  };

  // By wrapper id, the <details> last seen there and the state last
  // reported for it. A <details open> arriving in the server's HTML fires a
  // toggle too: one the server drew that way (the wrapper's
  // data-section-open) is not reported back.
  var known = {};

  document.addEventListener(
    'toggle',
    function (event) {
      var details = event.target;
      if (typeof HTMLDetailsElement === 'undefined' || !(details instanceof HTMLDetailsElement)) return;
      var wrapper = details.parentElement;
      if (!wrapper || !wrapper.hasAttribute('data-section-index')) return;
      var open = details.open ? 1 : 0;
      var seen = known[wrapper.id];
      var last = seen && seen.details === details ? seen.open : undefined;
      var drawnAttr = wrapper.getAttribute('data-section-open');
      var drawn = drawnAttr === '1' ? 1 : drawnAttr === '0' ? 0 : null;
      known[wrapper.id] = { details: details, open: open };
      if (toggleIsNews(last, drawn, open)) report(wrapper.id, open);
    },
    true
  );

  // ── The bar's words ────────────────────────────────────────────────────

  // The summary's shown words: its first child that is not the hidden suffix.
  function summaryWords(wrapper) {
    var summary = wrapper.querySelector(':scope > details > summary');
    if (!summary) return null;
    for (var i = 0; i < summary.children.length; i += 1) {
      if (!summary.children[i].classList.contains('visually-hidden')) return summary.children[i];
    }
    return null;
  }

  document.addEventListener(
    'input',
    function (event) {
      var field = event.target;
      if (!field || !field.id || !field.closest) return;
      var wrapper = field.closest('[data-section-list] > [data-section-index]');
      if (!wrapper || field.id !== wrapper.id + '-heading') return;
      var words = summaryWords(wrapper);
      if (words) words.textContent = summaryText(field.value, wrapper.getAttribute('data-section-untitled'));
    },
    true
  );

  // A change of the Type select (#<wrapper id>-type): the hidden suffix and
  // the words of a bar with no heading say the new type at once, from the
  // chosen option's label (the wrapper's data-section-unrecognized for the
  // first option of a section whose type this site does not know).
  document.addEventListener(
    'change',
    function (event) {
      var field = event.target;
      if (!field || !field.id || !field.closest || !field.options) return;
      var wrapper = field.closest('[data-section-list] > [data-section-index]');
      if (!wrapper || field.id !== wrapper.id + '-type') return;
      var option = field.options[field.selectedIndex];
      if (!option) return;
      var unrecognized = wrapper.getAttribute('data-section-unrecognized');
      var label = field.selectedIndex === 0 && unrecognized ? unrecognized : option.text;
      var untitled = untitledText(label);
      wrapper.setAttribute('data-section-untitled', untitled);
      var summary = wrapper.querySelector(':scope > details > summary');
      var suffix = summary && summary.querySelector(':scope > .visually-hidden');
      if (suffix) suffix.textContent = suffixText(suffix.textContent, label);
      var heading = document.getElementById(wrapper.id + '-heading');
      var words = summaryWords(wrapper);
      if (words) words.textContent = summaryText(heading ? heading.value : '', untitled);
    },
    true
  );

  // ── The gesture ─────────────────────────────────────────────────────────

  // The mouse or pen press that may become a drag: {wrapper, x, y, pointerId}.
  var armed = null;
  // The touch that may become a drag: {wrapper, id, x, y, timer}.
  var held = null;
  // The section lifted, while a drag is under way.
  var drag = null;
  // True between the end of a lift and the click that follows it.
  var ended = false;
  // True from a lift cancelled with the pointer still down (Escape, the
  // window losing focus) until that pointer's release, however late: the
  // click that release makes is the lift's, and is swallowed too.
  var awaitingRelease = false;
  var endedTimer = 0;
  var scrollFrame = 0;

  // The sections of `list`, in order.
  function items(list) {
    return Array.prototype.slice.call(list.children).filter(function (el) {
      return el.hasAttribute('data-section-index');
    });
  }

  function boxes(list) {
    return list.map(function (el) {
      var b = el.getBoundingClientRect();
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

  function lift(wrapper, x, y, source) {
    var list = wrapper.parentElement;
    if (!list || !geometry()) return false;
    var from = items(list).indexOf(wrapper);
    var summary = wrapper.querySelector(':scope > details > summary');
    if (from < 0 || !summary) return false;
    var box = summary.getBoundingClientRect();
    var words = summaryWords(wrapper);
    var copy = document.createElement('div');
    copy.className = 'section-drag-copy';
    copy.setAttribute('aria-hidden', 'true');
    copy.setAttribute('inert', '');
    copy.textContent = words ? words.textContent : summary.textContent;
    copy.style.width = box.width + 'px';
    copy.style.height = box.height + 'px';
    document.body.appendChild(copy);

    var bar = document.createElement('div');
    bar.className = 'section-drop-bar';
    bar.setAttribute('aria-hidden', 'true');
    bar.hidden = true;
    document.body.appendChild(bar);

    drag = {
      wrapper: wrapper,
      list: list,
      build: Number(list.getAttribute('data-section-build')) || 0,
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
    wrapper.classList.add('is-drag-origin');
    document.documentElement.classList.add('section-drag-active');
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
    // the section, its touchend never reaches the document.
    if (drag.touchId !== undefined && !drag.wrapper.isConnected) {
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
  // travelled, nothing over a list Wt has since replaced, nothing outside
  // the list, nothing where the section would stay where it is.
  function slotNow(x, y) {
    if (!drag || !drag.list.isConnected || !drag.travelled) return null;
    var slot = slotIn(geometry(), boxes(items(drag.list)), x, y);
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
    var at = drag.slot === null ? null : barAt(geometry(), boxes(items(drag.list)), drag.slot);
    if (!at) {
      drag.bar.hidden = true;
      return;
    }
    drag.bar.hidden = false;
    drag.bar.style.left = at.left + 'px';
    drag.bar.style.top = at.top + 'px';
    drag.bar.style.width = at.width + 'px';
  }

  // Ends the drag. With `drop` true and a slot under the pointer, the move
  // is sent and the section keeps its outline until the server's rebuild
  // replaces it (or, when the server does not move it, its answer takes the
  // outline away); otherwise everything is put back. `released` says the
  // pointer is up: else the click its later release makes is awaited.
  function finish(drop, released) {
    if (!drag) return;
    var slot = drop ? slotNow(drag.x, drag.y) : null;
    var current = drag;
    drag = null;
    if (scrollFrame) window.cancelAnimationFrame(scrollFrame);
    scrollFrame = 0;
    if (current.copy.parentNode) current.copy.parentNode.removeChild(current.copy);
    if (current.bar.parentNode) current.bar.parentNode.removeChild(current.bar);
    document.documentElement.classList.remove('section-drag-active');
    if (released) {
      markEnded();
    } else {
      awaitingRelease = true;
    }

    var to = slot === null ? null : finalIndex(current.from, slot);
    if (to !== null && typeof window.ntrSectionDrop === 'function') {
      // The server focuses the moved section's summary in the same update; a
      // focus left in the old list would only show a ring on what goes.
      var active = document.activeElement;
      if (active && active !== document.body && current.list.contains(active) && active.blur) active.blur();
      window.ntrSectionDrop(current.from, to, current.build);
    } else {
      current.wrapper.classList.remove('is-drag-origin');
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

  // The section whose summary a press on `node` is on, when it may be
  // lifted; else null.
  function liftable(node) {
    if (typeof window.ntrSectionDrop !== 'function') return null;
    var target = node && node.closest ? node : node && node.parentElement;
    if (!target) return null;
    if (target.closest('dialog[open]')) return null;
    var summary = target.closest('[data-section-list] > [data-section-index] > details > summary');
    if (!summary) return null;
    var wrapper = summary.parentElement.parentElement;
    return wrapper.getAttribute('data-drag') === 'on' ? wrapper : null;
  }

  document.addEventListener(
    'touchstart',
    function (event) {
      if (drag) finish(false, true);
      disarmTouch();
      if (event.touches.length !== 1) return;
      ended = false;
      awaitingRelease = false;
      window.clearTimeout(endedTimer);
      var wrapper = liftable(event.target);
      if (!wrapper) return;
      var touch = event.changedTouches[0];
      held = { wrapper: wrapper, id: touch.identifier, x: touch.clientX, y: touch.clientY };
      held.timer = window.setTimeout(function () {
        var press = held;
        held = null;
        if (!press || !press.wrapper.isConnected) return;
        if (!lift(press.wrapper, press.x, press.y, { touchId: press.id })) return;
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

  // Non-passive, so a lifted section's moves can stop the page scrolling;
  // the default is prevented only while a section is lifted.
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
      if (awaitingRelease) {
        // The release of a cancelled lift: no click after it.
        awaitingRelease = false;
        if (event.cancelable) event.preventDefault();
      }
      if (held && touchById(event.changedTouches, held.id)) disarmTouch();
      if (!drag || drag.touchId === undefined) return;
      var lifted = touchById(event.changedTouches, drag.touchId);
      if (!lifted) return;
      // No click after it: the section would open or close.
      if (event.cancelable) event.preventDefault();
      moveTo(lifted.clientX, lifted.clientY);
      finish(true, true);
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

  // The long press's own menu, on a section about to lift or lifted.
  document.addEventListener(
    'contextmenu',
    function (event) {
      if (!held && !drag) return;
      var target = event.target && event.target.closest ? event.target : null;
      if (target && target.closest('[data-section-list] > [data-section-index] > details > summary')) {
        event.preventDefault();
      }
    },
    true
  );

  // ── Mouse and pen ───────────────────────────────────────────────────────

  document.addEventListener(
    'pointerdown',
    function (event) {
      if (drag) finish(false, true);
      ended = false;
      awaitingRelease = false;
      window.clearTimeout(endedTimer);
      armed = null;
      if (event.button !== 0 || !event.isPrimary || event.pointerType === 'touch') return;
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      var wrapper = liftable(event.target);
      if (!wrapper) return;
      armed = { wrapper: wrapper, x: event.clientX, y: event.clientY, pointerId: event.pointerId };
    },
    true
  );

  document.addEventListener('pointermove', function (event) {
    if (drag) {
      if (event.pointerId === drag.pointerId) moveTo(event.clientX, event.clientY);
      return;
    }
    if (!armed || event.pointerId !== armed.pointerId) return;
    if (!armed.wrapper.isConnected) {
      armed = null;
      return;
    }
    var dx = event.clientX - armed.x;
    var dy = event.clientY - armed.y;
    if (dx * dx + dy * dy <= DRAG_THRESHOLD * DRAG_THRESHOLD) return;
    var wrapper = armed.wrapper;
    armed = null;
    lift(wrapper, event.clientX, event.clientY, { pointerId: event.pointerId });
  });

  document.addEventListener('pointerup', function (event) {
    armed = null;
    if (awaitingRelease && !drag) {
      // The release of a cancelled lift: the click it makes is swallowed.
      awaitingRelease = false;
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

  // The click that follows a pointer-up which ended a lift: the section
  // neither opens nor closes for it.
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
