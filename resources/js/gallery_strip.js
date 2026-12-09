// A gallery strip's Previous and Next (widgets/gallery.hpp): each moves the
// strip by one photo, to the next photo's start or the previous one's. Never
// on its own: nothing here runs but a press, and nothing ever autoplays.
//
// The server builds the two buttons only for a browser that runs scripts
// (ui::scripted_slot), each marked
//   data-gallery-step="-1" | "1"   which way it moves
//   aria-controls="<track id>"      the strip's scrolling region
// and this answers them with one delegated listener, so a gallery Wt draws
// later needs nothing bound, and no Wt::JSlot (CLAUDE.md). A button with
// nothing to move to is aria-disabled (never disabled: the focus stays on it),
// set again as the strip scrolls and as galleries reach the page.
//
// The pure part, window.ntrGalleryStrip, is tested by
// tests/js/test_gallery_strip.mjs (ctest js_gallery_strip).
(function () {
  if (window.ntrGalleryStrip) return;

  // A pixel of slack: snapping and zoom leave the scroll a fraction off a
  // photo's start.
  var SLACK = 1;

  // Where the track scrolls to from `at`, given where each photo starts
  // (`starts`, in the track's scroll coordinates), moving `step` (1 or -1),
  // never past `max`. Stays at `at` with nothing to move to.
  function target(starts, at, step, max) {
    var i;
    if (step > 0) {
      for (i = 0; i < starts.length; i++) {
        if (starts[i] > at + SLACK) return Math.min(starts[i], max);
      }
      return at;
    }
    for (i = starts.length - 1; i >= 0; i--) {
      if (starts[i] < at - SLACK) return Math.max(starts[i], 0);
    }
    return at;
  }

  function atStart(at) {
    return at <= SLACK;
  }

  function atEnd(at, max) {
    return at >= max - SLACK;
  }

  window.ntrGalleryStrip = { target: target, atStart: atStart, atEnd: atEnd };

  if (typeof document === 'undefined' || !document.querySelectorAll) return;

  function trackOf(button) {
    var id = button.getAttribute('aria-controls');
    return id ? document.getElementById(id) : null;
  }

  function startsOf(track) {
    var items = track.querySelectorAll('.gallery-items > li');
    // Measured from the first photo, so it is 0: the track's padding (kept
    // for the focus ring) is its scroll-padding too, and a photo snapped to
    // the start sits there.
    var starts = [];
    var first = items.length ? items[0].getBoundingClientRect().left : 0;
    for (var i = 0; i < items.length; i++) {
      starts.push(items[i].getBoundingClientRect().left - first);
    }
    return starts;
  }

  function maxOf(track) {
    return Math.max(0, track.scrollWidth - track.clientWidth);
  }

  // Marks the track's two buttons by whether each has anywhere to go.
  function sync(track) {
    if (!track || !track.id) return;
    var buttons = document.querySelectorAll('[data-gallery-step][aria-controls="' + track.id + '"]');
    for (var i = 0; i < buttons.length; i++) {
      var back = buttons[i].getAttribute('data-gallery-step') === '-1';
      var stuck = back ? atStart(track.scrollLeft) : atEnd(track.scrollLeft, maxOf(track));
      if (stuck) {
        buttons[i].setAttribute('aria-disabled', 'true');
      } else {
        buttons[i].removeAttribute('aria-disabled');
      }
    }
  }

  function syncAll() {
    var buttons = document.querySelectorAll('[data-gallery-step]');
    for (var i = 0; i < buttons.length; i++) sync(trackOf(buttons[i]));
  }

  document.addEventListener('click', function (event) {
    var button = event.target.closest ? event.target.closest('[data-gallery-step]') : null;
    if (!button) return;
    var track = trackOf(button);
    if (!track) return;
    var step = Number(button.getAttribute('data-gallery-step'));
    var to = target(startsOf(track), track.scrollLeft, step, maxOf(track));
    // The stylesheet's scroll-behavior decides smooth or not (reduced
    // motion), so scrollTo says nothing about it.
    track.scrollTo({ left: to });
  });

  // A scroll does not bubble; caught on its way down instead.
  var pending = null;
  document.addEventListener('scroll', function (event) {
    var track = event.target;
    if (!track || !track.classList || !track.classList.contains('gallery-track')) return;
    if (pending) return;
    pending = window.requestAnimationFrame(function () {
      pending = null;
      sync(track);
    });
  }, true);

  if (window.addEventListener) window.addEventListener('resize', syncAll);

  // Buttons arrive with the Ajax upgrade (scripted_slot), after the page.
  if (typeof MutationObserver !== 'undefined') {
    new MutationObserver(function (records) {
      for (var i = 0; i < records.length; i++) {
        if (records[i].addedNodes.length) {
          syncAll();
          return;
        }
      }
    }).observe(document.documentElement, { childList: true, subtree: true });
  }
  document.addEventListener('DOMContentLoaded', syncAll);
})();
