// Wt's history push leaves '?', '#' and '\' of an internal path unencoded.
//
// When the application sets an internal path, Wt.js pushes it as the page's
// address after its gentleURIEncode, which encodes only '%', '+', ' ' and '&'
// (Wt 4.15, src/web/skeleton/Wt.js). An internal path holding a '?' then
// becomes a query string in the address bar, a '#' a fragment, and a '\' a
// '/' (a browser reads it as one in an http URL). The page itself is right —
// the server holds the whole path — but a reload, a bookmark or a copied link
// carries only what comes before the character: /admin/accounts' search for
// "O?Brien" reloaded as a search for "O". The server's own links
// (bookmarkUrl, ui::page_link) are encoded already; only this push is not.
//
// So the push is caught on its way to the browser: Wt passes the raw internal
// path as the history state ({state: path}), and where that path holds one of
// the three, the gently encoded copy of it inside the address is swapped for
// one with every segment fully encoded. The server decodes either spelling to
// the same internal path. Every other push is left exactly as Wt made it.
(function () {
  if (window.ntrHistoryPath) return;
  window.ntrHistoryPath = true;

  // Wt.js's gentleURIEncode, character for character, to find its output.
  function gentle(path) {
    return path.replace(/%/g, '%25').replace(/\+/g, '%2b').replace(/ /g, '%20').replace(/&/g, '%26');
  }

  function encoded(path) {
    return path.split('/').map(encodeURIComponent).join('/');
  }

  function address(state, url) {
    if (!state || typeof state.state !== 'string' || typeof url !== 'string') return url;
    var path = state.state;
    if (!/[?#\\]/.test(path)) return url;
    var written = gentle(path);
    var at = url.indexOf(written);
    if (at < 0) return url;
    return url.slice(0, at) + encoded(path) + url.slice(at + written.length);
  }

  var push = window.history.pushState;
  window.history.pushState = function (state, title, url) {
    return push.call(window.history, state, title, address(state, url));
  };
})();
