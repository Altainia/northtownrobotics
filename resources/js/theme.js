// The footer's Dark · Auto · Light switch, with JavaScript.
//
// Each choice is a real link to /theme/<choice>?return=<path>, which without
// JavaScript sets the cookie server-side and 303s back (theme_resource.cpp).
// With it, this script takes the click first -- in the CAPTURE phase on the
// document, so it runs before anything else sees the event, Wt included --
// and does the same three things in place, with no navigation and no server
// round trip:
//   1. <html data-theme> set to dark or light, or removed for Auto;
//   2. the northtown_theme cookie written (or expired for Auto) with the same
//      attributes the server uses, so the next session starts in this theme;
//   3. aria-current moved to the chosen link.
//
// The server never hears about a scripted switch, so its session-start choice
// goes stale after one. That is why site_shell only ever re-points the links'
// hrefs on navigation and never re-sets aria-current, and why this script owns
// the marker: on load it syncs it from <html data-theme>, which is the truth.
(function () {
  var COOKIE = 'northtown_theme';
  var MAX_AGE = 31536000; // one year, as theme_resource.cpp sets it

  function chosen() {
    var value = document.documentElement.getAttribute('data-theme');
    return value === 'dark' || value === 'light' ? value : 'auto';
  }

  // "false", not removal: see site_shell::set_active.
  function mark(choice) {
    var links = document.querySelectorAll('[data-theme-choice]');
    for (var i = 0; i < links.length; i++) {
      var current = links[i].getAttribute('data-theme-choice') === choice;
      links[i].setAttribute('aria-current', current ? 'true' : 'false');
    }
  }

  function remember(choice) {
    var attributes = '; Path=/; SameSite=Lax';
    if (location.protocol === 'https:') attributes += '; Secure';
    if (choice === 'auto') {
      document.cookie = COOKIE + '=' + attributes + '; Max-Age=0';
    } else {
      document.cookie = COOKIE + '=' + choice + attributes + '; Max-Age=' + MAX_AGE;
    }
  }

  function apply(choice) {
    if (choice === 'auto') {
      document.documentElement.removeAttribute('data-theme');
    } else {
      document.documentElement.setAttribute('data-theme', choice);
    }
    remember(choice);
    mark(choice);
  }

  document.addEventListener(
    'click',
    function (event) {
      // A modified or non-primary click (open in a new tab, say) is left to
      // the browser: that tab follows the link and the server sets the cookie.
      if (event.button !== 0 || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
      var link = event.target.closest ? event.target.closest('[data-theme-choice]') : null;
      if (!link) return;
      var choice = link.getAttribute('data-theme-choice');
      if (choice !== 'dark' && choice !== 'auto' && choice !== 'light') return;
      event.preventDefault();
      event.stopPropagation();
      apply(choice);
    },
    true
  );

  function sync() {
    mark(chosen());
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', sync);
  } else {
    sync();
  }

  // Wt's progressive-bootstrap upgrade re-renders the footer from the server's
  // session-start marker, which a switch made before the upgrade has made
  // stale. Re-mark whenever a theme link is added to the document.
  function addsThemeLink(nodes) {
    for (var i = 0; i < nodes.length; i++) {
      var node = nodes[i];
      if (node.nodeType !== 1) continue;
      if (node.hasAttribute('data-theme-choice') || node.querySelector('[data-theme-choice]')) return true;
    }
    return false;
  }

  if (window.MutationObserver) {
    new MutationObserver(function (records) {
      for (var i = 0; i < records.length; i++) {
        if (addsThemeLink(records[i].addedNodes)) {
          sync();
          return;
        }
      }
    }).observe(document.documentElement, { childList: true, subtree: true });
  }
})();
