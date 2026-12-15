# Sponsors by dragging, and document headings that fold and drag — design

Date: 2026-12-15. From `docs/future-work.md`, "Dragging, after the draft changes work (2026-12-14)", asked for by
the partner on 2026-12-14. Written overnight without the partner; every decision below that the entry left open
is marked **Call** and listed for the partner's morning read.

## Why

The Sponsors list orders sponsors by an "Order" number typed into each sponsor's editor, which is a draft field:
putting one sponsor above another means opening two editors, typing numbers, submitting and publishing two
drafts. The Documents tab's headings can only be moved one step at a time with Move up / Move down, and a long
list of headings cannot be folded away. Both lists should work like the Pages list and the documents themselves
already do.

## Part 1: the Sponsors list sets the order

**Call: the order is live at once and leaves drafts**, as the Pages list's menu order did (spec
`2026-12-13-toasts-drag-batch-design.md`, `nav_order`). An order in a draft is rewritten by every publish, so a
drag on the list and an old draft would fight, and an order change is not words a reviewer needs to read.
`sort_order` therefore:

- leaves the sponsor editor (no "Order" field), the working copy, the draft, the draft's changes view and
  Submit's checks; an old payload's `sort_order` is read and ignored, so a reorder never makes a copy
  "changed since";
- is left alone by Publish and by a History revert of a sponsor;
- is still written by `--export-content` and read by the seed loader (it is the list's state, as the pages'
  `nav_order` is).

**Call: a sponsor is dragged within its own tier only.** The tier is a field of the sponsor's draft (it decides
which heading a visitor sees it under), so moving a sponsor to another tier stays an editor change through review.
The list is drawn as one table per tier (heading = tier name, in the public page's tier order, then any tier not
known to it, as the public page would draw it), each a drop list; a drop in another tier's table is not offered.
A sponsor whose published tier changes goes to the end of its new tier.

**The list**: a grip in its own first cell under a visually hidden "Move" header, and Move up / Move down as
stacked icon buttons at the right of the row (as Documents), within the tier; the Order column is gone. A
configuration of `resources/js/drag_gesture.js` (`resources/js/sponsors_drag.js`, `keyboard: true`, one list per
tier), reporting `window.ntrSponsorsDrop(tier, from, to, stamp)` to a `JSignal` bridge defined in the constructor
and again in `enableAjax()`. Without JavaScript only Move up / Move down, as posts.

**Stale lists**: each tier's table carries a stamp (its sponsor ids in order); `content_db::reorder_sponsors(tier,
ids_in_order)` (or a move by id and index) checks, inside its write lock, that the tier still holds exactly those
sponsors in that order, and otherwise refuses with "This list changed since it was shown. Nothing was moved." A
drop back in its own place writes and says nothing. Pure ordering logic (stamps, where a moved sponsor lands, the
sentences) in `src/admin/sponsor_order.hpp`, no Wt, like `page_order.hpp`.

**History**: a move records "Reordered the sponsors" before writing the order, offers no Revert ("The order is set
on the Sponsors list."), is skipped by `latest_revision_id`, and is withdrawn when the order is then not written —
the same rules and code paths as the pages' reorder (`reorder_summary`, `withdraw_reorder`), generalised to name
the kind rather than copied.

**Who moves what. Call: as the Pages list.** An Admin or coach (`administer_site`) moves any sponsor; a drafter
moves only sponsors Not on site, placed among the others without changing their relative order (`place_page`'s
rule, shared or generalised), and a forged move of a live sponsor is refused. The public Sponsors section draws
each tier by `sort_order` then name, as now.

**Words**: above the tables, "Sponsors appear on the site in this order within each tier." Toast on a move:
"Moved <name> to position N in <tier>." (or the pattern the Pages list already uses — reuse its words).

## Part 2: document headings fold and drag

On `/admin/documents`:

- **Each heading's section is a `ui::add_disclosure`** (`<details>` from template markup, never built in an Ajax
  update), its summary the heading's `h2` bar with the document count as hidden text (", 3 documents").
  **Call: all start open** (the tab today shows everything; folding is for hiding what one is not working on).
  The open state of each heading is kept across a rebuild, reported by the browser as the page editor's sections
  are (`section_list_bridge::toggled`'s pattern; one document `toggle` listener, reporting only a change), held for
  the life of the screen, not stored. A heading just added, moved by a button, or receiving a moved document is
  drawn open.
- **Headings drag** by a grip in their bar (another `drag_gesture.js` configuration,
  `resources/js/document_headings_drag.js` or an option of `documents_drag.js` — whichever keeps one copy of the
  geometry), with `keyboard: true`, alongside the existing Move up / Move down. A dragged heading takes its
  documents with it. Report `window.ntrHeadingsDrop(from, to, stamp)`; the stamp is the heading ids in order, and
  `document_db::move_heading_to(id, index, stamp)` refuses inside its write lock when the headings changed
  ("This list changed since it was shown. Nothing was moved."). The document drag is unchanged and a document can
  still be dropped into a folded heading's drop zone? **Call: no** — a closed heading shows only its bar; drop a
  document into it after opening it, or with Move up / Move down, which open the heading it lands in.
- The Rename… and Delete… controls stay in the bar, outside the summary's click target (a button inside
  `<summary>` toggles the section in some browsers), so the bar is the summary's sibling row or the controls stop
  propagation; the implementer chooses, and the e2e checks that pressing Rename… does not fold the heading.

## Tests and gates

- Unit: `sponsor_order.hpp` (stamps, placement, drafter's placement, sentences); `content_db::reorder_sponsors`
  stale refusal under the lock; `sort_order` absent from a sponsor's draft and ignored when present; Publish and a
  revert leave it; History's reorder rows for sponsors; `document_db::move_heading_to` and its stale refusal.
- e2e: drag and keyboard move on the Sponsors list (Chromium), a drafter's refusal, no-JS Move up / Move down;
  headings fold, keep their state across a document move, drag and keyboard-move; the axe states for a lifted
  sponsor row and a lifted heading (a11y-states entries), both palettes; `no-sideways-scroll` for the new tables
  at 390.
- `tests/js/test_drag_gesture.mjs` gains the new configurations if they add options.

## Non-goals

Dragging a sponsor to another tier; dragging documents into a closed heading; remembering folded headings
between visits; reordering robots or events.
