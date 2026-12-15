// Dragging a heading by its grip on /admin/documents, taking its documents
// with it (docs/superpowers/specs/2026-12-15-sponsors-drag-document-headings-
// design.md, Part 2).
//
// The gesture is drag_gesture.js's (window.ntrDragGesture, required first) for
// one list: #documents-admin-list ([data-headings-list]), its items every
// heading's section ([data-documents-heading]), folded or open. The sections
// are one column, so the geometry is documents_drag.js's
// (window.ntrDocumentsDrag, required before this): each box with its axes
// swapped, "before or after" the top or bottom half of a heading, and the
// orange bar (body > .documents-headings-drop-bar) lying across the list.
//
// A mouse or pen press on a heading's grip ([data-headings-grip], in its bar
// beside the fold's summary) moved more than 6 px, or a touch held 450 ms,
// lifts its heading; so does Space or Enter on the grip, after which Up and
// Down move the bar, Enter drops and Escape puts it back (drag_gesture.js's
// keyboard, said in its polite live region). Only a heading marked
// data-drag="on" (two or more headings, with scripts) is lifted. Letting go
// calls window.ntrHeadingsDrop(headingId, index, build): the heading, the
// 0-based place it takes (counted with it taken out) and the headings as drawn
// (data-headings-build). The server refuses a drop whose place no longer
// exists (the headings either side of it gone or reordered), moves the heading,
// redraws (a folded heading stays folded), focuses its grip and says where it
// went. Nothing happens until window.ntrHeadingsDrop exists:
// documents_drop_bridge defines it once the session runs scripts
// (src/admin/documents_admin.cpp), never through a Wt JSlot.
(function () {
  if (window.ntrHeadingsDrag) return;
  var gesture = window.ntrDragGesture;
  var geometry = window.ntrDocumentsDrag;
  if (!gesture || !geometry) return;
  window.ntrHeadingsDrag = true;

  var GRIP = '[data-headings-list] [data-headings-grip]';

  function nameOf(section) {
    var heading = section.querySelector('h2');
    return heading ? heading.textContent : '';
  }

  function headingsOf(list) {
    return Array.prototype.slice.call(list.children).filter(function (el) {
      return el.hasAttribute('data-documents-heading');
    });
  }

  gesture.register({
    name: 'documents-headings',
    keyboard: true,
    ready: function () {
      return typeof window.ntrHeadingsDrop === 'function';
    },
    find: function (target) {
      var grip = target.closest(GRIP);
      var section = grip && grip.closest('[data-documents-heading]');
      var list = section && section.parentElement;
      if (!list || !list.hasAttribute('data-headings-list') || section.getAttribute('data-drag') !== 'on') {
        return null;
      }
      return { origin: section, list: list };
    },
    items: headingsOf,
    itemOf: function (section) {
      return section;
    },
    // The heading's words, sized as its summary (the bar).
    copy: function (section) {
      var node = document.createElement('div');
      node.textContent = nameOf(section);
      return { node: node, box: section.querySelector('summary') || section };
    },
    copyHeight: true,
    slotAt: geometry.slotAt,
    barAt: geometry.barAt,
    menuSelector: GRIP,
    label: nameOf,
    listLabel: function () {
      return 'the headings';
    },
    describe: function (section, list) {
      return {
        headingId: section.getAttribute('data-documents-heading'),
        build: list.getAttribute('data-headings-build') || '',
      };
    },
    drop: function (described, from, to) {
      window.ntrHeadingsDrop(described.headingId, to, described.build);
    },
  });
})();
