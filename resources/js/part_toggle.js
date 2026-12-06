// A checkbox that turns an optional part of a form on or off: the event
// editor's "All day", "Has an end time" and "Ends on a later day".
//
// The server marks the box's own element, or one around it, with
//   data-part-clears="<id> <id> …"   the fields the part holds
//   data-part-clears-when="checked"  when ticking turns the part OFF
//                                    (All day); absent, unticking does.
// When the part is turned off, each named field is emptied (a box named
// there is unticked), and an `input` and a `change` are sent from it so
// form_dirty.js and dialog.js see the change as typing. Hiding the part is
// CSS (`html[data-scripted]` with `:has(:checked)`), so a rebuilt form is
// shown right with no script run. Without JavaScript every field shows,
// nothing is cleared, and the server ignores a field whose box is unticked.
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

  document.addEventListener('change', function (event) {
    var box = event.target;
    if (!(box instanceof HTMLInputElement) || box.type !== 'checkbox') return;
    var holder = box.closest('[data-part-clears]');
    if (!holder) return;
    var offWhenChecked = holder.getAttribute('data-part-clears-when') === 'checked';
    if (box.checked !== offWhenChecked) return;
    holder.getAttribute('data-part-clears').split(/\s+/).forEach(function (id) {
      if (!id) return;
      var el = control(id);
      if (el && el !== box) clear(el);
    });
  });
})();
