// Dragging a team document by its grip on /admin/documents, within its heading
// or to another (docs/superpowers/specs/2026-12-13-toasts-drag-batch-design.md,
// §4).
//
// The gesture is drag_gesture.js's (window.ntrDragGesture, required first), in
// its several-lists form: every heading (#documents-admin-list >
// [data-documents-heading]) is a list, its items the document rows
// (tr[data-document-id]), and a heading with no document takes a drop on its
// "No documents under this heading yet." line ([data-documents-zone]), which
// shows as a drop zone while a drag is under way (html.documents-drag-active).
// A folded heading ([data-documents-fold]'s <details> closed) is no list: a
// drag passes over it and the keyboard skips it.
// The rows are one column, so the geometry is section_drag.js's: each box with
// its axes swapped, "before or after" the top or bottom half of a row, and the
// orange bar (body > .documents-drop-bar) lying across the list.
//
// A mouse or pen press on a grip ([data-documents-grip]) moved more than 6 px,
// or a touch held 450 ms, lifts its row; so does Space or Enter on the grip,
// after which Up and Down move the bar, Enter drops and Escape puts it back
// (drag_gesture.js's keyboard, said in its polite live region). Letting go
// calls window.ntrDocumentsDrop(docId, headingId, index, build): the document,
// the heading it lands under, the 0-based place it takes there (counted with
// it taken out of its own heading) and the lists it touches as drawn: its own
// heading's data-documents-build, then "|" and the target heading's when that
// is another (buildFor). The server refuses a drop when either of those lists
// changed since (any other heading may have), moves the document, redraws,
// focuses its grip and says where it went. Nothing happens until window.ntrDocumentsDrop exists:
// documents_drop_bridge defines it once the session runs scripts
// (src/admin/documents_admin.cpp), never through a Wt JSlot.
(function () {
  if (window.ntrDocumentsDrag) return;
  var gesture = window.ntrDragGesture;

  // ── The pure half (tests/js/test_drag_gesture.mjs) ─────────────────────

  // A box with its axes swapped: a column read as a row.
  function flip(r) {
    return { left: r.top, top: r.left, right: r.bottom, bottom: r.right };
  }

  // The insertion slot under (x, y) among the rows' boxes, in order, or null.
  function slotAt(rects, x, y) {
    return gesture.slotAt(rects.map(flip), y, x);
  }

  // Where the bar for `slot` lies: {left, top, width}, across the gap above
  // row `slot` (below the last for slot n); for a list with no row, across
  // the middle of its zone's box `zone`; null otherwise.
  function barAt(rects, slot, y, zone) {
    if (!rects.length) {
      return zone ? { left: zone.left, top: (zone.top + zone.bottom) / 2, width: zone.right - zone.left } : null;
    }
    var at = gesture.barBetween(rects.map(flip), slot);
    return at ? { left: at.top, top: at.x, width: at.height } : null;
  }

  // What a drop sends as its build: the source heading's stamp, then "|" and
  // the target's when the target is another heading.
  function buildFor(source, target, same) {
    return same ? source : source + '|' + target;
  }

  // Whether a heading takes a drop: not while its fold is closed, when it
  // shows only its bar (a document goes into it once it is opened, or by
  // Move up / Move down, which open the heading it lands in).
  function takesDrop(heading) {
    var details = heading.querySelector(':scope > [data-documents-fold] > details');
    return !details || details.open;
  }

  window.ntrDocumentsDrag = { slotAt: slotAt, barAt: barAt, buildFor: buildFor, takesDrop: takesDrop };

  // ── The configuration ──────────────────────────────────────────────────

  var GRIP = '#documents-admin-list [data-documents-grip]';
  var HEADING = '[data-documents-heading]';

  function rowsOf(list) {
    return Array.prototype.slice.call(list.querySelectorAll('tr[data-document-id]'));
  }

  gesture.register({
    name: 'documents',
    keyboard: true,
    ready: function () {
      return typeof window.ntrDocumentsDrop === 'function';
    },
    find: function (target) {
      var grip = target.closest(GRIP);
      var row = grip && grip.closest('tr[data-document-id]');
      var list = row && row.closest(HEADING);
      var all = list && list.parentElement;
      if (!all) return null;
      var lists = Array.prototype.slice.call(all.children).filter(function (el) {
        return el.hasAttribute('data-documents-heading') && takesDrop(el);
      });
      return { origin: row, list: list, lists: lists };
    },
    items: rowsOf,
    itemOf: function (row) {
      return row;
    },
    // The title's words, sized as the row.
    copy: function (row) {
      var title = row.querySelector('.documents-admin-title');
      var node = document.createElement('div');
      node.textContent = title ? title.textContent : '';
      return { node: node, box: row };
    },
    copyHeight: true,
    slotAt: slotAt,
    barAt: barAt,
    zone: function (list) {
      return list.querySelector('[data-documents-zone]');
    },
    menuSelector: GRIP,
    label: function (row) {
      var title = row.querySelector('.documents-admin-title');
      return title ? title.textContent : '';
    },
    listLabel: function (list) {
      var heading = list.querySelector('h2');
      return heading ? heading.textContent : '';
    },
    describe: function (row, list) {
      return {
        docId: row.getAttribute('data-document-id'),
        list: list,
        source: list.getAttribute('data-documents-build') || '',
      };
    },
    drop: function (described, from, to, list) {
      var build = buildFor(
        described.source,
        list.getAttribute('data-documents-build') || '',
        list === described.list
      );
      window.ntrDocumentsDrop(described.docId, list.getAttribute('data-documents-heading'), to, build);
    },
  });
})();
