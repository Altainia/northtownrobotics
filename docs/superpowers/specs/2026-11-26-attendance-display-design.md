# Attendance display: dates, the clock, graphs, and the correction popup

Sub-project 13's follow-up, on `feat/attendance` before it merges. The partner used the seeded
test site and asked for nine changes. Mockups of the student record, the correction popup and
Team by day were approved on 2026-11-26 (the "Attendance mockups" canvas); this document is what
those mockups decided, plus the rest of the list.

## Why

The attendance screens work, but they read as a wall of text, the dates disagree with the date
picker beside them, times are on a clock the team does not use, the word "season" means a
different date range to an FRC team, and correcting a record means scrolling past an open form
for every entry on every day. A coach should be able to see a student's year at a glance, and a
correction should be one deliberate action on one day.

## Goals

1. **Sorting the coach table keeps the reader's place.** With JavaScript, a sort re-orders the
   rows in place, the scroll position does not change, and the address bar shows the sorted URL
   (so a reload or a shared link gives the same order). Without JavaScript, the sort links carry
   a fragment that lands on the table, not the top of the page.
2. **Dates follow the reader's order.** Every date the attendance screens print keeps its
   weekday and month names but puts day, month and year in the order the reader's browser uses
   for its date picker: `Thursday, November 19, 2026` (month first), `Thursday 19 November 2026`
   (day first), `Thursday, 2026 November 19` (year first; the weekday always leads). Short forms
   (a range sentence, a table cell) follow the same order.
3. **Times are 12-hour by default** (`5:57 pm`), 24-hour (`17:57`) by choice.
4. **A per-person "Dates and times" setting** on `/members`, for every signed-in member:
   - Clock: 12-hour (default) / 24-hour.
   - Date order: Match my browser (default) / Month first / Day first / Year first.
5. **Words.** "Entries" becomes "Sign-ins and sign-outs", each line saying which it is.
   "Season" becomes "school year" in everything a person reads (screens, the bell, docs,
   including `docs/attendance-terminal-protocol.md` if it says season). The date range itself
   is unchanged: 1 August to 31 July, named "2026–27".
6. **A student's record leads with a graph** (approved mockup "Student record"): the three
   totals as figures, then a calendar of the range (one square per day, columns are weeks,
   Monday at the top), shaded by hours, and the day-by-day text below it, collapsed.
7. **Team by day leads with a graph** (approved mockup "Team by day"): a bar per day in the
   range that had any student present, its height the number of students, the table below it,
   collapsed.
8. **Correcting a record is a popup per day** (approved mockup "Correct this day").

## Non-goals

- Tasks, the admin screens, the mail digests and the public schedule keep their current date
  and time formats on this branch. The partner agreed that converting them is a separate
  branch. This branch builds the shared formatter they will use and applies it to attendance only.
- No translation of words. Month and weekday names stay English; only their order changes.
- No change to what is stored, to visits, to the terminal protocol's behaviour, or to the
  school-year dates.
- No charting library and no client-side drawing: the graphs are built on the server and work
  without JavaScript, like the QR code.

## Anti-goals

- A graph that is the only place a fact appears. Every number the graphs show is also in the
  collapsed text below them.
- A colour that has not been measured in both themes.
- A correction that can be saved without the editor seeing what the day becomes.

## Decisions

### The formatter (`src/display/` or similar; the builder names it)

- One function decides the order from a language tag: `date_order_for(std::string_view tag)` →
  `month_first | day_first | year_first`. A pure table, unit-tested per row:
  - month first: `en-US` and bare `en`, plus the other regions whose browsers show
    month/day/year (`en-PH`, `en-AS`, `en-GU`, `en-MP`, `en-PR`, `en-UM`, `en-VI`, `es-US`);
  - year first: `zh`, `ja`, `ko`, `hu`, `lt`, `mn`, `sv`, `en-CA`, `fr-CA`, `eu`, `fa`;
  - day first: everything else, including an empty or unparseable tag.
  The builder may extend the table; every addition gets a test row.
- The tag is the first language in the request's `Accept-Language`, read from Wt's environment
  at session start. No header: month first (the team is in the United States).
- A member's saved Date order overrides the browser; "Match my browser" uses it.
- One struct carries the choice: `{ date_order order; bool clock_24h; }`, built once per request
  or session from the member's settings and the browser, and passed to every formatting call.
  Signed-out visitors get the browser's order and the 12-hour clock.
- Formats, month first / day first / year first:
  - long: `Thursday, November 19, 2026` / `Thursday 19 November 2026` / `Thursday, 2026 November 19`
  - range sentence uses the long form without the weekday: `August 1, 2026` / `1 August 2026` /
    `2026 August 1`
  - time: `5:57 pm` / `17:57`; midnight and noon are `12:00 am` / `12:00 pm`.
  - every table cell and list heading that names a day (coach table, Team by day, corrections
    log, the record's day list, the popup title) uses the long form.
  - the bell's forgotten sign-out notice has no year: `Wednesday, November 25` /
    `Wednesday 25 November` / `Wednesday, November 25` (year first drops the year, leaving
    month first).
  - a date with a time (the corrections log's "When"): the long form without the weekday, a
    comma, the time: `November 16, 2026, 9:00 pm`.
- The attendance screens' existing helpers that print dates and times all route through it;
  nothing in `src/attendance/` formats a date by hand afterwards.

### The setting

- Stored on the account: auth migration version 4 adds `clock_24h` (integer, default 0) and
  `date_order` (text, default `browser`) to `auth_user`, each guarded on `pragma_table_info`,
  like version 3. Unknown stored values read as the defaults.
- A "Dates and times" section on `/members` for every signed-in member, two `<select>`s and a
  Save, built like the task notification preferences there, working without JavaScript.
  Saving updates the choice held by the member's session at once and re-renders the current
  screen and the bell; nothing waits for a new session. (Your call: a Wt session is long-lived,
  so "the next page" would otherwise mean "after signing out".)

### Labels and pickers

- The browser draws `<input type="date">` and `<input type="time">` in its own format; we do
  not change that. Labels stop describing a format: "Date", "Time", never "(year-month-day)"
  or "on the 24-hour clock". The range fields stay `type="date"`.

### Sorting

- Without JavaScript the sort links are `…/sort/<column>#students-table` (the table's id; the
  builder names it).
- With JavaScript a sort click re-sorts the table without a page navigation, updates the URL
  with `setInternalPath(path, false)` (no re-dispatch), and the scroll position stays where it
  was. A refresh of the sorted URL renders the same order.

### The student record

- Order on the page: heading and name, "All students", the range form and its sentence, the
  three totals as figures (`Total hours`, `Days attended`, `Days with unknown hours`), the
  calendar, the "Show each day (N)" disclosure, "Add a missing day" (correctors only), the
  corrections log collapsed as "Corrections to this record (N)".
- The calendar covers the shown range, whole weeks, Monday to Sunday, month names above the
  first column of each month. Square states: no visit; a counted visit shaded by its hours in
  four steps (under 1 h — including a counted day of 0 min —, 1–2 h, 2–3 h, 3 h or more);
  forgotten sign-out (unknown hours) striped; today with an open visit ("here now") a solid
  outline in the 1–2 h shade's border with no fill; a day whose entries were all set aside
  reads as no visit; a day after today dashed; a day outside the range blank. A legend says all
  of that in words. (Your call on the three cases the mockup did not show.)
- It sits in a box that scrolls sideways on a narrow screen, as the Team by day chart does; the
  page never scrolls sideways. A range covering more than one school year shows one calendar per
  school year, stacked, each headed with its name (`2026–27`). (Your call.)
- Each square for a day in the day list (a visit, an open visit, a forgotten sign-out, or only
  set-aside entries) is a link to that day in the list
  (`#day-YYYY-MM-DD`, the anchor the bell already uses), with a hidden name (`Thursday,
  November 19, 2026: 2 h 2 min`) and the same text as its tooltip, built with the project's
  tooltip pattern (no `title` attribute; see `src/widgets/icons.hpp`). Following one opens the
  disclosure if it is closed. Other squares are not focusable. The calendar as a whole has a
  one-sentence description for a screen reader (the range, days attended, days unknown).
- "Show each day" is closed by default. It is a real disclosure: a `<details>`/`<summary>`
  (works without JavaScript). The server cannot see a `#fragment`, so a link meant to land on a
  day uses the path `/attendance/student/<id>/days#day-YYYY-MM-DD` (and `/attendance/me/days#…`),
  which renders the record with the disclosure already open. The bell's link and the calendar's
  square links use that form. (Your call.)
- Each day in the list: the long date, its visits on one line (`5:57 pm to 7:59 pm`, or
  `Signed in 6:18 pm, never signed out`), its hours (unknown hours as a warning-coloured
  "Unknown"), and for a corrector "Correct this day".

### Team by day

- The chart: one bar per day in the range with at least one student present, in date order,
  height proportional to the count against an axis from 0 to the largest count rounded up,
  month names under the first bar of each month, gridlines. Bars on Saturdays and Sundays are a
  second, darker shade (the "build day" shade) with a legend; no other meaning is encoded.
- Each bar is a link to that day's row in the table, with a hidden name
  (`Saturday, November 21, 2026: 10 students`) and a tooltip as above. The chart has a
  one-sentence description (range, number of days, fewest, most).
- The existing table follows, collapsed as "Show the table (N days)".
- Very long ranges: the chart scrolls sideways inside its own box; the page never scrolls
  sideways.

### The correction popup

- "Correct this day" opens `ui::modal_dialog` titled `Correct <long date>`, with the student's
  name and the day's current visits and hours under it.
- "Sign-ins and sign-outs": each counted or set-aside entry on its own row: `Signed in` /
  `Signed out` / `Pressed again (not counted)` (a double press), with `, added by <name>` after
  the label for a correction (`Signed out, added by Coach Rivera`; the name from the correction
  log row for that entry), its time, its source (`door terminal` or `correction`), and "Set aside…". A
  set-aside entry is shown struck through with its reason and no button.
- "Set aside…" reveals, in that row only, a required reason field, "Set aside" and "Cancel",
  and a sentence saying what the day becomes after it. Only one row is open at a time.
- "Add a missing sign-in or sign-out": a time field (`type="time"`), an optional reason, and
  "Add". The date is the popup's day. Before saving, a preview says what the day becomes, and
  warns (without refusing) when the result leaves an open visit or a forgotten sign-out that
  was not there before.
- "Add a missing day" opens the same popup with a date field first. Choosing a date (with
  JavaScript, on change; without, through a "Continue" button to the day route) loads that day:
  if it has entries already, the popup is that day's ordinary popup. (Your call.)
- Every save goes through the existing `add_correction` / `void_entry` (grant re-checked under
  the lock, logged). A refusal reports inside the popup through the status-region pattern; a
  success closes the popup, announces on the page, and refreshes the day, the totals and the
  calendar.
- Without JavaScript, "Correct this day" is a link to a page of its own,
  `/attendance/student/<id>/day/<YYYY-MM-DD>`, holding the same sections as plain forms (no live
  preview; the page shows the day as it now is after each save), with a link back to the record
  at that day. "Add a missing day" links to the same route without a day, showing the date
  field. Both routes give the ordinary 404 to anyone who may not correct.
- The previous inline forms on the record page are removed.

### Colours

- New colour roles for the calendar steps, its stripe, its dashed future border, the two bar
  shades and the chart's gridlines, in both palettes, each paired in `$contrast-pairs` per the
  project's four-edit rule. Every square and bar meets 3:1 against the page background through
  its fill or a border (a `ui` pair); the steps must be told apart by lightness, not hue alone.

## Accessibility

- New states in `e2e/specs/a11y-states.spec.ts`: the record with "Show each day" open; the
  correction popup open, with a "Set aside…" row open, and with the add preview showing a
  warning; the no-JS day page; the "Add a missing day" popup; Team by day with the table open;
  `/members` with the Dates and times section. All scanned in both palettes.
- The popup is the existing dialog widget, so focus, Escape and the discard confirmation come
  with it.

## Tests the partner will care about

- A member who sets 24-hour and Day first sees `17:57` and `Thursday 19 November 2026` on their
  own record and in their bell; a browser sending `en-GB` with no saved setting sees day first;
  `en-US` sees month first.
- Sorting with JavaScript keeps `window.scrollY`.
- A no-JS coach can set aside an entry and add one from the day page.
- Unicode, long names and a range spanning two school years render without horizontal page
  scroll at 390 px wide.

## Left to the builder

- File and function names, the exact visual sizes, how the chart is built (HTML elements or
  inline SVG through the XHTML-safe helpers), so long as the decisions above hold and the
  project's text and checkbox helpers are used.
- How the preview is computed, provided it uses the same `derive_day` the record uses.
