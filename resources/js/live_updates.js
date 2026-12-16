// The tick: a signed-in tab asks its own Wt session, now and then, whether
// anything it shows has changed (spec 2026-12-15-dynamic-updates-design.md,
// "The tick"). The server answers by redrawing only what moved: the header's
// icons, and the board or the account list in place.
//
// How often is the page's to say: <html data-live-period="5000"> on the task
// board and the account list, "60000" on every other signed-in page, "0"
// signed out and before the page has scripts (northtown_app's
// update_live_period, through setHtmlAttribute, so a navigation changes it in
// its own response). Read each time a tick is scheduled, and watched, so a
// navigation that starts, changes or stops the period takes effect at once.
// 0, a missing attribute or anything that is not a positive number stops it.
//
// A tick is sent only while the tab is visible, and is skipped (never queued)
// while the previous tick is in flight, while any request of the tab's own is
// pending (a press: a tick must not wait behind it), and while a drag is in
// progress (html.board-drag-active, or any drag_gesture.js drag's
// html.<name>-drag-active). A skipped tick is tried again a moment later, so
// a tick is never more than one at a time. A tab hidden past its due time
// sends one tick when it is shown again, then keeps its period: never a burst.
// A period that starts or changes counts from that moment (the navigation
// that changed it has just drawn the page).
//
// window.ntrLiveTick is defined by the application (northtown_app.cpp, in its
// constructor and again in enableAjax()), because only the server can write a
// JSignal's call; never a Wt JSlot (CLAUDE.md's JSlot hazard). Its response
// calls window.ntrLive.done(), which lets the next tick go. Until the page has
// upgraded there is no ntrLiveTick, and nothing is sent.
//
// "Pending" is counted by wrapping XMLHttpRequest.prototype.send: Wt keeps its
// own queue private, and every Ajax request this site makes is Wt's, over
// XMLHttpRequest (no WebSockets in wt_config). A request counts from its send
// to its loadend, so any XHR at all pauses ticks while it is open, Wt's
// server-push long poll included (held open while an upload has updates on).
(function () {
  'use strict';

  // A skipped tick is tried again this soon.
  var RETRY_MS = 1000;
  // A tick whose answer never came (a lost response) stops holding the next
  // one back after this long.
  var GIVE_UP_MS = 30000;

  function shouldTick(state) {
    return !!(state.visible && !state.inFlight && !state.pending && !state.dragging && state.due);
  }

  // The wait before the next tick, `sinceLast` after the last one; null for
  // no period.
  function nextDelay(period, sinceLast) {
    if (!(period > 0)) return null;
    return Math.max(0, period - sinceLast);
  }

  function readPeriod(html) {
    var text = html && html.getAttribute ? html.getAttribute('data-live-period') : null;
    if (text === null || text === undefined || !/^[0-9]+$/.test(String(text))) return 0;
    var value = parseInt(text, 10);
    return value > 0 ? value : 0;
  }

  function isDragging(html) {
    return /(^|\s)[a-z0-9-]+-drag-active(\s|$)/.test((html && html.className) || '');
  }

  var html = document.documentElement;
  var pending = 0;
  var inFlight = false;
  var inFlightSince = 0;
  var lastTick = Date.now();
  var lastPeriod = readPeriod(html);
  var timer = null;

  if (typeof XMLHttpRequest === 'function' && XMLHttpRequest.prototype) {
    var send = XMLHttpRequest.prototype.send;
    XMLHttpRequest.prototype.send = function () {
      var request = this;
      var counted = true;
      pending += 1;
      var settle = function () {
        if (!counted) return;
        counted = false;
        pending -= 1;
        request.removeEventListener('loadend', settle);
      };
      request.addEventListener('loadend', settle);
      try {
        return send.apply(request, arguments);
      } catch (e) {
        settle();
        throw e;
      }
    };
  }

  function visible() {
    return document.visibilityState === 'visible';
  }

  function stop() {
    if (timer !== null) {
      clearTimeout(timer);
      timer = null;
    }
  }

  function after(ms) {
    stop();
    timer = setTimeout(attempt, ms);
  }

  // Waits for the next tick: nothing while hidden (the show starts it again)
  // or with no period.
  function schedule() {
    stop();
    var period = readPeriod(html);
    if (!visible()) return;
    var delay = nextDelay(period, Date.now() - lastTick);
    if (delay === null) return;
    after(delay);
  }

  function attempt() {
    stop();
    var period = readPeriod(html);
    if (!(period > 0) || !visible()) return;
    var now = Date.now();
    if (inFlight && now - inFlightSince >= GIVE_UP_MS) inFlight = false;
    var due = now - lastTick >= period;
    var ready = typeof window.ntrLiveTick === 'function';
    var state = {
      visible: true,
      inFlight: inFlight,
      pending: pending > 0,
      dragging: isDragging(html),
      due: due,
    };
    if (!due) {
      schedule();
      return;
    }
    if (!ready || !shouldTick(state)) {
      after(RETRY_MS);
      return;
    }
    inFlight = true;
    inFlightSince = now;
    lastTick = now;
    window.ntrLiveTick();
    schedule();
  }

  // The tick's response: the next one may go.
  function done() {
    inFlight = false;
  }

  function periodChanged() {
    var period = readPeriod(html);
    // A period that starts or changes (a sign-in, a navigation to or from
    // the board) counts from now: the navigation has just drawn the page.
    if (period !== lastPeriod && period > 0) lastTick = Date.now();
    lastPeriod = period;
    stop();
    if (period > 0) attempt();
  }

  document.addEventListener('visibilitychange', function () {
    if (visible()) attempt();
    else stop();
  });

  if (typeof MutationObserver === 'function') {
    new MutationObserver(periodChanged).observe(html, {
      attributes: true,
      attributeFilter: ['data-live-period'],
    });
  }

  window.ntrLive = {
    shouldTick: shouldTick,
    nextDelay: nextDelay,
    readPeriod: readPeriod,
    isDragging: isDragging,
    done: done,
    // Whether a tick's answer is still to come (board_drag.js lifts no card
    // until it is in). A lost answer stops counting after GIVE_UP_MS.
    inFlight: function () {
      return inFlight && Date.now() - inFlightSince < GIVE_UP_MS;
    },
  };

  schedule();
})();
