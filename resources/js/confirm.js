// The browser half of a must-type confirmation (src/widgets/confirm_popup.hpp):
// the action button (data-confirm-action) inside the same [data-confirm] box
// as a field carrying data-confirm-must is enabled only while the field holds
// that text, surrounding whitespace ignored and everything else exact — the
// rule ui::typed_matches applies on the server, which checks the press again
// whatever this file did.
//
// Also the double-click guard on both answers (below).
//
// Delegated from the document, and every field synced when it appears, so a
// popup refilled in an Ajax update, or a page drawn as plain HTML and
// upgraded afterwards, needs nothing of its own
// (no Wt client function: see CLAUDE.md on JSlot).
//
// Loaded by confirm_popup.cpp via WApplication::require(), once per session.
(function () {
  // The two rules, apart from the listeners so tests/js/test_confirm_rules.mjs
  // can check them without a browser.

  // Whether `value` is the text `must` asks for: surrounding ASCII
  // whitespace ignored (as text::trim has it), everything else exact, so a
  // value the server would refuse is never shown as accepted. No text to
  // match is never a match.
  function typedMatches(value, must) {
    if (typeof must !== 'string') return false;
    return value.replace(/^[ \t\n\v\f\r]+|[ \t\n\v\f\r]+$/g, '') === must;
  }

  // Whether a click on an answer is a stray (see below): the second or later
  // click of a burst (`detail`), or a pointer press (`pressedAt`, the last
  // pointerdown's timeStamp) begun before the popup opened (`openedAt`,
  // dialog.js's ntrOpenedAt, undefined when not stamped). A keyboard press
  // (detail 0) always counts.
  function isStray(detail, pressedAt, openedAt) {
    if (detail >= 2) return true;
    if (detail < 1) return false;
    return typeof openedAt === 'number' && pressedAt < openedAt;
  }

  window.ntrConfirmRules = { typedMatches: typedMatches, isStray: isStray };

  function sync(field) {
    var box = field.closest('[data-confirm]');
    var action = box ? box.querySelector('[data-confirm-action]') : null;
    if (!action) return;
    action.disabled = !typedMatches(field.value, field.getAttribute('data-confirm-must'));
  }

  document.addEventListener('input', function (event) {
    var field = event.target;
    if (field && field.matches && field.matches('[data-confirm-must]')) sync(field);
  });

  // Every must-type field this script can see starts in sync, not only
  // after typing: the server never draws the in-place form's action disabled
  // (without JavaScript nothing could enable it again), so a scripted page
  // disables it here, on load and whenever an update adds a field.
  function syncWithin(node) {
    if (!node || node.nodeType !== 1) return;
    if (node.matches('[data-confirm-must]')) sync(node);
    var fields = node.querySelectorAll('[data-confirm-must]');
    for (var i = 0; i < fields.length; ++i) sync(fields[i]);
  }

  function start() {
    syncWithin(document.body);
    new MutationObserver(function (records) {
      for (var i = 0; i < records.length; ++i) {
        var added = records[i].addedNodes;
        for (var j = 0; j < added.length; ++j) syncWithin(added[j]);
      }
    }).observe(document.body, { childList: true, subtree: true });
  }

  // ── A double click never answers ──
  //
  // A confirmation opens one round trip after the click that asked, so the
  // second click of a double click lands on whatever is now where the opener
  // was: the backdrop (dialog.js ignores it there) or, when the opener sits
  // under the popup's centered buttons, an answer. Focusing the safe button
  // only guards Enter. So a click on either answer (data-confirm-action,
  // data-confirm-safe) is dropped, in the capture phase before Wt's own
  // handler sees it, when it is the second (or third) click of a burst
  // (detail >= 2) or when its press began before its popup opened
  // (dialog.js stamps ntrOpenedAt). A keyboard press (detail 0) always
  // counts.
  var lastPress = -Infinity;
  document.addEventListener(
    'pointerdown',
    function (event) {
      lastPress = event.timeStamp;
    },
    true,
  );

  function stray(event, button) {
    var dialog = button.closest('dialog');
    return isStray(event.detail, lastPress, dialog ? dialog.ntrOpenedAt : undefined);
  }

  document.addEventListener(
    'click',
    function (event) {
      var target = event.target && event.target.closest ? event.target : null;
      var button = target ? target.closest('[data-confirm-action], [data-confirm-safe]') : null;
      if (!button || !stray(event, button)) return;
      event.preventDefault();
      event.stopImmediatePropagation();
    },
    true,
  );

  if (document.body) start();
  else document.addEventListener('DOMContentLoaded', start);
})();
