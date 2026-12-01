// "Nothing unsaved" for an editor's form (drafts spec §7), tracked in the
// browser: typing marks the form dirty, the server marks it clean after a
// save, and the controls that depend on it follow the mark.
//
// A form is an element marked data-dirty-form; its state is data-dirty="1"
// (dirty) or anything else (clean). An `input` or `change` inside it marks it,
// unless the control is inside [data-dirty-ignore]. A control that follows a
// form names it by id in data-dirty-for and carries:
//   data-dirty-label / data-clean-label   its text in each state;
//   data-clean-disabled="1"              disabled while the form is clean;
//   data-dirty-focus                      where focus goes (an element id)
//                                         when it is disabled while focused.
// The server owns neither the text nor the disabled state of these controls
// (it renders the clean words, enabled, which is what a browser without
// JavaScript keeps): this script sets both, after every DOM change Wt makes.
//
// While any form is dirty:
//   * leaving the page asks with the browser's own "Leave page?" prompt
//     (beforeunload), for every way out of it;
//   * a ui::in_session link (in_session.js), which changes the page without
//     unloading it, asks "Discard what you've entered?" first, and does
//     nothing when that is declined.
//
// The server calls window.ntrFormDirty.clean(id) after a successful save and
// .mark(id) after a change the browser did not type (an image picked in a
// popup). One set of delegated listeners, never a Wt JSlot (CLAUDE.md's JSlot
// hazard).
(function () {
  'use strict';

  var QUESTION = "Discard what you've entered?";

  function isDirty(form) {
    return !!form && form.getAttribute('data-dirty') === '1';
  }

  function anyDirty() {
    var forms = document.querySelectorAll('[data-dirty-form]');
    for (var i = 0; i < forms.length; i++) {
      if (isDirty(forms[i])) return true;
    }
    return false;
  }

  function sync() {
    var controls = document.querySelectorAll('[data-dirty-for]');
    for (var i = 0; i < controls.length; i++) {
      var control = controls[i];
      var form = document.getElementById(control.getAttribute('data-dirty-for'));
      if (!form) continue;
      var dirty = isDirty(form);
      var label = control.getAttribute(dirty ? 'data-dirty-label' : 'data-clean-label');
      // Only when different: every write is a DOM change the observer below
      // sees, and an unconditional one would never settle.
      if (label !== null && control.textContent !== label) control.textContent = label;
      if (control.hasAttribute('data-clean-disabled')) {
        var off = !dirty && control.getAttribute('data-clean-disabled') === '1';
        if (control.disabled !== off) {
          var hadFocus = document.activeElement === control;
          control.disabled = off;
          if (off && hadFocus) {
            var target = document.getElementById(control.getAttribute('data-dirty-focus') || '');
            if (target) target.focus();
          }
        }
      }
    }
  }

  function mark(form) {
    if (!form || isDirty(form)) return;
    form.setAttribute('data-dirty', '1');
    sync();
  }

  function clean(form) {
    if (form) form.setAttribute('data-dirty', '0');
    sync();
  }

  function onEdit(event) {
    var target = event.target;
    if (!target || !target.closest) return;
    if (target.closest('[data-dirty-ignore]')) return;
    mark(target.closest('[data-dirty-form]'));
  }

  document.addEventListener('input', onEdit, true);
  document.addEventListener('change', onEdit, true);

  window.addEventListener('beforeunload', function (event) {
    if (!anyDirty()) return undefined;
    event.preventDefault();
    // Older engines show the prompt only for a non-empty returnValue.
    event.returnValue = '';
    return '';
  });

  // Capture phase, so this runs before in_session.js's own document listener.
  document.addEventListener(
    'click',
    function (event) {
      if (event.defaultPrevented || event.button !== 0) return;
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      var target = event.target && event.target.closest ? event.target : null;
      if (!target) return;
      var link = target.closest('a[data-in-session]');
      if (!link || typeof window.ntrInSession !== 'function' || !anyDirty()) return;
      if (!window.confirm(QUESTION)) {
        event.preventDefault();
        event.stopImmediatePropagation();
        return;
      }
      // Discarded: nothing on this page is worth a second question.
      var forms = document.querySelectorAll('[data-dirty-form]');
      for (var i = 0; i < forms.length; i++) forms[i].setAttribute('data-dirty', '0');
    },
    true
  );

  window.ntrFormDirty = {
    mark: function (id) {
      mark(document.getElementById(id));
    },
    clean: function (id) {
      clean(document.getElementById(id));
    },
    sync: sync,
  };

  // Wt adds, replaces and removes the controls in its updates (a rebuilt
  // form, a new bar): bring each new one into line once the update is in.
  var pending = false;
  function schedule() {
    if (pending) return;
    pending = true;
    window.requestAnimationFrame(function () {
      pending = false;
      sync();
    });
  }
  function start() {
    sync();
    new MutationObserver(schedule).observe(document.documentElement, { childList: true, subtree: true });
  }
  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', start);
  } else {
    start();
  }
})();
