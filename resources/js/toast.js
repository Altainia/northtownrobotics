// The browser half of ui::toast_area (src/widgets/toast.hpp): the toasts at
// the foot of the page.
//
// The server draws each toast in #toast-list; this file shows them, times
// them out and takes them away, and writes the live region #toasts-live's
// words (ntrToast.say, which the server calls after its response's DOM
// changes): never while the area sits in a page a modal popup has made inert,
// and never into a region that has just been moved, which is emptied before
// each move and filled a moment after it (a region that arrives holding its
// words is often not read). Without JavaScript the server draws the words. Nothing here talks to the server: a toast faded or dismissed here is
// hidden (the `hidden` attribute), and the server drops it at the next
// navigation, or when a fourth arrives. The X's click still reaches Wt, which
// removes it there too (and is the whole of it without JavaScript).
//
// The top layer. The list is made a popover="manual" and shown with
// showPopover(), which puts it above the page. A modal <dialog> makes
// everything outside it inert, a popover shown over it included, so while one
// is open the whole area (the list and the live region, which an inert page
// would silence) is moved into the innermost open modal dialog, and back to
// its place when that closes; the popover is shown again after each move,
// because a move hides it. Wt finds its elements by id, so a moved list still
// takes the server's updates. Should Wt remove a dialog holding the area, the
// area is put back.
//
// Timers: about 5 seconds for a toast alone; while more than one is shown the
// older ones run on about 2, so a burst clears quickly. A fourth removes the
// oldest at once; the same words again restart that toast rather than adding a
// second (limitAndTimers, pure). A toast's timer pauses while the pointer is
// over it or the focus is in it, and starts again in full on leaving. Escape
// with the focus in a toast dismisses that one only (taken in the capture
// phase on the window, before dialog.js, so a popup holding the toast stays
// open). The X sends the focus back to where it was before it reached the
// toasts, else to the page's h1 (or <main>), never <body>. A toast never takes
// the focus. Under reduced motion it goes without the fade.
//
// Loaded by site_shell.cpp with every page.
(function () {
  var SINGLE_MS = 5000;
  var OLDER_MS = 2000;
  var MAX_SHOWN = 3;
  var FADE_MS = 200;

  // The words without the repeat mark the server may add (a trailing
  // no-break space, as status_region has it).
  function words(text) {
    return String(text).replace(/ +$/, '');
  }

  // Pure. `list` is the toasts shown, oldest first, each { text, at }, `at`
  // when it was shown or restarted. Answers { remove: [index…], timers:
  // { index: ms } } — which leave at once, and how long each that stays has.
  function limitAndTimers(list, now) {
    var remove = [];
    var kept = [];
    var seen = {};
    // Newest first: a later copy of the same words is the one kept.
    for (var i = list.length - 1; i >= 0; i--) {
      var key = words(list[i].text);
      if (Object.prototype.hasOwnProperty.call(seen, key) || kept.length >= MAX_SHOWN) {
        remove.push(i);
        continue;
      }
      seen[key] = true;
      kept.push(i);
    }
    remove.sort(function (a, b) {
      return a - b;
    });
    var timers = {};
    kept.forEach(function (index, k) {
      var left = Math.max(0, SINGLE_MS - (now - list[index].at));
      // k === 0 is the newest.
      timers[index] = k === 0 ? left : Math.min(left, OLDER_MS);
    });
    return { remove: remove, timers: timers };
  }

  var area = null;
  var list = null;
  var home = null;
  var openDialogs = [];
  var lastOutside = null;
  var popovers = false;
  var ownCount = 0; // toasts this script raised, for their words' ids

  function reducedMotion() {
    return !!(window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches);
  }

  function shownToasts() {
    if (!list) return [];
    return Array.prototype.filter.call(list.children, function (el) {
      return el.hasAttribute('data-toast') && !el.hidden && !el.ntrLeaving;
    });
  }

  function textOf(el) {
    var t = el.querySelector('.toast-text');
    return t ? t.textContent : '';
  }

  function stopTimer(el) {
    if (el.ntrTimer) clearTimeout(el.ntrTimer);
    el.ntrTimer = null;
  }

  function hideNow(el) {
    stopTimer(el);
    el.ntrLeaving = false;
    el.classList.remove('is-leaving');
    el.hidden = true;
    // One this file raised is not Wt's: nothing else will ever remove it.
    if (el.ntrOwn && el.parentNode) el.parentNode.removeChild(el);
  }

  function leave(el) {
    stopTimer(el);
    if (el.hidden || el.ntrLeaving) return;
    if (reducedMotion()) {
      hideNow(el);
      refresh();
      return;
    }
    el.ntrLeaving = true;
    el.classList.add('is-leaving');
    setTimeout(function () {
      if (!el.ntrLeaving) return;
      hideNow(el);
      refresh();
    }, FADE_MS);
  }

  function paused(el) {
    return !!(el.ntrHover || el.contains(document.activeElement));
  }

  // The innermost open modal dialog, the one opened last that is still open.
  function topDialog() {
    openDialogs = openDialogs.filter(function (d) {
      return d.isConnected && d.open;
    });
    for (var i = openDialogs.length - 1; i >= 0; i--) {
      var d = openDialogs[i];
      if (!d.matches || d.matches(':modal')) return d;
    }
    return null;
  }

  // The live region, and what it is to say next (say, below).
  var NBSP = '\u00a0';
  var pending = null;
  var sayTimer = null;
  var placedAt = 0;
  // How long the region sits in its new place, empty, before words are
  // written into it: a region that arrives holding its words is often not
  // read.
  var SETTLE_MS = 150;

  function liveRegion() {
    return document.getElementById('toasts-live');
  }

  // Moves the area to `target`. The live region is emptied first, where it
  // is, so it never arrives anywhere holding words; any words still to say
  // are written once it has settled there.
  function moveTo(target) {
    var live = liveRegion();
    if (live && live.textContent !== '') live.textContent = '';
    target.appendChild(area);
    placedAt = Date.now();
    if (pending !== null) scheduleSay();
  }

  function place() {
    if (!area) return;
    var target = topDialog() || home;
    if (!target) return;
    if (area.parentNode !== target) moveTo(target);
  }

  function scheduleSay() {
    if (sayTimer) clearTimeout(sayTimer);
    var wait = Math.max(0, SETTLE_MS - (Date.now() - placedAt));
    sayTimer = setTimeout(flushSay, wait);
  }

  // Writes the words waiting, once the area is where it belongs (inside the
  // innermost open modal popup, else its home: never the page a modal popup
  // has made inert) and has been there a moment.
  function flushSay() {
    sayTimer = null;
    if (pending === null) return;
    place();
    if (Date.now() - placedAt < SETTLE_MS) {
      scheduleSay();
      return;
    }
    var live = liveRegion();
    var text = pending;
    pending = null;
    if (!live) return;
    // The same words twice are still a change: the repeat mark.
    live.textContent = live.textContent === text ? text + NBSP : text;
  }

  // Says `text` in the live region. Never written at once: by the time the
  // timer runs, the response that asked for it has made all its changes and
  // the area has been placed (the server calls this after the DOM changes).
  function say(text) {
    pending = String(text);
    scheduleSay();
  }

  // Takes back words said (or still to say): all of them with no argument,
  // else only while they are `text` (a failure said since contradicts them).
  function unsay(text) {
    var live = liveRegion();
    if (text === undefined || text === null) {
      pending = null;
      if (live && live.textContent !== '') live.textContent = '';
      return;
    }
    if (pending !== null && words(pending) === words(text)) pending = null;
    if (live && live.textContent !== '' && words(live.textContent) === words(text)) live.textContent = '';
  }

  function showList(any) {
    if (!popovers || !list) return;
    var open = list.matches(':popover-open');
    if (any && !open) list.showPopover();
    else if (!any && open) list.hidePopover();
  }

  // Everything follows from what is in the list now.
  function refresh() {
    if (!list) return;
    var now = Date.now();
    var shown = shownToasts();
    shown.forEach(function (el) {
      if (!el.ntrAt) el.ntrAt = now;
    });
    var result = limitAndTimers(
      shown.map(function (el) {
        return { text: textOf(el), at: el.ntrAt };
      }),
      now,
    );
    result.remove.forEach(function (index) {
      hideNow(shown[index]);
    });
    Object.keys(result.timers).forEach(function (key) {
      var el = shown[Number(key)];
      stopTimer(el);
      if (paused(el)) return;
      el.ntrTimer = setTimeout(function () {
        leave(el);
      }, result.timers[key]);
    });
    place();
    showList(shownToasts().length > 0);
  }

  function restart(el) {
    el.ntrAt = Date.now();
    refresh();
  }

  function toastOf(node) {
    return node && node.closest ? node.closest('[data-toast]') : null;
  }

  function focusHeading() {
    // The page's h1, else its <main> (made focusable); never <body>.
    var main = document.getElementById('main-content') || document.querySelector('main');
    var target = (main && main.querySelector('h1')) || main;
    if (!target) return;
    if (!target.matches('a[href], button, input, select, textarea, [tabindex]')) target.setAttribute('tabindex', '-1');
    target.focus({ preventScroll: true });
  }

  function focusBack() {
    var back = lastOutside;
    if (back && back.isConnected && !back.closest('[inert]') && back.getClientRects().length > 0) {
      back.focus({ preventScroll: true });
      if (document.activeElement === back) return;
    }
    focusHeading();
  }

  function dismiss(el) {
    if (el.contains(document.activeElement)) focusBack();
    hideNow(el);
    refresh();
  }

  // A toast the script raises itself (no server round trip): a copy of the
  // server's hidden #toast-prototype (so its X is the icon helpers' own), its
  // ids taken off. Its X has no server half; this file's click handles it.
  function show(text) {
    if (!list) return;
    var existing = shownToasts().filter(function (el) {
      return words(textOf(el)) === words(text);
    })[0];
    say(text);
    if (existing) {
      list.appendChild(existing);
      restart(existing);
      return;
    }
    var prototype = document.getElementById('toast-prototype');
    var el;
    if (prototype) {
      el = prototype.cloneNode(true);
      el.removeAttribute('id');
      el.removeAttribute('hidden');
      el.removeAttribute('data-toast-prototype');
      Array.prototype.forEach.call(el.querySelectorAll('[id]'), function (n) {
        n.removeAttribute('id');
      });
    } else {
      el = document.createElement('div');
      var made = document.createElement('span');
      made.className = 'toast-text';
      made.setAttribute('aria-hidden', 'true');
      el.appendChild(made);
    }
    el.className = 'toast';
    el.setAttribute('data-toast', '');
    el.ntrOwn = true;
    var said = el.querySelector('.toast-text');
    said.textContent = text;
    // The X is described by its toast's words, as the server's are.
    ownCount += 1;
    said.id = 'toast-text-own-' + ownCount;
    var x = el.querySelector('button');
    if (x) x.setAttribute('aria-describedby', said.id);
    list.appendChild(el);
    refresh();
  }

  function init() {
    area = document.getElementById('toasts');
    list = document.getElementById('toast-list');
    if (!area || !list) return false;
    home = area.parentNode;
    popovers = typeof list.showPopover === 'function';
    if (popovers) list.setAttribute('popover', 'manual');
    Array.prototype.forEach.call(document.querySelectorAll('dialog[open]'), function (d) {
      openDialogs.push(d);
    });

    new MutationObserver(function (records) {
      var changed = false;
      records.forEach(function (r) {
        if (r.type === 'attributes' && r.target.tagName === 'DIALOG') {
          var d = r.target;
          openDialogs = openDialogs.filter(function (x) {
            return x !== d;
          });
          if (d.open) openDialogs.push(d);
          changed = true;
        } else if (r.type === 'childList') {
          changed = true;
        }
      });
      if (!changed) return;
      if (!area.isConnected && home && home.isConnected) moveTo(home);
      var before = area.parentNode;
      place();
      // A move hides a shown popover; show it again, above the dialog.
      if (area.parentNode !== before || records.some(function (r) {
        return r.target === list;
      })) {
        refresh();
      } else if (shownToasts().length > 0) {
        showList(true);
      }
    }).observe(document.documentElement, {
      subtree: true,
      childList: true,
      attributes: true,
      attributeFilter: ['open'],
    });

    refresh();
    return true;
  }

  document.addEventListener('focusin', function (event) {
    if (!toastOf(event.target)) lastOutside = event.target;
    else stopTimer(toastOf(event.target));
  });
  document.addEventListener('focusout', function (event) {
    var el = toastOf(event.target);
    if (el && !el.contains(event.relatedTarget)) {
      setTimeout(function () {
        if (!el.hidden && !paused(el)) restart(el);
      }, 0);
    }
  });
  document.addEventListener('mouseover', function (event) {
    var el = toastOf(event.target);
    if (el && !el.ntrHover) {
      el.ntrHover = true;
      stopTimer(el);
    }
  });
  document.addEventListener('mouseout', function (event) {
    var el = toastOf(event.target);
    if (el && !el.contains(event.relatedTarget)) {
      el.ntrHover = false;
      if (!el.hidden && !paused(el)) restart(el);
    }
  });
  // The X: before Wt's own click handler, which removes it on the server.
  document.addEventListener(
    'click',
    function (event) {
      var button = event.target && event.target.closest && event.target.closest('[data-toast-action="dismiss"]');
      if (!button) return;
      var el = toastOf(button);
      if (el) dismiss(el);
    },
    true,
  );
  window.addEventListener(
    'keydown',
    function (event) {
      if (event.key !== 'Escape' && event.key !== 'Esc') return;
      var el = toastOf(event.target);
      if (!el) return;
      event.preventDefault();
      event.stopPropagation();
      dismiss(el);
    },
    true,
  );

  // Called by the server BEFORE a response's DOM changes (toast_area, through
  // doJavaScript(..., false)) whenever that response touches the toasts: the
  // area may sit inside a popup the same response removes (the quick look's
  // editor, holding the archive question), which would take the live region
  // and the list with it before Wt writes the new toast into them. Home first;
  // the observer places it in whatever popup is still open afterwards.
  // Its live region is emptied before it leaves the popup, where it is not
  // inert, and the words of this response are written later (say).
  function goHome() {
    if (area && home && home.isConnected && area.parentNode !== home) moveTo(home);
  }

  // A status note (status_region's, the words a reader must keep once a
  // toast has faded). Wt writes them in the response's update, which may run
  // while a modal popup the same response closes still makes the page inert,
  // or into a region that is itself new: a screen reader may hear neither.
  // So the note is emptied now (kept drawn, at no height, by the
  // is-note-pending class, so it is still a live region on the page and can
  // still take the focus) and the same words written again once the response
  // has settled and no open modal popup holds the page around it, or after
  // NOTE_WAIT_MS whatever is open. Words Wt writes there meanwhile are never
  // overwritten, and a later call for the same note replaces an earlier one.
  var NOTE_WAIT_MS = 3000;

  // Whether a note may be written now: no modal popup open, or it is inside
  // the innermost one.
  function noteReachable(el, top) {
    return !top || top.contains(el);
  }

  function note(id) {
    var el = document.getElementById(id);
    if (!el) return;
    var text = el.textContent;
    if (text === '') return;
    var turn = (el.ntrNoteTurn || 0) + 1;
    el.ntrNoteTurn = turn;
    el.classList.add('is-note-pending');
    el.textContent = '';
    var started = Date.now();
    function write() {
      if (el.ntrNoteTurn !== turn) return;
      if (!noteReachable(el, topDialog()) && Date.now() - started < NOTE_WAIT_MS) {
        setTimeout(write, SETTLE_MS);
        return;
      }
      el.classList.remove('is-note-pending');
      if (el.textContent === '') el.textContent = text;
    }
    setTimeout(write, SETTLE_MS);
  }

  // The server emptied the note (a failure, a clear, a success with none):
  // any rewrite still waiting is over, so the old words never come back on a
  // note Wt believes empty, which it could then never empty again.
  function unnote(id) {
    var el = document.getElementById(id);
    if (!el) return;
    el.ntrNoteTurn = (el.ntrNoteTurn || 0) + 1;
    el.classList.remove('is-note-pending');
  }

  window.ntrToast = {
    show: show,
    note: note,
    unnote: unnote,
    noteReachable: noteReachable,
    home: goHome,
    say: say,
    unsay: unsay,
    limitAndTimers: limitAndTimers,
    SINGLE_MS: SINGLE_MS,
    OLDER_MS: OLDER_MS,
  };

  if (!init()) {
    if (document.readyState === 'loading') {
      document.addEventListener('DOMContentLoaded', init);
    }
  }
})();
