// Copy buttons (the claim link's, account_manage.cpp's add_claim_link, and a
// terminal's key, terminals_view.cpp; data-copy-failed, when given, is what a
// failed copy says instead of the link's sentence). A
// control marked data-copy-text copies that text to the clipboard in the
// browser, so the secret makes no further round trip; data-copied-icon holds
// the drawing shown for two seconds after. "Copied." is a toast
// (window.ntrToast, resources/js/toast.js), as every confirmation is; a copy
// that failed is said in the status data-copy-status names, in place, where
// its instruction can be read again. Delegated from the document (never a
// Wt::JSlot: its function would not reach a page upgraded from plain HTML).
(function () {
  'use strict';
  var RESET_MS = 2000;
  var timers = new WeakMap();
  var originals = new WeakMap(); // the drawing a button had before its first copy

  function say(id, words) {
    var status = id ? document.getElementById(id) : null;
    if (status) status.textContent = words;
  }

  function swapIcon(button, markup) {
    var svg = button.querySelector('svg');
    if (!svg || !markup) return;
    var holder = document.createElement('template');
    holder.innerHTML = markup;
    var fresh = holder.content.firstElementChild;
    if (fresh) svg.replaceWith(fresh);
  }

  function copied(button) {
    if (!originals.has(button)) {
      var original = button.querySelector('svg');
      originals.set(button, original ? original.outerHTML : '');
    }
    var before = originals.get(button);
    swapIcon(button, button.getAttribute('data-copied-icon'));
    // An earlier failure no longer holds.
    say(button.getAttribute('data-copy-status'), '');
    if (window.ntrToast) {
      window.ntrToast.show('Copied.');
    } else {
      say(button.getAttribute('data-copy-status'), 'Copied.');
    }
    clearTimeout(timers.get(button));
    timers.set(button, setTimeout(function () {
      if (before && !button.hasAttribute('data-copy-keep')) {
        var now = button.querySelector('svg');
        if (now && button.isConnected) swapIcon(button, before);
        originals.delete(button);
      }
      var status = document.getElementById(button.getAttribute('data-copy-status') || '');
      if (status && status.textContent === 'Copied.') status.textContent = '';
    }, RESET_MS));
  }

  document.addEventListener('click', function (event) {
    var button = event.target instanceof Element ? event.target.closest('[data-copy-text]') : null;
    if (!button) return;
    var text = button.getAttribute('data-copy-text') || '';
    var failed = function () {
      say(button.getAttribute('data-copy-status'),
        button.getAttribute('data-copy-failed') || "Couldn't copy. Select the link and copy it.");
    };
    try {
      // Called inside the press, as browsers require.
      navigator.clipboard.writeText(text).then(function () { copied(button); }, failed);
    } catch (e) {
      failed();
    }
  });
})();
