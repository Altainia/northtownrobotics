# The timeline — design

**Date:** 2026-11-29
**From:** `docs/future-work.md`, "Layout findings not in the approved mockups", the timeline line
(the page-by-page review of 2026-11-26): underline "bars", task names that are not links, no
marker for today, a window size that needs a separate Apply.

## Intent

`/tasks/timeline` (`src/tasks/timeline_view.cpp`) is for **a general sense of how busy the team
is, and how the build season fits together**. It is read at a glance, so a row carries the least
it can: the task's name and its bar. Anything more is one click away in the task quick look.

People look at a **slice** of it: a sub-team (mechanical seeing how busy it is and what is coming
due), or one person seeing their own schedule.

## Decisions the partner made

- **Grouped by type, filtered by person** (of: filter only, group only, or both). Every type is
  shown at once in its own section, so the load of each sub-team can be compared; a person filter
  narrows that to one person's tasks.
- **A task's name opens the quick look**, as a card's title does on the board.
- **Bars are a light tint of the type's colour with an outline in it** (mockup B), not a solid bar
  and not the current top-and-bottom borders.
- **On a phone, each task's name sits on its own line above its bar**, the days across the full
  width (mockup 2), rather than a pinned name column with the days scrolling under it.
- **Build approach A**: one real `<table>`, restyled by CSS on a narrow screen, with explicit
  ARIA roles so the restyle cannot cost it its table semantics. Not a second, phone-only list
  (approach B: two representations of one dataset drift, the reason the original spec chose a
  table), and not a `<div>` grid with roles (approach C: hand-built meaning a table gives for free).
- Agreed with the design as proposed: today marked; the window sizes as links with no Apply; the
  window and the filter in the address.
- **The person select has a "Show" button for everyone** (of: Show, a list of name links, a
  type-ahead search), as the board's type filter has Apply.

Mockups: `.superpowers/brainstorm/*/content/timeline-layout-v1.html` (desktop, both bar styles)
and `timeline-mobile.html` (both phone layouts). Local only; not committed.

## Goals

1. **Bars read as bars.** A bar is the task's span drawn as a rounded, filled shape: a tint of the
   type's colour mixed with the page surface, outlined in the type's colour, in both palettes. A
   bar cut off by the window's edge has a square, dashed end on that side.
2. **Rows grouped by type.** One section per type, in the order Board settings lists them (by name), each
   opened by a heading row: a decorative swatch, the type's name and the number of tasks in it
   ("Mechanical (3)"). Tasks with no type (or a type deleted from under them) come last under
   "No type". A type with no task in the window is not shown. Within a section, by start date.
   The type's name no longer appears inside the bar; the heading says it.
3. **Task names are links.** Each row's name is `ui::page_link(task_path(id))` with the board's
   behaviour: a plain click with JavaScript opens the quick look over the timeline, with no history
   entry; a modified click, a new tab and no JavaScript reach the task page.
4. **Today is marked.** The column for today (in the team's zone) is tinted top to bottom and
   edged in the brand colour, and its header says "Today" in text above the day. Nothing is
   marked when today is outside the window.
5. **No Apply.** The window size is three links, "7 days", "14 days", "30 days", the current one
   marked (`aria-current`). Previous, Today and Next are links too.
6. **The window and the filter are in the address**, so every view of the timeline is a URL that
   can be bookmarked, shared, reloaded and reached without JavaScript, and with JavaScript changes
   in place without jumping to the top (`ui::in_session`).
7. **A person filter.** Chips Everyone · Mine · Unassigned, then a "Someone else…" select of
   every account that holds `use_task_board`.
8. **A phone shows the stacked layout** below 48rem: the name on its own line, its bar beneath
   across the day columns at the full width. At 7 and 14 days a 390px phone does not scroll
   sideways (a day is about 25px at 14, and its header shrinks to a letter over the date, "M / 23");
   at 30 days the table scrolls sideways inside its own region as it does today.

## Non-goals

- **No more on a row than the name and the bar.** No assignees, status, overdue mark, blocker
  count or done styling; the quick look has them.
- **No type filter.** Grouping shows every type at once; a sub-team reads its own section.
- **No grouping by person.** A task with three people would appear three times.
- **No phone-specific default window.** The server cannot tell a phone before it draws the page;
  the default is 14 days everywhere (an earlier mockup's "a phone opens on 7 days" was dropped for
  this reason).
- **No editing on the timeline itself** (no dragging a bar to change dates).
- No change to which tasks appear: archived tasks are left out, and a task missing either date is
  counted in the "N tasks have no dates and are not shown" note, one paragraph under the table as
  now. **The note counts under the person filter**: on "Priya Shah's tasks" it counts her undated
  tasks, not the team's. *(Builder check; my call.)*

## Anti-goals

- A second rendering of the data for phones, or for screen readers.
- Text drawn on an admin-chosen colour. Type colours are typed freely and cannot be held to a
  contrast pair at build time; that is why nothing is written on the bar.
- Colour as the only signal: the type is the section's heading text, today is the word "Today",
  a clipped end is also said in words (below).
- A control whose change alone navigates. The links are links; the select has its Show button.

## Constraints from the codebase

- **Wt 4.15 cannot create `<dialog>`, `<details>` or unknown tags (`<col>`, `<colgroup>` among
  the likely ones) in an Ajax update.** The quick look's `ui::modal_dialog` is built in the screen's
  constructor and refilled, never rebuilt. Anything in the table is built inside a container that
  is itself new in that update (as `rebuild()` does today with `m_region`), so it is written as
  innerHTML.
- **Links go through `ui::page_link`** (never `url()`, never an `InternalPath` link), and in-place
  ones through `ui::in_session`; a press that writes or opens a form built from server data
  re-checks the sign-in first (`ui::actor_check`) with nothing app-level after a sign-out.
- **Every date the screen prints goes through `display::`** with the reader's
  `render_context::formats`; day headers keep `short_weekday_name`. The visible "M" on a phone is
  a CSS-hidden remainder of that name, not a second weekday table.
- **Colours are roles.** The tint is `color-mix()` of the type's colour (still guarded by
  `is_valid_type_color`, falling back to the neutral default) with `v.role(surface)`, so it follows
  the dark palette; the today tint and edge are roles. No raw colour outside `_variables.scss`.
  The type's outline against the surface cannot be measured at build time (an admin types it);
  that is the same, already-accepted limit as the board card's type border, and goes in
  `docs/known-issues.md`.
- `e2e/specs/no-sideways-scroll.spec.ts` visits every signed-in route at 390 and 1280: the new
  paths go in its list, and the 30-day view must scroll only inside its named region.

## The design

### Paths

```
/tasks/timeline[/mine | /unassigned | /person/<id>][/from/<YYYY-MM-DD>][/days/<7|14|30>]
```

One spelling per view, as `board_path` / `board_filter_from` do for the board: segments in that
order; a default is omitted (no `who` = everyone, no `from` = the current week's Monday in the
team's zone, no `days` = 14); anything else under `/tasks/timeline` is the site's ordinary 404.
`timeline_path(view)` builds and `timeline_view_from(path)` parses, in `tasks_routes.hpp`, with
round-trip unit tests. `/person/<viewer's own id>` is not a second spelling of `/mine`: the select
sends the viewer to `/mine` when they pick themselves.

- **Previous / Next** move by the window's length from `from`; **Today** drops `from`;
  **7 / 14 / 30** keep `from` and change `days`; the **chips** keep `from` and `days`. Each is a
  `ui::page_link` with `ui::in_session`, so with JavaScript the table below changes and the reader
  stays where they were, focus back on the pressed link.
- A `from` date may be any valid date (Previous at 30 days does not land on a Monday). An invalid
  date is the 404.
- `/person/<id>` renders only for an id that holds `use_task_board` now (the select's own list).
  Any other id, one that never existed, one that no longer resolves, or an account without the
  capability (a parent), is the site's ordinary 404, so the path cannot be walked through ids to
  read the names `list_users_with_capability` withholds. *(Builder check; my call.)* Tasks still
  assigned to a removed account are reachable under Everyone, as now.
- `/person/<viewer's own id>` opened directly (a coach's shared link, say) renders as that person's
  view with their name in the caption, as it does for anyone else who opens it; it is not
  redirected and not the 404, so the parser never needs to know who is viewing. Only the select
  prefers `/mine` for oneself. *(Builder check; my call.)*

### The person select

"Someone else…" lists every `use_task_board` holder by display name
(`list_users_with_capability`), the current one selected when the view is `/person/<id>`, with a
**"Show" button beside it for everyone**, with or without JavaScript, exactly as the board's type
filter has Apply (`board_view::build_filters`): Chrome and Firefox fire `change` on every arrow key,
so a select that navigated on change would redraw the timeline at every step and lose a keyboard
user's place (WCAG 3.2.2). *(The partner chose this after planning found the board's precedent.)*
Show goes to the chosen person's path: `setInternalPath(path, true)` with JavaScript, a redirect to
`bookmarkUrl(path)` without, as Apply does.

### The table

One `<table>`, `<caption>` "Timeline, Nov 23 – Dec 6, 2026" (plus ", Priya Shah's tasks",
", your tasks" or ", unassigned tasks" when filtered), header row "Task" then one `th scope="col"`
per day. Each type section is its own `<tbody>`, opened by a row whose single
`th scope="rowgroup"` spans every column. Each task row is a `th scope="row"` (the name link) and
the day cells, the bar a merged cell with `colspan`, as now.

- **The bar's cell carries its dates in words** for a screen reader, visually hidden: the task's
  real start and end, not the clipped ones ("Nov 26 to Dec 3"), plus "starts before this window"
  or "continues after this window" when clipped. This replaces the type name the cell holds today.
- **Explicit roles** (`role="table"`, `rowgroup`, `row`, `columnheader`, `rowheader`, `cell`) on
  every element, because the narrow layout changes their `display`.
- **Today's column**: the header cell gets a class and "Today" in a visible span; the tint runs the
  table's full height in both layouts. How (a `<col>` background, or a gradient placed by a
  `--today-index` custom property on each row) is the builder's, within the `<col>` hazard above.
- **Narrow layout (below 48rem)**: each task row becomes a grid of the window's day columns with
  its row header spanning the full width above the bar; the header row shows a letter over the
  date; group heading rows span the width. At 30 days the grid keeps a minimum day width and the
  scroll region takes over.

### The quick look, shared

The board's quick look (`board_view::open_quick_look` / `quick_look_closed`, `m_quick_look`,
`m_retired_editor`, the `popup_host` hooks, `mark_task_viewed` plus `on_viewed`, `settled()` /
`has_unsaved_work()` and `mark_clean`) moves into one component both screens use. The board keeps
sharing its one dialog between New task and the quick look; the timeline builds its own dialog in
its constructor. The host supplies what differs:

- what to redraw after a close (the board's `rebuild()`, the timeline's table);
- where focus returns: the task's name or title if it is still shown, otherwise the host's fallback
  (the board's "+ New task" or its status line; the timeline's Today link or its status line);
- what to say when the task was archived from the popup, or had gone before it opened
  ("… is no longer on the board." / "… was archived."): the timeline says "timeline" rather than
  "board", or a word that fits both.

Everything the quick look spec settled carries over unchanged: no history entry, own-site links
inside it open in a new tab, archiving from inside retires rather than destroys the editor, and
the bell and the sub-nav's unread count follow the view. The board's behaviour must not change;
its existing unit and e2e tests are the check.

### What leaves

`timeline_view`'s `WComboBox`, its Apply button and its `go_previous` / `go_next` / `go_today` /
`apply_window_size` handlers and session state (the view is drawn from the path now), the
`index_for_window_days` fallback, and the top-and-bottom border bar style. `week_start` stays,
taking today in the team's zone (`attendance::team_zone()`) rather than the server's local
`WDate::currentDate()`.

## Testing

- **Unit:** path build/parse round trips and every 404 spelling; grouping (type order, "No type"
  last, empty types omitted, start-date order); the filters (mine, unassigned, a person, a removed
  person); clamping and the clipped-end words; today's column inside and outside the window, in the
  team zone; the quick look component through both hosts (`Wt::Test::WTestEnvironment`), including
  archive-from-inside on the timeline.
- **e2e:** a name opens the quick look with no history entry, and closing returns focus to it;
  Previous, a size link and a chip change the table without scrolling (`e2e/scroll-watch.ts`, after
  a `page.goto` as well as after an Ajax link); without JavaScript every link and the select's Show
  work; at 390px, 7 and 14 days do not scroll sideways and 30 does only inside its region.
- **Axe, both palettes:** the timeline grouped, filtered to a person, at 30 days, at 390px, without
  JavaScript, and with the quick look open from it, each an `a11y-states` entry with `present[]`
  selectors; the existing populated-timeline scan keeps running.
- Delete each new rule's code and see its test fail before trusting it (CLAUDE.md's testing rule).

## Documentation

Remove the timeline line from `docs/future-work.md`; add a paragraph to CLAUDE.md's completed
work; `docs/known-issues.md` for the unmeasurable outline and anything the builder finds;
`.superpowers/` added to `.gitignore`.

## Left to the builder

The quick look component's name, file and exact interface; how today's tint is painted; the
mechanism that sends the select's choice in place; the exact breakpoint styling and minimum day
width at 30 days; the visually hidden words' exact phrasing.
