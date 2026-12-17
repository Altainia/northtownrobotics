// A task's checklists (tasks/checklist_panel.cpp; spec 2026-12-17, Part 1):
// Enter (without Shift) in an item's add field adds it, rather than starting
// a new line (a paste of several lines still adds one item per line); Enter
// in an item's edit field saves it, and Escape there cancels the edit. A
// checklist's name field (Add checklist, Rename) names its own buttons:
// Enter presses data-checklist-enter, Escape data-checklist-escape. Escape
// while a checklist's "⋯" menu is open closes the menu (and not a popup
// holding it) and puts the focus on the "⋯". Each presses the server's own button, so the server's
// checks run as for a click.
//
// Delegated from the window in the capture phase, before dialog.js's popup
// Escape: the Escape is prevented, so the quick look holding the field stays
// open (dialog.js leaves a handled keypress alone). Never a Wt::JSlot: its
// function would not reach a page upgraded from plain HTML.
(function () {
  'use strict';

  function press(id) {
    var button = id ? document.getElementById(id) : null;
    if (button && !button.disabled) button.click();
  }

  // checklist-<cid>-new -> checklist-<cid>-add; checklist-item-<iid>-field ->
  // checklist-item-<iid>-save or -cancel.
  function sibling(field, from, to) {
    var id = field.id || '';
    if (id.slice(-from.length) !== from) return '';
    return id.slice(0, id.length - from.length) + to;
  }

  function isEscape(event) {
    return event.key === 'Escape' || event.key === 'Esc';
  }

  function isOpen(menu) {
    return !!menu && window.getComputedStyle(menu).display !== 'none';
  }

  // The "⋯" wrapper whose menu is open: the one holding `target`, else any
  // (a mouse click in Safari does not focus the button, so the focus may
  // be elsewhere while a menu is open).
  function openMenu(target) {
    var wrap = target.closest ? target.closest('[data-checklist-more]') : null;
    if (wrap && isOpen(wrap.querySelector('[data-checklist-menu]'))) return wrap;
    var menus = document.querySelectorAll('[data-checklist-more] [data-checklist-menu]');
    for (var i = 0; i < menus.length; i++) {
      if (isOpen(menus[i])) return menus[i].closest('[data-checklist-more]');
    }
    return null;
  }

  window.addEventListener(
    'keydown',
    function (event) {
      var field = event.target;
      // isComposing, or keyCode 229 for an IME that reports neither: its Enter
      // or Escape belongs to the composition.
      if (!field || !field.matches || event.isComposing || event.keyCode === 229) return;
      if (event.ctrlKey || event.metaKey || event.altKey) return;
      if (isEscape(event)) {
        var wrap = openMenu(field);
        if (wrap) {
          event.preventDefault();
          event.stopPropagation();
          var toggle = wrap.querySelector('button');
          if (toggle) {
            toggle.focus();
            toggle.click();
          }
          return;
        }
      }
      if (field.matches('[data-checklist-name]')) {
        if (event.key === 'Enter' && !event.shiftKey) {
          event.preventDefault();
          press(field.getAttribute('data-checklist-enter'));
          return;
        }
        if (isEscape(event)) {
          event.preventDefault();
          event.stopPropagation();
          press(field.getAttribute('data-checklist-escape'));
        }
        return;
      }
      if (field.matches('[data-checklist-add]')) {
        if (event.key !== 'Enter' || event.shiftKey) return;
        event.preventDefault();
        press(sibling(field, '-new', '-add'));
        return;
      }
      if (field.matches('[data-checklist-edit]')) {
        if (event.key === 'Enter') {
          event.preventDefault();
          press(sibling(field, '-field', '-save'));
          return;
        }
        if (isEscape(event)) {
          event.preventDefault();
          event.stopPropagation();
          press(sibling(field, '-field', '-cancel'));
        }
      }
    },
    true,
  );
})();
