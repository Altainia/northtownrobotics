// Progressive enhancement for the mobile navigation.
//
// The nav ships visible and the toggle ships hidden, so the menu works with
// JavaScript disabled. This script reveals the toggle and marks the nav
// collapsible, which is what activates the CSS that hides it on small screens.
(function () {
  // Marks the document as one that runs scripts, synchronously from <head>, so
  // it is in place before first paint. Wt's first response is plain HTML even
  // for a scripted visitor (progressive bootstrap) and carries no marker of its
  // own, so text that is true only WITHOUT JavaScript (the media screen's
  // #upload-nojs) is hidden by `html[data-scripted]` in _forms.scss rather than
  // flashing a false claim until Wt's upgrade lands. Other no-JS-only text can
  // use the same hook. Trade-off, accepted as rare: a scripted browser whose Wt
  // Ajax upgrade then fails sees neither the instructions nor the form.
  document.documentElement.setAttribute('data-scripted', 'true');

  function init() {
    var toggle = document.getElementById('nav-toggle');
    var nav = document.getElementById('site-nav');
    if (!toggle || !nav) return;

    nav.setAttribute('data-collapsible', 'true');
    toggle.removeAttribute('hidden');

    toggle.addEventListener('click', function () {
      var open = toggle.getAttribute('aria-expanded') === 'true';
      toggle.setAttribute('aria-expanded', open ? 'false' : 'true');
      nav.setAttribute('data-open', open ? 'false' : 'true');
    });

    // A press anywhere outside the toggle and the open menu closes it. The
    // state is this script's alone (the server never sees it), so the close
    // is here rather than through ui::outside_press. On `click`, not
    // `pointerdown`: the open menu is in the page's flow, and folding it at
    // the press moved the page under the pointer, so the press never reached
    // what it was aimed at (and a touch scroll folded it mid-gesture). Capture
    // phase, and nothing is prevented: the click still lands where it was
    // aimed; focus stays where the press put it.
    document.addEventListener('click', function (event) {
      if (nav.getAttribute('data-open') !== 'true') return;
      // A press, not a key: Enter or Space on a control elsewhere also fires
      // a click (with detail 0), and the keyboard closes the menu with Escape.
      if (event.detail === 0) return;
      var target = event.target;
      if (toggle.contains(target) || nav.contains(target)) return;
      toggle.setAttribute('aria-expanded', 'false');
      nav.setAttribute('data-open', 'false');
    }, true);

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
    //
    // Only an Escape nothing else took (a popup's, an open list's or menu's,
    // a tooltip's: each prevents its own), and only one pressed in the header
    // or with nothing focused. Otherwise a popup's Escape, after returning
    // focus to its opener, had focus moved again to the toggle at the top.
    var header = toggle.closest('header');
    document.addEventListener('keydown', function (event) {
      if (event.key !== 'Escape') return;
      if (event.defaultPrevented) return;
      if (nav.getAttribute('data-open') !== 'true') return;
      var target = event.target;
      if (target !== document.body && target !== document.documentElement && !(header && header.contains(target))) {
        return;
      }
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
