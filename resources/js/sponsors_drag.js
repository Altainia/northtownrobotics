// Dragging a sponsor by its grip on /admin/sponsors, which sets the order of
// the sponsors within their tier on the public Sponsors page
// (docs/superpowers/specs/2026-12-15-sponsors-drag-document-headings-design.md,
// Part 1).
//
// The gesture is drag_gesture.js's (window.ntrDragGesture, required first),
// one list per tier: each table's container ([data-sponsors-list],
// #sponsors-tier-<…>), its items the sponsor rows (tr[data-sponsor-id]), a
// sponsor on the site included when the reader may not move it (a drafter's
// live rows have no grip, but a sponsor may land beside them). A sponsor stays
// in its own tier: the tier is part of its draft, so letting go over another
// tier's table puts everything back. The rows are one column, so the geometry
// is documents_drag.js's (window.ntrDocumentsDrag, required before this): each
// box with its axes swapped, "before or after" the top or bottom half of a row,
// and the orange bar (body > .sponsors-drop-bar) lying across the table.
//
// A mouse or pen press on a grip ([data-sponsors-grip]) moved more than 6 px,
// or a touch held 450 ms, lifts its row; so does Space or Enter on the grip,
// after which Up and Down move the bar, Enter drops and Escape puts it back
// (drag_gesture.js's keyboard, said in its polite live region). Letting go
// calls window.ntrSponsorsDrop(tier, sponsorId, index, build): the tier's
// table (data-sponsors-tier), the sponsor, the 0-based place it takes (counted
// with it taken out) and the tier as drawn (data-sponsors-build). The server
// refuses a drop whose place no longer exists (the sponsors either side of it
// gone or reordered, or the sponsor in another tier now), moves the sponsor,
// redraws, focuses its grip and says where it went. Nothing happens until
// window.ntrSponsorsDrop exists: sponsors_drop_bridge defines it once the
// session runs scripts (src/admin/sponsor_editor.cpp), never through a Wt JSlot.
(function () {
  if (window.ntrSponsorsDrag) return;
  var gesture = window.ntrDragGesture;
  var geometry = window.ntrDocumentsDrag;
  if (!gesture || !geometry) return;
  window.ntrSponsorsDrag = true;

  var GRIP = '[data-sponsors-list] [data-sponsors-grip]';

  function nameOf(row) {
    var link = row.querySelector('.sponsor-row-name a');
    return link ? link.textContent : '';
  }

  gesture.register({
    name: 'sponsors',
    keyboard: true,
    ready: function () {
      return typeof window.ntrSponsorsDrop === 'function';
    },
    find: function (target) {
      var grip = target.closest(GRIP);
      var row = grip && grip.closest('tr[data-sponsor-id]');
      var list = row && row.closest('[data-sponsors-list]');
      if (!list) return null;
      return { origin: row, list: list };
    },
    items: function (list) {
      return Array.prototype.slice.call(list.querySelectorAll('tr[data-sponsor-id]'));
    },
    itemOf: function (row) {
      return row;
    },
    // The name's words, sized as the row.
    copy: function (row) {
      var node = document.createElement('div');
      node.textContent = nameOf(row);
      return { node: node, box: row };
    },
    copyHeight: true,
    slotAt: geometry.slotAt,
    barAt: geometry.barAt,
    menuSelector: GRIP,
    label: nameOf,
    listLabel: function (list) {
      return list.getAttribute('data-sponsors-tier') || '';
    },
    describe: function (row, list) {
      return {
        tier: list.getAttribute('data-sponsors-tier') || '',
        sponsorId: row.getAttribute('data-sponsor-id'),
        build: list.getAttribute('data-sponsors-build') || '',
      };
    },
    drop: function (described, from, to) {
      window.ntrSponsorsDrop(described.tier, described.sponsorId, to, described.build);
    },
  });
})();
