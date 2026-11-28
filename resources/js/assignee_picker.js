// The assignee picker's matches (src/tasks/assignee_picker.cpp) float under
// the "Add a person…" field instead of pushing everything below it down, so a
// popup the picker sits in keeps its size while a name is typed.
//
// CSS alone places the list under the field (position: absolute against
// .assignee-picker-field). That is clipped by the scrolling <dialog> it sits
// in, so this lifts it to position: fixed — which a <dialog>'s overflow does
// not clip — at the field's own coordinates, and keeps it there as anything
// scrolls or the window resizes. Below the field when there is room, above it
// when there is not, with its own height cap either way. "Room" is what can be
// seen (window.visualViewport, so not under a phone's on-screen keyboard), and
// the list is hidden while its field is scrolled out of the popup's view.
//
// The server rebuilds the list's items on every keystroke but never the list
// itself, so the inline position set here survives each update. The list
// closes (the server empties it) on Escape and on a press outside the field
// and its list (ui::outside_press); typing again opens it. One document
// listener per event, delegated, never a Wt JSlot (CLAUDE.md's JSlot hazard).
// Required by assignee_picker.cpp and by site_shell.cpp with the page.
(function () {
  var GAP = 4;
  var EDGE = 8;
  var MAX = 15 * 16; // 15rem, the stylesheet's cap

  // The part of the window a person can see, in the layout viewport's
  // coordinates (which getBoundingClientRect and position: fixed use). On a
  // phone the on-screen keyboard shrinks the visual viewport and not the
  // layout one, so measuring clientHeight there put the list under the
  // keyboard.
  function visibleArea() {
    var vv = window.visualViewport;
    if (vv) return { top: vv.offsetTop, bottom: vv.offsetTop + vv.height };
    return { top: 0, bottom: document.documentElement.clientHeight };
  }

  // The nearest box that scrolls the field (the popup's body or the
  // <dialog> itself), or null on a page that scrolls as a whole.
  function scroller(field) {
    for (var p = field.parentElement; p && p !== document.body && p !== document.documentElement; p = p.parentElement) {
      var overflow = getComputedStyle(p).overflowY;
      if (overflow === 'auto' || overflow === 'scroll') return p;
    }
    return null;
  }

  function place(field) {
    var wrap = field.closest('.assignee-picker-field');
    if (!wrap) return;
    var list = wrap.querySelector('.assignee-matches');
    if (!list) return;
    var rect = field.getBoundingClientRect();
    var area = visibleArea();

    // A fixed list does not scroll with its field: once the field has been
    // scrolled out of the box it sits in (or out of sight altogether), the
    // list would float over whatever took its place. Hidden until it is back.
    var box = scroller(field);
    var top = area.top;
    var bottom = area.bottom;
    if (box) {
      var clip = box.getBoundingClientRect();
      top = Math.max(top, clip.top);
      bottom = Math.min(bottom, clip.bottom);
    }
    list.style.visibility = rect.bottom <= top || rect.top >= bottom ? 'hidden' : '';

    var below = area.bottom - rect.bottom - GAP - EDGE;
    var above = rect.top - area.top - GAP - EDGE;
    var layout = document.documentElement.clientHeight;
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
      list.style.bottom = layout - rect.top + GAP + 'px';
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

  // Escape with the list open closes the list, and only the list: the
  // server hears it from the field's (or the match's) own Escape and empties
  // the list; this stops that keypress being a popup's too. On the window,
  // in the capture phase, so it comes before dialog.js's listener on the
  // <dialog>, which leaves a keypress already handled alone — and before
  // the native <dialog>'s cancel, which preventing the keydown stops (the
  // "Discard what you've entered?" question included). Not stopped from
  // propagating: Wt's own Escape handler on the field must still see it.
  // With the list empty, Escape is the popup's as before.
  window.addEventListener(
    'keydown',
    function (event) {
      if (event.key !== 'Escape' && event.key !== 'Esc') return;
      var target = event.target;
      var wrap = target && target.closest ? target.closest('.assignee-picker-field') : null;
      if (!wrap) return;
      var list = wrap.querySelector('.assignee-matches');
      if (!isOpen(list)) return;
      event.preventDefault();
      closing(list);
    },
    true,
  );

  // A list whose close has been asked for counts as closed at once, though
  // the server's emptying of it is still on its way: a second Escape, or a
  // second press outside a popup, in that gap is the popup's (dialog.js
  // honours data-closing too). Typing again, which the server answers by
  // filling the list, clears it.
  function isOpen(list) {
    return !!list && !!list.firstElementChild && !list.hasAttribute('data-closing');
  }

  function closing(list) {
    list.setAttribute('data-closing', '');
  }

  // A press outside a field whose list is open, or focus moving outside it:
  // the closes ui::outside_press sends to the server (assignee_picker.cpp).
  function leaving(target) {
    var lists = document.querySelectorAll('.assignee-picker-field .assignee-matches');
    for (var i = 0; i < lists.length; ++i) {
      var wrap = lists[i].closest('.assignee-picker-field');
      if (isOpen(lists[i]) && !(target && wrap.contains(target))) closing(lists[i]);
    }
  }
  // A press is judged where it began, as the server's pointerdown listener
  // judges it: a selection dragged out of the field and released outside is
  // not a close. Marked on pointerup, after dialog.js's own pointerdown has
  // seen the list as open (a first press outside a popup closes only the list).
  var pressedOn = null;
  document.addEventListener('pointerdown', function (event) { pressedOn = event.target; }, true);
  document.addEventListener('pointerup', function () { leaving(pressedOn); pressedOn = null; });
  document.addEventListener('focusin', function (event) { leaving(event.target); });
  document.addEventListener('input', function (event) {
    var target = event.target;
    if (!target || !target.matches || !target.matches('.assignee-picker-search')) return;
    var wrap = target.closest('.assignee-picker-field');
    var list = wrap && wrap.querySelector('.assignee-matches');
    if (list) list.removeAttribute('data-closing');
  });

  document.addEventListener('focusin', fromEvent);
  document.addEventListener('input', fromEvent);
  // Capture: a scroll inside the dialog does not bubble.
  document.addEventListener('scroll', placeAll, true);
  window.addEventListener('resize', placeAll);
  // The on-screen keyboard coming and going, and pinch zoom, move the visual
  // viewport without a window resize.
  if (window.visualViewport) {
    window.visualViewport.addEventListener('resize', placeAll);
    window.visualViewport.addEventListener('scroll', placeAll);
  }
})();
