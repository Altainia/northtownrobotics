# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## A task's quick look from the board

**From:** the partner's test drive of the layout overhaul, 2026-11-27. Clicking a card's title
opens the task's own page, as the approved mockup has it. The partner would like the option of a
popup that shows the task (its description, assignees, dates, blockers and recent activity) without
leaving the board, with a link through to the full page.

What it involves: a "quick look" popup on the board through `ui::modal_dialog` (one per screen,
refilled per card), opened from the card with JavaScript while the title stays a `ui::page_link`
to `/tasks/<id>` so a new tab, a bookmark and a visit without scripts still reach the page; and a
decision on whether anything in it is editable or it is read-only with "Open the task".

## Layout findings not in the approved mockups

**From:** the page-by-page review of 2026-11-26 (the "Site layout mockups" canvas covers the rest).

- Notifications: no read/unread styling (the list shows only unread items; the grouping by task
  and one short "Mark read" per task beside it have shipped).
- The timeline: underline "bars", task names that are not links, no marker for today, a window
  size that needs a separate Apply.
- Public pages: sections whose whole body is a NEEDS-INPUT marker show that text to visitors;
  a missing image shows as an empty dashed frame; the media page shows year headings with nothing
  under them; section headings that repeat the page title ("Sponsors" / "Our Sponsors").
- One site-wide button system (primary, secondary, destructive) beyond the screens the overhaul
  touches.
