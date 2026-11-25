# Admin navigation and the inbox — design

Sub-project 11. It comes from the partner's test drive of sub-project 10, and every item below is
the partner's own request unless marked "my call".

## Intent

The admin area has two kinds of work. Maintaining the site is editing pages, robots, sponsors,
events and media. The inbox is answering people. Today they are mixed together:

- the Inbox is one tab among the maintenance tabs;
- "At a glance" mixes content counts nobody acts on with real to-dos;
- a new contact message is only noticed by someone who happens to open the inbox.

Several people can read the inbox, so a message must not go unnoticed just because one person
saw it and decided it wasn't theirs to answer.

**Success:** a coach sees at once what needs doing. That means new contact messages in the bell,
unhandled ones on the Inbox tab, and site to-dos on the Overview. Nothing they must act on is
hidden behind a count that means nothing.

## Goals

1. **The Inbox tab stands apart** from the site-maintenance tabs, at the end of the tab bar. Its
   label carries the number of unhandled messages.
2. **Handled / Unhandled.** Handling a message is shared and explicit: whoever reads it marks it
   handled, whether or not a reply was sent. The flag already exists (`contact_submission.handled`,
   `contact_db::set_handled`); this work renames it and makes it the Inbox tab's default view.
3. **Read is per person.** Opening a message marks it read for the person who opened it, and only
   for them.
4. **The bell gets a "Contact messages" group.** Each eligible person sees their *new* messages:
   unhandled, with no read mark of theirs. **Once a message is handled it is new to nobody**,
   whoever has or hasn't read it.
5. **"At a glance" shows only work.** Only the rows with something to do, and one sentence when
   none has anything.
6. **The tab hover no longer shifts its neighbours.**

## Non-goals

- Replying from the site. Replies happen in people's own mail, as today.
- Assigning a message to a person.
- Email notifications for new messages. The contact digest from sub-project 5 is unchanged.
- Read marks for anything but contact messages.
- Coach photos. That is the next sub-project.

## Anti-goals

- **A message that silently stops counting.** No state may make an unhandled message invisible to
  everyone. The Inbox tab always lists every unhandled message, read or not, for everyone.
- **The bell nagging about handled work.** A handled message never counts as new.
- **A read mark that tells anyone who has read what.** Read marks only drive your own "New" and
  your own bell. No screen shows who has read a message.

## Approaches

- **A read-mark table in the contact domain (chosen).** A new table holds one row per person per
  message they have opened. "New for me" is a query: unhandled and no mark of mine. The bell asks
  `contact_db` for it.
- **Contact messages delivered as task-board notifications.** Rejected:
  - it couples the inbox to the task board;
  - an admin added later never sees messages that arrived earlier;
  - handling a message would mean finding and deleting a notification row for every reader.
- **A single shared "read" flag.** Rejected by the partner. One person glancing at a message
  would hide it from every other coach's bell, and Handled already says "someone dealt with it".

## Design

### 1. Data (`src/contact/`)

- **New table `contact_read`:** `user_id` (bigint, the auth user's id), `submission_id`
  (references `contact_submission`), `read_at` (datetime). One row per (user, submission), with a
  unique index on that pair.
  - Deleting a submission deletes its read rows in the same transaction.
  - Deleting a user deletes their read rows. *My call, from the builder check:* the task board
    purges only assignments, but read marks are the person's own data, so contact is stricter.
    `user_db` has one hook slot today (`set_assignment_purge_hook`, installed in
    `northtown_app.cpp`). Generalise it to a list of removal hooks, and add the contact purge as a
    second hook. Like the first, it runs on the session it is given, inside `remove_user`'s
    transaction.
- **Migration.** This is the contact domain's first real migration: version 2 creates the table,
  through `db::open_domain` / `db::migrator::run`.
  - The guard is on `sqlite_master` (`select count(*) from sqlite_master where type='table' and
    name='contact_read'`), the same pattern as tasks v4.
  - A fresh database gets the table from `createTables()`.
  - CLAUDE.md's "Two domains carry real migrations" paragraph becomes three, naming this one.
- **`contact_db` gains:**
  - `void mark_read(long long submission_id, long long user_id)`: idempotent. *My call:* one
    `INSERT OR IGNORE` against the unique index, which is atomic on its own. No immediate
    transaction is needed, and `contact_db` keeps its plain connection.
  - `std::size_t new_count_for(long long user_id)`: unhandled, with no read mark of this user's.
  - `std::vector<contact_notice> newest_new_for(long long user_id, std::size_t limit)`: the
    newest `limit` of the same set, newest first, as id, subject and `received_at` only (no
    body), limited in SQL. The bell asks on every page, so it takes `new_count_for` for its
    number and the newest five of these for its rows, never every new message whole.
  - `bool is_read_by(long long submission_id, long long user_id)`, for the list's "New" marker.
  - `unhandled_count()` keeps its name. The wording change is UI-only.
- **Tier.** A read mark holds ids and a time, no person-identifying text. It sits in
  `northtown.db` beside the submissions, which already live there. The do-not-delete warning in
  CLAUDE.md gains "every contact read mark".

### 2. The Inbox tab (`src/admin/inbox_view.cpp`, `admin_shell`)

**Placement.** The tab stays in the same `admin_shell` sub-nav, but last and visually set apart:
pushed to the far end of the bar (`margin-inline-start: auto`). When the bar wraps on a narrow
screen, Inbox starts the new row. It stays in the same `<nav>` list, so keyboard order and screen
readers are unchanged.

**Label.** The count is spelled out in words:
- "Inbox (N unhandled)" when there are unhandled messages;
- "Inbox" when there are none.

**List.**
- The default view is unhandled messages, newest first. Each row unread by the viewer carries
  a "New" tag, as text, not colour alone.
- A link, "Show handled messages too", switches to the full list at **`/admin/inbox/all`**, with
  "Show only unhandled messages" to come back. *My call:* Wt's internal paths carry no query
  string. `all` is not a number, so it cannot collide with `/admin/inbox/<id>`.
- With no unhandled messages: "There are no unhandled messages." plus the link.

**Wording.**
- "Needs a reply" becomes **"Unhandled"** everywhere, and the status shows "Unhandled" or
  "Handled".
- The toggle buttons read **"Mark as handled"** and **"Mark as unhandled"**.
- Announcements: "Marked as handled." / "Marked as unhandled."
- The help copy at the top of the list says that handled means dealt with, by a reply or by
  deciding none is needed, and that it is shared with everyone who reads the inbox.

**Opening a message** (`/admin/inbox/<id>`) calls `mark_read` for the viewer before rendering.
The opener's own bell must not go on counting the message they are reading. Today the badge
refreshes before the screen is dispatched, so the detail screen asks for a badge refresh after
`mark_read`, through a callback in `render_context` or the equivalent. *My call:* this beats
reordering every page's refresh.

### 3. The bell

- **Who sees it.** The bell appears, as today, for sessions that pass
  `tasks::session_wants_notification_badge`. Every role holding `administer_site` (coach,
  admin) also holds `use_task_board`, so every inbox reader already has a bell.
  - *My call:* no bell is built for a no-task-board inbox reader, since the case can't happen.
    A unit test pins the assumption (every role with `administer_site` has `use_task_board`), so a
    future role that breaks it fails loudly.
  - The contact group shows only when the session may read the inbox. It is re-checked on each
    refresh, as the task half's authorisation already is.
- **Layering.** *My call:* `src/tasks` must not depend on `src/contact`. `notification_badge`
  gains an injected source for the contact group, a callable returning the viewer's new messages
  (or nothing when not permitted). `northtown_app.cpp` wires it from `contact_db`.
- **The panel.** It gains a group headed **"Contact messages"**, listing up to five new messages
  newest first, each linking to `/admin/inbox/<id>`. Each row shows the subject, or "(no
  subject)", and when it arrived.
  - The sender's name is tier 2, but it is shown only inside the admin, exactly as the inbox list
    already shows it, so including it is acceptable. *My call:* subject and time only. The panel
    sits in the site header on every page, so it is kept to the minimum.
  - Below the rows sits a link, "Open the inbox".
  - **Long subjects** (the partner's request) stay on one line and end in an ellipsis. Use CSS:
    `white-space: nowrap; overflow: hidden; text-overflow: ellipsis`, with `min-width: 0` on the
    flex or grid child so it can actually shrink. The time stays visible beside it, never pushed
    out.
    - The full subject stays in the DOM, so a screen reader reads all of it.
    - No `title` attribute, per CLAUDE.md's icon rule. The whole subject is one click away on the
      message itself.
    - The panel's width stays fixed, so a long subject never widens it.
    - Tests: a unit or e2e case with a 300-character subject. The row's height equals a one-line
      row's, its `scrollWidth` exceeds its `clientWidth`, and the panel's width is unchanged.
- **The count.**
  - The bell's visible number is task unread plus contact new.
  - Its spoken name names both, e.g. "Notifications: 3 unread, 1 new contact message". When a half
    is zero, its part is left out. When both are zero, it keeps the existing zero sentence.
  - The empty panel keeps its existing sentence when both halves are empty.
- **Freshness.** The same per-request refresh the task half already uses. No push, no polling.

### 4. "At a glance" (`dashboard_view.cpp`)

- **Rows removed:** Pages, Robots, Sponsors, Events, and "Contact messages needing a reply" (which
  moves to the Inbox tab's label).
- **Rows kept**, each shown only when its count is above zero:
  - "Images referenced but missing";
  - "Image files not in the image list";
  - "Unused images";
  - "NEEDS-INPUT markers".
- The kept rows keep their ids (`count-unresolved`, `count-orphans`, `count-unused`,
  `count-needs-input`), so tests and anchors keep working.
- **Empty.** When every kept row is zero, the table is not rendered and the section shows "Nothing
  needs attention right now." (id `dashboard-glance-empty`).
  - The worklists below render as today, already empty.
  - **Live updates.** *My call:* the glance is one section, rebuilt whenever a worklist changes on
    the page. A review popup can lower a count, and an adopt can raise one (a new unused image),
    so rows can disappear, reappear, and the empty sentence can come or go. Polite announcement
    only.
  - **An unreadable image list** is itself a to-do. *My call, from the builder check:* the image
    rows can't be counted then, so instead of the empty sentence the section shows a row "The
    image list can't be read", linking to `/admin/media`. Otherwise a broken `manifest.json` would
    read as "nothing needs attention", which breaks the anti-goal.
- **Accessibility.** The table's caption changes from "Content at a glance" to "What needs
  attention" (*my call*). It keeps the row headers and "How many".

### 5. Tab hover

The admin sub-nav (`_admin.scss`) bolds a tab on `:hover` and on `.is-active`, which widens it.
The task board's `.tasks-nav` (`_tasks.scss`) has the same rule and gets the same fix. No bold
focus style is added. The fix is a
hidden bold copy of the label (`::after { content: attr(data-label); font-weight: bold; height:
0; visibility: hidden; overflow: hidden; display: block }`) that reserves the bold width.
`data-label` is set to the link text server-side. *My call:* this standard technique keeps the
bold. Dropping the bold would also fix it, but would remove the hover cue.

### Accessibility and tests

- **a11y states:**
  - the Inbox list with a "New" row;
  - the Inbox list showing handled messages;
  - the empty Inbox list;
  - the bell panel open with a contact group;
  - "At a glance" in its empty state.
  - Every scan runs in both palettes.
- **Unit tests:**
  - `contact_db` read marks:
    - idempotent `mark_read`;
    - `new_count_for` excludes handled messages, including ones the user never read;
    - per-user independence;
    - deleting a submission removes its marks.
  - The migration on a pre-existing database: the version moves 1 → 2, the table exists, nothing
    is lost, and running it twice is a no-op.
  - Inbox wording and the default view.
  - The bell's spoken name for each combination of halves.
  - At a glance: each row's presence, and the empty sentence.
- **E2e tests:**
  - With two coach sessions, a new contact message shows in both bells. One opens it, and only
    the other's bell still counts it. The first marks it handled, and neither bell counts it.
  - The Inbox tab's label count and the "Show handled messages too" round trip.
  - A hover over each admin tab leaves every other tab's bounding box unchanged.

## Left to the builder

- Where the read-mark cleanup on user removal hooks in, matching how the tasks domain cleans up a
  removed member.
- The bell panel's exact group order: contact messages first, *my call*, since they come from
  outside the team.
- CSS details for the Inbox tab's separation (a divider or spacing), using existing roles only.
