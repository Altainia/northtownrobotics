# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Change your own password

**From:** the layout overhaul (`docs/superpowers/specs/2026-11-27-layout-overhaul-design.md`),
2026-11-27. The approved "My account" mockup showed "Password · Change…"; the partner asked that
it be kept as future work rather than built with the layout.

Today a password is only ever set through a claim link (`/claim/<token>`) or a self-service reset
(which needs a verified email address). A signed-in member cannot change their own password, and a
member with no verified email who wants a new one needs an admin to mint a fresh claim link.

What it involves: a "Change password" control in My account's "Signing in" card (a popup with the
JavaScript path, a page without), asking for the current password and the new one twice; a new
`user_db` write that verifies the current password at authenticate()'s cost, applies
`check_password` to the new one, hashes it with `auth::hash_password`, and ends every other live
session the way a claim does; a rate limit like the sign-in limiters; and tests for each refusal.

## A task's quick look from the board

**From:** the partner's test drive of the layout overhaul, 2026-11-27. Clicking a card's title
opens the task's own page, as the approved mockup has it. The partner would like the option of a
popup that shows the task (its description, assignees, dates, blockers and recent activity) without
leaving the board, with a link through to the full page.

What it involves: a "quick look" popup on the board through `ui::modal_dialog` (one per screen,
refilled per card), opened from the card with JavaScript while the title stays a `ui::page_link`
to `/tasks/<id>` so a new tab, a bookmark and a visit without scripts still reach the page; and a
decision on whether anything in it is editable or it is read-only with "Open the task".

## Dates and times on the rest of the site

**From:** the attendance display work (`docs/superpowers/specs/2026-11-26-attendance-display-design.md`),
2026-11-26. `src/display/` (the reader's date order and clock, per the "Dates and times" setting)
is used by attendance, and since the layout overhaul by the task board's cards (due and finished
dates), the task page (its header dates and the Activity feed), board settings' change log, My
account (the digest times), `/admin/accounts` (the "link created" dates) and the admin overview's
Recent changes. The mail digests, the public schedule, the timeline, notifications and the
remaining admin screens (History, the inbox, attachment review) still print their own formats.

## Layout findings not in the approved mockups

**From:** the page-by-page review of 2026-11-26 (the "Site layout mockups" canvas covers the rest).

- Pages that scroll sideways on a phone: the timeline (also at 1,280 px), Team by day's chart,
  the attendance terminals table, and the admin pages' tables (except Accounts', which the
  overhaul put in a region of its own that scrolls inside the page).
- Notifications: no read/unread styling (the list shows only unread items; the grouping by task
  and one short "Mark read" per task beside it have shipped).
- The timeline: underline "bars", task names that are not links, no marker for today, a window
  size that needs a separate Apply.
- Dark theme: the header stays bright lavender over a near-black page, and the footer is almost the
  page's own color, so the page has no visible end.
- Public pages: sections whose whole body is a NEEDS-INPUT marker show that text to visitors;
  a missing image shows as an empty dashed frame; the media page shows year headings with nothing
  under them; section headings that repeat the page title ("Sponsors" / "Our Sponsors").
- One site-wide button system (primary, secondary, destructive) beyond the screens the overhaul
  touches.
