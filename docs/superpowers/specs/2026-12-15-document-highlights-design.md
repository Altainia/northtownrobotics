# Highlighting team documents — design

Date: 2026-12-15. Builds on team documents (`2026-12-07-team-documents-design.md`) and the document headings work
(`2026-12-15-sponsors-drag-document-headings-design.md`, Part 2).

## Why

Some documents need the team's attention at a given moment: a travel permission form before a trip, or Team
Guidelines at the start of each school year (for new students, and as a reminder to returning ones). Today a
document sits under its heading on `/documents`, folded closed, and nothing tells anyone to look. A coach should be
able to **highlight** a document so that the people who may open it notice it, once, without the site nagging anyone
who has already looked.

The partner's guiding rule: *make it known that there are highlighted documents, but do not try to steal attention
from someone who has already seen them. Pulling attention is the bell's job, and the bell clears once they've looked.*

## Goals

- A coach or admin highlights a document **Indefinitely**, **For** a span (days or weeks), or **Until** a date.
- `/documents` shows highlighted documents first, in an open **Highlighted** section, and each document still under its
  own heading too.
- While a viewer has any highlighted document they may open, the member area's **Documents** link has a steady glow.
- Someone who has not opened `/documents` since a document they may open became highlighted is told so **in the bell**,
  and that document carries a **dot** on `/documents`; both clear when they open the page.
- **Parents get the bell**, holding only document notices (they have no task board).

## Non-goals

- No email about highlights (no digest entry, no notice mail).
- No history of past highlights, and no History (admin) rows for them.
- No "Highlighted until …" line anywhere a reader sees (the partner judged it useless to the reader). The admin side may
  say when a highlight ends.
- No per-document "mark as seen": opening `/documents` sees everything at once.
- No highlight of a heading; only documents.

## Anti-goals

- **Nothing that moves or pulses.** The link's glow is steady; no animation, at any motion setting.
- No notice for a document the viewer may not open (`documents::may_open` decides, as everywhere).
- No notice when a coach merely changes the end of a highlight already running.
- No "New" wording: the document may be old; what is new is the highlight.

## Who

Highlighting is on Site admin's Documents tab, which is `administer_site`'s: **coaches and admins** (they hold the same
set; `auth::capabilities_for`). Every press re-checks the sign-in and `administer_site`, as the tab's other actions do.
Readers are every signed-in role, as `/documents` already is.

## Approaches considered

**A. Each person's "last looked" time (chosen by the partner).** One stored time per person: when they last opened
`/documents`. Unseen = currently highlighted, openable by them, and highlighted after that time (or they have never
opened the page). Expiry, Stop highlighting and a role change take a document out of the count by themselves, because
the count is derived at read time. It matches "since a user last looked" exactly, and is how the attendance notice
already sits in the bell.

**B. One stored notification row per recipient,** as task notifications are. Gives per-row read marks and a history, but
rows are fixed when written: expiry, stopping, role and document-role changes each need cleanup or people are told
about documents they cannot open or that are no longer highlighted. Rejected.

## Design

### What a highlight is (data)

The `documents` domain moves to **version 2** (it is at its baseline today; `docs` and CLAUDE.md say every migration
meets a populated database, guarded, with the migrator's backup taken first):

- `document.highlighted_at` — UTC time the document **became** highlighted; null when not highlighted. Orders the
  Highlighted section.
- `document.highlight_until` — UTC instant the highlight ends; null for Indefinitely.
- New table `document_highlight_role` — (`document_id`, `role`, `since`, `by_user_id`), unique on (`document_id`,
  `role`): **when the highlight reached each role**, and who caused it. This is what "unseen" is measured against, so
  a role added to a document already highlighted reaches that role's people without telling anyone else again (the
  partner's choice, below). Deleted with the document.
- New table `document_seen` — `user_id` (unique), `seen_at` (UTC): when that person last opened `/documents`.
  Removed with the account (`remove_user`'s cleanup, as the other per-person rows are).

Guards: a `pragma_table_info` check per added column, a `sqlite_master` check for the table; its unique index is made
in the store's opener, as every other index.

**Highlighted now** = `highlighted_at` not null and (`highlight_until` null or now < `highlight_until`). Derived at
every read; nothing runs on a timer. An expired highlight's columns may be left as they are (a read treats it as not
highlighted) until the next highlight or stop rewrites them.

**Becoming highlighted** sets `highlighted_at` to now and writes one `document_highlight_role` row per role ticked on
the document, each `since` = now, `by_user_id` = the coach. That happens when a highlight is saved on a document that is
not highlighted now (never was, was stopped, or has expired; any old role rows are replaced). Saving a highlight on a
document **already highlighted now** changes only `highlight_until` and touches no role row, so it notifies nobody
again. **Stop highlighting** sets both columns to null and deletes the role rows. So re-highlighting Team Guidelines
each autumn (after the last one ended or was stopped) reaches everyone again.

**A role change on a document highlighted now** (the Edit form's "Who can open it", `update_document`, in the same
transaction): each role newly ticked gets a row with `since` = now and `by_user_id` = the editor; each role unticked
loses its row. Roles that stay keep theirs. So ticking Parents on a travel form highlighted a week ago notifies parents
only; unticking and ticking a role again later notifies that role again (accepted). A role change on a document not
highlighted now writes no role rows.

**Unseen** for a viewer = the document is highlighted now, the viewer's own role has a row on it (see "Who sees what"),
that row's `since` is after the viewer's `seen_at` (or the viewer has none), and that row's `by_user_id` is not the
viewer (**nobody is notified of their own highlight or role change**).

### The coach's side (`/admin/documents`)

- Each document row gets **Highlight…** (secondary, small, beside Edit… and Delete…). On a document highlighted now it
  reads **Highlighted…** and the row carries a "Highlighted" state pill (the site's existing pill look), and, for the
  coach only, the end in words ("until Mar 6" or "indefinitely") is allowed in the pill's accessible text or beside it —
  builder's call, kept short.
- It opens one popup, `#documents-highlight-dialog` (built in the screen's constructor like `#documents-dialog`, refilled
  per document), or without JavaScript `/admin/documents/<id>/highlight` (exact compare; anything else under it the 404):

  ```
  Highlight "Team guidelines"
    (•) Indefinitely
    ( ) For   [ 2 ] [ weeks ▾ ]       (days / weeks)
    ( ) Until [ 2027-03-06 ]          through the end of that day
               [Cancel]  [Highlight]
  ```

  On a document highlighted now it opens with its current choice shown (Until with its date; a span chosen with For is
  shown as Until, since only the end is stored) and adds **Stop highlighting** (destructive look is not needed; it loses
  nothing — secondary). Heading: "Highlight “<title>”".
- **For** is a whole number of days (1–365) or weeks (1–52), turned into an end at save: the end of the day that many
  days ahead, in the team's zone. **Until** is a date (`<input type="date">`), meaning through the end of that day in
  the team's zone (`attendance::team_zone()`, UTC when unset). A date before today is refused on the field ("Choose
  today or a later date."); a blank or malformed number or date is refused on its field. Each refusal keeps the typing.
- A save says "Highlighted “<title>”." / "Stopped highlighting “<title>”." as a toast; the list redraws (in a new
  container, as `reload()` does, because of the `<details>` hazard).
- The writes go through `document_db` under its write lock (`write_under_lock`, answering busy / failed as its other
  writes do). A document deleted meanwhile is "That document no longer exists." as other presses on the tab say.
- The choice uses radio buttons; the For and Until inputs show only for their choice with JavaScript (CSS
  `html[data-scripted] :has(:checked)`, as the event editor's parts do), and all show without it (the unchosen ones are
  ignored).

### The reader's side (`/documents`)

- When the viewer may open at least one document highlighted now, the page starts with a **Highlighted** section,
  before the headings: a `ui::add_disclosure`, **open**, `#documents-highlighted`, its summary an `h2`
  "Highlighted" (`#documents-highlighted-heading`) with the visible count " (2 documents)" through
  `ui::disclosure_suffix`, as the headings' folds do. Its look: a light gold surface with a gold left border (new colour
  roles, below). A star before the word is decorative (`aria-hidden`).
- In it, the viewer's highlighted documents, **most recently highlighted first** (`highlighted_at` descending, then
  title), each drawn as on the rest of the page (title link to `/document/<id>`, description, type and size), plus
  "Under <heading>". No end date is shown.
- Each highlighted document also stays under its own heading, drawn the same as before.
- **The dot**: a document highlighted now that is unseen by this viewer (highlighted after their `seen_at`, or no
  `seen_at`) carries a small dot before its title, in the Highlighted section and under its heading alike. The dot is a
  `ui::add_tooltip_beside`-style element: hover or focus shows "Highlighted since your last visit", and a screen reader
  hears those words with the title (visually hidden text, not colour alone). Colour from a role (brand).
- **Opening the page marks it seen**: the render reads `seen_at` first (for the dots), then writes `seen_at = now` for the
  viewer. The write's failure is logged and ignored (the page still renders). The bell and the link are refreshed at once
  (`render_context::refresh_notifications`), so the bell's count drops as the page opens. A reload shows no dots.
- Nothing about highlights is shown to a signed-out visitor (the page is the 404 for them already).

### The Documents link

- In the member area, `#member-documents` gets the class `member-link-highlighted` while at least one document
  highlighted now is **counted** for the viewer (their own role ticked), seen or not. It is removed when none is.
- Look: a **steady** soft gold glow and a light gold fill behind the link text (new roles: the fill, the glow, and the
  text on the fill as a contrast pair at 4.5:1 in both palettes). **No animation.** Under `forced-colors`, an outline in
  `Highlight`/`CanvasText` instead of the glow.
- Accessible name: "Documents, N highlighted" (the visible word plus visually hidden ", N highlighted", through
  `ui::set_link_label` or equivalent); plain "Documents" with none.
- Re-evaluated on every refresh the member area already does (navigation, `refresh_notifications`), not live; live
  updates are the separate "Dynamic site updates" future work.

### The bell

- **Everyone signed in gets the bell**: `tasks::session_wants_notification_badge` becomes "signed in" (every role). The
  bell's sources are: task notifications (only for `use_task_board`, as now), the attendance notice (students, as now),
  and a new **document notice** source (every role).
- The document notice is one row in the bell's panel when the viewer has unseen highlighted documents they may open:
  "Documents: N highlighted since your last visit", a page link to `/documents` (`ui::page_link`). It counts into the
  bell's number and its accessible name ("Notifications: 2 documents highlighted since your last visit", combined with
  the others as `notification_badge_name` already combines parts; a singular for 1). It clears only by opening
  `/documents` (no "mark read" of its own). It follows the attendance notice's pattern
  (`widgets/attendance_notice.hpp`, injected into `notification_badge`).
- **"View all notifications"** (`#notifications-view-all`) is shown only to a `use_task_board` holder; for anyone else
  `/notifications` is the 404 and the link is not drawn. A parent's panel with nothing in it says the bell's existing
  empty sentence.
- The member-area focus rules (`member_area_focus.hpp`) already include the bell; a parent now has one, which they must
  handle (the bell shown for every signed-in role).

### Who sees what (the partner's choice for coaches)

`documents::may_open` lets an `administer_site` holder (coach, admin) open every document, so two predicates are used:

- **Listed** (the Highlighted section): every document highlighted now that `may_open` allows. A coach therefore sees
  every highlight in the section, as they see every document on the page.
- **Counted** (the bell's document notice, the dot, the Documents link's glow): only documents highlighted now whose
  roles include **the viewer's own role** (the role bit, never `administer_site`), and, for the bell and dot, unseen as
  above. A coach is not nagged about a Students-only form; their section still lists it, with no dot.

For a student, mentor or parent the two are the same set. A role change takes effect at the next refresh with no
cleanup.

## Colour roles (four edits each, per CLAUDE.md)

New roles in both palettes: the highlight surface (Highlighted section, link fill), its border/glow colour, and text on
the surface as a contrast pair (4.5:1); the dot uses the brand role on the page surface (a `ui` pair, 3:1). No raw
colours.

## Testing on the shared e2e server (builder's note, settled by the designer)

A highlight changes the bell and the Documents link of everyone it counts for, on a server eight workers share. So the
highlight specs and a11y states use **documents ticked for the Parent role only**, read by **their own parent accounts**:
parents had no bell before this work, no other spec asserts on a parent's bell, and coaches, students and mentors are
not counted for a Parent-only document. Their fixtures are removed when the spec ends (as `document-fixtures.ts` does),
so `serial-after-all/empty-documents.spec.ts` still finds none. The role-change case adds Mentor to such a document
only for a mentor account of its own, then removes the document. An existing spec that names the `#member-documents`
link exactly must tolerate ", N highlighted" only if it signs in as a parent; the builder checks.

## Tests the builder must include

- Unit: highlighted-now derivation (indefinite, until in the future, until passed, stopped); becoming highlighted vs
  changing the end; a role added while highlighted reaches only that role, a role removed loses its row, a role change
  while not highlighted writes none; one's own highlight is never unseen for oneself; a coach counts only Coach-ticked
  documents but lists all; For → end-of-day in a zone (including a DST change day); Until today accepted, yesterday refused;
  unseen count by role (`may_open`) and by `seen_at`; seen marking; account removal deletes `document_seen`; migration
  from a v1 database with rows (columns added, data kept, backup taken).
- e2e: a coach highlights (each of the three choices) and stops; a parent sees the link's class, the
  section, the dot and the bell row, then open `/documents` and the bell clears and the dots go (link stays); a
  document whose roles exclude the parent is never counted for them; without JavaScript the highlight page works; a
  parent's bell has no "View all notifications".
- `a11y-states.spec.ts` entries (scanned in both palettes): the highlight popup, its no-JS page, `/documents` with a
  Highlighted section and dots, the bell open with a document notice (a parent's), the glowing link.
  New states take the lane of the documents states.
- Builder's note (2026-12-16): the student cases are unit-tested only (`test_document_highlight.cpp`): a Students
  highlight on the shared e2e server would ring every student's bell, which other specs assert exactly.
- `no-sideways-scroll.spec.ts`: `/admin/documents/<id>/highlight` in its list.
- `test_switch_system` / `test_button_system` gates stay green (radios are not checkboxes; buttons through
  `ui::add_button`).

## Left to the builder

The exact ids beyond those named; the pill's wording for the end on the admin side; the dot's size; whether the
document notice source lives in `src/documents/` or `src/widgets/`; the order of the bell's parts.
