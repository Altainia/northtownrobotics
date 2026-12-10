// The Documents tab's add and edit form (src/admin/documents_admin.cpp).
//
// Title from the file: a file control marked data-fills-title="<id>" fills
// the named Title with the chosen file's name less its last extension, but
// only while the Title is empty; a Title already typed is left alone. The
// value goes in as typing does (an `input` and a `change` from the field), so
// form_dirty.js and dialog.js count it and Wt sends it.
//
// Everyone: the box marked data-roles-everyone, in the fieldset that holds
// the five role boxes, ticks all five when ticked, and follows them (unticked
// when any is, ticked when the last of the five is). What is saved is still
// the five roles. Without JavaScript the server reads a ticked Everyone as
// all five.
//
// Delegated from the document, never a Wt::JSlot (CLAUDE.md): the form is
// built after the page upgrades.
(function () {
  'use strict';

  // The name less its last extension; a name with none, or only a leading dot,
  // is used whole.
  function titleFrom(name) {
    var trimmed = String(name || '').trim();
    var dot = trimmed.lastIndexOf('.');
    if (dot <= 0 || dot === trimmed.length - 1) return trimmed;
    return trimmed.slice(0, dot).trim();
  }

  window.ntrDocumentForm = { titleFrom: titleFrom };

  function control(id) {
    var el = document.getElementById(id);
    if (el && !/^(INPUT|SELECT|TEXTAREA)$/.test(el.tagName)) el = el.querySelector('input');
    return el;
  }

  function send(el) {
    el.dispatchEvent(new Event('input', { bubbles: true }));
    el.dispatchEvent(new Event('change', { bubbles: true }));
  }

  function setChecked(box, on) {
    if (box.checked === on) return;
    box.checked = on;
    send(box);
  }

  function roleBoxes(everyone) {
    var fieldset = everyone.closest('fieldset');
    if (!fieldset) return [];
    return Array.prototype.filter.call(fieldset.querySelectorAll('input[type="checkbox"]'), function (box) {
      return box !== everyone;
    });
  }

  // The server draws Everyone unticked (a ticked one on a form posted without
  // scripts would put every role back); where scripts run it is ticked, as
  // the boxes arrive, when all five are. Set quietly: not a change.
  function sync(everyone) {
    var boxes = roleBoxes(everyone);
    everyone.checked = boxes.length > 0 && boxes.every(function (box) { return box.checked; });
  }

  function syncWithin(root) {
    if (!root.querySelectorAll) return;
    if (root.matches && root.matches('input[data-roles-everyone]')) sync(root);
    root.querySelectorAll('input[data-roles-everyone]').forEach(sync);
  }

  syncWithin(document);
  new MutationObserver(function (records) {
    records.forEach(function (record) {
      record.addedNodes.forEach(syncWithin);
    });
  }).observe(document.documentElement, { childList: true, subtree: true });

  document.addEventListener('change', function (event) {
    var target = event.target;
    if (!(target instanceof HTMLInputElement)) return;

    if (target.type === 'file') {
      var holder = target.closest('[data-fills-title]');
      if (!holder || !target.files || target.files.length === 0) return;
      var title = control(holder.getAttribute('data-fills-title'));
      if (!title || title.value.trim() !== '') return;
      var name = titleFrom(target.files[0].name);
      if (name === '') return;
      title.value = name;
      send(title);
      return;
    }

    if (target.type !== 'checkbox') return;
    if (target.hasAttribute('data-roles-everyone')) {
      if (target.checked) {
        roleBoxes(target).forEach(function (box) { setChecked(box, true); });
      }
      return;
    }
    var fieldset = target.closest('fieldset');
    var everyone = fieldset && fieldset.querySelector('input[data-roles-everyone]');
    if (!everyone) return;
    setChecked(everyone, roleBoxes(everyone).every(function (box) { return box.checked; }));
  });
})();
