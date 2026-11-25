// The browser half of ui::modal_dialog (src/widgets/modal_dialog.hpp): a
// native <dialog>, opened with showModal() so the page behind it is inert and
// Escape closes it.
//
// The server opens and closes it through ntrDialog.open/close. A close the
// browser makes on its own — Escape — is reported back from the native
// `close` event through the callback open() was given, which emits the
// widget's "dialog-closed" JSignal.
//
// Focus on close is the browser's: a modal <dialog> returns it to the element
// that had it when showModal() ran, the Review button that opened it. The one
// exception is a close the server names a target for (the row that button sat
// in has just been removed), which every close, whoever made it, applies
// here.
//
// Also the arrow keys of a tablist inside one (below).
//
// Loaded by site_shell.cpp and modal_dialog.cpp via WApplication::require(),
// which loads a URL once per session however many widgets ask for it.
(function () {
  var FOCUSABLE = 'a[href], button, input, select, textarea, [tabindex]';

  // A heading named as the target cannot take focus by itself; it is given
  // tabindex="-1" now, by script, so it is never a tab stop for anyone else.
  function focusOn(element) {
    if (!element || !element.isConnected) return;
    if (!element.matches(FOCUSABLE)) element.setAttribute('tabindex', '-1');
    element.focus();
  }

  // Each close is queued, at the moment it is made, with what belongs to IT:
  // the focus target the server named, and the report for the open it ends.
  // The native `close` event that follows is dispatched asynchronously, so by
  // the time it runs the server may already have re-opened the dialog with a
  // new report; reading dialog state then would apply one use's close to the
  // next. A server close() needs no report (the server already knows), so it
  // queues none; an Escape queues the current open's, from the `cancel` event,
  // which fires synchronously before the close.
  function bind(dialog) {
    if (dialog.ntrBound) return;
    dialog.ntrBound = true;
    dialog.ntrQueue = [];
    dialog.addEventListener('cancel', function () {
      dialog.ntrQueue.push({ report: dialog.ntrReport, focus: null });
    });
    dialog.addEventListener('close', function () {
      var entry = dialog.ntrQueue.shift() || { report: dialog.ntrReport, focus: null };
      if (entry.focus) focusOn(document.getElementById(entry.focus));
      if (entry.report) entry.report();
    });
  }

  // The WAI-ARIA tab pattern's keys, for any role="tablist" (the image
  // picker's, admin/image_picker.cpp): Left and Right move to the previous
  // and next tab, wrapping, Home and End to the first and last. Activation is
  // automatic: the tab is focused and clicked, and the server shows its panel
  // and moves aria-selected and the one tabindex="0" onto it. Delegated from
  // the document, so a tablist built after this script loaded — every picker
  // is — needs nothing of its own.
  document.addEventListener('keydown', function (event) {
    var tab = event.target && event.target.closest ? event.target.closest('[role="tab"]') : null;
    if (!tab) return;
    var list = tab.closest('[role="tablist"]');
    if (!list) return;
    var tabs = Array.prototype.slice.call(list.querySelectorAll('[role="tab"]'));
    var at = tabs.indexOf(tab);
    var next;
    switch (event.key) {
      case 'ArrowRight': next = (at + 1) % tabs.length; break;
      case 'ArrowLeft': next = (at - 1 + tabs.length) % tabs.length; break;
      case 'Home': next = 0; break;
      case 'End': next = tabs.length - 1; break;
      default: return;
    }
    event.preventDefault();
    tabs[next].focus();
    if (tabs[next].getAttribute('aria-selected') !== 'true') tabs[next].click();
  });

  window.ntrDialog = {
    open: function (id, report) {
      var dialog = document.getElementById(id);
      if (!dialog) return;
      bind(dialog);
      dialog.ntrReport = report;
      if (!dialog.open) dialog.showModal();
    },
    close: function (id, focusId) {
      var dialog = document.getElementById(id);
      if (!dialog) return;
      bind(dialog);
      if (!dialog.open) {
        if (focusId) focusOn(document.getElementById(focusId));
        return;
      }
      dialog.ntrQueue.push({ report: null, focus: focusId || null });
      dialog.close();
    },
    focus: function (id) {
      focusOn(document.getElementById(id));
    },
  };
})();
