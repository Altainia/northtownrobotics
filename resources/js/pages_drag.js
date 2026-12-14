// Dragging a page by its grip on /admin/pages, which sets the order of the
// main navigation (docs/superpowers/specs/2026-12-13-toasts-drag-batch-design.md,
// §6).
//
// The gesture is drag_gesture.js's (window.ntrDragGesture, required first) for
// one list: #pages-admin-list ([data-pages-list]), its items every page's row
// (tr[data-page-id]), a page on the site included when the reader may not move
// it (a drafter's live rows have no grip, but a page may land beside them).
// The rows are one column, so the geometry is documents_drag.js's
// (window.ntrDocumentsDrag, required before this): each box with its axes
// swapped, "before or after" the top or bottom half of a row, and the orange
// bar (body > .pages-drop-bar) lying across the list.
//
// A mouse or pen press on a grip ([data-pages-grip]) moved more than 6 px, or
// a touch held 450 ms, lifts its row; so does Space or Enter on the grip, after
// which Up and Down move the bar, Enter drops and Escape puts it back
// (drag_gesture.js's keyboard, said in its polite live region). Letting go
// calls window.ntrPagesDrop(pageId, index, build): the page, the 0-based place
// it takes (counted with it taken out) and the list as drawn
// (data-pages-build). The server refuses a drop whose place no longer exists
// (the pages either side of it gone or reordered), moves the page, redraws,
// focuses its grip and says where it went. Nothing happens until
// window.ntrPagesDrop exists: pages_drop_bridge defines it once the session
// runs scripts (src/admin/page_editor.cpp), never through a Wt JSlot.
(function () {
  if (window.ntrPagesDrag) return;
  var gesture = window.ntrDragGesture;
  var geometry = window.ntrDocumentsDrag;
  if (!gesture || !geometry) return;
  window.ntrPagesDrag = true;

  var GRIP = '#pages-admin-list [data-pages-grip]';

  function titleOf(row) {
    var title = row.querySelector('.page-row-title');
    return title ? title.textContent : '';
  }

  gesture.register({
    name: 'pages',
    keyboard: true,
    ready: function () {
      return typeof window.ntrPagesDrop === 'function';
    },
    find: function (target) {
      var grip = target.closest(GRIP);
      var row = grip && grip.closest('tr[data-page-id]');
      var list = row && row.closest('[data-pages-list]');
      if (!list) return null;
      return { origin: row, list: list };
    },
    items: function (list) {
      return Array.prototype.slice.call(list.querySelectorAll('tr[data-page-id]'));
    },
    itemOf: function (row) {
      return row;
    },
    // The title's words, sized as the row.
    copy: function (row) {
      var node = document.createElement('div');
      node.textContent = titleOf(row);
      return { node: node, box: row };
    },
    copyHeight: true,
    slotAt: geometry.slotAt,
    barAt: geometry.barAt,
    menuSelector: GRIP,
    label: titleOf,
    listLabel: function () {
      return 'the menu order';
    },
    describe: function (row, list) {
      return {
        pageId: row.getAttribute('data-page-id'),
        build: list.getAttribute('data-pages-build') || '',
      };
    },
    drop: function (described, from, to) {
      window.ntrPagesDrop(described.pageId, to, described.build);
    },
  });
})();
