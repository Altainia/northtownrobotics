// Saving as you go in the drafted editors (working-copy spec): the page,
// robot, sponsor and event editors store what is typed as the person's own
// working copy, a moment after typing stops and at once when a field's value
// changes (a select, a box, a field left).
//
// A form marked data-working-copy (ui::track_working, src/widgets/
// dirty_form.hpp) is stored by calling window.ntrWorkingStore[<form id>](seq),
// a JSignal's call the server defines (admin::working_form, never a JSlot:
// CLAUDE.md); Wt sends every field's value with it. The server answers
// window.ntrWorkingCopy.result(<form id>, seq, word): "stored" (written, or
// nothing to write), "failed" (said through the screen's status, with Try
// again here) or "stopped" (another tab's copy: nothing more is stored from
// this one). seq 0 is a press's own store (Submit, Preview, an album change),
// which the server makes before it acts. .reset(<form id>) follows every
// rebuild of the form: nothing typed in it is waiting.
//
// The bar's status ([data-working-status], plain text, never a live region,
// so a screen reader is not interrupted at every store) says "Saving…" while
// a store is waiting or on its way and "All changes saved" once it lands, in
// the words its data attributes carry. Try again ([data-working-retry]) is
// shown after a failed store and asks again; so does the next change.
//
// form_dirty.js asks .unsaved(id) (a store waiting, on its way, or failed)
// for its reduced leave guard, .pending(id) whether a link must wait, and
// .whenStored(id, done) to follow a link once the store lands (done(true)) or
// to ask once it fails (done(false)). .flush(id) sends what is waiting now
// (Back, which cannot wait).
(function () {
  'use strict';

  // How long after the last keystroke a store is sent.
  var QUIET_MS = 2000;
  // How long to wait for the server's store function before trying again
  // (a page still plain HTML, before Wt's Ajax upgrade defines it).
  var RETRY_UNDEFINED_MS = 500;

  var states = {};

  function state(id) {
    if (!states[id]) {
      states[id] = { timer: null, inflight: 0, seq: 0, dirty: false, failed: false, stopped: false, waiters: [] };
    }
    return states[id];
  }

  function formOf(target) {
    if (!target || !target.closest) return null;
    var form = target.closest('[data-working-copy]');
    if (!form) return null;
    // A popup's fields are its own (the picker, the link popup): their
    // answers reach the form through the server. A form inside the popup
    // (the album photo popup's) is that popup's own, and stored as typed.
    var dialog = target.closest('dialog');
    if (dialog && form.closest('dialog') !== dialog) return null;
    if (target.closest('[data-dirty-ignore]')) return null;
    return form;
  }

  function statusOf(id) {
    return document.querySelector('[data-working-status="' + id + '"]');
  }

  function retryOf(id) {
    return document.querySelector('[data-working-retry="' + id + '"]');
  }

  function say(id, which) {
    var status = statusOf(id);
    if (!status) return;
    var words = status.getAttribute('data-' + which);
    if (words !== null && status.textContent !== words) status.textContent = words;
  }

  function showRetry(id, shown) {
    var retry = retryOf(id);
    if (!retry) return;
    if (shown) retry.removeAttribute('hidden');
    else retry.setAttribute('hidden', 'hidden');
  }

  function pending(id) {
    var s = state(id);
    return !s.stopped && (s.timer !== null || s.inflight !== 0 || s.dirty);
  }

  function settle(id, ok) {
    var s = state(id);
    var waiting = s.waiters;
    s.waiters = [];
    for (var i = 0; i < waiting.length; i++) {
      try {
        waiting[i](ok);
      } catch (e) {
        // One waiter's failure is not the others'.
      }
    }
  }

  function flush(id) {
    var s = state(id);
    if (s.timer !== null) {
      clearTimeout(s.timer);
      s.timer = null;
    }
    if (s.stopped) return;
    // One store at a time: what is waiting goes once the one on its way lands
    // (result() sends it), so a change made during the round trip, or a Back
    // flushing it, is never dropped.
    if (s.inflight !== 0) return;
    var store = window.ntrWorkingStore && window.ntrWorkingStore[id];
    if (typeof store !== 'function') {
      // Not defined yet: kept waiting, and tried again shortly.
      s.dirty = true;
      s.timer = setTimeout(function () {
        s.timer = null;
        flush(id);
      }, RETRY_UNDEFINED_MS);
      return;
    }
    s.seq += 1;
    s.inflight = s.seq;
    s.dirty = false;
    say(id, 'saving');
    store(s.seq);
  }

  function changed(id, now) {
    var s = state(id);
    if (s.stopped) return;
    s.dirty = true;
    say(id, 'saving');
    if (s.timer !== null) clearTimeout(s.timer);
    // A change goes after Wt's own handlers have queued theirs (a key field's
    // changed()), so the server sees the store last.
    s.timer = setTimeout(function () {
      s.timer = null;
      flush(id);
    }, now ? 0 : QUIET_MS);
  }

  function onEdit(event) {
    var form = formOf(event.target);
    if (!form || !form.id) return;
    changed(form.id, event.type === 'change');
  }

  document.addEventListener('input', onEdit, false);
  document.addEventListener('change', onEdit, false);

  // A popup closing (Done, Close, Escape) sends what its form holds now,
  // rather than after the pause: nothing typed waits on a closed popup.
  // `close` does not bubble, so it is heard in the capture phase.
  document.addEventListener(
    'close',
    function (event) {
      var dialog = event.target;
      if (!dialog || !dialog.querySelectorAll) return;
      var forms = dialog.querySelectorAll('[data-working-copy]');
      for (var i = 0; i < forms.length; i++) {
        if (forms[i].id && forms[i].closest('dialog') === dialog && state(forms[i].id).timer !== null) {
          flush(forms[i].id);
        }
      }
    },
    true
  );

  document.addEventListener('click', function (event) {
    var retry = event.target && event.target.closest ? event.target.closest('[data-working-retry]') : null;
    if (!retry) return;
    event.preventDefault();
    var id = retry.getAttribute('data-working-retry');
    var s = state(id);
    s.dirty = true;
    showRetry(id, false);
    flush(id);
  });

  function result(id, seq, word) {
    var s = state(id);
    if (seq !== 0) {
      // An answer to a request this state no longer waits for (a rebuild
      // reset it since).
      if (seq !== s.inflight) return;
      s.inflight = 0;
    } else if (s.inflight !== 0) {
      // A press's store while a request is on its way: that answer decides.
      return;
    }
    if (word === 'stopped') {
      s.stopped = true;
      s.dirty = false;
      s.failed = false;
      if (s.timer !== null) {
        clearTimeout(s.timer);
        s.timer = null;
      }
      showRetry(id, false);
      say(id, 'stopped');
      // Nothing more can be stored from here: a waiting link goes.
      settle(id, true);
      return;
    }
    if (word === 'failed') {
      s.failed = true;
      showRetry(id, true);
      say(id, 'failed');
      settle(id, false);
      // Changed while it was on its way: tried again after the usual pause
      // (never at once, which a refusing database would answer as fast).
      if (s.dirty && s.timer === null) {
        s.timer = setTimeout(function () {
          s.timer = null;
          flush(id);
        }, QUIET_MS);
      }
      return;
    }
    s.failed = false;
    showRetry(id, false);
    if (s.dirty || s.timer !== null) {
      // Changed while it was on its way (a change, or a Back's flush): sent
      // now. Typing still within its pause keeps its timer.
      if (s.timer === null || s.waiters.length > 0) flush(id);
      return;
    }
    say(id, 'saved');
    settle(id, true);
  }

  function reset(id) {
    var s = state(id);
    if (s.timer !== null) clearTimeout(s.timer);
    var waiting = s.waiters;
    states[id] = null;
    var fresh = state(id);
    fresh.waiters = waiting;
    showRetry(id, false);
    // Whatever waited on the old form: nothing of it is unstored now.
    settle(id, true);
  }

  window.ntrWorkingCopy = {
    result: result,
    reset: reset,
    flush: flush,
    pending: pending,
    unsaved: function (id) {
      var s = state(id);
      return !s.stopped && (pending(id) || s.failed);
    },
    failed: function (id) {
      return state(id).failed;
    },
    // done(true) once nothing typed is waiting, done(false) when a store
    // fails first.
    whenStored: function (id, done) {
      var s = state(id);
      if (!pending(id)) {
        done(!s.failed);
        return;
      }
      s.waiters.push(done);
      flush(id);
    },
  };
})();
