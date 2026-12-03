// The browser half of a must-type confirmation (src/widgets/confirm_popup.hpp):
// the action button (data-confirm-action) inside the same [data-confirm] box
// as a field carrying data-confirm-must is enabled only while the field holds
// that text, surrounding whitespace ignored and everything else exact — the
// rule ui::typed_matches applies on the server, which checks the press again
// whatever this file did.
//
// Delegated from the document, so a popup refilled in an Ajax update, or a
// page drawn as plain HTML and upgraded afterwards, needs nothing of its own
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
})();
