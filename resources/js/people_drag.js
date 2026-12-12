// Dragging a person's card to a new place in its grid on /admin/media/people
// (docs/superpowers/specs/2026-12-11-people-cards-used-in-design.md, §2).
//
// The gesture is drag_gesture.js's (window.ntrDragGesture, required first),
// with album_drag.js's grid geometry: a mouse or pen press moved more than
// 6 px, or a touch held 450 ms, lifts a card. The lifted card is outlined
// where it was (.is-drag-origin), a copy follows the pointer
// (body > .people-drag-copy), and an orange bar (body > .people-drop-bar)
// stands between the cards where the person will land. Letting go there calls
// window.ntrPeopleDrop(gridId, from, to, build): the grid's id, the lifted
// card's place in it (its data-person-index) and the 0-based place it takes,
// counted with the lifted card taken out, and the build the grid was drawn in
// (data-people-build); the server checks the grid is still as it drew it,
// stores the move, redraws, focuses the moved card in place and says where it
// went. Anything else puts everything back and sends nothing
// (drag_gesture.js says when).
//
// Only a grid marked data-drag="on" (two or more cards, with scripts) is
// touched, and a drag never leaves its grid: an alumnus cannot change year
// by dragging, because each year is a grid of its own. Nothing happens until
// window.ntrPeopleDrop exists: people_drop_bridge defines it once the
// session runs scripts (src/admin/people_cards.cpp), never through a Wt
// JSlot.
(function () {
  if (window.ntrPeopleDrag) return;
  var gesture = window.ntrDragGesture;

  // ── The pure half (tests/js/test_people_drag.mjs) ──────────────────────

  // The 0-based place the card lifted from `from` takes with a drop at the
  // insertion slot `slot`, or null: drag_gesture.js's finalIndex.
  window.ntrPeopleDrag = { finalIndex: gesture.finalIndex };

  // ── The configuration ──────────────────────────────────────────────────

  var CARD = 'ul.people-grid > li > [data-person-index]';

  function gridOf(card) {
    var grid = card.closest('ul.people-grid[data-people-grid]');
    return grid && grid.getAttribute('data-drag') === 'on' ? grid : null;
  }

  gesture.register({
    name: 'people',
    ready: function () {
      return typeof window.ntrPeopleDrop === 'function';
    },
    find: function (target) {
      var card = target.closest(CARD);
      var grid = card && gridOf(card);
      return grid ? { origin: card, list: grid } : null;
    },
    // The grid's list items, in order.
    items: function (grid) {
      return Array.prototype.slice.call(grid.children).filter(function (li) {
        return li.tagName === 'LI';
      });
    },
    itemOf: function (card) {
      return card.closest('li');
    },
    copy: function (card) {
      return { node: gesture.stripCopy(card), box: card };
    },
    copyHeight: true,
    slotAt: gesture.slotAt,
    barAt: function (rects, slot, y) {
      var at = gesture.barBetween(rects, slot, y);
      return at ? { left: at.x, top: at.top, height: at.height } : null;
    },
    menuSelector: 'ul.people-grid > li',
    describe: function (card, grid) {
      return {
        gridId: grid.getAttribute('data-people-grid'),
        build: Number(grid.getAttribute('data-people-build')) || 0,
      };
    },
    drop: function (described, from, to) {
      window.ntrPeopleDrop(described.gridId, from, to, described.build);
    },
  });
})();
