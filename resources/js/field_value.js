// What a field holds, and whether it differs from what it held when it was
// first touched: the one rule behind "a change undone is no change" for a
// popup (dialog.js, whether closing it asks "Discard what you've entered?")
// and for an editor's form (form_dirty.js, whether Save is enabled and
// leaving asks). Each caller keeps only its own rule for WHICH controls count
// (form_dirty.js: data-dirty-ignore and nested forms; dialog.js:
// data-dialog-ignore and nested popups) and its own baselines, kept under its
// own property, so a tracked form inside a popup is cleaned by its rules and
// the popup by its own.
//
//   hasValue(control)  an input, select or textarea whose value is typed or
//                      chosen: never a button-like input or a hidden one.
//   valueOf(control)   a box or radio is its tick ("1"/"0"), a select every
//                      chosen option by position and value, anything else
//                      its value.
//   baselines(key)     one caller's baselines, kept on each control as
//                      control[key]:
//     take(controls)   each control without a baseline takes its value now.
//                      Called before anything can change one: the first
//                      focus, press, key or edit the person makes.
//     unknown(control) edited with no touch seen first (a browser's
//                      autofill): what it held is not known, so it counts as
//                      changed until forgotten. Never replaces a baseline.
//     has(control)
//     forget(controls) the next touch takes them again.
//     differs(controls) any control whose baseline is unknown or differs
//                      from what it holds now (one never touched does not).
//   isTouch(event)     whether a focus, press, key or edit is the person's
//                      first touch: every one is, except a focus the browser
//                      moves on its own while dialog.js opens or closes a
//                      popup (quietly, below).
//   quietly(fn)        runs fn (a showModal() or close()) with its focus
//                      moves not counted as touches. Closing a popup puts
//                      focus back on its opener at once, inside the response
//                      that closed it, and the rest of that response may not
//                      have landed yet: after Revert changes… the question's
//                      close focused Revert changes… in the task's form
//                      before the reverted values were written back, so the
//                      typed values became the baselines and the put-back
//                      values read as a change.
//
// Loaded before dialog.js and form_dirty.js (site_shell.cpp, and
// modal_dialog.cpp for a popup outside the shell).
(function (root) {
  'use strict';

  var UNKNOWN = {};
  var NO_VALUE = ['button', 'submit', 'reset', 'image', 'hidden'];

  function typeOf(control) {
    return (control.type || '').toLowerCase();
  }

  function hasValue(control) {
    if (control.tagName === 'SELECT' || control.tagName === 'TEXTAREA') return true;
    return control.tagName === 'INPUT' && NO_VALUE.indexOf(typeOf(control)) < 0;
  }

  function valueOf(control) {
    if (control.tagName === 'SELECT') {
      var chosen = [];
      for (var i = 0; i < control.options.length; i++) {
        if (control.options[i].selected) chosen.push(i + ':' + control.options[i].value);
      }
      return chosen.join('\n');
    }
    var type = typeOf(control);
    if (type === 'checkbox' || type === 'radio') return control.checked ? '1' : '0';
    return control.value;
  }

  function baselines(key) {
    return {
      take: function (controls) {
        for (var i = 0; i < controls.length; i++) {
          if (!(key in controls[i])) controls[i][key] = valueOf(controls[i]);
        }
      },
      unknown: function (control) {
        if (!(key in control)) control[key] = UNKNOWN;
      },
      has: function (control) {
        return key in control;
      },
      forget: function (controls) {
        for (var i = 0; i < controls.length; i++) delete controls[i][key];
      },
      differs: function (controls) {
        for (var i = 0; i < controls.length; i++) {
          if (!(key in controls[i])) continue;
          var baseline = controls[i][key];
          if (baseline === UNKNOWN || baseline !== valueOf(controls[i])) return true;
        }
        return false;
      },
    };
  }

  var quiet = 0;

  function quietly(fn) {
    quiet++;
    try {
      return fn();
    } finally {
      quiet--;
    }
  }

  function isTouch(event) {
    return !(quiet > 0 && (event.type === 'focusin' || event.type === 'focus'));
  }

  root.ntrFieldValue = {
    hasValue: hasValue,
    valueOf: valueOf,
    baselines: baselines,
    isTouch: isTouch,
    quietly: quietly,
  };
})(window);
