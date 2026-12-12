// Dragging an album photo to a new place in its album
// (docs/superpowers/specs/2026-12-11-media-library-album-editor-design.md).
//
// The gesture is drag_gesture.js's (window.ntrDragGesture, required first):
// a mouse or pen press moved more than 6 px, or a touch held 450 ms, lifts a
// tile. The lifted tile is outlined where it was (.is-drag-origin), a copy
// follows the pointer (body > .album-drag-copy), and an orange bar
// (body > .album-drop-bar) stands between the tiles where the photo will
// land. Letting go there calls window.ntrAlbumDrop(editorId, key, newIndex),
// newIndex being the 0-based place the photo takes in the final list, counted
// over every tile (a drafter's withheld ones included) with the lifted one
// taken out; the server stores the move, redraws the grid, focuses the moved
// tile in place and says where it went. Anything else puts everything back
// and sends nothing (drag_gesture.js says when).
//
// Only a grid marked data-drag="on" (the viewer may change the album) is
// touched, only a tile carrying data-album-key can be lifted (a withheld
// photo has none), and nothing happens until window.ntrAlbumDrop exists:
// album_drop_bridge defines it once the session runs scripts
// (src/admin/album_draft_editor.cpp), never through a Wt JSlot. No phone drop
// bar: a photo moves within one grid, which a finger can reach, and the
// popup's buttons are the other way.
(function () {
  if (window.ntrAlbumDrag) return;
  var gesture = window.ntrDragGesture;

  // ── The pure half (tests/js/test_album_drag.mjs) ───────────────────────

  // Whether a drop at `slot` moves the tile lifted from `from`: its own
  // place, either side of it, is no move.
  function changes(from, slot) {
    return slot !== from && slot !== from + 1;
  }

  // The 0-based index the lifted tile takes with the drop at (x, y), or
  // null when nothing is under it.
  function dropIndex(rects, x, y, from) {
    var slot = gesture.slotAt(rects, x, y);
    if (slot === null) return null;
    return slot > from ? slot - 1 : slot;
  }

  // The geometry the people and the sections read too: slotAt and
  // barBetween are drag_gesture.js's.
  window.ntrAlbumDrag = {
    slotAt: gesture.slotAt,
    changes: changes,
    dropIndex: dropIndex,
    barBetween: gesture.barBetween,
  };

  // ── The configuration ──────────────────────────────────────────────────

  var TILE = 'ul.album-grid > li > [data-album-key]';

  function gridOf(tile) {
    var grid = tile.closest('[data-album-editor]');
    return grid && grid.getAttribute('data-drag') === 'on' ? grid : null;
  }

  gesture.register({
    name: 'album',
    ready: function () {
      return typeof window.ntrAlbumDrop === 'function';
    },
    find: function (target) {
      var tile = target.closest(TILE);
      var grid = tile && gridOf(tile);
      return grid ? { origin: tile, list: grid } : null;
    },
    // The grid's list items, in order: every tile, withheld ones included.
    items: function (grid) {
      return Array.prototype.slice.call(grid.querySelectorAll('ul.album-grid > li'));
    },
    itemOf: function (tile) {
      return tile.closest('li');
    },
    copy: function (tile) {
      return { node: gesture.stripCopy(tile), box: tile };
    },
    copyHeight: false,
    slotAt: gesture.slotAt,
    barAt: function (rects, slot, y) {
      var at = gesture.barBetween(rects, slot, y);
      return at ? { left: at.x, top: at.top, height: at.height } : null;
    },
    menuSelector: 'ul.album-grid > li',
    describe: function (tile, grid) {
      return { editor: grid.getAttribute('data-album-editor'), key: tile.getAttribute('data-album-key') };
    },
    drop: function (described, from, to) {
      window.ntrAlbumDrop(described.editor, described.key, to);
    },
  });
})();
