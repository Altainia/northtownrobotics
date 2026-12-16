# Dynamic site updates — design

Date: 2026-12-15. Replaces the "Dynamic site updates" entry in `docs/future-work.md` (remove it when this ships). Lands
after document highlights (`2026-12-15-document-highlights-design.md`), whose Documents link glow and bell row it
keeps current.

## Why

With two sessions open, the partner saw a notification, a new contact message and a used claim link fail to show in
the other session until it was clicked. Today nothing reaches an open tab by itself: every count and list updates at the
tab's next navigation or press (`docs/known-issues.md`, "An idle tab learns at its next click"). An idle tab shows what
was true when it was drawn, which misleads: a coach waiting at Accounts for a student to finish claiming sees "Not set
up" until they click; someone watching the board does not see a card someone else moved.

## Goals

- **Within a minute**, on every page of a signed-in tab: the bell (its count, its name and its rows, new notifications
  included), the mail icon (count and panel), and the Documents link's highlight glow.
- **Within about five seconds**, while a tab shows the task board or `/admin/accounts`: **the change itself appears** —
  a card moved, added, edited (title, type, assignees, dates, blockers' counts) or archived by someone else; an account
  created, deleted, its role, its "Signs in with" (Not set up → Password / Google / both) or other listed facts changed.
- Nothing is taken from under someone mid-action, nothing they typed is lost, and the focus never jumps.

## Non-goals

- No change to the task page (`/tasks/<id>`), the timeline, the notifications page, the drafted editors or any other
  screen: they keep updating at the next click.
- No updates without JavaScript (those visitors keep today's behaviour).
- No server push (`enableUpdates`, `WServer::post`, WebSockets, a registry of live sessions). Considered and rejected
  for the connection cost (below).
- No announcement of every change to screen readers.

## Anti-goals

- A redraw that moves the focus, scrolls the page, closes an open popup, panel or menu, or discards typing.
- Anything that pulses or animates to draw the eye (the partner's rule from highlights: make a change findable, do not
  steal attention).
- A tick that keeps a hidden or abandoned tab busy: a hidden tab does not tick.

## Approaches considered

1. **Polling from the tab's own script into its own Wt session (chosen).** A script (`resources/js/live_updates.js`,
   required by `site_shell`) calls a `JSignal` the app defines (`window.ntrLiveTick`, defined in the constructor and
   again in `enableAjax()`, never a `JSlot`), every 5 s while the board or Accounts is shown and every 60 s otherwise,
   only while `document.visibilityState === 'visible'` (and once at once when a hidden tab becomes visible, if a tick
   was due). The server compares cheap change counters and redraws only what changed. Authenticated by the session
   already, reusing the redraw code a click uses; an unchanged tick is a tiny request.
2. **A separate stateless "anything new?" resource the script polls.** Cheaper idle ticks, but a second sign-in check
   from the cookie and a hand-off to the session to redraw. Rejected: two paths.
3. **Server push.** Instant, but a held connection per open tab on a server that has run out of open files before
   (`2026-12-11-shared-connections-design.md`), a session registry, and proxy long-poll tuning. Rejected: five seconds
   is close enough for this team (partner).

## Design

### The tick

- The script ticks only when the page carries scripts and a member is signed in (the app tells it the period through a
  `data-live-period` on `<html>` or the like: `5000` on the board and Accounts, `60000` elsewhere, absent when signed
  out). A navigation that changes the screen changes the period.
- A tick is skipped (not queued) while a previous tick is in flight, while a drag is in progress (board drag, any
  `drag_gesture.js` drag), and while any Wt request of the tab's own is pending. Ticks never stack.
- The handler re-checks the sign-in first (`ui::actor_check` / `admin::refresh_actor`); a tick finding the sign-in ended
  retires the tab exactly as a press does (the existing rule), since a tick is an event like any other.
- **A tick finding the viewer's permissions changed** (still signed in: a coach demoted from `manage_users`, a student
  who lost `create_tasks`) acts as a navigation to the same path would: the member area is rebuilt and the screen is
  drawn again under the route's own access check (the ordinary 404 for a screen they may no longer open; the board
  without the controls they lost). It never keeps redrawing rows they may no longer read. (Designer's call.)
- `db::settle_this_thread` runs as for every event (it already runs at the top of `notify`).
- Cost guard: every tick's server work is reading counters; the redraw runs only when one moved.

### What changed (counters)

Each watched thing has a cheap way to say "changed since you last drew me", read per tick without loading the rows:

- **The bell**: the viewer's unread count and newest notification id (task notifications), the attendance notice set,
  and the highlights' unseen count. Compared with what the bell last drew; on a difference, the bell redraws (never moving
  the focus, and never collapsing an open panel: see below).
- **The mail icon**: `contact_in_use`, the viewer's new count and the newest message id, likewise.
- **The Documents link**: the highlights' counted number for the viewer.
- **The board**: a board revision that every board-changing write raises (task create, edit of a field the card shows,
  move, archive/unarchive, assignee and blocker changes, type rename/recolor/delete). The builder may store it (a
  counter row raised in each write's transaction) or derive it (e.g. the maximum of the live tasks' versions plus their
  count plus the archive count), as long as **no board-visible change can leave it equal**; a test pins each write kind.
- **Accounts**: an accounts revision likewise raised by account create, delete, role change, claim (password or Google),
  sign-in method changes, display name, attendance number and the per-person grants — everything the list or an open
  Manage shows.

**An open panel is never collapsed by a tick.** Today `refresh()` collapses the bell's panel; a tick must instead update
the count and name and, if the panel is open, leave its rows as they are (they are redrawn at its next open). Same for
the mail icon.

### The board, updating in place

On a board revision change the board redraws **only the cards and columns that differ** from what it drew (compare
the drawn card set — id, column, position, and the card's drawn fields — with a fresh load):

- A card in another column is moved there (removed and re-added at its place); a new card is added; an archived (or
  now filtered-out, e.g. no longer "mine") card is removed; a changed card is redrawn in place. Column counts follow.
- Each card the update added, moved or changed carries `.board-card-updated` for about two seconds (a static tint from
  a colour role; **no transition, no animation**), then loses it (a server-side timer or the script removing the class:
  builder's choice, but the tint must not depend on a later tick).
- **Focus**: if the focus is on a card (or inside it) that moved or changed, it is put back on the same control in the
  card's new place with `ui::focus_in_place` (no scroll). If that card was removed, the focus goes to its column's
  heading (made focusable as `focus_heading_in_place` does). Focus anywhere else is untouched.
- **Waits** (the tick changes nothing on the board, and the next tick after the wait ends redraws): a drag in progress;
  a card's "⋯" move menu open; the New task popup open **with typing in it** (`dialog.js`'s dirty rule) — otherwise
  the board behind any popup updates.
- **Whose change counts**: any change this tab did not make itself, the same member's other tabs included (the tab that
  made a change already redraws from it, so its drawn snapshot matches and nothing tints there). Counters therefore need
  no actor. (Designer's call.)
- **The quick look**: the board behind it updates; the popup itself is never redrawn by a tick. If its task changed
  (its version moved) since it was drawn, the popup shows a note at its top, once, in a polite live region: "This task
  was changed since you opened it. Reload it to see the change." with a "Reload" button that redraws the quick look (asking
  "Discard what you've entered?" first when it holds unsaved work, through the existing rule). If the task was
  archived, the note says "This task was archived since you opened it." and offers Close.
- The live region: the board's existing `status_region` says nothing for a tick, except a polite sentence when the
  focused card moved ("<title> moved to <column>.") or was removed ("<title> was archived.").
- Filters (`/tasks/mine`, `/type/<id>`…) are applied to the fresh load exactly as the board's own render applies them.

### Accounts, updating in place

On an accounts revision change `/admin/accounts` redraws **only the rows that differ** (by account id: added, removed,
changed cells), keeping the search, the role chips and the scroll; the same two-second static tint (`.account-row-updated`).
The focus rule is the board's (a removed row's focus goes to the table's caption or the page heading).

- The **Manage popup**, when open on an account that changed (the partner's choice): **everything in it that holds no
  typing is rebuilt to the account's current state** — its facts (Signs in with, Set up, Name history), the permission
  switches (present or not, on or off, as the role now allows), Change role's current value, the attendance number's
  presence (a student's only) and value, and the claim-link offer (asking first once the account is set up). A part
  holding typing (the attendance number typed, Change role moved but not saved, the name form, a stacked confirmation
  or claim-link question) is left exactly as it is. The focus stays on the same control by id when it still exists,
  else goes to the popup's heading. A claim link already shown in it stays shown. If the account was deleted, the
  popup says "This account was deleted." and offers Close.
- The "Create account" result (`#account-created`) is never redrawn by a tick.
- The **Manage page without JavaScript** has no ticks (non-goal).

### Screen readers

Silent by default. The only announcements are the board's focused-card sentences above and the quick look's note. The
bell's and mail icon's accessible names change (they are the button's names), with no live region.

## Tests the builder must include

- Unit: each counter moves for every write kind it covers, and stays put for writes it does not (a comment, a watch);
  the board diff (moved, added, removed, changed, filtered out) as a pure function over two card lists; the accounts row
  diff likewise.
- e2e, two browser contexts (the partner found it so): a second coach's board shows a card moved, added and archived by
  the first within 5 s; the focus on a moved card follows it; a drag in progress is not disturbed; an open quick look
  gets the note and keeps typed text; a coach's Accounts shows a claim (Not set up → Password) within 5 s, with Manage
  open on that account updating its facts; the bell count and the mail icon catch up within 60 s (the test may shorten
  the period through a test-only setting, documented beside `NORTHTOWN_E2E_*`, never set in production); a hidden tab
  (`page.evaluate` overriding `visibilityState` is not enough — use a second page in front, or the script's own test
  hook) does not tick; a signed-out session's tab is retired at a tick.
- The a11y states registry: the board with a tinted card, the quick look with its note, Accounts with a tinted row and
  Manage's deleted-account note, in both palettes.
- The board specs already share the board between workers; the new tests watch only their own coach's `/tasks/mine` and
  their own accounts (search for their stamp), as CLAUDE.md requires.

## Left to the builder

Stored vs derived counters (within the rule above); where the tick's server side lives (one dispatcher in
`northtown_app` handing to the current screen's `live_update()` is the expected shape); the exact ids and the tint's
colour role names; the test-only period override's name.
