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
// A strip's track is a named, focusable region (ui::add_scroll_region) so a
// keyboard can scroll it. While it has nothing to scroll (Automatic with 4 to
// 6 photos is a grid on a wide screen, inside the same track) this takes its
// tab stop, role and name away, and puts them back once it overflows,
// watching each track's size (ResizeObserver). Without scripts the server's
// markup stands: a region and a tab stop either way.
//
// The pure part, window.ntrGalleryStrip, is tested by
// tests/js/test_gallery_strip.mjs (ctest js_gallery_strip).
(function () {
  if (window.ntrGalleryStrip) return;

  // A pixel of slack: snapping and zoom leave the scroll a fraction off a
  // photo's start.
  var SLACK = 1;
  // A photo's position is read from layout boxes, which are whole pixels
  // (offsetLeft, offsetWidth, clientWidth), so it may be a pixel and a half
  // off where the track really rests on it.
  var ROUNDED = 2;

  // Where the track scrolls to from `at`, given where each photo starts
  // (`starts`, in the track's scroll coordinates), moving `step` (1 or -1),
  // never past `max`. Stays at `at` with nothing to move to.
  function target(starts, at, step, max) {
    var i;
    if (step > 0) {
      for (i = 0; i < starts.length; i++) {
        if (starts[i] > at + ROUNDED) return Math.min(starts[i], max);
      }
      return at;
    }
    for (i = starts.length - 1; i >= 0; i--) {
      if (starts[i] < at - ROUNDED) return Math.max(starts[i], 0);
    }
    return at;
  }

  // Whether the track is at its start or end: its scroll's own end, or, for
  // a centred strip, the first or last photo's snap position (`first`,
  // `last`). The track's end padding is in one engine's scrollable area and
  // not in another's, so the scroll's end alone can lie a few pixels past
  // the last photo, where Next would stay live and move nothing.
  function atStart(at, first) {
    return at <= SLACK || (first !== undefined && at <= first + ROUNDED);
  }

  function atEnd(at, max, last) {
    return at >= max - SLACK || (last !== undefined && at >= Math.min(max, last) - ROUNDED);
  }

  // Whether a track has anything to scroll: content wider than its box by
  // more than the slack.
  function overflows(scrollWidth, clientWidth) {
    return scrollWidth > clientWidth + SLACK;
  }

  // Which photo is the current one: the index of the centre nearest `middle`
  // (all in the same coordinates). A tie goes to the lower index; -1 with no
  // photos.
  function currentIndex(centres, middle) {
    var best = -1;
    var gap = Infinity;
    for (var i = 0; i < centres.length; i++) {
      var d = Math.abs(centres[i] - middle);
      if (d < gap) {
        gap = d;
        best = i;
      }
    }
    return best;
  }

  window.ntrGalleryStrip = {
    target: target,
    atStart: atStart,
    atEnd: atEnd,
    overflows: overflows,
    currentIndex: currentIndex
  };

  if (typeof document === 'undefined' || !document.querySelectorAll) return;

  function trackOf(button) {
    var id = button.getAttribute('aria-controls');
    return id ? document.getElementById(id) : null;
  }

  // The scroll position that puts each photo in the middle of the track: its
  // centre (in the track's scroll coordinates: the track is the photos'
  // offsetParent, .scroll-region being position: relative) less half the
  // track. From layout boxes, never drawn rects. (The room before the first
  // photo and after the last, set while it is centred, lets those two get
  // there.)
  function snapsOf(track) {
    var items = track.querySelectorAll('.gallery-items > li');
    var half = track.clientWidth / 2;
    var snaps = [];
    for (var i = 0; i < items.length; i++) {
      snaps.push(items[i].offsetLeft + items[i].offsetWidth / 2 - half);
    }
    return snaps;
  }
  window.ntrGalleryStrip.snapsOf = snapsOf;

  // Whether the photos themselves are wider than the track: measured from
  // their layout boxes (offsetLeft / offsetWidth), which ignore the
  // neighbours' scale(0.9) (a drawn rect would shrink the span once centring
  // is on and flip it off again), and not from scrollWidth, which the
  // centring room before the first photo and after the last would always push
  // past the track.
  function scrolls(track) {
    var items = track.querySelectorAll('.gallery-items > li');
    if (!items.length) return false;
    var left = Infinity;
    var right = -Infinity;
    for (var i = 0; i < items.length; i++) {
      left = Math.min(left, items[i].offsetLeft);
      right = Math.max(right, items[i].offsetLeft + items[i].offsetWidth);
    }
    var style = window.getComputedStyle ? window.getComputedStyle(track) : null;
    var pad = style ? (parseFloat(style.paddingLeft) || 0) + (parseFloat(style.paddingRight) || 0) : 0;
    return overflows(right - left, track.clientWidth - pad);
  }
  window.ntrGalleryStrip.scrolls = scrolls;

  // Marks the photo nearest the middle as the current one (only while the
  // track scrolls: a grid, or a strip that fits, has no current photo).
  function markCurrent(track) {
    var items = track.querySelectorAll('.gallery-items > li');
    var on = scrolls(track);
    // data-fits turns off a Strip's centring, which the stylesheet starts
    // from the server's data-strip so that this first run moves nothing.
    if (on) {
      track.setAttribute('data-centred', '');
      track.removeAttribute('data-fits');
    } else {
      track.removeAttribute('data-centred');
      track.setAttribute('data-fits', '');
    }
    var at = -1;
    if (on) {
      at = currentIndex(snapsOf(track), track.scrollLeft);
    }
    for (var j = 0; j < items.length; j++) {
      if (j === at) {
        items[j].classList.add('is-current');
      } else {
        items[j].classList.remove('is-current');
      }
    }
  }

  window.ntrGalleryStrip.markCurrent = markCurrent;

  function maxOf(track) {
    return Math.max(0, track.scrollWidth - track.clientWidth);
  }

  // Marks the track's two buttons by whether each has anywhere to go.
  function sync(track) {
    if (!track) return;
    markCurrent(track);
    if (!track.id) return;
    // A centred strip ends at its first and last photo's snap positions.
    var snaps = track.hasAttribute('data-centred') ? snapsOf(track) : [];
    var buttons = document.querySelectorAll('[data-gallery-step][aria-controls="' + track.id + '"]');
    for (var i = 0; i < buttons.length; i++) {
      var back = buttons[i].getAttribute('data-gallery-step') === '-1';
      var stuck = back
        ? atStart(track.scrollLeft, snaps.length ? snaps[0] : undefined)
        : atEnd(track.scrollLeft, maxOf(track), snaps.length ? snaps[snaps.length - 1] : undefined);
      if (stuck) {
        buttons[i].setAttribute('aria-disabled', 'true');
      } else {
        buttons[i].removeAttribute('aria-disabled');
      }
    }
  }

  // A track is a region and a tab stop only while it scrolls. Its name is
  // kept aside while it is not (aria-labelledby on an element with no role
  // names nothing, and axe refuses it).
  function fit(track) {
    if (scrolls(track)) {
      var kept = track.getAttribute('data-region-labelledby');
      if (kept !== null) {
        track.setAttribute('aria-labelledby', kept);
        track.removeAttribute('data-region-labelledby');
      }
      track.setAttribute('role', 'region');
      track.setAttribute('tabindex', '0');
      return;
    }
    var name = track.getAttribute('aria-labelledby');
    if (name !== null) {
      track.setAttribute('data-region-labelledby', name);
      track.removeAttribute('aria-labelledby');
    }
    track.removeAttribute('role');
    track.removeAttribute('tabindex');
  }

  var resized = typeof ResizeObserver !== 'undefined'
    ? new ResizeObserver(function (entries) {
      for (var i = 0; i < entries.length; i++) {
        var track = entries[i].target.closest ? entries[i].target.closest('.gallery-track') : null;
        if (track) {
          fit(track);
          sync(track);
        }
      }
    })
    : null;

  function syncAll() {
    var tracks = document.querySelectorAll('.gallery-track');
    for (var i = 0; i < tracks.length; i++) {
      var track = tracks[i];
      if (resized && !track.hasAttribute('data-observed')) {
        track.setAttribute('data-observed', '');
        resized.observe(track);
        var list = track.querySelector('.gallery-items');
        if (list) resized.observe(list);
      }
      if (resized) fit(track);
      sync(track);
    }
  }

  // At most one syncAll a frame, however many updates ask.
  var allPending = false;
  function syncAllSoon() {
    if (allPending) return;
    allPending = true;
    window.requestAnimationFrame(function () {
      allPending = false;
      syncAll();
    });
  }

  document.addEventListener('click', function (event) {
    var button = event.target.closest ? event.target.closest('[data-gallery-step]') : null;
    if (!button) return;
    var track = trackOf(button);
    if (!track) return;
    var step = Number(button.getAttribute('data-gallery-step'));
    var to = target(snapsOf(track), track.scrollLeft, step, maxOf(track));
    // The stylesheet's scroll-behavior decides smooth or not (reduced
    // motion), so scrollTo says nothing about it.
    track.scrollTo({ left: to });
  });

  // A scroll does not bubble; caught on its way down instead. One sync a
  // frame for each strip: a strip scrolled while another waits is synced too.
  document.addEventListener('scroll', function (event) {
    var track = event.target;
    if (!track || !track.classList || !track.classList.contains('gallery-track')) return;
    if (track.ntrSyncPending) return;
    track.ntrSyncPending = true;
    window.requestAnimationFrame(function () {
      track.ntrSyncPending = false;
      sync(track);
    });
  }, true);

  if (window.addEventListener) window.addEventListener('resize', syncAllSoon);

  // Whether a node an update added or removed is, or holds, a strip or its
  // buttons: every other update on the page is none of this script's.
  var WATCHED = '.gallery-track, [data-gallery-step]';
  function touchesStrips(nodes) {
    for (var i = 0; i < nodes.length; i++) {
      var node = nodes[i];
      if (node.nodeType !== 1) continue;
      if ((node.matches && node.matches(WATCHED)) || (node.querySelector && node.querySelector(WATCHED))) return true;
    }
    return false;
  }
  window.ntrGalleryStrip.touchesStrips = touchesStrips;

  // Buttons arrive with the Ajax upgrade (scripted_slot), after the page,
  // and a strip with a page Wt draws later.
  if (typeof MutationObserver !== 'undefined') {
    new MutationObserver(function (records) {
      for (var i = 0; i < records.length; i++) {
        if (touchesStrips(records[i].addedNodes) || touchesStrips(records[i].removedNodes)) {
          syncAllSoon();
          return;
        }
      }
    }).observe(document.documentElement, { childList: true, subtree: true });
  }
  document.addEventListener('DOMContentLoaded', syncAll);
})();
