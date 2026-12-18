// A page's sections in the page editor, each a <details> whose summary is its
// bar (docs/superpowers/specs/2026-12-11-help-photo-questions-section-
// accordion-design.md, §3): dragging a bar to reorder, every open and close
// reported to the server, and the bar's words following the Heading field.
//
// Dragging. The gesture is drag_gesture.js's (window.ntrDragGesture, required
// first), with album_drag.js's geometry given each section's box with its axes
// swapped, so that a one-column list reads as one row and "before or after" is
// the top or bottom half of a section. A primary-button press on a section's
// summary (mouse or pen) moved more than 6 px, or a touch held 450 ms, lifts
// it. The lifted section is outlined where it was (.is-drag-origin), a copy of
// its bar follows the pointer (body > .section-drag-copy, aria-hidden and
// inert), and an orange bar (body > .section-drop-bar) lies across the list
// where it will land. Letting go calls window.ntrSectionDrop(from, to, build):
// the lifted section's place in the list (its data-section-index), the 0-based
// place it takes, counted with it taken out, and the build the list was drawn
// in (data-section-build); the server refuses a drop from an older build,
// stores the move in the working copy, redraws, focuses the moved section's
// summary and says where it went. Anything else puts everything back and sends
// nothing. The click that ends a lift is swallowed, so a drag never opens or
// closes the section: after a drop at once, after a cancel with the pointer
// still down at that pointer's release, however late (drag_gesture.js).
//
// Only a section marked data-drag="on" (two or more sections, with scripts,
// and the viewer may draft) is touched, and nothing happens until
// window.ntrSectionDrop exists: section_list_bridge defines it once the
// session runs scripts (src/admin/section_list.cpp), never through a Wt
// JSlot.
//
// Open and closed. Every section's toggle event is reported through
// window.ntrSectionToggle(wrapperId, open), so the server's next rebuild draws
// the same sections open; only a change from what was last reported, or from
// what the server drew (data-section-open), is reported. One listener for the
// document, in the capture phase (toggle does not bubble): here, in a script
// site_shell requires, so a page reload of a live session keeps it. It is the
// site's one toggle listener, for every list whose folds the server keeps
// (FOLDS, below): a heading on /admin/documents ([data-documents-fold],
// drawn as data-documents-fold-open) goes to window.ntrHeadingToggle. A toggle
// made before its function exists is held and sent by window.ntrToggleFlush
// (window.ntrSectionFlush is the same), which each bridge calls once it has
// defined its function.
//
// The bar's words. Typing in a section's Heading field (#<wrapper id>-heading)
// puts its trimmed value in the summary, else the wrapper's
// data-section-untitled ("Text (no heading)"). Changing the Type select
// (#<wrapper id>-type) puts the new type in the visually hidden ", Text,
// section 1 of 3" after it and in data-section-untitled.
//
// Every listener is on the document, so a list Wt rebuilds needs nothing
// re-attached.
(function () {
  if (window.ntrSectionDrag) return;
  var gesture = window.ntrDragGesture;

  // ── The pure half (tests/js/test_section_drag.mjs) ─────────────────────

  // The 0-based place the section lifted from `from` takes with a drop at
  // the insertion slot `slot`, or null: drag_gesture.js's finalIndex.
  var finalIndex = gesture.finalIndex;

  // A box with its axes swapped: a column read as a row.
  function flip(r) {
    return { left: r.top, top: r.left, right: r.bottom, bottom: r.right };
  }

  // The insertion slot under (x, y) among the sections' boxes, in order, or
  // null: album_drag.js's slotAt over the swapped boxes.
  function slotIn(geometry, rects, x, y) {
    return geometry.slotAt(rects.map(flip), y, x);
  }

  // Where the bar for `slot` lies: {left, top, width}, across the gap above
  // section `slot` (below the last for slot n); null outside the list.
  function barAt(geometry, rects, slot) {
    var at = geometry.barBetween(rects.map(flip), slot);
    return at ? { left: at.top, top: at.x, width: at.height } : null;
  }

  // What a section's bar says for a Heading field holding `value`.
  function summaryText(value, untitled) {
    var heading = String(value || '').trim();
    return heading || untitled || '';
  }

  // What a bar with no heading says for a section of the type `label`
  // (admin::section_untitled).
  function untitledText(label) {
    return label + ' (no heading)';
  }

  // The hidden suffix ", Text, section 1 of 3" with its type now `label`
  // (admin::section_summary_suffix); a suffix of another shape is left.
  function suffixText(suffix, label) {
    var found = /, (section \d+ of \d+)$/.exec(String(suffix || ''));
    return found ? ', ' + label + ', ' + found[1] : suffix;
  }

  // Whether a section's toggle to `open` is news to the server: it differs
  // from what was last reported for that <details> (`last`, undefined for
  // one not reported yet), else from what the server drew (`drawn`, null
  // when it did not say).
  function toggleIsNews(last, drawn, open) {
    var known = last === undefined ? drawn : last;
    return open !== known;
  }

  window.ntrSectionDrag = {
    finalIndex: finalIndex,
    slotIn: slotIn,
    barAt: barAt,
    summaryText: summaryText,
    untitledText: untitledText,
    suffixText: suffixText,
    toggleIsNews: toggleIsNews,
  };

  // ── Open and closed ────────────────────────────────────────────────────

  // The lists whose folds are reported: the wrapper (the <details>'s
  // parent) carries `marker`, how the server drew it is `drawn` ("1" or
  // "0"), and the report is window[report](wrapperId, open).
  var FOLDS = [
    { marker: 'data-section-index', drawn: 'data-section-open', report: 'ntrSectionToggle' },
    { marker: 'data-documents-fold', drawn: 'data-documents-fold-open', report: 'ntrHeadingToggle' },
    // A schedule's At risk and each of its months (schedule_page.cpp).
    { marker: 'data-schedule-fold', drawn: 'data-schedule-fold-open', report: 'ntrScheduleFoldToggle' },
  ];

  function foldOf(wrapper) {
    for (var i = 0; i < FOLDS.length; i += 1) {
      if (wrapper.hasAttribute(FOLDS[i].marker)) return FOLDS[i];
    }
    return null;
  }

  // Opens and closes made before their function existed (a Used in landing,
  // scroll_to_use.js, on the page's first, plain render), by function and
  // wrapper id, the last state each reached. Each bridge calls
  // window.ntrToggleFlush once it has defined its function.
  var pending = {};

  function report(fold, id, open) {
    if (typeof window[fold.report] === 'function') {
      window[fold.report](id, open);
    } else {
      pending[fold.report] = pending[fold.report] || {};
      pending[fold.report][id] = open;
    }
  }

  window.ntrToggleFlush = function () {
    Object.keys(pending).forEach(function (name) {
      if (typeof window[name] !== 'function') return;
      var held = pending[name];
      delete pending[name];
      Object.keys(held).forEach(function (id) {
        window[name](id, held[id]);
      });
    });
  };
  window.ntrSectionFlush = window.ntrToggleFlush;

  // By <details>, the state last reported for it. A <details open> arriving
  // in the server's HTML fires a toggle too: one the server drew that way
  // (the wrapper's data-section-open) is not reported back. Weak, so a list
  // Wt has removed is not kept alive by it.
  var known = new WeakMap();

  document.addEventListener(
    'toggle',
    function (event) {
      var details = event.target;
      if (typeof HTMLDetailsElement === 'undefined' || !(details instanceof HTMLDetailsElement)) return;
      var wrapper = details.parentElement;
      var fold = wrapper && foldOf(wrapper);
      if (!fold) return;
      var open = details.open ? 1 : 0;
      var last = known.get(details);
      var drawnAttr = wrapper.getAttribute(fold.drawn);
      var drawn = drawnAttr === '1' ? 1 : drawnAttr === '0' ? 0 : null;
      known.set(details, open);
      if (toggleIsNews(last, drawn, open)) report(fold, wrapper.id, open);
    },
    true
  );

  // ── The bar's words ────────────────────────────────────────────────────

  // The summary's shown words: its first child that is not the hidden suffix.
  function summaryWords(wrapper) {
    var summary = wrapper.querySelector(':scope > details > summary');
    if (!summary) return null;
    for (var i = 0; i < summary.children.length; i += 1) {
      if (!summary.children[i].classList.contains('visually-hidden')) return summary.children[i];
    }
    return null;
  }

  document.addEventListener(
    'input',
    function (event) {
      var field = event.target;
      if (!field || !field.id || !field.closest) return;
      var wrapper = field.closest('[data-section-list] > [data-section-index]');
      if (!wrapper || field.id !== wrapper.id + '-heading') return;
      var words = summaryWords(wrapper);
      if (words) words.textContent = summaryText(field.value, wrapper.getAttribute('data-section-untitled'));
    },
    true
  );

  // A change of the Type select (#<wrapper id>-type): the hidden suffix and
  // the words of a bar with no heading say the new type at once, from the
  // chosen option's label (the wrapper's data-section-unrecognized for the
  // first option of a section whose type this site does not know).
  document.addEventListener(
    'change',
    function (event) {
      var field = event.target;
      if (!field || !field.id || !field.closest || !field.options) return;
      var wrapper = field.closest('[data-section-list] > [data-section-index]');
      if (!wrapper || field.id !== wrapper.id + '-type') return;
      var option = field.options[field.selectedIndex];
      if (!option) return;
      var unrecognized = wrapper.getAttribute('data-section-unrecognized');
      var label = field.selectedIndex === 0 && unrecognized ? unrecognized : option.text;
      var untitled = untitledText(label);
      wrapper.setAttribute('data-section-untitled', untitled);
      var summary = wrapper.querySelector(':scope > details > summary');
      var suffix = summary && summary.querySelector(':scope > .visually-hidden');
      if (suffix) suffix.textContent = suffixText(suffix.textContent, label);
      var heading = document.getElementById(wrapper.id + '-heading');
      var words = summaryWords(wrapper);
      if (words) words.textContent = summaryText(heading ? heading.value : '', untitled);
    },
    true
  );

  // ── Dragging ───────────────────────────────────────────────────────────

  var SUMMARY = '[data-section-list] > [data-section-index] > details > summary';

  // The section, its bar and the list, for a press on `target` when the
  // section may be lifted; else null.
  function liftable(target) {
    var summary = target.closest(SUMMARY);
    if (!summary) return null;
    var wrapper = summary.parentElement.parentElement;
    if (wrapper.getAttribute('data-drag') !== 'on' || !wrapper.parentElement) return null;
    return { origin: wrapper, list: wrapper.parentElement };
  }

  // The sections of `list`, in order.
  function items(list) {
    return Array.prototype.slice.call(list.children).filter(function (el) {
      return el.hasAttribute('data-section-index');
    });
  }

  gesture.register({
    name: 'section',
    ready: function () {
      return typeof window.ntrSectionDrop === 'function';
    },
    find: liftable,
    items: items,
    itemOf: function (wrapper) {
      return wrapper;
    },
    // A copy of the bar's words, sized as the bar.
    copy: function (wrapper) {
      var summary = wrapper.querySelector(':scope > details > summary');
      if (!summary) return null;
      var words = summaryWords(wrapper);
      var node = document.createElement('div');
      node.textContent = words ? words.textContent : summary.textContent;
      return { node: node, box: summary };
    },
    copyHeight: true,
    slotAt: function (rects, x, y) {
      return slotIn(gesture, rects, x, y);
    },
    barAt: function (rects, slot) {
      return barAt(gesture, rects, slot);
    },
    menuSelector: SUMMARY,
    describe: function (wrapper, list) {
      return { build: Number(list.getAttribute('data-section-build')) || 0 };
    },
    drop: function (described, from, to) {
      window.ntrSectionDrop(from, to, described.build);
    },
  });
})();
