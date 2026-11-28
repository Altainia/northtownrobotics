// A page link that, on a plain click, changes only what is below it — a role
// chip, an attendance tab, "Show this school year", a sort header — moves this
// session to its path in place, so the page keeps its scroll position.
//
// Every such link is an ordinary page link (ui::page_link): its href works in
// a new tab, without JavaScript and bookmarked, and carries no ?wtd=. Marked
// with data-in-session (ui::in_session in src/widgets/page_link.hpp), a plain
// unmodified primary click is answered here instead: the default is prevented
// and the path is sent to the application, which validates it and calls
// setInternalPath(path, true) — a navigation that does not scroll, where a
// Wt internal-path link scrolls to the top (Wt.scrollHistory) and a page link
// reloads the document. A click with Ctrl, Cmd, Shift or Alt, or any button
// but the first, falls through to the href, so opening a new tab still works.
//
// After the update the server focuses the pressed control again (by its id),
// or data-in-session-focus's element when the update removed the control.
//
// A link marked data-in-place (ui::in_place) is answered by a handler of its
// own on the server; only its plain click's page load is stopped here.
//
// One document listener, delegated, never a Wt JSlot (CLAUDE.md's JSlot
// hazard). window.ntrInSession is defined by the application itself
// (northtown_app.cpp), because only the server can write a JSignal's call.
(function () {
  document.addEventListener('click', function (event) {
    if (event.defaultPrevented || event.button !== 0) return;
    if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
    var target = event.target && event.target.closest ? event.target : null;
    if (!target) return;
    // Answered by a server handler on the link itself (a sort header): only
    // the page load is stopped here.
    if (target.closest('a[data-in-place]')) {
      event.preventDefault();
      return;
    }
    var link = target.closest('a[data-in-session]');
    if (!link || typeof window.ntrInSession !== 'function') return;
    event.preventDefault();
    window.ntrInSession(
      link.getAttribute('data-in-session'),
      link.id || '',
      link.getAttribute('data-in-session-focus') || ''
    );
  });
})();
