# Layout overhaul: the board, the task page, settings, accounts, admin overview, public pages

The partner reviewed screenshots of every page with the seeded test data, listed what felt wrong
(busy pages laid out untidily, the task edit page, board settings, adding a task welded to the
board, the Members page for an admin, left-aligned public text, coach photos of different sizes),
and approved seven mockups on 2026-11-26: the "Site layout mockups" canvas
(https://claude.ai/artifact/4qc6Q4b7otssRWis4ERAZR). This document is what those mockups decided,
plus one change the partner added when approving them (blocker wording and a "holding up" mark).
The partner said: build all of them, in whatever order.

## Why

The site works, but its busiest screens read as one long column of controls in which nothing lines
up, the destructive action is the most prominent button, and things that belong together are far
apart (a Save 300 px from what it saves; a reason box for archiving above the task's title). The
people using it are coaches and students in a robotics room, often on a phone, who need to find one
task or one person quickly and should not delete the wrong account because Delete was the loudest
button in the row.

## Goals (each is one approved mockup, except 2b)

1. **Task board** (mockup "Task board"): a "+ New task" button opposite the heading opens a popup;
   the board itself no longer starts with a form. Each column ends with "+ Add to <column>", which
   opens the same popup with that column chosen. Filters: All / Mine / Unassigned, and Type. Cards
   show title, type chip, due date (red and "Overdue · <date>" when past and not done; "Finished
   <date>" in Done), the blocker mark, and up to three assignees' initials ("+N" beyond). The heavy
   "Move" button becomes a small "⋯" icon button that opens the existing move choices.
   The popup's buttons: "Create and open" (opens the new task, as creating does today) and "Create"
   (stays on the board: the popup closes, the card appears, "Created." is announced). Without
   JavaScript, "+ New task" is a link to `/tasks/new`, the same fields and both buttons. (Your
   call.)
2. **Blockers, worded and marked both ways** (the partner's addition):
   - "Blocked by N" becomes **"1 blocker" / "N blockers"** everywhere it appears (card, task page).
   - A task that is currently holding others up shows **"Holding up 1 task" / "Holding up N tasks"**,
     on its card and on its task page, in a style distinct from the blocker mark. "Currently" means
     the same live rule the blocker count already uses (`live_blockers`): a dependent counts while
     the blocker is not done and the dependent is not archived.
3. **Task page** (mockup "Task page"):
   - Breadcrumb "Task board › <title>"; the heading is the task's title; under it a line with the
     status pill, type chip, the date range, and the blocker / holding-up marks.
   - Top right: "Watching ✓" / "Watch" toggle, and a "⋯" menu holding "Archive this task…", which
     opens a popup asking for the optional reason. The always-visible reason box goes.
   - Two columns at 64 rem and wider, stacked below that (details first, collapsed under "Details"
     on a phone):
     - Main: Title (a field, at the top; the heading shows the saved title), Description with
       Write / Preview tabs; then **Activity**, one feed of comments and
       history in time order, history lines in words with people's names ("Ben Tarrow moved this to
       In progress · Nov 19, 12:20 pm"), and each attachment as its own item at its upload time
       (file name, caption, who, when); then the comment box, with "Attach a file" inside it.
       An attachment stays its own record, not tied to a comment; the separate Attachments list
       goes. (Your call.)
     - Side panel: **Status** (new: a select that acts at once, exactly as Move does — the same
       `move_task`, the same `move_cards` permission, the task goes to the end of that column; a
       viewer without `move_cards` sees the status as text), Type, Start and End as date pickers, Assignees as removable chips plus an
       "Add a person…" field, Blocked by (each blocker with its status; a finished one struck
       through), "+ Add a blocker", Watchers.
   - One sticky bar at the bottom: "Unsaved changes: <fields>", Discard, "Save changes". The fields
     `update_task` saves (title, description, type, dates, assignees) wait for it. Actions that
     already happen at once stay at once: status, watch, archive, blockers, comments, attachments.
     When a save comes back stale, today's "What changed / Theirs / Yours" conflict panel shows
     just above the bar, as it does above Save today. (Your call: one write per action, never a
     save that half-succeeds.)
   - Every date and time on the task page goes through `src/display/` (the reader's order and
     clock). History names people through `auth::display_name_for`, falling back to
     `auth::removed_member_name`; ids stay what is stored.
4. **Board settings** (mockup "Board settings"):
   - Card "What members may do": the five toggles, each with the mockup's one-line explanation,
     and "Save permissions" in the card's footer. Copy, exactly (the "move" line corrected from the mockup, which described dragging the board
     does not have — your call):
     - Move tasks between columns — "Use ⋯ on any card, or Status on the task, to move it."
     - Take an unassigned task — "Add themselves to a task nobody holds yet."
     - Join an assigned task — "Add themselves alongside the people already on it."
     - Remove themselves from a task — "Step off a task they were assigned to."
     - Edit task details — "Change the title, description, type and dates."
     Under the heading: "Coaches and admins can always do all of these."
   - Card "Task types": a table (Type chip | Tasks using it | Edit, Delete…), "+ Add a type" in its
     header. Add and Edit open a popup with Name and Color (`<input type="color">` plus the hex
     text), previewing the chip. "Delete…" asks first and says how many tasks use the type.
     Types can now be renamed and recolored (`update_type` exists).
   - "Change log (N)", collapsed, as a captioned table: When (display format), Who (name), Change
     in words ("Members may remove themselves from a task: Allowed → Not allowed").
5. **My account** (mockup "My account"; today's `/members` for a signed-in person):
   - The page's heading reads "My account" while signed in (instead of the CMS page title; signed
     out it is the CMS title as today), so there is one `h1`. A header card under it: initials,
     the name as its heading, "username · Role · password set|not set · email or no email",
     Sign out; for anyone holding `administer_site`, a "Site admin" link to `/admin` (whose
     Accounts tab reaches the list); for a `manage_users` holder without `administer_site`, a
     "Manage accounts" link to `/admin/accounts` instead.
   - Cards: "Signing in" (whether a password is set, and the existing email address controls —
     add, verify, change, remove — as they work today; no new change-password feature: passwords
     are still set through claim and reset links, your call), "Dates and times", "Task board
     notifications" (the existing two checkboxes and the digest time). With JavaScript the selects
     and checkboxes save as they change and say "Saved."; the email controls keep their own
     buttons; without JavaScript each card has its own Save.
   - The account list and Create account leave this page. The main navigation item for this page
     reads "My account" when signed in, whatever its admin-edited label, and its usual label
     signed out; it updates when someone signs in or out on the page, without a reload. (Your
     call.)
6. **Accounts** (mockup "Accounts"): a new admin screen, `/admin/accounts`, for `manage_users`.
   - "+ Create account" opposite the heading opens a popup (the existing create form; the claim
     link and QR it produces show in the popup).
   - A "Find a person…" search and role chips with counts (All / Students / Coaches / Admins; plus
     any other role present).
   - A table: Name (display name, username under it) | Role badge | Attendance no. (students) |
     Attendance ("Can correct" / "View only" for coaches and admins) | Set up ("Yes", or
     "Not yet: link created <date>"; the header's tooltip: "Whether this person has used their
     claim link to choose a password.") | Manage.
   - Manage opens a popup: role select + "Change role"; attendance number + "Save number" (only for
     a viewer holding `edit_attendance`, as today); the attendance-editing grant (as today);
     "Attendance record" link (students); "New claim link (with QR code)"; and, set apart at the
     bottom with a sentence saying what it does, a red-outlined "Delete account…" that confirms.
     The sentence is true to today's behavior, which does not change: "Removes the account, its
     sign-in, its task assignments and its attendance record." (Correcting the mockup's "Attendance
     history is kept", which was wrong: `attendance_db::purge_user` removes it. Your call.)
   - Without JavaScript, Manage is a link to `/admin/accounts/<id>` holding the same sections, and
     Create account a link to `/admin/accounts/new`.
   - Every rule the current Members rows enforce (who may change whose role, the last-admin guard,
     the grant rules, the claim and QR behaviour) is kept; this moves and regroups them.
7. **Admin overview and tab bar** (mockup "Admin overview"):
   - Tab bar: Overview · Pages · Robots · Sponsors · Events · Media · People · Accounts · Terminals ·
     History · Inbox (N), one row that scrolls sideways on a phone. Every admin screen, including
     `/attendance/terminals`, highlights its own tab.
   - "Needs attention" tiles, each a link: Unhandled messages, Missing images, Unlisted files,
     Unused images, Needs input, "Image list has problems" (today's unreadable / errors flags), and
     Refused terminal entries **in the last 7 days** (derived from the refusals' times, nothing
     stored; your call), each with its count and a one-line explanation. A tile with
     nothing to do is not shown; with none at all, "Nothing needs attention right now." (today's
     sentence).
   - Each worklist the overview used to expand inline moves to its own page, reached from its
     tile, keeping all of today's review popups and actions. "Needs input" is a new list: where
     each NEEDS-INPUT marker is (page and section, robot, …), each linking to its editor.
   - The dashboard's Attendance terminals section moves to the Terminals tab.
   - Below: "Recent changes" (last five, names and display format, "All history") and "Export the
     site's text" (no server path in its copy).
8. **Public pages** (mockup "Public page"):
   - Every content page's title (`h1.page-title`) sits in the same centered container as the
     sections, not at the screen edge.
   - Text no longer hugs the left of a wider section. The public content is one centered column:
     headings, text and forms in a centered reading width (about 62 characters), grids and
     galleries in the wider centered container. A section with body text and exactly one image
     shows them side by side at 64 rem and wider (text 7/12, image 5/12), stacked below that.
   - Coaches: every photo fills the same 4:5 frame (`object-fit: cover`, cropped from the top),
     whatever size was uploaded; cards in a centered grid (`auto-fit`, 200–240 px columns); name
     and role centered; a visible "Email <name>" link with the icon.
   - "Our robots" becomes a compact list of links (name, year) instead of tall cards.

## Non-goals

- A change-own-password feature, and any change to what deleting an account removes.

- The other review findings not mocked up: pages that scroll sideways on a phone outside these
  screens (timeline, Team by day, terminals table), notifications' layout, the timeline's bars,
  dark-mode header and footer, NEEDS-INPUT text and empty image frames on public pages, `/contact`
  being unpublished in the seed, the site-wide button system beyond what these screens use, and
  converting the remaining screens (mail, schedule, timeline, notifications) to `src/display/`.
  They stay listed in `docs/known-issues.md` for later work.
- A phone-only column switcher on the board.
- New permissions, roles or stored data, beyond what the goals above need. (Renaming and
  recoloring types uses `update_type`, which exists; the "holding up" count is derived, never
  stored.)

## Anti-goals

- A destructive action that is the most prominent control near it, or that acts without a
  confirmation naming what it destroys.
- A screen that needs JavaScript to do something it can do today without it.
- British spellings in anything a person reads (color, center, organize, canceled). The existing
  "colour" strings in `src/tasks/settings_view.cpp` go.
- A second copy of a rule that lives in a shared helper (CLAUDE.md, "Shared utilities").

## Constraints

- Everything in CLAUDE.md: `ui::set_plain_text` and the `ui::add_*` text helpers, `ui::add_table`
  with a caption, `ui::form_checkbox`, `ui::modal_dialog` (one per screen, built once on a full
  render, `return_focus_to` when the opener's row is rebuilt), `ui::add_disclosure` for
  `<details>`, `ui::scripted_slot` for script-only controls, `data-dialog-action` rather than
  `Wt::JSlot`, `bookmarkUrl` for links a person may open in a new tab, colour roles and contrast
  pairs for every new colour (the new destructive red is a role in both palettes with its pairs),
  `paths::claimed_prefixes` for any new top-level prefix (none is expected: `/admin/accounts` is
  under `admin`).
- Every new popup, menu, tab, filter state and confirmation gets an `a11y-states.spec.ts` entry;
  every scan in both palettes; no-JS e2e for each form that exists without JavaScript.
- No page scrolls sideways at 390 px on any screen this work touches.
- `/members` keeps working as the sign-in page for signed-out visitors, and as a URL for "My
  account" (bookmarks keep working).

## Approaches

1. **Rebuild each screen inside the existing Wt widgets and helpers** (chosen). Server-rendered,
   the popups on `ui::modal_dialog`, no-JS fallbacks as plain pages, as the attendance work did.
   It is how every screen on the site is built, keeps the no-JS guarantee, and reuses the
   accessibility machinery that already passes the axe gates.
2. Client-side components for the busy screens (board, task page, accounts). Faster to make feel
   slick, but breaks the no-JavaScript rule and duplicates every permission check in the browser.
3. A CSS-only reskin. Cheap, but cannot fix the structural problems (the archive box's place, the
   account rows, the welded add form, Save far from its fields).

## Order (my call)

Board and blockers, then the task page (both share the card and blocker work), then board
settings, then My account and Accounts (one move), then the admin overview and tab bar (which
gains the Accounts tab), then public pages. Each part ends green and is reviewed before the next.

## Left to the builder

File and function names, the exact CSS, how filters are carried in the URL (path segments, as
attendance does, so the no-JS links work), how the popups' no-JS pages share code with the popups
(as `correct_day` does), and which existing tests move with the code they cover.
