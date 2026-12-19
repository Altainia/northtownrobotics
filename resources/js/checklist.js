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
//
// An item is dragged within its checklist by its grip ([data-checklist-grip],
// first in each row, on the task page and in the quick look): a
// drag_gesture.js configuration (window.ntrDragGesture, required first), one
// list per checklist (ul[data-checklist-list]), its items the rows
// (li[data-checklist-item]), so an item never leaves its checklist. The rows
// are one column, so the geometry is documents_drag.js's
// (window.ntrDocumentsDrag, required before this): the orange bar
// (.checklist-drop-bar) lies across the list. It is the one configuration
// marked inDialog: in the quick look its copy and bar are drawn inside the
// popup (the innermost open <dialog> holding the press), and Escape during
// the drag cancels the drag and leaves the popup open. A mouse or pen press moved
// more than 6 px, a touch held 450 ms, or Space or Enter on the grip lifts the
// row; letting go calls window.ntrChecklistDrop(checklistId, itemId, index,
// build) (data-checklist-id, data-checklist-item-id's row, the 0-based place
// it takes counted with it taken out, and data-checklist-build as drawn),
// which checklist_drop_bridge defines once the session runs scripts. A tick
// redraws these lists, so nothing is lifted while a tick's answer is still to
// come (window.ntrLive.inFlight()).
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

(function () {
  'use strict';
  if (window.ntrChecklistDrag) return;
  var gesture = window.ntrDragGesture;
  var geometry = window.ntrDocumentsDrag;
  if (!gesture || !geometry) return;
  window.ntrChecklistDrag = true;

  var GRIP = '[data-checklist-list] [data-checklist-grip]';

  function textOf(row) {
    var text = row.querySelector('.checklist-item-text');
    return text ? text.textContent : '';
  }

  gesture.register({
    name: 'checklist',
    keyboard: true,
    inDialog: true,
    ready: function () {
      return typeof window.ntrChecklistDrop === 'function' && !(window.ntrLive && window.ntrLive.inFlight());
    },
    find: function (target) {
      var grip = target.closest(GRIP);
      var row = grip && grip.closest('li[data-checklist-item]');
      var list = row && row.closest('ul[data-checklist-list]');
      if (!list) return null;
      return { origin: row, list: list };
    },
    items: function (list) {
      return Array.prototype.slice.call(list.querySelectorAll(':scope > li[data-checklist-item]'));
    },
    itemOf: function (row) {
      return row;
    },
    // The item's words, sized as the row.
    copy: function (row) {
      var node = document.createElement('div');
      node.textContent = textOf(row);
      return { node: node, box: row };
    },
    copyHeight: true,
    slotAt: geometry.slotAt,
    barAt: geometry.barAt,
    menuSelector: GRIP,
    label: textOf,
    listLabel: function (list) {
      var block = list.closest('.checklist');
      var heading = block && block.querySelector('.checklist-name');
      return 'the checklist ' + (heading ? heading.textContent : '');
    },
    describe: function (row, list) {
      return {
        checklistId: list.getAttribute('data-checklist-id') || '',
        itemId: row.getAttribute('data-checklist-item') || '',
        build: list.getAttribute('data-checklist-build') || '',
      };
    },
    drop: function (described, from, to) {
      window.ntrChecklistDrop(described.checklistId, described.itemId, to, described.build);
    },
  });
})();
