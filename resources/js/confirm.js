// The browser half of a must-type confirmation (src/widgets/confirm_popup.hpp):
// the action button (data-confirm-action) inside the same [data-confirm] box
// as a field carrying data-confirm-must is enabled only while the field holds
// that text, surrounding whitespace ignored and everything else exact — the
// rule ui::typed_matches applies on the server, which checks the press again
// whatever this file did.
//
// Delegated from the document, and every field synced when it appears, so a
// popup refilled in an Ajax update, or a page drawn as plain HTML and
// upgraded afterwards, needs nothing of its own
// (no Wt client function: see CLAUDE.md on JSlot).
//
// Loaded by confirm_popup.cpp via WApplication::require(), once per session.
(function () {
  // ASCII whitespace only, as text::trim has it: a value the server would
  // refuse is never shown as accepted.
  function trimAscii(value) {
    return value.replace(/^[ \t\n\v\f\r]+|[ \t\n\v\f\r]+$/g, '');
  }

  function sync(field) {
    var box = field.closest('[data-confirm]');
    var action = box ? box.querySelector('[data-confirm-action]') : null;
    if (!action) return;
    action.disabled = trimAscii(field.value) !== field.getAttribute('data-confirm-must');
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

  if (document.body) start();
  else document.addEventListener('DOMContentLoaded', start);
})();
