# Admin navigation and the inbox Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The Inbox becomes its own tab, listing unhandled messages. Contact messages get
per-person read marks and their own group in the bell. "At a glance" shows only work. Admin
tabs no longer shift on hover.

**Architecture:** A new `contact_read` table and its migration live in the contact domain.
`contact_db` answers "new for this user". The bell takes the contact group through an injected
callable, so `src/tasks` never includes `src/contact`. The inbox and dashboard screens change in
place.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, SCSS, Catch2 + `Wt::Test`, Playwright + axe.

**Spec:** `docs/superpowers/specs/2026-11-25-admin-inbox-design.md`. Read it before each task;
it is the authority.

## Global Constraints

- **Branch.** Work on `feat/admin-inbox`, made from `main` after this plan is committed. Build with
  `cmake --build build -j8`, never a bare `-j`.
- **Never** use `pkill -f` / `pgrep -f` with a pattern that is in your own command line. Never
  touch `media/`, `northtown.db` or any Docker container. **Never delete `northtown.db`.**
- **Exact copy:**
  - "Inbox (N unhandled)" / "Inbox"
  - "Unhandled" / "Handled"
  - "Mark as handled" / "Mark as unhandled"
  - "Marked as handled." / "Marked as unhandled."
  - "New"
  - "Show handled messages too" / "Show only unhandled messages"
  - "There are no unhandled messages."
  - "Contact messages" / "Open the inbox" / "(no subject)"
  - "Nothing needs attention right now."
  - "The image list can't be read"
  - "What needs attention"
  - The bell's name: "Notifications: <a> unread, <b> new contact messages". "message" is singular
    when b is 1. A part that is zero is left out, giving "Notifications: 3 unread" or
    "Notifications: 1 new contact message". Both zero keeps the existing zero sentence.
- **Ids kept:** `count-unresolved`, `count-orphans`, `count-unused`, `count-needs-input`.
  **New:** `dashboard-glance-empty`.
- **The handled-messages URL** is `/admin/inbox/all`.
- **Migrations.** The contact migration is version 2, guarded on `sqlite_master`. It goes through
  `db::open_domain`, never by creating tables before migrating.
- **Text.** All text goes through the `ui::` helpers. Status goes through `status_region`. There
  are no raw colours.
- **a11y states.** Every click-only or data-only state gets an `a11y-states.spec.ts` entry, and
  every scan runs in both palettes.
- **E2e hygiene.** An e2e test that creates a contact message or an image removes it in a
  `finally`.
- **Mutation-check every new test.** `touch` a file after restoring it.

## Review Focus

1. **A message handled by someone who never read it.** It must drop out of everyone's bell,
   including the bell of the person who handled it. Task 1's `new_count_for` test, and Task 3's
   two-session e2e.
2. **Upgrading an existing database** (contact at version 1, real submissions present). After the
   upgrade, no submission is lost, and a second run does nothing. Task 1.
3. **A user removed while their read marks exist.** The marks are gone, and `remove_user` still
   succeeds inside its single transaction. Task 1.
4. **A 300-character subject in the bell.** It stays one line, ends in an ellipsis, leaves the time
   visible, and does not widen the panel. Task 3.
5. **An adopt on the dashboard that creates the first unused image after the empty sentence was
   showing.** The glance table reappears with that row. Task 4.

---

### Task 1: Read marks in the contact domain

**Files:**
- Modify: `src/contact/contact.hpp` (record and mapping), `src/contact/contact_db.{hpp,cpp}`, and
  `src/auth/user_db.{hpp,cpp}` (removal hooks)
- Modify: `src/northtown_app.cpp` (hook installation), `src/main.cpp` if hooks are installed
  there, and CLAUDE.md (the migrations paragraph and the do-not-delete list)
- Test: `tests/test_contact_db.cpp` (create it if absent; register it in `tests/CMakeLists.txt`),
  `tests/test_user_db.cpp`

**Interfaces:**
- Produces, in `contact_db`:
  - `void mark_read(long long submission_id, long long user_id);`
  - `std::size_t new_count_for(long long user_id);`
  - `std::vector<contact_submission_entry> new_for(long long user_id);` (newest first)
  - `bool is_read_by(long long submission_id, long long user_id);`
- Produces, in `user_db`:
  `void add_removal_hook(std::function<void(long long user_id, Wt::Dbo::Session& session)> hook);`.
  It replaces `set_assignment_purge_hook`. Every hook runs, in order, on the given session inside
  `remove_user`'s transaction. Move the existing caller to it.
- Produces: the static helper `static void contact_db::purge_reads_of(long long user_id,
  Wt::Dbo::Session& session)`. It runs raw `delete from contact_read where user_id = ?` on the
  session it is given.

- [ ] **Step 1: Write the failing tests.**
  - "mark_read is idempotent": calling it twice leaves one row, and `is_read_by` is true.
  - "new_for excludes handled messages, read or not": submissions A (unhandled) and B (handled).
    User 1 has read neither. `new_count_for(1) == 1`. `set_handled(A, true)` →
    `new_count_for(1) == 0`.
  - "read marks are per user": user 1 reads A. Then `new_count_for(1) == 0` and
    `new_count_for(2) == 1`.
  - "new_for is newest first".
  - "deleting a submission deletes its read marks": a raw count of `contact_read` rows for it is
    0.
  - "the contact domain migrates 1 → 2 in place": build a version-1 database (the current schema
    with its version stamp) holding two submissions. Open it with the new code. The version is 2,
    `contact_read` exists, both submissions survive, and reopening leaves the version at 2 with
    no error.
  - `test_user_db`: "removing a user runs every removal hook in its transaction". Two hooks both
    run, and `remove_user` succeeds. With the contact purge hook installed on a database holding
    marks for that user, the marks are gone.
- [ ] **Step 2: Run them and confirm they fail.** `ctest --test-dir build -R "contact_db|user_db"`
- [ ] **Step 3: Implement** the record (`contact_read`: user_id, submission, read_at), the unique
  index on (user_id, submission), the migration v2 with its `sqlite_master` guard, and the
  functions above. `mark_read` is one `INSERT OR IGNORE`. The removal-hook list replaces the single
  slot.
- [ ] **Step 4: Run all of `ctest`.** Everything passes.
- [ ] **Step 5: Docs.** In CLAUDE.md:
  - "Two domains carry real migrations" becomes three, and names contact v2 (`contact_read`,
    `sqlite_master` guard).
  - The do-not-delete list gains "every contact read mark".
- [ ] **Step 6: Commit.** `feat(contact): per-person read marks, contact migration v2`

### Task 2: The Inbox tab, its wording, and tab hover

**Files:**
- Modify: `src/admin/inbox_view.{hpp,cpp}`, `src/admin/admin_shell.{hpp,cpp}` (the label count,
  the `/admin/inbox/all` route, `data-label`)
- Modify: `src/widgets/render_context.hpp` (add `std::function<void()> refresh_notifications;`),
  wired in `northtown_app.cpp`
- Modify: `resources/scss/_admin.scss`, `resources/scss/_tasks.scss`, and the tasks sub-nav source
  (`data-label`)
- Test: `tests/test_admin_shell.cpp` (inbox cases), `e2e/specs/admin.spec.ts`,
  `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 1's `mark_read`, `is_read_by`.
- Produces: `render_context::refresh_notifications`, called by the inbox detail after
  `mark_read`.

- [ ] **Step 1: Write the failing tests.**
  - **Unit:**
    - "the Inbox tab label counts unhandled messages": "Inbox (2 unhandled)", and "Inbox" with
      none.
    - "the Inbox list shows only unhandled messages by default, with a New tag on ones the viewer
      hasn't read".
    - "/admin/inbox/all lists handled ones too, and links back".
    - "the empty list says There are no unhandled messages."
    - "the detail page says Unhandled / Handled, and toggles with Mark as handled / Mark as
      unhandled".
    - "opening a message marks it read for the viewer and calls refresh_notifications once".
  - **E2e:**
    - The label count, and the all/unhandled round trip.
    - "hovering any admin tab leaves every other tab's bounding box unchanged": compare
      `boundingBox()` of every tab before and while hovering each tab in turn.
    - The same check on the task board's sub-nav.
  - **A11y states:** "inbox with a New row", "inbox showing handled messages" and "empty inbox".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement.**
  - Separate the tab with `margin-inline-start: auto` on the Inbox item, using roles only.
  - Reserve the bold width with `::after { content: attr(data-label); font-weight: <the bold
    weight>; display: block; height: 0; visibility: hidden; overflow: hidden; }` on both sub-navs.
  - `data-label` is set server-side to the link text.
- [ ] **Step 4: Run all of `ctest` and all of `cd e2e && npm test`.** Everything passes.
- [ ] **Step 5: Commit.** `feat(admin): Inbox tab of its own; Handled/Unhandled; tabs keep their
  width on hover`

### Task 3: Contact messages in the bell

**Files:**
- Create: `src/widgets/contact_notice.hpp`, holding
  `struct contact_notice { long long id; std::string subject; Wt::WDateTime received_at; };`
- Modify: `src/tasks/notification_badge.{hpp,cpp}`, `src/northtown_app.cpp`,
  `resources/scss/_tasks.scss` (or wherever the panel's styles live)
- Test: `tests/test_notification_badge.cpp` (or the existing badge test file),
  `tests/test_capabilities.cpp` (or the existing roles test), `e2e/specs/tasks.spec.ts` or
  `admin.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 1's `new_for(user_id)`; Task 2's `refresh_notifications`, which calls the badge's
  `refresh()`.
- Produces: the `notification_badge` constructor gains
  `std::function<std::vector<contact_notice>()> contact_source`. An empty function, or an empty
  result, means no contact group. `northtown_app.cpp` supplies a lambda that returns
  `new_for(user)` mapped to `contact_notice` when the session holds `administer_site`, and
  nothing otherwise, re-checked on every call.

- [ ] **Step 1: Write the failing tests.**
  - "every role with administer_site also has use_task_board": loop over every role in
    `role.hpp`.
  - "the bell's name names both halves": cover (3,1), (3,0), (0,1) and (0,0) with the exact
    sentences from the Global Constraints.
  - "the visible count is task unread plus contact new".
  - "the panel shows a Contact messages group first, up to five rows, each linking to
    /admin/inbox/<id>, with subject or (no subject) and time, then Open the inbox".
  - "no contact group when the source returns nothing".
  - **E2e (two coach contexts):**
    - Submit a contact message, and both bells count it.
    - Coach A opens it: A's bell drops it on that same page, and B's still counts it.
    - A marks it handled: neither bell counts it.
    - Clean up in `finally`.
  - **E2e (long subject):**
    - A 300-character subject.
    - The row's height equals a short-subject row's.
    - The subject element's `scrollWidth > clientWidth`.
    - The time element is visible.
    - The panel's width equals its width with a short subject.
  - **A11y state:** "bell panel with a contact group".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement.**
  - Lay out each row as a grid or flex row. The subject gets `min-width: 0; white-space: nowrap;
    overflow: hidden; text-overflow: ellipsis`, the time keeps its intrinsic width, and the
    panel's width is fixed.
  - No `title` attribute.
- [ ] **Step 4: Run all of `ctest` and all of `cd e2e && npm test`.** Everything passes.
- [ ] **Step 5: Commit.** `feat(bell): new contact messages, per person, in the notification
  bell`

### Task 4: "At a glance" shows only work

**Files:**
- Modify: `src/admin/dashboard_view.cpp`
- Test: `tests/test_admin_shell.cpp` (dashboard cases), `e2e/specs/admin.spec.ts`,
  `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: the dashboard's existing image worklists and their sync functions
  (`sync_after_adoption` and its siblings).
- Produces: a private `rebuild_glance()`, called at build time and from every worklist sync.

- [ ] **Step 1: Write the failing tests.**
  - "At a glance has no Pages, Robots, Sponsors, Events or contact rows".
  - "a row appears only when its count is above zero, keeping its id".
  - "the table's caption is What needs attention".
  - "all zero shows Nothing needs attention right now. (id dashboard-glance-empty) and no table".
  - "an unreadable image list shows The image list can't be read, linking to /admin/media, and
    never the empty sentence".
  - "resolving the last item from a review removes its row, and the empty sentence appears".
  - "an adopt that creates the first unused image brings the table back with Unused images"
    (Review Focus 5).
  - **E2e:** the existing dashboard count assertions are updated to the new rows.
  - **A11y state:** "At a glance empty".
- [ ] **Step 2: Run them and confirm they fail.**
- [ ] **Step 3: Implement** `rebuild_glance()`. It clears and refills one container. A change is
  announced through the dashboard's existing status region, politely.
- [ ] **Step 4: Run all of `ctest` and all of `cd e2e && npm test`.** Everything passes.
- [ ] **Step 5: Docs.** CLAUDE.md gains a sub-project 11 status sentence, and its spec in the
  "Read before changing anything" list. Lines stay at 100 columns or less.
- [ ] **Step 6: Commit.** `feat(admin): At a glance lists only what needs attention`
