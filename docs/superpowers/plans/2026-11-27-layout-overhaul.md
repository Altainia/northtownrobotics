# Layout Overhaul Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build the seven approved layout mockups — task board, task page, board settings, My account, Accounts, admin overview, public pages — plus the "N blockers" / "Holding up N tasks" marks.

**Architecture:** Each screen is rebuilt inside the existing Wt widgets and shared helpers (`ui::modal_dialog`, `ui::add_disclosure`, `ui::add_table`, `ui::scripted_slot`, `src/display/`), server-rendered, with a plain page as the no-JavaScript path of every popup, as `src/attendance/correct_day.cpp` does. No new stored data; the "holding up" count is derived.

**Tech Stack:** C++23, Wt 4.15 (Dbo/SQLite), Catch2, Playwright + axe-core, Sass.

**Spec:** `docs/superpowers/specs/2026-11-27-layout-overhaul-design.md` — read it whole. The mockups it implements are HTML sources, the visual reference for every task: `/tmp/claude-1000/-home-altainia-code-northtownrobotics/6bd4ac5f-768e-4033-9a00-4b1eac35237b/scratchpad/sitemock/project/` (`Main.dc.html` = task board, `TaskEdit`, `BoardSettings`, `MyAccount`, `Accounts`, `PublicPage`, `AdminOverview`). Copy in the spec wins over copy in a mockup.

## Global Constraints

- Build only with `cmake --build build -j8`; never a bare `-j`. Never rebuild while an e2e server runs. Never `pkill`/`pgrep -f` with a pattern from your own command line.
- American spelling in everything a person reads: color, center, organize, canceled, gray. Never colour/centre.
- Everything in CLAUDE.md: `ui::set_plain_text` and `ui::add_*`; `ui::add_table` with a caption; `ui::form_checkbox`; `ui::modal_dialog` (one per screen, built once on a full render, `return_focus_to` when the opener's row is rebuilt); `ui::add_disclosure` for `<details>`; `ui::scripted_slot` for script-only controls; `data-dialog-action`, never `Wt::JSlot`; `bookmarkUrl` for links a person may open in a new tab; colour roles and contrast pairs (four-edit rule) for every new color; tooltips through the icon helpers (no `title` attribute).
- No destructive action is the most prominent control near it; each confirms, naming what it destroys.
- Every screen works without JavaScript; every popup has a plain-page path.
- No page this work touches scrolls sideways at 390 px.
- Every control that appears after a click, toggle, setting or filter gets an `e2e/specs/a11y-states.spec.ts` entry; every scan in both palettes (`scanBothSchemes`).
- Dates and times on every screen this work touches go through `src/display/` and `render_context::formats`.
- Names of people come from `auth::display_name_for`, with `auth::removed_member_name` as the fallback; stored ids do not change.
- No new tables or columns.
- New unit tests are seen to fail before they are trusted; `touch` a restored file before rebuilding.
- Commits end with the `Co-Authored-By:` trailer for the model doing the work.

## Review Focus

1. A filter, a popup or a page reached by a full page load (not an Ajax link) works the same — the class of bug `Wt::JSlot` caused. Every task's e2e opens its screen with `page.goto` at least once. (All tasks.)
2. A viewer with fewer permissions (a student; a coach without `edit_attendance`; a member without `move_cards` or `edit_details`) sees no control they cannot use, and a crafted no-JS post to it is refused. (Tasks 2, 3, 5, 7.)
3. Long, non-ASCII names and titles ("Zoë Ñúñez-Østergaard Abernathy-Wolfeschlegelsteinhausen") keep each screen within 390 px and do not break the chips, badges or table cells. (Tasks 2, 3, 7, 9.)
4. Two people editing at once: a stale save on the task page shows the conflict panel above the bar and loses nothing typed; a Manage popup acting on an account another admin just changed or deleted reports it instead of throwing. (Tasks 3, 7.)
5. Empty states: a board with no tasks or no match for a filter, a task with no activity, an Accounts search with no match, an overview with nothing to do — each says so in a sentence. (Tasks 2, 4, 7, 8.)

---

### Task 1: Blocker marks, both ways, and the destructive color

**Files:**
- Modify: `src/tasks/task_db.{hpp,cpp}` (a derived count), `src/tasks/board_view.cpp`, `src/tasks/task_editor.cpp` (the marks only; layout is Task 3), `resources/scss/_variables.scss`, `resources/scss/_contrast.scss` (if pairs live there), the tasks SCSS partial, `tests/js/test_contrast.mjs`
- Test: `tests/test_task_db.cpp` (or the blockers test), `tests/test_board_view.cpp` (or wherever board badges are tested), `e2e/specs/tasks.spec.ts`

**Interfaces:**
- Produces: `std::map<long long, int> tasks::task_db::holding_up();` — for each task currently blocking at least one other, how many (the live rule `live_blockers` uses, inverted: blocker not done, dependent not archived). `std::string tasks::blocker_mark(int n)` → `"1 blocker"` / `"N blockers"`; `std::string tasks::holding_up_mark(int n)` → `"Holding up 1 task"` / `"Holding up N tasks"`. Colour roles `danger` (text/border on page and surface, both palettes) and `holding-up` (the holding-up badge), each with contrast pairs.

- [ ] **Step 1: Failing tests** — `holding_up` with A blocking B and C (both live) is `{A: 2}`; after B is archived `{A: 1}`; after A is done `{}`; a blocker chain A→B→C gives `{A: 1, B: 1}`. `blocker_mark(1) == "1 blocker"`, `blocker_mark(3) == "3 blockers"`, `holding_up_mark(1) == "Holding up 1 task"`, `holding_up_mark(2) == "Holding up 2 tasks"`. Board render: a blocked card shows "2 blockers" and never "Blocked by"; a blocking card shows "Holding up 1 task" in a distinct class.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement**; replace every "Blocked by N" on the board and the task page header; add the two roles and their pairs.
- [ ] **Step 4: Run** ctest (contrast gate included) and `tasks.spec.ts` — PASS; update e2e strings that said "Blocked by N".
- [ ] **Step 5: Commit** `feat(tasks): "N blockers" and "Holding up N tasks", and a destructive color role`.

### Task 2: The task board

**Files:**
- Modify: `src/tasks/board_view.cpp`, `src/tasks/tasks_routes.hpp`, `src/tasks/tasks_shell.cpp`, the tasks SCSS partial
- Create: `src/tasks/new_task_form.{hpp,cpp}` (the popup body and the `/tasks/new` page share it)
- Test: `tests/test_board_view.cpp`, `tests/test_tasks_routes.cpp` (or the routes test), `e2e/specs/tasks.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 1's marks; `task_db::create_task`, `list_types`, `live_blockers`, `holding_up`; `display::` for dates.
- Produces: routes `/tasks/new` (optional `/tasks/new/<status>`), board filters as path segments: `/tasks/mine`, `/tasks/unassigned`, `/tasks/type/<id>` and combinations in that order (`/tasks/mine/type/3`); `struct board_filter { enum who { all, mine, unassigned } who; std::optional<long long> type_id; };` with `board_filter board_filter_from(std::string_view path)` and `std::string board_path(const board_filter&)`; `task_card_meta` data for a card: due text (`"Due Dec 4"`, `"Overdue · Nov 23"` when the end date is past and the task is not done, `"Finished Nov 18"` in Done, from the last move into Done), up to three initials plus `"+N"`.

- [ ] **Step 1: Failing tests** — routes round-trip every filter combination; an unknown segment is the ordinary 404. Board render: no title field at the top; a "+ New task" control; "+ Add to To do" (etc.) at each column's foot; cards carry the type chip, due text, marks, initials; Move is an icon button named "Move <title>". New-task form: "Create" and "Create and open"; a blank title refused with the existing message; the chosen column used. A filter with no matches shows "No tasks match these filters." with a link back to All.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.** The popup is `ui::modal_dialog`; "Create" closes it, adds the card and announces "Created."; "Create and open" opens the task. Without JavaScript "+ New task" and "+ Add" are links to `/tasks/new[/<status>]`. Members without `manage_tasks` see no create controls (as today's rule). The "⋯" opens today's move choices.
- [ ] **Step 4: Run** unit tests and `tasks.spec.ts` (with a `page.goto` of `/tasks/mine` and a no-JS create) — PASS; a11y states: the new-task popup, a filtered board, the empty filter result.
- [ ] **Step 5: Commit** `feat(tasks): a New task popup, filters, and cards that say who and when`.

### Task 3: The task page layout

**Files:**
- Modify: `src/tasks/task_editor.{hpp,cpp}` (split into focused files if it grows: e.g. `task_header.cpp`, `task_details_panel.cpp`), the tasks SCSS partial
- Test: `tests/test_task_editor.cpp`, `tests/test_blockers_section.cpp`, `e2e/specs/tasks.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 1's marks; `task_db::update_task`, `move_task`, `archive_task`, `set_watching`, blockers API.
- Produces: the page structure Task 4 fills: a main column container with Title, Description (Write/Preview), and an empty Activity slot `activity_host()`; the side panel; the save bar.

- [ ] **Step 1: Failing tests** — heading is the task title; breadcrumb "Task board › <title>"; meta line (status pill, type chip, `display::` date range, marks); Watch toggle reads "Watching ✓" / "Watch" with `aria-pressed`; the archive reason box is absent until "Archive this task…" in the "⋯" menu opens its popup (no-JS: `/tasks/<id>/archive`); Status select present for `move_cards`, text otherwise, and changing it calls `move_task` at once; dates are `type="date"`; assignees as chips with remove buttons plus "Add a person…" (no-JS: a checkbox list inside a closed disclosure); blockers listed in the side panel with status, a done one struck through (`<s>`); the save bar lists unsaved fields with JavaScript and is a plain Save without; a stale save shows the conflict panel above the bar with the typed values intact; a member without `edit_details` sees fields read-only and no save bar.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement** per the mockup and the spec's task-page section; two columns at 64 rem and wider, stacked below with the side panel collapsed under "Details" on a phone.
- [ ] **Step 4: Run** unit tests and `tasks.spec.ts` (JS and no-JS, plus a `page.goto` of a task) — PASS; a11y states: the "⋯" menu open, the archive popup, the conflict panel, the phone Details disclosure.
- [ ] **Step 5: Commit** `feat(tasks): the task page in two columns, with Status and one save bar`.

### Task 4: Activity — comments, history and attachments in one feed

**Files:**
- Modify: `src/tasks/comment_thread.{hpp,cpp}`, `src/tasks/task_editor.cpp` (its history list goes), the tasks SCSS partial
- Create: `src/tasks/activity_feed.{hpp,cpp}` (the merge and the wording)
- Test: `tests/test_activity_feed.cpp`, `tests/test_comment_thread.cpp`, `e2e/specs/tasks.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: Task 3's `activity_host()`; `task_db` events, comments, attachments; `auth::display_name_for`; `display::date_time`.
- Produces: `struct activity_item { enum kind { comment, event, attachment } kind; Wt::WDateTime at; long long actor_id; ... };` and `std::vector<activity_item> build_activity(...)` (oldest first, stable within one instant: event before comment before attachment); `std::string describe_event(const task_event_entry&, name_fn)` — e.g. `"created this task"`, `"moved this to In progress"`, `"added blocker Order swerve module bearings"`, `"changed the end date from Nov 20 to Nov 23"`, `"assigned Jun Lark"`.

- [ ] **Step 1: Failing tests** — order and tie-break; each event type's sentence (one assertion per type `event_type_label` knows); a removed account reads `auth::removed_member_name`; times in the viewer's format (24-hour + day first, and 12-hour + month first); an attachment item shows file name, caption, uploader and time; no separate Attachments list; "Attach a file" inside the comment box; a task with no activity says "No activity yet."; comment edit/delete controls are not heavier than the comment (Delete is the danger style, set apart).
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** — PASS; e2e: post a comment with a mention and attach a file, see both in order. a11y states: a comment in edit mode, the delete confirmation.
- [ ] **Step 5: Commit** `feat(tasks): one activity feed with names, in the reader's date format`.

### Task 5: Board settings

**Files:**
- Modify: `src/tasks/settings_view.{hpp,cpp}`, the tasks SCSS partial
- Test: `tests/test_settings_view.cpp`, `e2e/specs/tasks.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `task_db::settings`, `update_settings`, `list_types`, `create_type`, `update_type`, `delete_type`, `settings_events`; Task 1's `danger` role.
- Produces: `std::string setting_label(std::string_view key)` and the "Allowed → Not allowed" wording for the change log.

- [ ] **Step 1: Failing tests** — the permission card with the spec's five labels and explanations verbatim and "Coaches and admins can always do all of these."; "Save permissions" in the card; the types table (chip, "N tasks" / "N tasks, M archived", Edit, Delete…); Add/Edit popup with Name and `type="color"` plus hex text and a live chip preview (no-JS: `/tasks/settings/types/new` and `/tasks/settings/types/<id>`); a rename and a recolor saved through `update_type`; Delete asks first, naming the count; the change log collapsed as "Change log (N)", captioned, with human labels, names and `display::` times; no "colour" anywhere.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** — PASS; e2e JS and no-JS for add, rename, delete; a11y states: the type popup, the delete confirmation, the change log open.
- [ ] **Step 5: Commit** `feat(tasks): board settings as cards, types you can rename and recolor`.

### Task 6: My account

**Files:**
- Modify: `src/widgets/members_section.{hpp,cpp}` (split the account card pieces into focused files if it helps), the site nav builder (`src/site_shell.cpp` or where nav items are made), the members SCSS
- Test: `tests/test_members_section.cpp`, `e2e/specs/members.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: today's sign-in, email, notification-preference and Dates and times code.
- Produces: nothing new for later tasks except that `/members` no longer contains the account list (Task 7 moves it).

- [ ] **Step 1: Failing tests** — signed in: one `h1` reading "My account"; the header card (initials, name, "username · Role · password set · no email address"), Sign out, and "Manage accounts" for `manage_users`; three cards; with JavaScript a select or checkbox change saves and says "Saved."; without JavaScript each card has its own Save; no account list on the page; the nav item reads "My account" signed in and the page's own label signed out, updating on sign-in without a reload. Signed out: unchanged sign-in page.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.** The account list is not deleted in this task; it is moved in Task 7 (keep it reachable until then behind "Manage accounts", which may point at the old list for one task).
- [ ] **Step 4: Run** — PASS; a11y: signed-in My account at 390 and 1280.
- [ ] **Step 5: Commit** `feat(members): My account, in cards, saved as you change it`.

### Task 7: Accounts

**Files:**
- Create: `src/admin/accounts_view.{hpp,cpp}` (the table, search, filters), `src/admin/account_manage.{hpp,cpp}` (the Manage body, shared by the popup and `/admin/accounts/<id>`)
- Modify: `src/widgets/user_admin_widget.{hpp,cpp}` (its rules move into the new screen; delete what nothing uses), `src/admin/admin_routes.hpp`, `src/admin/admin_shell.cpp`, `src/widgets/members_section.cpp` ("Manage accounts" points here), the admin SCSS
- Test: `tests/test_accounts_view.cpp`, `tests/test_account_manage.cpp`, `tests/test_user_admin_widget.cpp` (moved/renamed with the code), `e2e/specs/members.spec.ts` → the account-management cases move to `e2e/specs/accounts.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: every `user_db` call `user_admin_widget` makes today (create, change role, mint claim link + QR, delete, grant/revoke `edit_attendance`), `attendance_db` number calls.
- Produces: `/admin/accounts`, `/admin/accounts/new`, `/admin/accounts/<id>` (ordinary 404 without `manage_users`); an "Accounts" admin screen entry.

- [ ] **Step 1: Failing tests** — table columns and contents per the spec (role badge; attendance number only for students; "Can correct"/"View only" for coaches and admins; "Yes" / "Not yet: link sent <date>"); search by display name or username, case-insensitive; role chips with counts, filtering; "No accounts match." for an empty result; Manage popup sections and the delete sentence verbatim ("Removes the account, its sign-in, its task assignments and its attendance record."), Delete confirms; number fields only for an `edit_attendance` holder; every existing refusal (last admin, self-demotion, the grant rules) still refused with its message; acting on an account deleted meanwhile reports "That account no longer exists." Without JavaScript: `/admin/accounts/<id>` and `/new` do the same.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement**; remove the account list from `/members`.
- [ ] **Step 4: Run** unit tests and the moved e2e (JS, no-JS, a `page.goto` of `/admin/accounts`) — PASS; a11y states: Manage open, create popup with its claim link and QR, delete confirmation, a filtered and an empty search.
- [ ] **Step 5: Commit** `feat(admin): Accounts, a table with a Manage popup`.

### Task 8: Admin overview and the tab bar

**Files:**
- Modify: `src/admin/admin_routes.hpp`, `src/admin/admin_shell.{hpp,cpp}`, `src/admin/dashboard_view.cpp`, `src/admin/media_worklist.cpp` (lists become pages), `src/admin/terminals_view.cpp` (its tab; the dashboard's terminals section moves here), the admin SCSS
- Create: `src/admin/worklist_pages.{hpp,cpp}` (one page per list), `src/admin/needs_input.{hpp,cpp}` (find NEEDS-INPUT markers)
- Test: `tests/test_dashboard_view.cpp`, `tests/test_needs_input.cpp`, `tests/test_admin_routes.cpp`, `e2e/specs/admin.spec.ts`, `e2e/serial-after-all/` and `e2e/specs/glance-empty.spec.ts` (their "nothing needs attention" assertions), `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Produces: admin screens in the order Overview, Pages, Robots, Sponsors, Events, Media, People, Accounts, Terminals, History, Inbox; worklist pages `/admin/worklists/missing`, `/unlisted`, `/unused`, `/needs-input`, `/problems`; `std::vector<needs_input_hit> find_needs_input(content_db&, ...)` (where: page and section, robot, sponsor, event; and a link to its editor); `refused_since(sys_seconds)` count for the last 7 days.

- [ ] **Step 1: Failing tests** — tab order and labels; each screen, `/attendance/terminals` included, highlights its own tab; the tab bar is one scrolling row at 390 px; tiles (count, label, one-line help, action link) only for lists with work; "Nothing needs attention right now." when none; each worklist page keeps today's review popups and actions; Needs input lists each marker with a link to its editor; Recent changes shows five with names and `display::` times and "All history"; Export's copy has no filesystem path.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** unit tests, `admin.spec.ts`, `glance-empty.spec.ts`, the serial project — PASS; a11y states: each worklist page with a review popup open.
- [ ] **Step 5: Commit** `feat(admin): an overview of tiles, each list its own page, and a full tab bar`.

### Task 9: Public pages and coaches

**Files:**
- Modify: `src/pages/content_page.cpp`, the section renderers that lay out text and images, `src/widgets/staff_section.cpp`, the robots listing, `resources/scss/_base.scss` and the content/staff partials
- Test: `tests/test_staff_section.cpp`, the content page/section tests, `e2e/specs/public.spec.ts` (or the route sweep spec)

**Interfaces:**
- Produces: nothing for later tasks.

- [ ] **Step 1: Failing tests** — `h1.page-title` inside the centered content container (e2e: its left edge equals the first section's at 1280 px, and is at least 16 px from the screen edge at 390 px); text blocks centered at the reading width; a section with body text and exactly one image renders side by side at ≥ 64 rem and stacked below; coach photos all render at the same height whatever the uploaded ratio (e2e with a square and a portrait photo: equal `getBoundingClientRect().height`), `object-fit: cover`; coach cards centered, name and role centered, a visible "Email <name>" link; "Our robots" is a list of links with name and year.
- [ ] **Step 2: Run** — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** — PASS; the route sweep a11y scans stay green.
- [ ] **Step 5: Commit** `feat(public): one centered column, side-by-side sections, even coach cards`.

### Task 10: Copy sweep, docs and the whole suite

**Files:**
- Modify: any rendered string still British (grep `-i "colour\|centre\|organis\|favourite\|cancell\|grey"` in strings a person reads), `CLAUDE.md` (new routes, `/admin/accounts`, the shared new-task and account-manage bodies, the worklist pages), `docs/known-issues.md`, `docs/future-work.md` (remove anything this shipped), `README.md` if it describes these screens

- [ ] **Step 1:** Sweep and fix the copy; write the docs.
- [ ] **Step 2:** `ctest --test-dir build` and `cd e2e && npm test`, both green (a known shared-server flake may be rerun once and is named).
- [ ] **Step 3: Commit** `docs: the layout overhaul`.
