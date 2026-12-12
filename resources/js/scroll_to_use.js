// Landing on the place a "Used in" link names
// (docs/superpowers/specs/2026-12-11-people-cards-used-in-design.md, §1).
//
// The library's image popup links each use to its editor with a fragment
// naming the spot: a page section (#section-12), a robot's hero or gallery, a
// sponsor's logo, a person's card (#staff-card-0). The browser's own fragment
// scroll is no help here: it runs on the first, plain-HTML render, before the
// Ajax upgrade draws the editor again. So this reads the fragment once, at
// load, and for a few seconds looks for the element it names, now and as the
// page changes (a MutationObserver): each element that arrives with that id
// (the upgrade may replace it) is scrolled into view (block start; smooth
// unless the person prefers reduced motion) and outlined with .use-highlight,
// which fades (.use-highlight-fading) and is then removed. A closed <details>
// holding it (a page section, closed in the editor's accordion) is opened
// first. The focus is never
// moved. Once the person scrolls, presses or types, nothing is scrolled
// again; a fragment naming nothing (a section deleted since) does nothing.
//
// Only an id-shaped fragment is read: a letter, then letters, digits, "-" and
// "_". Anything else (a "#/…" path, a selector) is ignored. The pure half,
// window.ntrScrollToUse, is tested by tests/js/test_scroll_to_use.mjs (ctest
// js_scroll_to_use).
(function () {
  if (window.ntrScrollToUse) return;

  // How long the page is watched for the element, and the fade's fallback
  // when no transitionend arrives (its delay plus duration, and a margin).
  var WATCH_MS = 5000;
  var HOLD_MS = 2000;
  var FADE_FALLBACK_MS = 3600;

  function targetId(hash) {
    if (typeof hash !== 'string') return null;
    var match = /^#([A-Za-z][A-Za-z0-9_-]*)$/.exec(hash);
    return match ? match[1] : null;
  }

  // The closed <details> that hide `el`, which are opened before it is
  // scrolled to: a page section's own, when `el` is the section's wrapper
  // (section-<id>, data-section-index, whose one child is its <details>), and
  // every one `el` is inside. Read through tagName, open, children,
  // parentElement and hasAttribute only.
  function closedDetails(el) {
    var out = [];
    var isClosed = function (node) {
      return !!node && node.tagName === 'DETAILS' && !node.open;
    };
    if (!el) return out;
    var section = typeof el.hasAttribute === 'function' && el.hasAttribute('data-section-index');
    if (section && el.children && el.children.length === 1 && isClosed(el.children[0])) out.push(el.children[0]);
    for (var node = el.parentElement; node; node = node.parentElement) {
      if (isClosed(node)) out.push(node);
    }
    return out;
  }

  window.ntrScrollToUse = { targetId: targetId, closedDetails: closedDetails };

  var id = targetId(window.location && window.location.hash);
  if (!id || typeof MutationObserver === 'undefined') return;

  var reduced =
    typeof window.matchMedia === 'function' && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
  var handled = typeof WeakSet === 'function' ? new WeakSet() : null;
  var last = null;
  var settled = false;

  function stopScrolling() {
    settled = true;
  }
  ['wheel', 'touchstart', 'keydown', 'pointerdown'].forEach(function (type) {
    window.addEventListener(type, stopScrolling, { capture: true, passive: true, once: true });
  });

  function seen(el) {
    if (handled) {
      if (handled.has(el)) return true;
      handled.add(el);
      return false;
    }
    if (el === last) return true;
    last = el;
    return false;
  }

  function clear(el) {
    el.classList.remove('use-highlight');
    el.classList.remove('use-highlight-fading');
  }

  function land(el) {
    // Opened first, so the scroll lands on what is shown; each opening fires
    // the <details>' toggle event, which section_drag.js reports, so the
    // server draws the section open from now on.
    closedDetails(el).forEach(function (details) {
      details.open = true;
    });
    el.classList.add('use-highlight');
    if (!settled) {
      el.scrollIntoView({ block: 'start', behavior: reduced ? 'auto' : 'smooth' });
    }
    if (reduced) {
      window.setTimeout(function () {
        clear(el);
      }, HOLD_MS);
      return;
    }
    var done = false;
    function finish() {
      if (done) return;
      done = true;
      clear(el);
    }
    window.requestAnimationFrame(function () {
      window.requestAnimationFrame(function () {
        el.classList.add('use-highlight-fading');
        el.addEventListener('transitionend', function (e) {
          if (e.target === el) finish();
        });
        window.setTimeout(finish, FADE_FALLBACK_MS);
      });
    });
  }

  function look() {
    var el = document.getElementById(id);
    if (el && !seen(el)) land(el);
  }

  var observer = new MutationObserver(look);
  function start() {
    look();
    observer.observe(document.documentElement, { childList: true, subtree: true });
    window.setTimeout(function () {
      observer.disconnect();
    }, WATCH_MS);
  }
  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', start);
  } else {
    start();
  }
})();
