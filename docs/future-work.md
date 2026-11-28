# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## One sign-in per browser

**From:** the final review of the change-password work
(`docs/superpowers/specs/2026-11-28-change-password-design.md`), 2026-11-28. Every form sign-in on
`/members` mints a new session-token row, and the cookie holds only the newest, so a browser whose
tabs each signed in again (after a claim or a reset, which sends every tab to `/members`) holds
several rows. Then a password change keeps only the row of the tab it was made in, signing out this
browser's other tabs and leaving the cookie naming a deleted row, and Sign out deletes only its
tab's row, leaving the others signed in. `docs/known-issues.md`, "Changing a password, and signing
out elsewhere", has the walk-through.

What it involves: a stable per-browser id cookie (random, HttpOnly, long-lived), set once and
never rotated; each Wt session reads it from its initial request; the id is stored on the token row
at sign-in (an `auth` migration adding the column, guarded on `pragma_table_info` as auth versions
3 and 4 are); a password change keeps every row carrying this browser's id rather than only this
tab's, and Sign out deletes every row carrying it. The confirmation's "tabs in this browser stay
signed in" then holds as written.

## Confirm before re-issuing a claim link for an account that has already been claimed

**From:** the change-password design (`docs/superpowers/specs/2026-11-28-change-password-design.md`),
2026-11-28. Manage's "New claim link (with QR code)" mints at once (`account_manage::mint_link`).
Minting signs nobody out, but whoever redeems the link sets the password and signs every one of
that account's sessions out, so a link minted on the wrong row is a takeover waiting for its
holder.

What it involves: when `has_usable_credential` is true, a confirmation naming the account ("Anyone
with this link can set a new password for <name> and sign them out everywhere"), in the Manage
popup with JavaScript and a page without; unclaimed accounts mint as now.

## A signed-out visitor following a link to a members-only page

**From:** the change-password design, 2026-11-28. A member who bookmarks `/tasks/12`, or mails it
to themselves and opens it in another browser, gets the site's ordinary 404 if that browser is not
signed in: the deliberate rule for `/tasks`, `/admin`, `/attendance` and `/attachment`, which never
offer a sign-in prompt. The partner would like such a visitor to be able to sign in and land on the
page.

What it involves: deciding whether a signed-out visitor to a members-only path sees a sign-in page
(which tells a stranger the path exists) or something that does not; then reusing the
change-password design's return-to-page mechanism on `/members`; and checking each earlier spec
that relies on the 404.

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
