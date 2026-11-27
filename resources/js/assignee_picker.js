// The assignee picker's matches (src/tasks/assignee_picker.cpp) float under
// the "Add a person…" field instead of pushing everything below it down, so a
// popup the picker sits in keeps its size while a name is typed.
//
// CSS alone places the list under the field (position: absolute against
// .assignee-picker-field). That is clipped by the scrolling <dialog> it sits
// in, so this lifts it to position: fixed — which a <dialog>'s overflow does
// not clip — at the field's own coordinates, and keeps it there as anything
// scrolls or the window resizes. Below the field when there is room, above it
// when there is not, with its own height cap either way.
//
// The server rebuilds the list's items on every keystroke but never the list
// itself, so the inline position set here survives each update. One document
// listener per event, delegated, never a Wt JSlot (CLAUDE.md's JSlot hazard).
// Required by assignee_picker.cpp and by site_shell.cpp with the page.
(function () {
  var GAP = 4;
  var EDGE = 8;
  var MAX = 15 * 16; // 15rem, the stylesheet's cap

  function place(field) {
    var wrap = field.closest('.assignee-picker-field');
    if (!wrap) return;
    var list = wrap.querySelector('.assignee-matches');
    if (!list) return;
    var rect = field.getBoundingClientRect();
    var viewport = document.documentElement.clientHeight;
    var below = viewport - rect.bottom - GAP - EDGE;
    var above = rect.top - GAP - EDGE;
    list.style.position = 'fixed';
    list.style.left = rect.left + 'px';
    list.style.width = rect.width + 'px';
    list.style.right = 'auto';
    if (below >= Math.min(MAX, 160) || below >= above) {
      list.style.top = rect.bottom + GAP + 'px';
      list.style.bottom = 'auto';
      list.style.maxHeight = Math.max(0, Math.min(MAX, below)) + 'px';
    } else {
      list.style.top = 'auto';
      list.style.bottom = viewport - rect.top + GAP + 'px';
      list.style.maxHeight = Math.max(0, Math.min(MAX, above)) + 'px';
    }
  }

  function placeAll() {
    var fields = document.querySelectorAll('.assignee-picker-search');
    for (var i = 0; i < fields.length; ++i) place(fields[i]);
  }

  function fromEvent(event) {
    var target = event.target;
    if (target && target.matches && target.matches('.assignee-picker-search')) place(target);
  }

  document.addEventListener('focusin', fromEvent);
  document.addEventListener('input', fromEvent);
  // Capture: a scroll inside the dialog does not bubble.
  document.addEventListener('scroll', placeAll, true);
  window.addEventListener('resize', placeAll);
})();
