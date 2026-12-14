// The Documents tab's add and edit form (src/admin/documents_admin.cpp).
//
// Title from the file: a file control marked data-fills-title="<id>" fills
// the named Title with the chosen file's name less its last extension, but
// only while the Title is empty; a Title already typed is left alone. The
// value goes in as typing does (an `input` and a `change` from the field), so
// form_dirty.js and dialog.js count it and Wt sends it.
//
// All and None: a button marked data-roles-set="all" or "none", in the
// fieldset that holds the five role switches, ticks or unticks all five. Each
// box that changes sends an `input` and a `change`, as a click would, so
// dialog.js and form_dirty.js count it as typing and Wt hears it. What is saved
// is the five roles; the server knows nothing of All or None.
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

  document.addEventListener('click', function (event) {
    var button = event.target instanceof Element && event.target.closest('button[data-roles-set]');
    if (!button) return;
    var fieldset = button.closest('fieldset');
    if (!fieldset) return;
    var on = button.getAttribute('data-roles-set') === 'all';
    fieldset.querySelectorAll('input[type="checkbox"]').forEach(function (box) {
      setChecked(box, on);
    });
  });

  document.addEventListener('change', function (event) {
    var target = event.target;
    if (!(target instanceof HTMLInputElement)) return;

    if (target.type !== 'file') return;
    var holder = target.closest('[data-fills-title]');
    if (!holder || !target.files || target.files.length === 0) return;
    var title = control(holder.getAttribute('data-fills-title'));
    if (!title || title.value.trim() !== '') return;
    var name = titleFrom(target.files[0].name);
    if (name === '') return;
    title.value = name;
    send(title);
  });
})();
