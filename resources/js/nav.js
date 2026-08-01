// Progressive enhancement for the mobile navigation.
//
// The nav ships visible and the toggle ships hidden, so the menu works with
// JavaScript disabled. This script reveals the toggle and marks the nav
// collapsible, which is what activates the CSS that hides it on small screens.
(function () {
  function init() {
    var toggle = document.querySelector('.nav-toggle');
    var nav = document.getElementById('site-nav');
    if (!toggle || !nav) return;

    nav.setAttribute('data-collapsible', 'true');
    toggle.removeAttribute('hidden');

    toggle.addEventListener('click', function () {
      var open = toggle.getAttribute('aria-expanded') === 'true';
      toggle.setAttribute('aria-expanded', open ? 'false' : 'true');
      nav.setAttribute('data-open', open ? 'false' : 'true');
    });

    // Escape closes the menu and returns focus to the toggle.
    //
    // Listening on `nav` would miss this: right after opening the menu with
    // Enter/Space, focus is still on the toggle button, which is a SIBLING
    // of <nav> in the markup (both are direct children of <header>), not a
    // descendant of it. A keydown fired while the toggle has focus bubbles
    // through <header> and never passes through <nav> at all, so a listener
    // scoped to <nav> never sees it. Listening on `document` instead catches
    // Escape regardless of whether focus is on the toggle or inside the open
    // menu, and the open-state guard keeps it from doing anything when the
    // menu is already closed.
    document.addEventListener('keydown', function (event) {
      if (event.key !== 'Escape') return;
      if (nav.getAttribute('data-open') !== 'true') return;
      toggle.setAttribute('aria-expanded', 'false');
      nav.setAttribute('data-open', 'false');
      toggle.focus();
    });
  }

  // Move focus to <main> when the skip link is used, so screen readers and
  // keyboard users land in the content rather than merely scrolling to it.
  function wireSkipLink() {
    var skip = document.querySelector('.skip-link');
    var main = document.getElementById('main-content');
    if (!skip || !main) return;
    skip.addEventListener('click', function (event) {
      event.preventDefault();
      main.focus();
      main.scrollIntoView();
    });
  }

  function start() {
    init();
    wireSkipLink();
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', start);
  } else {
    start();
  }
})();
