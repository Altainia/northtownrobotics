# Dragging a card between columns — design

**Date:** 2026-11-30
**From:** the partner, after using the board on phones and moving several cards in a row.
**Mockups:** the "Board drag-and-drop" canvas, https://claude.ai/artifact/HwLbGBu1SLwTn8aiCJ1t5U
(desktop and phone artboards, both clickable; private to the partner, who can share it), approved
2026-11-30 with one change: on a phone, the columns are drop targets as well as the bar. Where this
document and the mockups disagree (the mockups are drawn with hex colours and a click in place of a
press-and-hold), this document wins.
**Supersedes:** the "Drag-and-drop is deferred out of Part B" conditions in
`2026-08-17-team-ops-tasks-design.md` (Part B amendment) and `docs/known-issues.md`: the move menu
stays canonical, as they ask; focus is restored, as they ask, but without scrolling (below); and Wt's
own `setDraggable`/`dropEvent` is not used (Approaches). Update both entries when this ships.

## Intent

Today a card moves through its "⋯" menu (`board_view::build_move_menu`), or the Status select on the
task page. The partner wants to **pick a card up and drop it on another column**, because that is
quicker and more natural when moving several cards, and because people expect to drag on a phone.
Dragging is a second way to start the **same** move: `board_view::perform_move`, with its sign-in
re-check, permission re-check, version guard and announcements, unchanged.

## Decisions the partner made

- **Order within a column is not a concern.** A drop anywhere in a column does what the menu does:
  the card goes to the top of that column (`move_task(..., target_index = 0, ...)`). There is no
  insertion point, no reordering inside a column, and the filtered boards (`/tasks/mine`,
  `/tasks/type/<id>`, …) need nothing special.
- **Approach: our own pointer script with a drop bar on phones** (below), over native HTML5
  drag-and-drop and over a library.
- **On a phone both work**: drop on a column (the stacked columns are targets) **or** on the drop
  bar's column names, whichever is closer. People will use whichever is easier.
- **After a drop the page stays put.** The reader stays where they were (typically in To do, about to
  drag the next card); the page does not scroll to where the card landed. Focus still goes to the
  moved card's "⋯" button, without scrolling, and on a phone the outcome is shown briefly at the
  bottom of the screen (below).

## Goals

- With a mouse or pen, press on a card and move it; it lifts and follows the pointer; the other
  columns light up; letting go over one moves the card there.
- On a touch screen, press and hold a card for a moment; it lifts (a short vibration where the
  phone supports it); an ordinary swipe still scrolls the board.
- Below 48rem (`$bp-mobile`, where the columns stack), a drop bar fixed to the bottom of the screen
  offers the four columns and "Drop here to cancel", so a card never has to be carried down the
  whole page.
- The board scrolls while a lifted card is held near the top edge of the screen or near the bottom
  edge (just above the bar on a phone), so an off-screen column can be reached.
- A drop announces exactly what the menu announces today ("<title> moved to Review.", or "… was not
  moved: someone else moved it to …"), through the board's one live region.

## Non-goals

- Reordering within a column, or choosing where in a column a card lands.
- Dragging on the timeline, in the quick look, on `/tasks/archive` or anywhere but the board.
- Dragging several cards at once.
- A keyboard drag. The keyboard, screen-reader and no-JavaScript paths are the "⋯" menu, the
  "Move…" link and the task page's Status select, all unchanged (they are what satisfies WCAG 2.5.7,
  Dragging Movements).
- Anything without JavaScript. Without scripts the board is exactly what it is today.

## Anti-goals (a failure even if dragging works)

- **A phone where the board no longer scrolls** smoothly, or where scrolling picks cards up.
- **A card title that opens the quick look after a drag.** A press that became a drag never also
  counts as a click.
- **A second move path.** No new `task_db` call, no second permission check, no second set of
  announcement sentences; the drop reaches `perform_move`.
- Client-side widgets inserted into Wt's own containers (Wt then owns a DOM it did not build, and
  the next update can break).

## Approaches considered

1. **Our own pointer-events script, with a drop bar on phones (chosen).** One delegated script, like
   `in_session.js`, that handles mouse, pen and touch the same way and sends the result to the
   server through one `JSignal`. It answers the stacked-column problem with the bar, and it keeps
   every rule of the move on the server.
2. **Native HTML5 drag-and-drop (`draggable`).** Least code on a desktop, but touch support is
   uneven across phone browsers and it has no answer to the stacked columns: it fails exactly where
   the partner most wants it.
3. **Wt's own `setDraggable` / `dropEvent`**, which the Part B amendment named as the intended
   vehicle because it is Wt's JavaScript rather than ours. Rejected: Wt.js's drag is built on mouse
   events, and a `touchstart` aborts it (`dragAbort`, checked in Wt 4.13.1's `Wt.js`), so it cannot
   do the phone half of the request at all.
4. **A library (SortableJS or similar).** Handles touch, but is built around reordering, which is a
   non-goal; it would be vendored code to pin and track for a feature of a couple of hundred lines,
   and it still needs the drop bar.

## Design

### The pieces

- **`resources/js/board_drag.js`**, required from `site_shell` beside `in_session.js` (one document
  listener set, delegated; never a `Wt::JSlot`, per the JSlot hazard in CLAUDE.md).
- **A `JSignal` on `board_view`** carrying the task id and the destination status (as the same
  string `to_string(status)` writes). Its call is exposed to the script as a window function the
  server defines, the way `window.ntrInSession` is (`northtown_app::define_in_session`): the
  definition has to reach the browser on the Ajax upgrade as well as on a board built after it,
  because progressive bootstrap renders plain HTML first. The script does nothing while the function
  is undefined (the moment before the upgrade), so a press then is an ordinary press.
- **Markup the server writes**, all of it on elements Wt already builds:
  - the board root gets `data-drag` **only when the viewer holds `move_cards`**; without it the script
    never lifts a card (the server re-checks regardless);
  - each `li.board-card` gets `data-task-id` and `data-status`;
  - each `section.board-column` gets `data-status` and `data-drop-label` (its `status_label`, so
    every word the drag shows comes from the server).
- **Styles in `_tasks.scss`**, colours as roles only (`scss_no_raw_colour`). The drag adds no button,
  so the button-system gate is not involved; nothing the script draws is a `.button` or a family.

### Picking up

- **Mouse and pen:** a primary-button `pointerdown` on a card, then a move of more than about 6px,
  lifts it. Less than that and it was a click: the title link, the "⋯" button and the assignee
  tooltip behave exactly as today.
- **Touch:** a hold of about 450ms without moving more than about 8px lifts it, with
  `navigator.vibrate` where it exists. Moving sooner than that is a scroll and nothing lifts. Once
  lifted, the script's `touchmove` listener (registered non-passive) prevents the default, so the
  page stops scrolling under the finger; `contextmenu` from the long press is prevented on a card,
  and the title gets `-webkit-touch-callout: none` so iOS does not offer its link preview.
- A press on the "⋯" button, inside its open menu, or on anything in an open dialog never starts a
  drag. The browser's own drag of the title link (`dragstart`) is prevented inside a card.
- On a lift: the card's `li` gets `.is-drag-origin` (faded, dashed, as in the mockup); a copy of the
  card follows the pointer (a `cloneNode` with every `id` stripped, `aria-hidden="true"` and `inert`,
  `position: fixed`, `pointer-events: none`, a shadow, and a slight tilt that
  `prefers-reduced-motion` turns off); the board root gets `.is-dragging`.

### Targets

- **Columns.** Every column other than the card's own gets `.is-drop-target`: the dashed brand
  outline and pale fill of the mockup (the existing `pale` role), and a "Drop in <label>" zone drawn
  by CSS (`::before` with `content: "Drop in " attr(data-drop-label)`), so the script inserts nothing
  into Wt's containers. **The zone is laid over the column's heading, absolutely positioned, never
  inserted into the flow** (my call): a zone that pushed the cards down would shift three stacked
  columns under the finger mid-drag on a phone. Any text-on-fill combination this introduces that is
  not already a contrast pair is added the four-edit way. The one under the pointer also gets `.is-drop-over`. This holds at every width,
  phones included (the partner's change).
- **The drop bar (below 48rem only,** `matchMedia` on the same breakpoint as `$bp-mobile`). The
  script appends it to `document.body`, outside Wt's root, on a lift and removes it at the end:
  a heading line "Drop on a column to move it", the four column names in a 2×2 grid (labels from
  `data-drop-label`; the card's own column greyed and marked "(now)" and not a target), and "Drop
  here to cancel". It is `aria-hidden="true"` and made of plain elements, not buttons: it is a
  pointer target only, and the keyboard paths are the menu and the Status select. Its colours are
  the ink fill and text of the mockup (`footer-bg` / `footer-text`, an existing pair) with targets
  in `raised` and `link` (an existing pair); any combination that is not already a contrast pair
  goes into `$contrast-pairs` the four-edit way CLAUDE.md describes.
- **Hit testing:** `document.elementFromPoint` at the pointer (the copy has `pointer-events: none`),
  then the nearest bar target or `.board-column[data-status]`.

### Scrolling while dragging

While a card is lifted and the pointer is within about 48px of the top of the viewport, or of the
bottom (of the bar's top edge, on a phone), the window scrolls on `requestAnimationFrame`, faster the
closer the pointer is to the edge, and the target under the pointer is re-tested each frame.

### Dropping and cancelling

- **Over another column or its bar entry:** the script blurs the focused element if it is inside
  the board (a mouse press on a title focused it, and the rebuild is about to remove it: see the
  `focus_in_place` hazard), then calls the window function with the task id and the status, removes the copy, the bar and the target classes, and leaves `.is-drag-origin` on the
  card until the server's rebuild replaces it (the update is a few hundred milliseconds away; the
  card does not jump back first).
- **Cancel** puts everything back and sends nothing: Escape, letting go anywhere that is not a target
  (the card's own column, the "(now)" entry, "Drop here to cancel", outside the board),
  `pointercancel` / `touchcancel`, the window losing focus, or the page being hidden.
- **The click after a drag is swallowed:** a capture-phase `click` listener eats the one click that
  follows a pointer-up which ended a lift, so the title's quick look (and `in_session.js`'s
  `data-in-place` handling) never sees it.

### On the server

- The signal's handler validates the status string (anything that is not one of the four is
  ignored) and calls `perform_move(task_id, destination, origin::drag)`.
- `perform_move` is unchanged except for that origin. **After a drag, focus goes to the moved
  card's "⋯" button in its new column through `ui::focus_in_place`, which focuses with
  `preventScroll`**, in the same response as the rebuild: the Part B condition (focus follows the
  card) holds, and the page does not move (the partner's decision). `setFocus`, which the menu path
  uses and which scrolls, is never used for a drag. Programmatic focus after a pointer press shows no
  focus ring in current browsers, so nothing visibly jumps. The menu keeps today's behaviour.
- **The outcome on a phone.** The board's live region sits above the columns, out of sight once a
  phone user has scrolled down to drag. After a drop, below 48rem, the script watches the board's
  live region (a `MutationObserver`, from the drop until its text changes or two seconds pass) and,
  when the region is not in the viewport, shows its new text in a strip fixed to the bottom of the
  screen, where the bar was, for about four seconds. The strip is appended to `document.body`,
  `aria-hidden="true"` (the live region already speaks it) and uses the bar's colours. The words are
  the server's, whatever the outcome (moved, someone else moved it, no longer permitted).
- A drop onto the card's current column (only possible from a stale page, since the script does not
  offer it) does nothing and announces nothing: the rendered status in `m_rendered` is compared
  first. Every other outcome — signed out, no longer permitted, the task gone, someone else moved or
  changed it, the move refused — is `perform_move`'s existing behaviour and sentence.
- The handler takes the same `ui::actor_check` path as the menu (inside `perform_move`), so nothing
  app-level follows a sign-out.

### Copy

Board settings' permission line "Move tasks between columns — Use ⋯ on any card, or Status on the
task, to move it." becomes "Drag a card to another column, or use ⋯ on it or Status on the task."
(the builder's call on exact wording, which the partner may adjust).

## Testing

- **Unit (`tests/test_board_view.cpp`):** a `drop_for_test(task_id, status_string)` hook into the
  signal handler. A drop moves the card to the top of the destination and announces it; an unknown
  status and a drop on the current column do nothing; a viewer who lost `move_cards` gets today's
  refusal; a drag's focus target is the moved card's "⋯" (by id, through `focus_in_place`), never
  `setFocus`.
  Delete the handler and confirm the tests fail (CLAUDE.md).
- **e2e (`e2e/specs/board-drag.spec.ts`), after a `page.goto` as well as after an Ajax link** (the
  JSlot lesson):
  - desktop, mouse: press, move, release over another column; the card is there and the live region
    says so; the column under the pointer had `.is-drop-over` mid-drag;
  - a plain click on a title still opens the quick look; a drag that started on the title does not;
  - Escape mid-drag, and release over the card's own column, leave the card where it was;
  - phone (390px, `hasTouch`): a hold then a move onto a stacked column moves it; a hold then a move
    onto a bar entry moves it; "Drop here to cancel" does not; a quick swipe scrolls and lifts
    nothing; the bar never appears at 1280px;
  - a viewer without `move_cards` cannot lift a card;
  - auto-scroll: holding a lifted card at the bottom edge scrolls the page;
  - **the page stays put**: after a drop (desktop and phone, column and bar), `e2e/scroll-watch.ts`
    records no scroll jump, and focus is on the moved card's "⋯";
  - phone, scrolled down: after a bar drop the bottom strip shows the live region's sentence, and it
    is gone a few seconds later.
- **`e2e/specs/a11y-states.spec.ts`:** two states, "board mid-drag (desktop)" and "board mid-drag,
  drop bar (phone)", each with the targets and bar in `present[]`, scanned in both schemes.
- **`e2e/specs/no-sideways-scroll.spec.ts`:** the bar and the tilted copy do not make a 390px page
  scroll sideways (covered if the mid-drag state is visited there, or by an assertion in the drag
  spec).
- `ctest`: the contrast gate for any new pair; `scss_no_raw_colour`; the button-system gate (which
  this should not trip).

## Docs

- CLAUDE.md: a paragraph in the status section, as each sub-project has, naming `board_drag.js`, the
  signal and window function, the data attributes, and that a drag reaches `perform_move`.
- `docs/known-issues.md`: replace the "Drag-and-drop is deferred" entry; record that the suite
  runs only Chromium (touch emulation, no WebKit project, my call: adding one is a browser install
  and every existing spec to re-prove), so iOS Safari's long press, `-webkit-touch-callout` and the
  non-passive `touchmove` are checked by hand on a real iPhone before release.
- `2026-08-17-team-ops-tasks-design.md`: a line under its drag-and-drop amendment pointing here.

## Left to the builder

- The window function's name and where exactly it is defined, so that it reaches the browser both on
  the Ajax upgrade and for a board built after it.
- The exact thresholds (6px, 450ms, 8px, 48px) within reason, and the scroll speed curve.
- How the touch long press is simulated in Playwright (CDP `Input.dispatchTouchEvent`, or a
  synthesised `TouchEvent` sequence), provided the test still exercises the non-passive `touchmove`.
