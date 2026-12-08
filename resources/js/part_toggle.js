// A checkbox that turns an optional part of a form on or off: the event
// editor's "All day", "Has an end time" and "Ends on a later day".
//
// The server marks the box's own element, or one around it, with
//   data-part-clears="<id> <id> …"   the fields the part holds
//   data-part-clears-when="checked"  when ticking turns the part OFF
//                                    (All day); absent, unticking does.
//   data-part-requires="<id> …"      the fields the part needs filled
//                                    (All day's Starts at): aria-required
//                                    while the part is on, none while off
// When the part is turned off, each named field is emptied (a box named
// there is unticked), and an `input` and a `change` are sent from it so
// form_dirty.js and dialog.js see the change as typing. The required marks
// are the script's alone, set on every holder as it reaches the page and
// again at each change: without JavaScript every field shows whatever its
// box says, so none is marked, and a refusal names the field. Hiding the part is
// CSS (`html[data-scripted]` with `:has(:checked)`), so a rebuilt form is
// shown right with no script run. Without JavaScript every field shows,
// nothing is cleared, and the server ignores a field whose box is unticked.
//
// aria-required is set again only on a box's `change` event and on nodes
// arriving. A server-side `setChecked` on a box already on the page must
// therefore rebuild the fields, as the event editor does, or call the script.
//
// One delegated listener, so a form Wt rebuilds needs nothing re-bound, and
// no Wt::JSlot (CLAUDE.md, "No Wt::JSlot for client-only behaviour").
(function () {
  if (window.ntrPartToggle) return;
  window.ntrPartToggle = true;

  function control(id) {
    var el = document.getElementById(id);
    if (!el) return null;
    // A Wt checkbox may carry its id on the element around its <input>.
    if (!/^(INPUT|SELECT|TEXTAREA)$/.test(el.tagName)) {
      el = el.querySelector('input, select, textarea');
    }
    return el;
  }

  function clear(el) {
    if (el.type === 'checkbox' || el.type === 'radio') {
      if (!el.checked) return;
      el.checked = false;
    } else {
      if (el.value === '') return;
      el.value = '';
    }
    el.dispatchEvent(new Event('input', { bubbles: true }));
    el.dispatchEvent(new Event('change', { bubbles: true }));
  }

  function ids(holder, name) {
    return (holder.getAttribute(name) || '').split(/\s+/).filter(Boolean);
  }

  // Whether the part `holder` governs is on, as its box now says.
  function partOn(holder, box) {
    var offWhenChecked = holder.getAttribute('data-part-clears-when') === 'checked';
    return box.checked !== offWhenChecked;
  }

  function markRequired(holder) {
    var box = holder.querySelector('input[type="checkbox"]');
    if (!box) return;
    var on = partOn(holder, box);
    ids(holder, 'data-part-requires').forEach(function (id) {
      var el = control(id);
      if (!el) return;
      if (on) el.setAttribute('aria-required', 'true');
      else el.removeAttribute('aria-required');
    });
  }

  function markWithin(root) {
    if (root.matches && root.matches('[data-part-requires]')) markRequired(root);
    if (root.querySelectorAll) root.querySelectorAll('[data-part-requires]').forEach(markRequired);
  }

  document.addEventListener('change', function (event) {
    var box = event.target;
    if (!(box instanceof HTMLInputElement) || box.type !== 'checkbox') return;
    var holder = box.closest('[data-part-clears]');
    if (!holder) return;
    if (holder.hasAttribute('data-part-requires')) markRequired(holder);
    if (partOn(holder, box)) return;
    ids(holder, 'data-part-clears').forEach(function (id) {
      var el = control(id);
      if (el && el !== box) clear(el);
    });
  });

  // An image key whose place's words sit beside it (a People row): the
  // server marks the key field with data-key-clears="<id> …", the words'
  // fields, and data-drawn-key, the key they were drawn for. Words are for
  // the photo they describe, so a change to another key empties them, in
  // the capture phase, before Wt sends the change: the server then has
  // nothing to empty, and no reply of its can overwrite words typed next.
  document.addEventListener('change', function (event) {
    var field = event.target;
    if (!(field instanceof HTMLInputElement) || !field.hasAttribute('data-key-clears')) return;
    var key = field.value.trim();
    if (key === (field.getAttribute('data-drawn-key') || '')) return;
    field.setAttribute('data-drawn-key', key);
    ids(field, 'data-key-clears').forEach(function (id) {
      var el = control(id);
      if (el) clear(el);
    });
  }, true);

  // A form already on the page, and every one Wt draws or redraws later.
  markWithin(document);
  new MutationObserver(function (records) {
    records.forEach(function (record) {
      record.addedNodes.forEach(function (node) {
        if (node.nodeType === 1) markWithin(node);
      });
    });
  }).observe(document.documentElement, { childList: true, subtree: true });
})();
