# Northtown Robotics — Claude Guidelines

Coding style, git workflow, dependency locations, and build/run commands follow the same
conventions as the sibling `altinf` project and are stored in Claude's project memory files.

## Read before changing anything

- `README.md` — build, run, test, and how to add a page or a robot
- `docs/known-issues.md` — what the test gates do *not* cover, and the operational
  behaviours that will otherwise be discovered the hard way
- `docs/future-work.md` — what the partner has agreed to build later (a change-your-own-password
  feature among it); remove an entry when it ships
- `docs/superpowers/specs/2026-07-30-public-site-recreation-design.md` — the design, and why
  this is four sub-projects rather than one
- `docs/superpowers/specs/2026-08-01-accounts-and-roles-design.md` — sub-project 2, and why
  this does not use the Wt::Auth widget stack
- `docs/superpowers/specs/2026-08-03-admin-cms-design.md` — sub-project 3, and the Part A
  (tier-1 editing) / Part B (contact inbox, tier-2 editors, media upload) split
- `docs/superpowers/specs/2026-08-17-team-ops-tasks-design.md` — sub-project 4's task-tracking
  half, and its own Part A (the board, editor, timeline, settings) / Part B (comments, watching,
  notifications, mentions, attachments) split
- `docs/superpowers/specs/2026-08-24-outbound-email-design.md` — sub-project 5, and its Part A
  (the sending layer and the contact digest) / Part B (optional verified account email) / Part C
  (self-service password reset) / Part D (the per-member task digest) split
- `docs/superpowers/specs/2026-08-25-claim-link-qr-design.md` — sub-project 6, the claim-link QR
  code, and why the encoder is ours rather than a library or a client-side script
- `docs/superpowers/specs/2026-08-26-task-attachment-review-design.md` — sub-project 7, the
  `/admin/media/tasks` review screen, and why a takedown is about who is *in* a file rather than
  who uploaded it
- `docs/superpowers/specs/2026-08-26-task-blocking-design.md` — sub-project 8, task blocking, and
  why blocked-ness is derived rather than stored
- `docs/superpowers/specs/2026-11-24-media-worklists-design.md` — sub-project 9, the dashboard's
  image worklists, the review popups and the image picker, and why deleting and adopting are not
  in the admin history while re-pointing content is
- `docs/superpowers/specs/2026-11-25-popups-picker-formats-design.md` — sub-project 10, closing a
  popup (outside click, and a confirmation before discarding what was typed), the picker from both
  directions, WebP and SVG uploads, and why SVG is rebuilt by our own allow-list over libxml2
  rather than DOMPurify on the server or rasterised
- `docs/superpowers/specs/2026-11-25-admin-inbox-design.md` — sub-project 11, the Inbox tab set
  apart with Handled / Unhandled, per-person read marks, new contact messages in the bell, and
  "At a glance" counting only what needs work
- `docs/superpowers/specs/2026-11-25-person-photos-design.md` — sub-project 12, coach photos, and
  why a person's photo leaves with them (and the previous one with a change) by default
- `docs/superpowers/specs/2026-11-25-attendance-design.md` — sub-project 13, attendance: the door
  terminal's numbers and entries, visits derived rather than stored, logged corrections, and the
  forgotten sign-out notice in a student's bell
- `docs/superpowers/specs/2026-11-26-attendance-display-design.md` — sub-project 13's display
  follow-up: one date formatter and the "Dates and times" setting, the record's calendar and Team
  by day's chart, the correction popup, and why a day without JavaScript has its own page with a
  Confirm step and why `<details>` and `<del>` are never built in an Ajax update
- `docs/superpowers/specs/2026-11-27-layout-overhaul-design.md` — the layout overhaul: the task
  board's New task popup and filters, the task page in two columns, board settings as cards, My
  account, `/admin/accounts`, the admin overview's tiles and worklist pages, and the public pages'
  centered column — one approved mockup per goal, and why each is rebuilt in Wt rather than on the
  client
- `docs/superpowers/specs/2026-11-28-change-password-design.md` — changing your own password, ending
  every other sign-in, and why a signed-out tab is found out at its next press and the screen
  retired rather than destroyed
- `docs/superpowers/specs/2026-11-28-task-quick-look-design.md` — a card's title opening the task in
  a popup over the board, the editor's popup mode, what counts as unsaved work, and why nothing
  enters the browser's history
- `docs/superpowers/specs/2026-11-28-claim-link-confirm-design.md` — asking before a new claim link
  for an account already set up, and why nobody may mint one for their own account
- `docs/superpowers/specs/2026-11-29-notifications-design.md` — notifications one at a time: a stored
  row per recipient, viewing a task marking its rows read, read ones kept and shown on request, and
  why the per-task watermark was retired rather than given exceptions
- `docs/superpowers/specs/2026-11-29-public-page-gaps-design.md` — public pages show only what is
  there: no NEEDS-INPUT marker, no frame for a missing image, no empty gallery, no heading repeating
  its page title, and why the e2e image gate reads the server's log
- `docs/superpowers/specs/2026-11-29-button-system-design.md` — one button system: three kinds, a
  size, and the control families, and the gate that keeps it so
- `docs/superpowers/specs/2026-11-29-timeline-design.md` — the timeline: grouped by type, filtered by
  person, the window and the filter in the address, today marked, names opening the quick look, and
  one restyled table with explicit roles rather than a second phone list
- `docs/superpowers/specs/2026-11-30-board-drag-design.md` — dragging a board card to another column
  (mouse, pen, touch long press), the phone's drop bar, and why a drop is `perform_move`
- `docs/superpowers/specs/2026-12-01-content-drafts-design.md` — sub-project 14, drafts, review and the
  photo tray: the two grants, a draft as a saved copy (never a flag on live rows), publish's three
  steps, the tray's neutral keys, and its Part A (pages) / Part B (robots, sponsors, events) split
- `docs/superpowers/specs/2026-12-02-admin-polish-design.md` — the inbox's Handled / Unhandled marks and
  "Reply by email", Manage's grid and Permissions block, and one Save rule for every editor
- `docs/superpowers/specs/2026-12-03-confirmation-popups-design.md` — every "are you sure?" one popup
  (and in place without JavaScript), a question stacked over a popup, the typed-username account
  delete, a change undone being no change, Revert changes on the task page, and the leave popup
- `docs/superpowers/specs/2026-12-02-content-drafts-part-b-design.md` — sub-project 14 Part B: drafts for
  robots, sponsors and events, an addendum to the drafts design
- `docs/superpowers/specs/2026-12-03-preview-unsaved-design.md` — Preview keeping what was typed as a
  private unsaved copy, rather than a warning about discarding it (superseded by the working copy, below)
- `docs/superpowers/specs/2026-12-08-working-copy-design.md` — the drafted editors save as you go into
  each person's working copy: Submit for review, one item revision for "changed since", `/preview` and
  `/preview/draft`, and why leaving those editors asks nothing
- `docs/superpowers/specs/2026-12-03-quick-fixes-design.md` — group 1 of the 2026-12-03 list: the small
  frictions with one sensible fix each
- `docs/superpowers/specs/2026-12-05-navigation-notifications-design.md` — group 3: the admin bar's
  Content row, the mail icon shown only when contact is in use, a handled message never New, and
  notifications at `/notifications`
- `docs/superpowers/specs/2026-12-05-accounts-names-and-task-grant-design.md` — group 4: display names
  (the rules, the unique key, changing your own, a coach's override, the history, choosing one when
  claiming) and the grant to create, assign and archive tasks
- `docs/superpowers/specs/2026-12-06-editors-design.md` — group 5: event date and time controls with All
  day and "Happening now", the Markdown toolbar with its link popup and per-field preview, @mention
  suggestions, and task attachments taking the site's images with a Board limit for other files
- `docs/superpowers/specs/2026-12-07-team-documents-design.md` — team documents: `/documents` for
  every signed-in role, each document open to the roles a coach ticked, the Site admin Documents tab,
  and why `/document/<id>` is checked on every request and the files are stored byte for byte
- `docs/superpowers/specs/2026-12-08-google-sign-in-design.md` — signing in with Google beside the password,
  linking at claim or in My account, why Google is never a proof, and why a Google sign-in is finished on
  its own page (`/oauth2callback/finish`) rather than in the session that pressed
- `docs/superpowers/specs/2026-12-07-alt-text-per-use-design.md` — alt text per use: a description
  belongs to the place an image is shown, never the image; the manifest's `places`, the one-time
  migration, Decorative, deletes taking their words, and the Missing descriptions worklist
- `docs/superpowers/specs/2026-12-08-test-drive-feedback-design.md` — the partner's test drive: form pages
  centered, the inbox subject as its link, "Decorative only" first, faster uploads and their true limit, the
  album's pending tag, and a gallery's Display (Automatic, Grid, Strip) with each photo's 800 px copy
- `docs/superpowers/specs/2026-12-10-accounts-documents-followups-design.md` — the partner's 2026-12-10
  findings: the claim password twice, Copy on a claim link, what Create account made, Manage's columns,
  and the documents form (Add per heading, the title from the file name, "Everyone", since replaced by All / None)
- `docs/superpowers/specs/2026-12-11-shared-connections-design.md` — one database connection per thread and
  domain rather than per session, and junk paths answered by Caddy without a session
- `docs/superpowers/specs/2026-12-11-add-people-design.md` — adding a coach or an alumnus on
  `/admin/media/people`: one popup per kind, its page without JavaScript, and a new person unpublished
- `docs/superpowers/specs/2026-12-11-media-library-album-editor-design.md` — `/admin/media` as a library,
  and a gallery's album edited in place (drag, the photo popup) as a whole album state in the draft
- `docs/superpowers/specs/2026-12-11-people-cards-used-in-design.md` — people as cards with their own order,
  and a Used in link landing on the spot in its editor
- `docs/superpowers/specs/2026-12-11-help-photo-questions-section-accordion-design.md` — the circled "?" help
  button, the people editor's photo questions at Save and Delete (the replaced uploads included), and a page's
  sections as an accordion that can be dragged
- `docs/superpowers/specs/2026-12-12-switches-strip-account-layout-design.md` — switches for every on/off choice
  (in forms too), the Strip gallery centered with its arrows on the edges, My account's Signing in and Dates and
  times as aligned rows, and a worklist's Edit landing on the spot
- `docs/superpowers/specs/2026-12-13-toasts-drag-batch-design.md` — confirmations as toasts, the strip's last photo
  centered, Export for Admins, documents dragged between headings, All / None, the Pages list setting the menu order
  (and a drafter placing a page not on the site), and why `nav_order` left drafts
- `docs/superpowers/specs/2026-12-14-draft-changes-review-design.md` — what a draft changes (words struck and
  underlined, photos as cards, the whole album), each submission kept, review on the task board with Send back and
  "Comment on this change", and why parents no longer draft
- `docs/superpowers/specs/2026-12-15-document-highlights-design.md` — highlighting a team document (Indefinitely,
  For, Until), the Highlighted section on `/documents` with its dots, the Documents link's steady glow, and the bell for
  every role
- `docs/superpowers/specs/2026-12-15-dynamic-updates-design.md` — open tabs catching up by themselves: a tick
  from each visible tab, the header icons within a minute, the task board and Accounts in place within five seconds,
  and why it polls rather than pushes
- `docs/superpowers/specs/2026-12-17-forms-polish-design.md` — one order for every form's buttons (`form_actions`), help
  text moved behind the circled "?", the claim link's box, and registering a terminal as a popup
- `docs/superpowers/specs/2026-12-17-document-links-design.md` — a team document as a link: one row, one order, and why
  "Who can open it" only hides a link
- `docs/superpowers/specs/2026-12-17-checklists-copy-search-design.md` — checklists on a task (Part 1: per-row writes that
  never raise the task's version, the 5 s task page, the card's count), and the copy (Part 2) and search (Part 3) built on them
- `docs/superpowers/specs/2026-12-17-attendance-lettering-design.md` — attendance schedules and lettering: meetings, a
  threshold and assigned students, credit as the overlap of visits with a forgotten sign-out counting 0, standing decided in
  integers, the coach's card and the student's closed fold
- `docs/superpowers/specs/2026-12-18-schedule-tabs-design.md` — a schedule in Students and Dates tabs, At risk and each month
  folding, today marked, Met and Not met (never "Lettered": attendance alone cannot say a student lettered), and the
  bell's attendance and documents notices on `/notifications`
- `docs/superpowers/specs/2026-12-18-extra-credit-design.md` — extra credit on a lettering schedule: a window (a date, a start
  and an end) naming no students, credited to every student assigned that day for their time in it outside the schedule's
  meetings, added to credited time and never to scheduled time

Sub-projects 1 (the public site), 2 (accounts and roles) and 3 (admin CMS) are complete and
merged — sub-project 3's Part A (tier-1 editing, history and export) and Part B (the contact
inbox, tier-2 editors, and media upload) both. Sub-project 4 (team ops) is two halves: task
tracking, and attendance. Task tracking is merged — Part A (the board) and Part B (comments,
watching, notifications, mentions, attachments) both, plus the archiving UI (the editor's
Archive button and the `/tasks/archive` screen) that Part A and Part B each left as
data-layer-only. Attendance, the other half, became sub-project 13 (below).
Sub-project 5 (outbound email) is complete and merged, Parts A–D: the outbox and sending
thread, the contact digest, optional verified account email, self-service password reset, and
the per-member task digest. **Mail is optional throughout** — with no `NORTHTOWN_SMTP_HOST`
every one of those degrades to the site's pre-Part-A behaviour, which is a supported way to
run and not a degraded one.
Sub-project 6 (the claim-link QR code) is complete and merged: `src/qr/`, and a QR beside the
claim link (on `/members` then; in `/admin/accounts`' Manage since the layout overhaul).
Sub-project 7 (task attachment review) is complete and merged: `src/admin/attachment_review.cpp`,
the `/admin/media/tasks` screen, and `task_db::all_attachments` / `remove_attachment` under it.
Sub-project 8 (task blocking) is complete and merged: the `task_blocker` join table, the
board's "Blocked by N" badge and border, and the task editor's "Blocked by" fieldset.
Sub-project 9 (media worklists and the image picker) is complete: uploads staged in
`media/pending/`, the dashboard's missing / unlisted / unused image lists with their review
popups (`src/admin/media_review.cpp`), the admin-only `/unlisted/` preview, the image picker
beside every image-key field (`src/admin/image_picker.cpp`), and "use an existing image instead"
for a missing key (`admin::repoint_references`, `src/admin/media_repoint.cpp`).
Sub-project 10 (popups, the two-way picker, and WebP/SVG uploads) is complete: the dialog's
"Discard what you've entered?" confirmation for a dirty popup however it is closed, WebP uploads
(`media::strip_webp`) and SVG uploads rebuilt by our own allow-list (`src/media/svg_clean.cpp`),
the missing-key chooser (`src/admin/key_chooser.hpp`) on every "add an unlisted file", unlisted
files offered on the picker's Choose tab, and adding a photo to a gallery section's album from
the page editor, with previews of a chosen file and of the image a key names. The preview of chosen
files (`admin::add_upload_preview`, `resources/js/upload_preview.js`) draws one item per file in the
browser; the Photos tab uses it for several at once and, after an upload, replaces its file control
with an empty one (`clear_upload_preview`), so Upload cannot add the same files twice.
Sub-project 11 (admin navigation and the inbox) is complete: the Inbox tab at the end of the bar,
listing unhandled messages by default (labelled "Inbox (N unhandled)" then; "Inbox" and a badge
since the layout overhaul, below); per-person read marks driving each person's "New" and a "Contact messages" group in the
bell (the mail icon's since group 3, below); and an "At a glance" that shows only rows with work in them, rebuilt as the worklists
change, with "Nothing needs attention right now." when none has any (tiles since the layout
overhaul, below).
Sub-project 12 (person photos) is complete: a coach's photo on `/admin/media/people` and their
staff card (`staff.asset_key`); Delete's question offering "Also delete their photo", ticked, when
nothing else uses it, so a takedown removes the photo's entry with the person in one save, then its
file, then the backups; and Save's question offering "Also delete their previous photo", ticked, which
does the same for a Save that changes or clears the photo, without a backup purge (since the 2026-12-11
photo questions, below; they were boxes on the row before).
Sub-project 13 (attendance) is complete: attendance numbers (on `/members` then; in
`/admin/accounts` since the layout overhaul), the door terminal's
endpoint `POST /attendance/terminal` and the admin's `/attendance/terminals`, the coach table, Team
by day and each student's record with logged corrections (`src/attendance/`), and a forgotten
sign-out notice in the student's bell (`widgets/attendance_notice.hpp`, injected into
`notification_badge` as an attendance source). `docs/attendance-terminal-protocol.md` is the
contract for the separate Pi terminal project. **An attendance number is the student's school ID: exactly six ASCII digits**
(`attendance::number_digits`, `valid_number`; kept as typed, so leading zeros survive), refused otherwise by
Manage (whose label carries the circled "?" `#attendance-number-<id>-help-button`, "The student's 6-digit school ID.") and
answered `malformed` by the terminal endpoint.
Its display follow-up (spec `2026-11-26-attendance-display-design.md`) is complete: every date and
time the attendance screens print goes through `src/display/date_format.hpp`, in the order and
clock a member chose under "Dates and times" on `/members` (or their browser's); the student's
record leads with a calendar and Team by day with a chart, both built on the server
(`year_calendar.cpp`, `day_chart.cpp`); a correction is one popup per day, or a page without
JavaScript (`correct_day.cpp`). The text under each graph is a `<details>` that
`/attendance/student/<id>[/range/a/b]/days` and `/attendance/by-day[/range/a/b]/days` open, and a
day's own page is `/attendance/student/<id>/day[/<date>]`. "Season" is "school year" in anything a
person reads; the dates (1 August to 31 July) are unchanged.
The layout overhaul (spec `2026-11-27-layout-overhaul-design.md`) is complete. **The task board**
has "+ New task" and a "+ Add to <column>" per column, opening one popup (`tasks/new_task_form`),
or `/tasks/new[/<status>]` without JavaScript; its filters are path segments, `/tasks/mine`,
`/tasks/unassigned`, `/tasks/type/<id>` and `/tasks/{mine,unassigned}/type/<id>`
(`tasks::board_path` / `board_filter_from`, anything else the 404); cards say "N blockers" and
"Holding up N tasks" (derived from `live_blockers`, never stored), the due or finished date and up
to three people's initials, with "⋯" for the move menu. **The task page** is two columns with a
Status select that moves at once, one sticky save bar for the fields `update_task` saves, an
Activity feed of comments, history and attachments in time order (`tasks/activity_feed`), and
"Archive this task…" in a "⋯" menu, a popup or `/tasks/<id>/archive`. **Board settings** are cards;
types can be renamed and recolored, in a popup or `/tasks/settings/types/new`, `/<id>` and
`/<id>/delete`. **My account replaced the signed-in `/members`**: one `h1`, "My account", a header
card, and the cards Signing in, Dates and times and Task board notifications, saving as they change
with JavaScript and each with its own Save without; the main navigation's link to it reads "My
account" while signed in. Signed out, `/members` is still the sign-in page. **The account list
moved to `/admin/accounts`** (`src/admin/accounts_view.cpp`, `account_manage.cpp`, for
`manage_users`): a table with search and role chips (`/admin/accounts/role/<role>`,
`/find/<query>`, both), "+ Create account" and a Manage popup per account holding the role, the
attendance number, the editing grant, a new claim link with its QR (asking first for an account
already set up, and never offered on one's own: `mint_claim_token` refuses it as `self_claim`), and
"Delete account…"; without JavaScript, `/admin/accounts/new`, `/admin/accounts/<id>`,
`/admin/accounts/<id>/claim-link` and `/admin/accounts/<id>/delete`. **The
admin overview** is tiles under "Needs attention", one per worklist with work in it, each a link
to its own page, `/admin/worklists/missing`, `unlisted`, `unused`, `needs-input` and `problems`
(the review popups and actions unchanged; "Needs input" lists every NEEDS-INPUT marker with a link
to its editor), then Recent changes and the export. The tab bar (since the navigation
spec, `2026-12-05-navigation-notifications-design.md`) is six top tabs, Overview · Content ·
Accounts · Terminals · History · Inbox, and, inside any content screen, a second row: Pages · Robots ·
Sponsors · Events · Photos · Media · People · Documents, the current one `aria-current="page"` and Content
`aria-current="true"`. Each row is one line that scrolls sideways on a phone in its own
`ui::add_scroll_region` (`#admin-nav-top`, named "Site admin"; `#admin-nav-content`, named by the
Content tab), every tab a page link with `ui::in_session`. Both rows come from `admin_screens`
(`screen_info::group`, `admin::tab_group`) through `may_open`: a top tab shows when the viewer may
open a screen under it, and Content leads to `admin::content_landing(access)` (Pages for a coach or
a drafter, Photos for an uploader, whose top row is Content alone); the Inbox tab is "Inbox" with a
count badge, its accessible name "Inbox N unhandled", plain "Inbox" at zero; the dashboard's terminals section is
the Terminals tab (`/attendance/terminals`), whose Register terminal is a popup with scripts (`#terminal-register-open`,
`#terminal-dialog`, built in the constructor: the name, then the key shown once in `code#terminal-key` with Copy and
Done, emptied by every close) and the in-page form and key panel without. **Public pages** are one centered column: the page
title in the sections' container, text at a 35rem reading width, a section with body text and its
own one image side by side from 64rem, coach photos in one 4:5 frame, and "Our robots" a compact
list of links.
Changing your own password (spec `2026-11-28-change-password-design.md`) is complete: the Password
row's "Change" (named "Change password", `#change-password-open`) in My account's Signing in card (`src/widgets/change_password_form.{hpp,cpp}`, a popup, or
`/account/password` without JavaScript) asks for the current password and the new one twice;
`user_db::change_password` keeps this browser's token, ends every other and any claim token in one
transaction, and a verified address gets a notice mail with no link in it
(`mail::compose_password_changed`). A claim or reset signs out every session, the redeeming tab's
included. A tab whose sign-in ended finds out at its next press (`admin::refresh_actor`,
`ui::actor_check`; presses that only reveal what the page holds are not re-checked), is sent to
`/members` with the cause, and returns to its page after signing in as the same account.
The task quick look (spec `2026-11-28-task-quick-look-design.md`) is complete: a card's title, on a
plain click, opens the task in a popup over the board (`board-dialog`, shared with New task, built
for every viewer and wide through `modal_dialog::set_wide`) holding `task_editor` in its popup mode
(`editor_host::popup`: an "Open full page" link in a new tab in place of the breadcrumb and `h1`,
`h3` section headings, the page's two columns keyed on a container query inside the dialog), while
the href is still `ui::page_link(task_path(id))`, so a modified click, a new tab and no JavaScript
reach the page. **It makes no history entry**, and every own-site link inside it opens in a new tab
(`ui::mark_new_tab`; attachment downloads are not marked, they download and never navigate).
Closing it asks "Discard what you've entered?" only for unsaved work: the browser marks the dialog
dirty on typing, the server cleans it when the editor's `settled()` fires and
`has_unsaved_work()` (an unsaved field, `comment_thread::has_draft()`, a chosen file) is false.
**Archiving from it closes the popup from inside the editor's own handler, so the closed quick
look's editor is moved into `tasks::quick_look::m_retired`, never destroyed in the close**, and
released by the next `open()`, by `release_retired()` or by the quick look's destruction.
`dialog.js` gives an event to the innermost dialog holding its target (`mine()`), so the
archive confirmation inside it takes its own Escape and typing.
Notifications one at a time (spec `2026-11-29-notifications-design.md`) are complete: each is a
`task_notification` row per recipient, written in the activity's own transaction (`task_db::notify_locked`)
to the task's watchers less the actor, with `assigned` / `unassigned` ("assigned you to this task",
"removed you from this task") for whoever a save adds or removes, watching or not. `comment_edited`
("edited your comment") goes the same way to a comment's author when someone else edits it, and
`comment_deleted` ("deleted your comment", never the text) when someone else deletes it. **The per-task watermark is gone** (`task_read_mark`, `mark_read`, the watch seeding).
The bell's panel always ends with "View all notifications" (`#notifications-view-all`), a page link
to `/notifications`. **Notifications are a page of their own** (since the navigation spec,
`2026-12-05-navigation-notifications-design.md`): `/notifications`, rendered by
`tasks::render_notifications_screen` (`tasks_shell.hpp`) outside `tasks_shell`, its one `h1` the
view's "Notifications" (`#notifications-heading`) and each task's group an `h2`, routed by
`northtown_app::try_notifications_path` for `use_task_board` and the ordinary 404 for anyone else
(a parent included: a parent has the bell, for the document notice, but no View all notifications). It starts with the
bell's other notices, each an `h2` group drawn only when it has a row: "Attendance" (`#notifications-attendance-heading`,
each forgotten sign-out `#notifications-attendance-<date>`) then "Documents" (`#notifications-documents-row`), read from the
bell's own sources (`northtown_app::attendance_notices_for` / `unseen_documents_for`, as `render_context::attendance_notices`
and `unseen_documents`), never marked or counted by Mark all as read, and not drawn on an older page. It groups rows under their task, each with its own "Mark read" or "Mark unread"
(`notification-mark-<id>`), "Mark all as read", "Show read notifications" (a `ui::form_checkbox` on
`task_user_prefs.show_read_notifications`, off by default, saving as it changes with JavaScript and
saying nothing, and with its own Save, which says "Saved.", without), and 50 rows a page with "Show
older notifications" (appended in place, or `/notifications/before/<id>`). `/tasks/notifications` and anything under it are the ordinary 404. **Never a resource mounted under `/tasks/`**: that would stop Wt's httpd handing a bare `/tasks` to the app, the `/attendance` trap (`docs/known-issues.md`). **The Tasks sub-nav is Board · Timeline · Archive ·
Settings** (Settings for `manage_tasks` only), with no Notifications link and no "(N unread)": the
bell holds the one unread count. **Viewing a task reads every row of the viewer's on it**
(`mark_task_viewed`: the task page, with or without JavaScript, and the board's quick look), and the
bell follows every mark (`render_context::refresh_notifications`); the bell, the list and the
digest are built from one `where` clause. Read rows are kept forever. The task digest mail never
linked to the notifications page and is unchanged.

The timeline (spec `2026-11-29-timeline-design.md`) is complete. `/tasks/timeline[/mine | /unassigned |
/person/<id>][/from/<YYYY-MM-DD>][/days/<7|14|30>]`: one spelling per view, a default omitted (everyone,
the current week's Monday in the team's zone, 14 days), built by `tasks::timeline_path` and parsed by
`timeline_spec_from` (`tasks_routes.hpp`), anything else the 404. **`/person/<id>` renders only for an
account that holds `use_task_board` now**; any other id (never existed, removed, a parent) is the
ordinary 404, so ids cannot be walked to read the names `list_users_with_capability` withholds.
`/person/<own id>` opened directly renders as that person's view, and only the select sends oneself to
`/mine`. Rows are grouped by type in Board settings' order, each section a `<tbody>` opened by a heading
row ("Mechanical (3)"), "No type" last (`timeline_layout.{hpp,cpp}` computes it, with no Wt); a row is
the task's name, a `ui::page_link` that opens the quick look, and its bar, a tint of the type's color
outlined in it. The window sizes, Previous, Today, Next and the chips are links (`ui::in_session`); the
person select has a "Show" button for everyone, never navigating on change, and its no-JavaScript
redirect is `makeAbsoluteUrl(ui::bookmark_url(...))`, because a relative one resolved against the deep
page it was posted from and hit the 404. **`tasks::quick_look` (`quick_look.{hpp,cpp}`) is the quick
look for both the board and the timeline**: the retired-editor rule (`quick_look::m_retired`), `on_viewed` and the
close-and-ask behavior live there, and the host (`quick_look_host`) supplies the redraw, where focus
returns and whether the page is "board" or "timeline". Today is the column for `today_in(zone)` in the
team's zone, placed by `--today-column`, tinted with the `timeline-today` role and headed "Today" in
text, nothing when outside the window.
Below 48rem each task row becomes a grid, the name on its own line above its bar (7 and 14 days fit a
390px phone; 30 scrolls inside its region); **every element carries an explicit `role`** (`table`,
`rowgroup`, `row`, `columnheader`, `rowheader`, `cell`) because that restyle changes its `display` and
would otherwise cost the table its semantics. The control groups shrink so the person select, as wide
as the longest display name, cannot push the page sideways.

Board drag (spec `2026-11-30-board-drag-design.md`) is complete: a card can be dragged to another
column with a mouse or pen (lifted after 6px) or a touch long press (450ms), all in
`resources/js/board_drag.js`. The script finds cards by `data-task-id` / `data-status` and columns
by `data-status` / `data-drop-label`, and reports a drop by calling `window.ntrBoardDrop(taskId,
status)`, which `board_view` defines in its constructor and again in `enableAjax()` (the `boardDrop`
`JSignal`; a board built after the upgrade and one built before both have it). The board root
always carries `data-drag="on"` or `"off"`, never no attribute, because Wt cannot remove one.
**A drop is `perform_move(..., move_origin::drag)`**, the same path as the "⋯" menu and Status, so
it announces itself in the live region and refocuses the moved card's "⋯" with `ui::focus_in_place`
(no scroll; the menu keeps `setFocus`). Below 48rem a lifted card shows a drop bar (`body >
.board-drop-bar`, a heading, one `.board-drop-bar-target[data-status]` per column with
`.is-current` marking the origin, and `.board-drop-bar-cancel`) and, after a drop, an outcome strip
(`body > .board-drop-strip`), both built in `document.body` by the script so no Wt update touches
them. Classes: `html.board-drag-active`, `.board-card.is-drag-origin`, `.board-column.is-drop-target`
and `.is-drop-over`, `body > .board-drag-copy`. **A drop-target column keeps its surface fill**
(a dashed link-surface outline and a CSS "Drop in <label>" zone), because the mockup's pale fill
could not hold contrast. A touch drag ends on `touchcancel` and ignores `pointercancel`. Moving a
card no longer bumps the versions of the other tasks in its destination column
(`task_db::renumber_column_locked`). The suite runs in Chromium and, as `webkit-iphone`, in WebKit
(synthesised touch): a real phone's long press is still a hand check before release
(`docs/known-issues.md`).

Sub-project 14 (drafts, review and the photo tray; spec `2026-12-01-content-drafts-design.md`) is
**complete**: Part A (pages) and Part B (robots, sponsors and events, below). **Two per-person grants**, given in
`/admin/accounts`' Manage popup (uploading to a student, mentor or parent, `auth::may_hold_upload_grant`; drafting
to a student or mentor only, `auth::may_hold_draft_grant`, since the draft review work: parents never draft, and the
auth domain's v2 migration turned any drafting parent into an uploader; each cleared by a role change it does not
allow): "Allow uploading photos" (`upload_photos`,
`auth_user.photo_uploader`) and "Allow drafting site content" (`draft_content`,
`auth_user.content_drafter`), which implies uploading in the session set. Both are OR-ed into the
session like `edit_attendance`, never returned by `capabilities_for()`. **Who opens what in `/admin`
is one table**, `admin::access_of` / `may_open` (`admin_routes.hpp`): `administer_site` everything (the
Documents tab, `/admin/documents` and every page under it, is theirs alone); a
drafter `/admin` (the drafts tile only), `/admin/pages`, `/admin/robots`, `/admin/sponsors` and
`/admin/events`, each item's editor, its `/preview` and its `/preview/draft`, `/admin/photos` and
`/admin/worklists/drafts`; an uploader `/admin/photos` alone (and `/admin` sends them there);
anything else the ordinary 404. The member area's Admin link and My account's "Site admin" follow
`access_of`. **The photo tray** is the Photos tab, `/admin/photos` (`src/admin/photo_tray_view.cpp`):
several files at once, no alt text asked, every upload stored under a **neutral key and file name**
(`photo.YYYY-MM-DD-N`, `YYYY-MM-DD-N.<ext>`, never the uploaded name, which only the `photo_tray` row
keeps), served to tray users at `/unlisted/tray/<file>`. **A page's edits are the person's working copy until Submit for review** (see "Working copies"
below); **a submitted draft** is one
`content_draft` row per page (`admin::draft_db`, domain `draft`), holding the page in `to_json`'s
format with section ids, its placements (the alt text, credit, Decorative tick and caption written
for the place a photo is used, `admin::placement`) and its album states; version-checked (a draft's version is the item's revision, `item_revision`, raised by every save and
discard and never lowered, so a version never comes back after a discard and a new draft), so a second save over a newer one is refused and keeps
the typing, and a drafter's save re-checks, under its lock, that each tray photo Submit's checks accepted
is still in the tray (`draft_db::save`'s `tray_keys`, refusing `draft_save::photo_gone`: "That photo is no longer
in the tray. Choose it again."; an album add from the tray is not re-checked). Public renderers read only the live tables. **The editor saves as you go** (spec
`2026-12-08-working-copy-design.md`, the "Working copies" hazard below): what is typed is stored as the
person's private working copy, and the draft changes only on **Submit for review**. The editor
(`page_editor.cpp`) has the draft banner (with "Preview the draft"), a Live / Not on site pill, the note
"Your changes from <when> aren't submitted yet." over a stored copy, the bottom bar (the save status,
"Saving…" / "All changes saved", plain text and never a live region; Discard my changes… while a copy is
stored; Discard draft…; Preview; Submit for review, `#save-draft`; Publish… or "Publish draft…"), and a
"This page" block (Unpublish…, Delete page…); Add and Delete section store the copy and keep what was
typed. **Preview** is `/admin/<pages/<slug>|robots/<id>|sponsors/<id>|events/<id>>/preview`
(`draft_preview.cpp`): the viewer's own working copy, else the draft, else live, under "Preview of your
changes — not on the site" or the draft's note; **`/preview/draft`** is always the shared draft (the
404 with none), linked by the drafts list's Preview column (`#draft-preview-<kind>-<id>`) and the
banner. Both are the public renderer over `draft_images`; a drafter sees images outside `drafter_visible_keys`
(`image_picker.hpp`: what published content shows, plus the tray) as a stand-in with no picture or
alt text (`withholding_images`). **Publish** (`admin::publish_page_draft`, `draft_publish.cpp`,
`administer_site` only) refuses a draft with an image place neither a placement nor the place's live words
describe, lists the draft's
tray photos in the image list (media, with no words of their own), records History, writes the content,
then writes the draft's places' words (each to its own place only) and applies album states, undoing
the media step if History or the content step fails; the nav of
this tab is rebuilt at once. A new page starts Not on site with a draft. The drafters' picker shows
the tray ("Not yet on the site") and asks for the place's words (Alt text, Credit, Decorative); album
adds and removes from the
page editor are draft changes, coaches' included. The overview's "Drafts waiting for review" tile
and `/admin/worklists/drafts` list every draft of every kind; every image worklist, delete and
takedown counts drafts, each named by `admin::subject_of` (`draft_subject.hpp`: "Draft of the FRC
page", "Draft of the robot …", "… sponsor …", "… event …", linking its editor). **Raster uploads are
shrunk** (`src/media/image_shrink.cpp`, libvips): up to 40 MB received,
over 2400 px on the long side scaled down, oriented, converted to sRGB, re-encoded (JPEG and WebP at
85), refused over 100 megapixels before decoding, and the stored result held to 8 MB.

**Part B: robots, sponsors and events** (spec `2026-12-02-content-drafts-part-b-design.md`). Each has a `published` column; every public read filters
on it (`find_robot`, `load_sponsors_by_tier`, `load_upcoming_events`, `load_events_by_season` take
`published_only`, default true, as their one unfiltered form): a Not-on-site robot's page is the
ordinary 404, and a Not-on-site sponsor or event is left out of Sponsors, the schedule and Upcoming
Events. **"Our robots" drops the line of a link to a robot a visitor cannot open** (a preview keeps
it). **A new robot, sponsor or event starts Not on site with no draft**, until its first Submit for
review (the list's "On the site" column says "Not on site"; a never-submitted new item is not in
"Drafts waiting for review"); drafters may create one. `--export-content` writes `published` and the seed loader reads
it, a missing key as true. **A History revert restores the content and keeps the current
`published`**, so an old snapshot cannot republish an item taken off; an item restored after deletion
comes back Not on site, for a coach to publish again. The three editors are one
`draft_item_editor<Entry>` over `item_traits<Entry>` (`draft_item.hpp`) in the shared
`draft_editor_frame` (banner, bottom bar, "This <kind>" block, confirmations), publishing through
`run_publish` / `run_unpublish` (`draft_publish_steps.hpp`). A robot's hero and a sponsor's logo are
placed with their own words (`placed_image_field`, placements `robot-hero` and `sponsor-logo`,
published to `robot:<id>` and `sponsor:<id>`); without JavaScript, "New robot" and Delete answer in place and leave the address
unchanged. **Previews**: `/admin/robots/<id>/preview` is the robot's page, `/admin/sponsors/<id>/preview`
the whole sponsors section (every tier, the sponsor drawn in place, or added in its tier when Not on
site) and `/admin/events/<id>/preview` the whole schedule with the event in place (after Upcoming
Events until it has ended); a logo another sponsor also shows keeps that sponsor's own words in the
preview, because the draft's words are only for the drafted sponsor's place. **A robot's gallery is the album its slug names,
edited in the draft (`album_draft_editor`, shared with a page's gallery) under the draft's slug**: a
publish that changes the slug moves the live album (`move_robot_album`, `after_content`) before the
album step applies the draft's album state, and the preview shows that state merged with the live album as Publish would. A sponsor's Submit for review and Publish accept a website unchanged from live even when it is not a
URL (a seeded NEEDS-INPUT one), so one bad seeded field does not block every other edit.

Admin polish (spec `2026-12-02-admin-polish-design.md`) is complete. **The inbox**: a handled row is
`.inbox-row-handled`, muted, with a grey "Handled" tag, an unhandled one a filled "Unhandled" tag, and
the view toggle is a `ui::in_session` link so it does not jump to the top. **"Reply by email"** on a
message (`#inbox-reply`) is a `mailto:` link built by `contact::reply_mailto`
(`src/contact/reply_mailto.{hpp,cpp}`, pure, RFC 6068 encoding, the quoted message cut at 1,500 code
points with "> […]"); it does not mark the message handled. **Manage** is one three-column grid
(label, value, action) with an `h3` "Permissions" block (with scripts a switch per grant, `#<stem>-switch-<id>`, uploading on and disabled with "Included with
drafting" while drafting is on; without, Yes / No and Allow / Remove buttons whose full names survive through
`ui::set_button_label`). **Every Save follows its
form** (`src/widgets/dirty_form.hpp`): disabled with nothing to save, then "Save", and "Saved ✓" after
a save, in People and Media rows, the task page (`task-form`), Board settings, comment edit and Manage's
attendance number. (The four drafted editors have no Save: they store as you go, and their Submit and
Publish are always enabled, saying "There are no changes to submit." or "There is nothing new to
publish." when that is so.)

Confirmations as popups (spec `2026-12-03-confirmation-popups-design.md`) is complete. **Every "are you
sure?" is one `ui::confirm_popup`** (below), stacked over whatever popup is open, with the safe button
first and focused, and **in place without JavaScript** (`ui::add_inline_confirmation`, the same ids and
words, or a page of its own: `/admin/accounts/<id>/claim-link` and `/delete`,
`/tasks/settings/types/<id>/delete`): Accounts' new claim link and Delete account (which now asks for the
username to be typed, `#delete-account-typed`), Media's image Delete… and a gallery entry's Delete…
(newly asking: "Remove from album"), the Photos tab, the review popups and the re-point, **Staff and
alumni's Delete** (newly asking, on the photo box as the question showed it), a comment's Delete, Delete
type, the task attachments page's Remove, My account's Remove my email, Terminals' Revoke and the inbox's
"Delete this message permanently…" (newly asking). The task page's undo is **"Revert changes…"**
(`#task-revert`, scripts only), answered by Keep changes / Revert changes. **A change undone is no
change**: a field typed and erased, a select moved back or a box unticked leaves the form clean, in every
editor and every popup, and the task page's status line agrees with its Save as one types. Leaving a dirty
editor asks in the site's own `#leave-dialog` (`window.confirm` only as a fallback on a page without the
site shell); `docs/known-issues.md` has the two exceptions to "a change undone is no change". The
task attachments page opens a
live task's name in the quick look. The drafted editors' frame (Publish…, Discard draft…) and Archive
task keep the popups they already had.

Navigation and notifications (group 3, spec `2026-12-05-navigation-notifications-design.md`) is
complete. **The mail icon** (`src/contact/mail_badge.{hpp,cpp}`, on `ui::header_panel`: `#mail-toggle`,
`#mail-panel`, `#mail-view-inbox`) sits immediately before the bell, only for a session holding
`administer_site`, and only while **`contact::contact_in_use`** (`src/contact/contact_in_use.hpp`) is
true: a live page a visitor can reach (`content::is_for_visitors`: its title not a NEEDS-INPUT marker)
has a `contact_form` section, or any message exists, handled or not. Both are asked
again on every refresh (every navigation, `refresh_notifications`, a page published or unpublished),
and a no hides and blanks the icon, closing its panel. Its count is the viewer's own new messages
(`new_count_for`), named "Contact messages" or "Contact messages: N new"; its panel the newest five
(sender, subject linking to `/admin/inbox/<id>`, time) or "No new messages.", then "View inbox".
**Contact messages left the bell**: its count, name and panel are task notifications and attendance
notices only, and `widgets/contact_notice.hpp` is gone (`contact_notice`, with its sender, is in
`contact/contact.hpp`).
**The inbox list** tints an unhandled row the viewer has not opened (`.inbox-row-new`, the `inbox-new`
role and its `*-inbox-new` pairs), with its subject bold and "New" a tag in the Status cell before
Unhandled; a handled message is never New (as the mail icon counts it), so its row is muted
(`.inbox-row-handled`) and never tinted, and no muted text is drawn on the tint. While `contact_in_use` is false, `/admin/inbox` is one explanation
(`#inbox-not-set-up`, linking to `/admin/pages`) with no view toggle; the shared e2e server cannot reach
it (it publishes `/contact`), so `glance-empty.spec.ts`'s own server scans it.

Display names and the task grant (group 4, spec `2026-12-05-accounts-names-and-task-grant-design.md`)
is complete. **What a display name is** is
`src/auth/display_name_rules.{hpp,cpp}`: `normalize_display_name` (ends trimmed, every whitespace run,
the Unicode spaces included, one space), `display_name_refusal` (empty, `@`, over 40 code points, a Cc
character or one that draws nothing, of any category, from our own table `draws_nothing`: invisible Cf
and the tag characters, the variation selectors, the Hangul fillers, the blank Braille pattern and the
rest; or not valid UTF-8) and `display_name_key` (ASCII
letters lower-cased); `draws_no_text` (text of nothing but spaces, control characters and characters that draw nothing) is the
one "blank" rule, shared with checklist names and items and schedule names, stored as `auth_user.display_name_key` under the unique index
`idx_auth_user_display_name_key`, which **is** the taken-name check: `create_user` and
`user_db::set_display_name` let the insert or update fail and turn that one constraint
(`is_display_name_clash`) into "That name is already in use. Choose another." (`create_error::
display_name_taken` for the former), which never names the other account. Every path that sets a
name goes through `create_user` or `set_display_name`, `--create-admin` included. A change writes one
`auth_display_name_change` row (subject, actor id, old and new name) in the same transaction;
`name_history` lists them newest first, and `remove_user` deletes the subject's. **Two more per-person
grants**, OR-ed into the session and never from `capabilities_for()`: `change_own_name`
(`auth_user.name_self_service`, default 1 for every role, `set_name_self_service`, never on one's own
account) and `create_tasks` (`auth_user.task_creator`, default 0, `set_task_creator`, a student or
mentor only, `auth::may_hold_task_grant`, cleared by a role change to anything else). Their
`auth_event` types are `name_permission_given` / `name_permission_removed` and `task_grant_given` /
`task_grant_removed`. All four per-person grants are one body, `user_db::set_person_grant`, over a
table of rules. **On the board**, `tasks::permissions_for` gives a `create_tasks` holder
`create_tasks`, `archive_tasks`, `reassign` and `edit_details`, never subtracted by the toggles (as a
coach's are not), and never `manage_settings` or `take_down_attachments`; every press re-derives it, and
a "+ New task" or "+ Add" pressed after the grant went (removed, or the role changed) is refused with
"You are no longer permitted to create tasks." and redraws the board without them
(`board_view::refuse_create`). The comment thread's post, edit, delete and attachment refuse an account
that no longer holds `use_task_board` (`comment_thread::may_use_board`). **A comment edit notifies the
names it adds** (`task_db::edit_comment` takes the fresh roster: new `task_mention` rows and "mentioned"
notifications in the edit's transaction, the editor never notified, a removed name keeping its row, so a
name typed back is not notified again; and, after the commit, a watch for each name it adds, overturning a
stored unwatch, as a post's mentions do), and
**tells the comment's author when someone else edits it** (`comment_edited`, "edited your comment", at
most one row per person per event, winning over "mentioned" for an author the edit also names; none when
the author edits their own comment or no longer holds `use_task_board`), and likewise **tells the author
when someone else deletes it** (`comment_deleted`, "deleted your comment", `task_db::delete_comment` taking
the same roster). **In Manage**, for a
`manage_users` holder, the Permissions block has
"Changing their own name" (any account but one's own; `#name-self-service-<id>`, "Allow changing their
own name" / "Remove …") and "Creating, assigning and archiving tasks" (a student or mentor;
`#task-creator-<id>`, "Allow creating, assigning and archiving tasks"), each a switch with scripts (`#name-self-service-switch-<id>`, `#task-creator-switch-<id>`) and Yes / No with
Allow / Remove without. **Changing your own name**: My account's Signing in card shows "Display
name" and the name (`#signin-name`) and "Change" (`#change-name-open`, named "Change display name"), a popup (`#change-name-dialog`, built in
`members_section`'s constructor beside `m_confirm`) or `/account/name` without JavaScript
(`src/widgets/change_name_page.{hpp,cpp}`, routed with `/account/password` by `try_account_path`, the
404 signed out); without `change_own_name` the card and the page say "Your name can be changed by a
coach." and offer no form. A save goes through `user_db::set_display_name` as the account itself,
re-checking the sign-in first; it updates `session_data::display_name`, the header card's name and
initials and the card's name in place ("Name changed."), and other tabs read it at their next press.
The form is **`ui::name_form`**, and the claim page's field is `ui::add_name_field` (both in
`src/widgets/name_form.hpp`, under Shared utilities); `set_display_name` answers the stored name. **The coach's
override**: Manage's grid starts with a "Display name" row (`#manage-name-value-<id>`) and, for a `manage_users`
holder on any account but their own, "Change…" (`#manage-name-open-<id>`), whether or not the person holds the
name permission: a `ui::name_form` (`manage-name-*`) in `#account-name-dialog`, built in `accounts_view`'s
constructor beside `account-confirm`, stacked over Manage and closed with it, or `/admin/accounts/<id>/name`
without JavaScript, in place of the sections (`account_manage::show_name_form`). The history row records the
coach. Under the grid, for a `manage_users` holder only, "Name history" (`#manage-name-history-list`, newest
first: "“Sam” → “Samwise”, by Coach Rivera, Dec 5, 3:12 pm", each name its own `<strong dir="auto">`
(isolated as `<bdi>` would be, which Wt 4.15 cannot create in an Ajax update), so a name cannot fake a
line or reorder one, "by themselves", `auth::removed_member_name` for a
removed actor, the date through `ui::short_when`) or "No changes." (`#manage-name-history-empty`). Mentions need no
change: they resolve at write time against a fresh roster and store ids, so a renamed person keeps
every past mention, the new name reaches them, and the old one reaches nobody (`members.spec.ts`).
**Choosing a name when claiming**: the claim page (`claim_page.cpp`, a plain form, so the same
without JavaScript) has, below the password, `ui::add_name_field` with the prefix `claim-name`
(`#claim-name-field`, `#claim-name-hint`), pre-filled with the current name; without `change_own_name`
no field, only "Your name on the site: <name>." (`#claim-name-note`). `user_db::redeem_claim(token,
password, display_name)` applies a changed name in the claim's one write transaction, before the
password, with the account as its own actor (the history's "by themselves", never `actor::system()`),
through the same write as `set_display_name` (`write_display_name_locked`); blank, or the stored name
once normalized, keeps the name and writes no history. A refused name (the rules, a taken key from the
unique index, or no `change_own_name`, which only a forged post reaches) refuses the whole claim as
`claim_error::name_refused` with `claim_result::sentence`: nothing written, the token unspent, the typed
name kept and marked, the password cleared. A weak password is judged with the name: `weak_password`
carries the name's sentence too when it was refused (a taken key read for it only then, since the write
never runs), and the page marks both fields and says both in its summary; every refused claim clears the
password. **The drawn name is no choice**: the claim page compares the typed name, normalized, with the one
it was drawn with, and an equal one sends no name. Every `ui::name_form` (My account, `/account/name`,
Manage's Change…) reads the stored name at the press (`name_form_options::stored`): the stored name
typed says "Nothing changed."; the drawn name (or last stored) typed when the stored one has changed
since writes nothing, shows the stored name in the field, says "This name was changed to <stored> since
you opened the form." and marks the form clean (the field holds what is stored, so leaving loses
nothing and asks nothing; `form_dirty.js` takes its baseline again at the next touch, so the old name
typed again is a change and Save saves it: a coach putting back a member's rename); neither calls
submit or writes history. So a page left open cannot put back a name changed since without being told
first. Account creation with Display name blank names the account after its username, and a refusal of
that says so: "The display name was left blank, so the username was used: <sentence>", on the Display
name field. `e2e/claim-flow.ts`'s `claimAccount` takes a `name`.


Editors (group 5, spec `2026-12-06-editors-design.md`) is complete. **Events** have native date and
time pickers with All day, Has an end time and Ends on a later day (see `date_format.hpp` below), the public schedule prints times through
`display::event_when`, and Upcoming Events draws a started event under "Happening now". **Every
Markdown field** has `ui::md_editor`'s toolbar, link popup and Write / Preview (Shared utilities).
**Task attachments** take whatever the site's images take, through `media::prepare_upload`, and other
files up to Board settings' "Largest task attachment (MB)". **A comment edit
notifies the names it adds** (above). **@mention suggestions**: the comment box, a comment's edit form
and the archive reason carry `data-mention-roster`, a JSON array of the board's display names less the
viewer's (`tasks::mention_names_json`, `src/tasks/mentions.hpp`, over the same roster a post is parsed
against: `tasks::board_roster`, `src/tasks/board_roster.hpp`, the one read of who a mention can reach), never a username; and
`resources/js/mention_suggest.js` (required by `site_shell`, after `md_editor.js`) lists up to 8 matches
while the cursor is in an "@ word" (an `@` at the start or after anything but a letter or digit, to the
next whitespace). **The query is the word the `@` starts, wherever the cursor is in it**, less punctuation at
its end, so an `@` typed before an existing "Alex Smith" asks for "Alex"; a name matches when the query
starts any word of it or starts the name with its spaces removed ("@alexst" finds "Alex Steele"), best
first: a match at the name's start, then the shortest, then alphabetical (`window.ntrMention`'s `atWord`,
`matches`, `replace`, `tabChooses`, pure, `tests/js/test_mention_suggest.mjs`, ctest `js_mention_suggest`).
Up and Down, Enter, a click or a tap choose, and Tab once something follows the `@` (with nothing typed,
Tab closes the list and moves on); Escape, or a choice, closes the list until the cursor leaves that word;
**only while the list is open are those keys taken**, so Enter is otherwise a newline. **A choice replaces
the `@` and the longest text after it that matches the start of the name** (case-insensitively, the name's
spaces skippable), or the query when it found the name by a later word, cut back to where a word of the
text ends and never further: "@|Alex Smith" stays whole, "@Al." becomes "@Alex Smith.", and "@Alex
Smithers" chosen as "Alex Smith" becomes "@Alex Smith Smithers" (the longer word kept, never cut to
"ers"). It goes through `ntrMd.apply` (undoable, counted as typing), with a space after the name unless
whitespace or punctuation already follows; that boundary is what keeps a chosen "Alex Smith" from reading
as "Alex Smithers" to `parse_mentions`, which **is still the authority**, at write
time. The list is `#mention-list` (`ul role=listbox`, options `#mention-option-<n>`), built by the
script inside the `<dialog>` the field is in (else the page's `<main>`, a landmark) so a modal popup neither covers nor
inerts it, `data-closes-first` for `dialog.js`, placed `position: fixed` under the `@`; its Escape is
prevented on the window in the capture phase, so a popup holding the field stays open. **The field
keeps its textbox role**: `aria-autocomplete="list"`, and `aria-controls` / `aria-activedescendant`
while the list is open, but no `role="combobox"` or `aria-expanded`, which axe refuses on a `<textarea>`
(`aria-allowed-role`, `aria-allowed-attr`). `aria-autocomplete` is set by the script on every such field
as it arrives (a `MutationObserver`), before any list opens; a polite `#mention-status` says how many
names are listed, put in place empty when the field takes the focus and filled on a later tick (a live
region that arrives holding its text is often not read).
Without JavaScript there is no list, and typing a name mentions as before.

Team documents (spec `2026-12-07-team-documents-design.md`) is complete: the `documents` domain and
`src/documents/` (headings, documents, a document's roles one bit set, `documents::may_open`), the
members' `/documents` page, the `/document/<id>` download (hazards, below), and the Site admin
**Documents** tab, `/admin/documents` (`src/admin/documents_admin.cpp`, `administer_site` only, last in
the Content row): a section per heading with Move up / Move down, Rename… and Delete… (only when empty:
"Move or delete its documents first."), and per document Move up / Move down, Edit… and Delete…, every
press re-checking the sign-in and `administer_site`. **Adding and editing is one form**,
`admin::document_form` (`#documents-form`), in `#documents-dialog` or, without JavaScript, on
`/admin/documents/new` and `/admin/documents/<id>`: File (adding only), Title, Description (one line,
optional), Heading (the first by default), "Who can open it" (five `ui::form_checkbox`es,
`#documents-role-<role>`), the upload note and Save. **Upload and the first save are one press**: with
JavaScript Save starts the upload and `uploaded()` delivers it, without it the file came with the post,
and either way `document_form::deliver` checks every field (each refusal on its field, the typing kept),
holds the file to `tasks::attachment_ceiling_mb()` ("This file is larger than the limit of N MB."),
then `documents::accept_document` and `add_document`; an edit is `document_db::update_document` and
never offers a file. A request over `max-request-size` is `fileTooLarge`, said with
`media::server_refused_sentence("uploaded")`. "+ Add document" with no heading yet says "Add a heading
first." and opens nothing. **No `document_db` write throws**: each runs in `write_under_lock`, which
catches a `Wt::Dbo::Exception` anywhere in it, a COMMIT that cannot get the exclusive lock among them,
rolls back through `read_then_write::rollback` (so the long-lived session keeps nothing queued for its
next transaction to flush) and answers `busy` ("nothing changed", the lock not had) or `failed`
(anything else, logged); a busy heading save keeps its popup and the typing. **A delete is the row, then
the file**: `remove_document` commits the row's delete (`document_db::remove_row`) and only then removes
the file, so a failed commit keeps both, and a file that will not go is logged and left, an orphan no
row names, while the delete answers success.

Alt text per use (spec `2026-12-07-alt-text-per-use-design.md`) is complete. **Words belong to the place,
never the image** (the hazard paragraph on descriptions below has the manifest's `places` and the startup gate): every editor of an image place (a page section, a robot's hero, a sponsor's logo, an
album photo, a coach, an alumnus) has "Alt text", "Credit" and "Decorative only"
(`admin::place_fields`), Submit for review and Publish refuse an undescribed place ("Describe this image, or tick
Decorative."), a publish writes only its own places' words, and Media, People and the picker edit places
(the review popups' "Used in" fact, each place with its words, "Decorative" or "No description"; the
picker's search reads the words of every place using an image, and choosing never copies them). **A
delete takes its places**: a page's delete its sections', a robot's or sponsor's its own and a publish the
sections it drops, each through `admin::remove_places` (`draft_publish_steps.hpp`), `write_place_words`
with an empty image key, **after** the content delete commits; a removal that fails (the image list
unreadable or holding an error elsewhere) is logged with its place keys (never the words) and said beside
the delete (`places_left_sentence`), never undone or blocking: a stale place draws nothing, because words
count only for the image they were written for and section ids are never reused. **Deleting an image takes every place written for it**
(`admin::detach_asset` erases each place whose `image_key` is the key, in the same save as the image, for
the Media Delete and a person-photo takedown alike), so a stale place's words never outlive the photo. **A
page's History revert** gives every section a new id: `admin::move_places_after_revert`
(`places_after_revert`, pure, in one `write_place_words` save) removes the old ids' places and gives a
restored image section the words of the one removed place written for its image, when exactly one removed
place and exactly one restored section have that image; anything else is undescribed, and the message
counts them ("N images on this page now need a description: Missing descriptions lists them."). Otherwise
a History revert restores content, never descriptions: a restored robot hero or sponsor logo keeps only
the words its place still holds for that image. **A tray key is never one the
image list or live content still names** (`admin::tray_taken_keys`: every listed key, every place's
`image_key`, every album, coach and alumnus key, every key a draft or working copy uses, and every key a
live section, robot or sponsor names, listed or not), so a stale place cannot hand its words to a new photo
given the same neutral key, and content whose `photo.*` image was deleted cannot show the next photo given
it once published. **Missing descriptions** is the overview's tile (`#tile-descriptions`, `#count-undescribed`, "Images
not shown until described") and `/admin/worklists/descriptions` (`admin::find_undescribed_places`, over the
same references as the other worklists, each with its `edit_path`; `add_descriptions_list`, one row per
place: where, the key, "No description" and an Edit link to its editor), listing every place whose image is
in the image list but has neither alt text nor Decorative; a key the list lacks is Missing instead, and a
draft's references never count (its words are its placements). `--export-content` writes no description,
and the seed loader reads none. The Unused list's row shows the key and the file name, an image having no
words of its own, and a missing key resolved by an upload or adoption says "The places that refer to it
show it once each is described" when any of them has no words.

Signing in with Google (spec `2026-12-08-google-sign-in-design.md`) is complete.
**Google is optional, like mail**: `auth::google_sign_in::from_config()` reads `wt_config.xml`'s
`google-oauth2-client-id`, `-client-secret` and `-redirect-endpoint`, and is null (said once on stderr) when
any is unset, the redirect path is empty or `/`, `log-config` would log Google's answer, or
`NORTHTOWN_E2E_GOOGLE_BASE` names another machine; then no Google control renders anywhere and
`/oauth2callback*` is the ordinary 404. **An account once set up has a password, a Google link, or both, never neither** (an unclaimed one
has neither, and Manage says Not set up)
(`auth_user.google_sub`, unique over non-null, and `google_email`, tier 2, shown only); Google never
creates or finds an account by email. **Google is never a proof**: Link (Google), Remove (Google) and
Remove (password) are each proved by the current password (`user_db::prove_password`, then the
`*_proved` write comparing that hash and requiring the proof's sign-in (its token row, this account's,
unexpired), each inside its immediate transaction, refusing as `signed_out`, after which the screen's
re-check retires the tab or says `auth::sign_in_ended_sentence`), through `ui::method_change_form` (`src/widgets/sign_in_methods.{hpp,cpp}`) in
`#signin-method-dialog`, or `/account/google/link`, `/account/google/unlink`, `/account/password/remove`
without JavaScript; the proof is a `ui::proved_mark` (account, sign-in, hash, 5 minutes), never the
password. Unlink and Remove end every other browser's sign-in; a Google-only account gains a password only by a coach's claim link: **"Forgot your password?" only
replaces a password that exists** (`begin_password_reset` answers an account with none as any other
refusal, and a reset link on an account with no password is no link: `claim_token_user` answers nothing for it, so the
claim page says at once that it is no longer valid, and it is left unspent; the notice after Remove password says to ask a
coach for a new link, `mail::compose_sign_in_changed` taking the `auth::sign_in_change`, `src/auth/sign_in_change.hpp`), because My
account changes the email address with no proof (`docs/known-issues.md`, "A Google-only member gains
a password only through a coach"). A claim resets the ways in to the one chosen, and a claim that
removes a way in mails its notice; My account's Google-only line says "To add a password, ask a coach
for a new link. Setting up with a password there replaces Google sign-in; you can link Google again
afterwards in My account." The claim page offers "Set up with a password" then "or set up with Google"
(`auth::claim_google_first`). **Manage's "Signs in with"** (`admin::signs_in_with_text`,
`#manage-signs-in-value-<id>`) says Password, Google, "Password, Google" or Not set up, and "Google (off)"
for a stored link while Google is off; a coach never links or unlinks. **Turned off later**, nothing is
deleted, a link still counts, and startup prints one line with the number of Google-only accounts
(`auth::google_off_warning`, `user_db::google_only_count`); the password row's Remove is never offered while Google
is off. The notice mail for each change is `ui::install_sign_in_notices` (`mail::compose_sign_in_changed`).

Test-drive feedback (spec `2026-12-08-test-drive-feedback-design.md`) is complete. **Form pages**: the claim
page, every verify state and signed-out `/members` carry `.form-page` (the heading keeps the page's left
edge, the 35rem form column is centered below it), and `ui::add_name_field` puts its hint between the label
and the field. **The inbox list's first column is the subject**, a `ui::page_link` to `/admin/inbox/<id>`
named by `contact::subject_or_placeholder(subject)` ("(no subject)" for a blank one) then a visually hidden
", from <sender>"; there is no Actions column, and specs find a message with `messageLinkName(sender)`
(`e2e/contact-fixtures.ts`). **"Decorative only" comes first** in every place's fields (below), and a checkbox
in a `.field` sits beside its words. **Uploads** shrink in the browser, show their progress, state the true
limit and record each raster's size (`upload_send.hpp`, the `media/pending/` hazard). **A gallery section has
Display: Automatic (default), Grid or Strip** (`gallery.hpp`, a select in the
page editor after Album, part of the working copy, the draft, History and `--export-content`, written only for
a gallery section; a robot's gallery is Automatic): Grid is one 4:3 frame, `cover`, or `contain` on the
surface fill when the recorded ratio is wider than 2:1 or taller than 1:2; Strip is a `ui::add_scroll_region`
named by the section heading (else `content-page-title`, the content page's `h1` id), photos whole at 20rem
(16rem below 48rem), scroll snap, Previous / Next only with scripts (`ui::scripted_slot`,
`resources/js/gallery_strip.js`, `aria-disabled` at an end, never autoplay); with scripts, while the photos overflow,
the track is `data-centred`: the current photo (`.is-current`, the nearest to the middle) centered, its neighbours
at 0.9 scale with the picture dimmed, and the arrows round icon buttons (`chevron_left` / `chevron_right`, "Previous
photo in <name>") over its edges; overflow is measured from layout boxes (`offsetLeft` / `offsetWidth`), never drawn
rects, which carry the scale; Automatic is marked by the server
(`data-count`, `.gallery-some` above 3, `.gallery-many` above 6) and chosen by the stylesheet by width. The
e2e fixture `/e2e-galleries` is a published page left out of the nav.

**Students have no email address** (spec `2026-12-09-students-no-email-design.md`; district policy: the
site never mails a student). `user_db::set_email` and `mint_verification_token` refuse a Student
(`email_error::student_account`, said as `auth::student_email_sentence`), after the permission check;
`verified_email` and the sign-in notice answer nothing for one, and every sender reads an address through
them (the change-password notice included); a role change to Student clears the address and its
confirmation, spends its verification tokens and drops its unsent outbox rows unless another account holds
the address. My account shows a Student no email panel and no daily-summary time, and says "Ask a coach if
you need a new link to sign in." (`#signin-student-note`); the Forgot form says "Students: ask a coach for a
new link." (`#reset-student-note`); Manage's line names no email state for a Student. A coach's new claim
link is a Student's reset. An e2e or unit-test member that adds an address is a Mentor.

The accounts and documents follow-ups (spec `2026-12-10-accounts-documents-followups-design.md`) are
complete. **The claim page asks for the new password twice** (`#claim-password-again`; a mismatch, checked
before the claim runs, says `change_password_form::mismatch_message` on that field, spends nothing and
keeps the name), and every e2e claim fills both. **Every claim link has a Copy button**
(`#claim-link-copy`, the `clipboard` / `clipboard_check` icons, a polite `#claim-link-copy-status`
"Copied." or "Couldn't copy. Select the link and copy it."), copied in the browser by
`resources/js/copy_link.js`, scripts only. **After Create account** the form is replaced by
`#account-created` ("Created <username> (<display name>), <Role>."), the link, its QR and Copy, then
`#account-create-another` and `#account-created-manage` (Manage's popup, focus on its heading, or
`/admin/accounts/<id>`). Manage's grid columns are fixed, and Change role follows `ui::follow_dirty`.
**Documents**: "+ Add document" under each heading (`#documents-add-<heading id>`,
`/admin/documents/new/<heading id>` without JavaScript; with no heading, "Add a heading, then add documents
under it."); choosing a file fills an empty Title with its name less the last extension; and
"Who can open it" has, with JavaScript only, a joined **All / None** pair (`ui::add_button_pair`, prefix
`documents-roles`, group "Select roles": `#documents-roles-first` / `-second`) that ticks or unticks the five role
switches in the browser (`resources/js/document_form.js`, counted as typing); "Everyone" is gone, and without
scripts there is no pair, only the five switches.

**Adding people** (spec `2026-12-11-add-people-design.md`) is complete. `/admin/media/people` has "+ Add
coach" (`#staff-add`) after the last Staff row and "+ Add alumnus" (`#alumni-add`) after the last Alumni
row, each opening `#staff-add-dialog` / `#alumni-add-dialog` (built in the screen's constructor), or
`/admin/media/people/staff/new` / `/alumni/new` without JavaScript (exact compares in `admin_shell.cpp`'s
dispatcher; everything else under `/admin/media/people/` the 404). The rows and the Add form share one
field builder (`add_staff_fields` / `add_alumni_fields`), so the fields and the photo's words rules are one
copy. Name is the only required field; a duplicate (name, role) or (name, graduation year) is refused inside
the save, under the write lock, on the Name field with the typing kept; a graduation year is a text field
(`inputmode="numeric"`) read as typed: blank (no year) or a whole number 1900–2100. One
`manifest_writer::save` per Add, no History; a new person starts unpublished, a coach last, an alumnus
before the first lower graduation year. After Add, "Added <name>. They are not on the site until you
publish them." is announced and the focus is on the new row's Publish; the page without JavaScript returns
to the list, which says the same and autofocuses Publish, carried by `admin::notice_carrier`
(`src/admin/notice_carrier.hpp`), which `northtown_app` takes at the top of every `handle_path` and clears
in `forget_session`, so it never outlives its one navigation.

**The album editor and the library are complete** (spec `2026-12-11-media-library-album-editor-design.md`).
A page's gallery section and a robot's gallery are a grid of tiles (`album_draft_editor`), each "<caption or
key>, photo N of M", a photo dragged to a new place (`resources/js/album_drag.js`, `window.ntrAlbumDrop`
through `album_drop_bridge`'s `albumDrop` `JSignal`; mouse or pen after 6px, a touch long press after 450 ms,
an orange `album-drop` bar, Escape cancels) or moved with First / Move earlier / Move later / Last in
`#album-photo-dialog`, whose position sentence and strip follow each move and whose caption and place fields
store as typed (`album-photo-form`, `track_working`; Done only closes). A removed photo leaves the grid for
"N photos removed, still on the site until published" with Undo. Without JavaScript a tile is a link to the
photo's page, `/admin/pages/<slug>/album/<section id|new-n>/<n>` or `/admin/robots/<id>/album/<n>` (the
same moves as posts, Save, Remove asked in place; anything else under them the 404). **A draft holds each
touched album's whole state** (`admin::album_state`: `base`, the live album when the copy began, and
`photos`, in `album_changes_json` as `{"albums": …}`; a state equal to live is dropped, and a store drops the
state of an album no section or slug still names); an old array is read against the live album at each read,
its `album:<name>` placements folded in. Publish's album step is `apply_album_states` over
`merge_album_state` (a deleted key left out, a live add appended, a live removal kept unless the copy changed that photo's words or caption, and a caption or words the copy left as its base held them taken from live), and the editor draws and edits the state rebased on the live album (`admin::rebased`), so its grid, the preview and Publish agree. Submit and Publish ask every photo whose
words the copy added or changed for a description (`album_states_refusal`). **`/admin/media` is the library**
(`media_library_view.cpp` over `media_library.hpp`): a labelled search (key, file name, any place's words or
caption), chips (All, In albums, On pages, Robots & sponsors, Not used) and a sort, all in the address
(`/admin/media[/in/<albums|pages|items|unused>][/sort/<oldest|key>][/find/<q>]`, `/page/<n>`), 60 tiles a
page with Show more, and `#media-image-dialog` (`/admin/media/image/<key>` without JavaScript): facts, Used in
(each place, its words and its editor in a new tab), Replace file… (the key fixed) and Delete… (naming the
places it leaves). **Album words, captions and order change only through a draft and Publish**; the library
edits no words, and an album no page or robot shows has no editor.

People as cards (spec `2026-12-11-people-cards-used-in-design.md`) is complete. `/admin/media/people` draws a card per person (`src/admin/people_cards.{hpp,cpp}`: picture or the person placeholder, the name on one line with its tooltip in `li.person-card-slot`, "Not on site"): Staff one grid `#people-staff-grid` by `ordinal, name`, alumni a grid per year `#people-alumni-grid-<year|none>` under `h3` "Class of <year>", newest first, "No year" last, each `ul.people-grid[data-people-grid]` with `data-drag="on"` at two or more cards with scripts. A card (`staff-card-<n>` / `alumni-card-<n>`, n the manifest index) opens `#person-dialog` (built in the constructor, refilled per person, the closed contents retired), holding the person's form and a Position block (`#person-position`, First / Move earlier / Move later / Last); without JavaScript it is a link to `/admin/media/people/staff/<n>` or `/alumni/<n>` (`people_person_path`; anything else the 404), whose posts refuse a changed list with "This list changed since the page was opened." Order is `src/admin/people_order.hpp`: a staff move rewrites ordinals 1…N, never the array; every alumni write groups the array by year first, and the public Alumni section draws the same order (`alumni.ordinal`, `media` v2). Dragging is `resources/js/people_drag.js` (the shared gesture, `resources/js/drag_gesture.js`, its geometry through `window.ntrDragGesture`'s `slotAt` / `barBetween`), reporting `window.ntrPeopleDrop(grid, from, to, build)` to `people_drop_bridge`'s `JSignal` (constructor and `enableAjax()`). A drop is refused, "This list changed since it was shown. Nothing was moved.", only when the moved person or the people drawn either side of where it landed are gone from that grid or swapped (`admin::place_drop`, `people_order.hpp`, over `list_order::place_in_list`, the Pages list's rule; a person is matched by name and role or year, else by name alone when it is held once), so someone added or removed elsewhere refuses nothing, a drag never leaves its grid and an alumnus never changes year by dragging; the Position buttons and the no-JavaScript posts still refuse any change to the list. **Used in lands on the spot**: the library's popup and `/admin/media/image/<key>` link to `<editor>#<anchor>` (`src/admin/editor_anchors.hpp`, `use_anchor`; one entry per gallery showing an album, from `image_reference::homes`; a draft's at the editor's top); the Needs input and Missing descriptions worklists' Edit links land the same way (`needs_input_hit::anchor`: a section's anchor, `admin::page_details_anchor` for a page's own fields, the top for a robot, sponsor or event), and `resources/js/scroll_to_use.js` scrolls there once the editor is drawn and adds `.use-highlight` (the `use-highlight` role, held 1 s then faded; shown 2 s under reduced motion), stopping once the person scrolls, presses or types.

Help, the photo questions and the section accordion (spec
`2026-12-11-help-photo-questions-section-accordion-design.md`) are complete. **Help**: every page editor field
(Page details, each section's fields and every place's Decorative, Alt text and Credit) and Accounts' Set up
header has the circled "?" (`ui::add_help_button`, Shared utilities, icons). **The people editor asks about
photos at the press**, not with boxes on the form: Save, when its photo choices apply
(`admin::choices_for_save`, `src/admin/photo_choices.hpp`, pure), asks "Save <name>'s changes?"
(`#person-save-photo`, Cancel then Save, primary) with "Also delete their previous photo"
(`#person-save-photo-previous`, ticked, while the saved photo is listed, changed and used by nothing else) and,
for photos **uploaded** into the field during this edit and replaced before saving (never a library photo
picked or a key typed: `picker_options::on_uploaded`), "Also delete the photo you replaced before saving
(<key>)" or "… the N photos …" (`#person-save-photo-replaced`), asked even when the saved photo is put back;
Delete asks with "Also delete their photo" (`#person-delete-photo`) when the photo is listed and only theirs. A Save in `#person-dialog` redraws only the person, keeping the popup's summary and its note, and a popup Delete
puts the focus on a refusal's summary, else the section's heading, never the kept photo's note (`toast.js` empties it a
moment before writing it again, so the focus would land on an empty element; the rewrite is heard politely wherever the
focus is).
Every box is decided again at the confirm, and the confirm re-runs the whole Save; without JavaScript both are
`ui::add_inline_confirmation` with the same ids. **A page's sections are an accordion**: each is
`section-<id>` (the anchor `editor_anchors.hpp` spells) holding a `<details>` from `ui::add_disclosure`, its
summary the heading (else "Text (no heading)", `admin::section_summary` / `section_untitled`,
`src/admin/section_list.hpp`) and a hidden ", Text, section 1 of 3"; all start closed, and a rebuild draws
open the ones the browser reported open (`section_list_bridge::toggled()`, `window.ntrSectionToggle`, held
until the bridge's functions exist and then flushed), plus a section just added, moved by a button, or holding a
refused field. The Order field is gone: "Section N actions" holds First / Move earlier / Move later / Last
(`section-<id>-first`, `-earlier`, `-later`, `-last`) and Delete section…; every move is
`page_editor_screen::move_section`, a store of the working copy. **Dragging** is `resources/js/section_drag.js`
(the shared gesture, `drag_gesture.js`, the summary the handle, the module's geometry with its axes swapped),
reporting `window.ntrSectionDrop(from, to, build)` against `#section-list`'s `data-section-build`; a stale or
refused drop puts the bar back and refocuses its summary (`ui::focus_selector_in_place`), and a dropped
closed section stays closed. The script also holds the one document `toggle` listener (its `FOLDS` table routes a
section's toggle to `ntrSectionToggle` and a document heading's to `ntrHeadingToggle`; `ntrToggleFlush`, which
`ntrSectionFlush` names too, sends what was held) and keeps a summary in
step with its heading and its type as changed, reporting a toggle only when it changes what was last reported.
A Used in landing inside a closed section opens it (`scroll_to_use.js`). A new section open at Publish stays open
under the id the publish gave it. **`/admin/pages/<slug>/open/<section id|new-n>`** is the editor with that section
drawn open by the server (anything else under `/open/` the 404): without JavaScript an album photo page's way back
and its Remove return there, with `#section-<id>-album`.

Switches, the centered strip and My account's rows (spec `2026-12-12-switches-strip-account-layout-design.md`) are
complete. **Every on/off choice is a `ui::form_switch`** (Shared utilities), in forms (an event's All day and its
parts, every place's Decorative only, a document's roles, Board settings' toggles) and where a change
saves at once (My account's task notifications, "Show read notifications", Manage's Permissions as
`#<stem>-switch-<id>`, uploading on and disabled with "Included with drafting" while drafting is on, and a person's
"On the site", `#<kind>-on-site-<n>`, in their popup and page, at the left of the form's last row with Save and Delete
at its right, `.person-actions`). **My account's Signing in card** is `.signin-grid`:
rows Display name, Password ("Set" / "Not set") and Google ("Linked to …" / "Not linked"), each label | value |
small actions ("Change", "Remove", "Link", their full names through `ui::set_button_label` / `ui::set_link_label`),
spanning two of `.account-cards`' columns from 48rem; the unlink question is "Remove Google sign-in?" and the link
popup "Link Google sign-in". **Dates and times** is `.prefs-grid`, Clock and Date order each beside its label.

The toasts and drag batch (spec `2026-12-13-toasts-drag-batch-design.md`) is complete. **Confirmations are toasts**
(`ui::toast`, Shared utilities): `status_region::announce()` raises one, while a refusal, a field's error and any
consequence or instruction the person must act on stay in place. **The Strip's ends are its photos**: a centered track
ends at the first and last photo's snap positions (`gallery_strip.js`, from layout boxes), so the last photo centers and
Next is disabled there in every engine. **"Export the site's text" is the Admin role's alone** (`admin::may_export_content`,
re-checked at the press). **Documents move by drag** (`resources/js/documents_drag.js`, a configuration of
`drag_gesture.js` with `lists` and `keyboard`): a grip in its own first cell under a visually hidden "Move" header,
within a heading or to another (an empty heading shows a drop zone), and Move up / Move down as stacked icon buttons
at the right that cross headings; each heading carries its own stamp (its document ids in order), and
`document_db::move_document(id, heading, index)` refuses, inside its write lock, only when the source or target
heading changed ("This list changed since it was shown. Nothing was moved."). **The Pages list sets the menu order**
(`resources/js/pages_drag.js`, `window.ntrPagesDrop`, `content_db::reorder_pages`, `src/admin/page_order.hpp`): "Pages
on the site appear in the main navigation in this order.", a page on the site that `nav::build` leaves out (a NEEDS-INPUT title or nav label) carries a "Not in the menu"
state pill (a page Not on site shows only its Not on site pill), and there is no Navigation order column or field. **`nav_order` is not in drafts or working copies** (an old payload's is read and
ignored), so a reorder never makes a copy "changed since"; Publish and a History revert leave it, and the Publish
question names the place ("It will appear in the menu after <label>" / "It will appear first in the menu"). A move
records History ("Reordered the pages", `admin::page_reorder_summary`) before writing the order, and withdraws that row when
the order is then not written (`revision_db::withdraw_reorder`, which removes only a reorder's row); such a row offers no Revert
("The order is set on the Pages list.") and `latest_revision_id` skips it. **A drafter moves only pages Not on site**,
placed among the others without changing their relative order (`admin::place_page` over `place_in_list`, which refuses a move whose
neighbours drawn either side of the drop are gone or swapped); a forged move of a live page is refused. A drop back in
its own place writes and says nothing. **A Needs input Edit link for a draft** lands where the viewer's own working copy
draws the section (`needs_input_anchor_for(draft, viewer_copy)`), never another person's copy.

Draft changes and review (spec `2026-12-14-draft-changes-review-design.md`) is complete. **What a draft changes** is
`/admin/<pages/<slug>|robots/<id>|sponsors/<id>|events/<id>>/changes` (the viewer's own working copy, else the draft),
`/changes/draft` and `/changes/submission/<n>` (anything else under `/changes` the 404; Preview's access), a `.form-page`
whose column is `--form-column: 48rem` (a form page's column is `var(--form-column, 35rem)`, never a `<dialog>`): a box per
changed section, removed words `<s>` on a red tint and added `<u>` on a green one, each with a hidden "removed:" /
"added:", format notes in words, unchanged sections folded (`N sections unchanged — Show`, "Hide" while open), photos as cards (Replaced
side by side at every width, `This image was deleted`, a drafter's withheld key the stand-in on both sides) with the
whole album as a strip and a full-screen viewer (`#changes-photo-dialog`). It is reached from the editor's banner (`#draft-changes-link`), the drafts list
(`#draft-changes-<kind>-<id>`) and Publish's question (`#publish-see-changes`, a new tab). **Each Submit for review is
kept** (`draft_submission`, numbered per item, with live as it was), deleted with the item and kept by Discard draft;
a submission is a record, never a use of an image, and a takedown strips the key from it. **A student's or mentor's
Submit opens a review task** (`Review: <subject>`, type `Site review`, in Review, watched by its author and every coach,
who get `review_submitted`, "submitted this task for review"); a coach's own Submit makes none. **A review task moves
only with its draft** (`task_error::review_locked`, "This review moves with its draft.": no drag, "⋯", Status, edit,
assignees or Archive, and `/tasks/<id>/archive` is the 404). A coach's **Send back…** (`#send-back`, `send-back-confirm`,
the note `#send-back-note`) assigns the task to the author with the note as a comment, and the author's banner says
"Sent back by <name> — see the review task" (`#sent-back-note`); a draft submitted again since the coach opened it is
refused, under the task's write lock, with "The draft changed since you opened it. Nothing was sent back.", and an author
who can no longer draft is said instead of the button (`#send-back-unavailable`); a new Submit moves it back to Review; Publish, Discard
draft and Delete archive it. **"Comment on this change"** on the changes view links to `/tasks/<id>/comment/<n>/<change
id>` (for `draft_content` or `administer_site` holders on the board; a closed review, an unknown number or id the 404),
the task page with the comment box holding the quote and a link to the change; a review task's comment box says
"The task board is seen by the whole team. Keep students' names and photo descriptions out of comments." **Parents no
longer draft** (above).

Sponsors by dragging (spec `2026-12-15-sponsors-drag-document-headings-design.md`, Part 1) is complete. `/admin/sponsors`
is a table per tier, each under an `h2` with the tier's name (`#sponsors-tier-<slug>-heading`; the table keeps a visually
hidden caption), the public tiers first, then any other by name (`admin::sponsor_tables`, `src/admin/sponsor_order.hpp`;
`#sponsors-tier-business` / `-foundations` / `-education`, `#sponsors-tier-other-<n>`), only tiers holding a sponsor, under
"Sponsors appear on the site in this order within each tier." A sponsor is dragged within its own tier
(`resources/js/sponsors_drag.js`, `window.ntrSponsorsDrop(tier, sponsorId, index, build)`, `sponsors_drop_bridge`, the
tier read again under the write lock) or moved with the stacked Move up / Move down, live at once
(`content_db::reorder_sponsors`, which refuses any list that is not exactly the tier's sponsors), recording "Reordered the
sponsors" with no Revert ("The order is set on the Sponsors list."); a drop is refused as stale only when the sponsors
drawn either side of it are gone or swapped, or the sponsor changed tier (the Pages list's rule). A drafter moves only
sponsors Not on site. **`sort_order` is not in drafts or working copies** (`to_draft_json`; an old payload's is read and
ignored, and the changes view skips it): `content_db::update_sponsor` ignores the order it is handed and keeps the stored
one, or puts the sponsor last in a new tier (`sponsor_order_for`, which the preview uses), so Publish, Unpublish, a
History revert and a re-point never move a sponsor; a new sponsor goes last in its own tier, and one restored after
deletion keeps its snapshot's order (ties by name, then id). Reads order a tier by `sort_order, name, id`.

Document headings fold and drag (spec `2026-12-15-sponsors-drag-document-headings-design.md`, Part 2) is complete. On
`/admin/documents` each heading's documents are a `ui::add_disclosure`, `#documents-heading-fold-<id>`, whose summary is
the heading's `h2#documents-heading-name-<id>` (through `ui::disclosure_summary`) and a hidden ", N documents"; the grip
`#documents-heading-grip-<id>` (with scripts and two or more headings only), Rename…, Delete… and the moves sit in a bar
beside the summary and **never inside it** (a button in a `<summary>` toggles it). All start open; a fold is reported
through `section_drag.js`'s one toggle listener and kept for the screen's life, never stored; a heading added, moved by
its buttons or receiving a document is drawn open, and a dragged one keeps its fold. A heading drags by its grip, or
Space or Enter (`resources/js/document_headings_drag.js`, `window.ntrHeadingsDrop(id, index, build)` against
`#documents-admin-list`'s `data-headings-build`), taking its documents, through `document_db::move_heading_to`, which
refuses under its write lock only when the headings drawn either side of the drop are gone or swapped
(`list_order::place_in_list`) and writes nothing for a drop back in place. **A document's drag skips a folded heading**
(`ntrDocumentsDrag.takesDrop`, pointer and keyboard alike). `reload()` draws the list in a new container, because Wt
cannot create a `<details>` in an Ajax update.

Document highlights (spec `2026-12-15-document-highlights-design.md`) is complete. **Highlighted now** is `highlighted_at`
set and `highlight_until` unset or later than now; **counted** for a viewer is highlighted now with the viewer's own role
ticked (never `administer_site`), **listed** is highlighted now and `documents::may_open`, and **unseen** is counted, with a
`document_highlight_role` row for the viewer's role whose `since` is after their `seen_at` (or none) and whose `by_user_id`
is not theirs: all in `documents::highlights_for` (`src/documents/highlight.{hpp,cpp}`, pure). Becoming highlighted sets
`highlighted_at` and writes a row per ticked role; a role ticked later while highlighted gets its own row (only it is
notified); changing the end notifies nobody; nobody is notified of their own action. No mail, no History. **On the
Documents tab**, each document has **Highlight…** (`#documents-highlight-<id>`, "Highlighted…" on one highlighted now, whose
row shows the `Highlighted` pill `#documents-highlighted-<id>` and its end, `#documents-highlight-end-<id>`, in a Highlight
cell after the title under a visually hidden header, never in the row header), opening `admin::document_highlight_form`
(`src/admin/document_highlight_form.{hpp,cpp}`) in `#documents-highlight-dialog`, or `/admin/documents/<id>/highlight`
without JavaScript (exact; anything under it the 404): Indefinitely, For N days (1–365) or weeks (1–52), or Until a date
(through the end of that day in `attendance::team_zone()`, UTC unset; a past day, or one more than 365 days ahead, refused: "Choose a date within a year."), radios in one `WButtonGroup`,
each part shown for its choice with scripts and every part without, only the chosen one's fields read; Stop highlighting
on one highlighted now; a span reopens as Until (`documents::last_day_of`). The no-JavaScript save carries its toast to
the list (`documents_admin::say_carried`), and every press re-checks through `admin::documents_press_refusal`. **On
`/documents`**, when the viewer may open any document highlighted now, the page starts with `#documents-highlighted`, an
open `ui::add_disclosure` whose summary is `h2#documents-highlighted-heading` "Highlighted" and the visible count
(`#documents-highlighted-count`, " (N documents)"), listing them most recently highlighted first with "Under <heading>"
(ids `highlighted-document-…`) and no end date; an unseen one carries `.document-unseen-dot` before its title there and under
its heading, "Highlighted since your last visit" visually hidden (`<prefix>-unseen-text-<id>`, the link's
`aria-describedby`) and as a tooltip. The page reads `seen_at`, draws from the event's one read of the documents (`documents::documents_reads`, shared with the bell and the link through `document_counts_now`), then `mark_seen`s and redraws the bell and link from those reads with nothing unseen.
**The Documents link** (`#member-documents`) carries `member-link-highlighted`, a steady gold glow (never animated; dropped
while focused, so the focus ring sits on the member band), and the `aria-label` "Documents, N highlighted" while counted
is above 0 (`documents::documents_link_for` / `show_documents_link`, from `northtown_app::refresh_documents_link` on every
member-area refresh); its text stays "Documents", and the `aria-label` is always set, since Wt cannot remove one. The
colour roles are `highlight-surface`, `highlight-link` and `highlight-glow` (the glow and the section's gold edge are
decoration, with no pair; the words carry the state), with the pairs `*-highlight` and `ui-brand-highlight`. **Every
signed-in role has the bell** (the header_panel paragraph, below).

Links as team documents (spec `2026-12-17-document-links-design.md`) are complete. A document is **a file or a link**
(`kind` `link`, `document.url`, documents v3, no file in `media/documents/`). The address is
`documents::link_address_from` (`src/documents/link_address.hpp`) over `links::website_from`, at most 2,000 bytes,
refused on `#documents-url` (never marked required: both parts are drawn without scripts), and the store
(`document_db::insert_link`, `update_document`'s `bad_address`) and `/documents` accept only an address in that
rule's stored form, **`documents::is_stored_address`**. The add form's choice is
`#documents-source` (A file / A link, CSS-switched with scripts, both parts drawn without and only the chosen one
read), and Edit never offers it or changes `kind`. `/documents` draws a link through `ui::mark_external`, its host
(`links::host_for_display`) where a file shows its type and size (`documents::meta_line`), and a stored address that is
not `is_stored_address` as its title alone; the Documents tab's column is "Type" ("Link, <host>"), and a link's delete
asks "Delete link". `/document/<id>` for a link is the ordinary 404 byte for byte, `remove_document` touches no file for
one, and highlights, the bell and the glow count links like files. **"Who can open it" only hides a link**
(`#documents-url-note`; `docs/known-issues.md`).

Dynamic updates (spec `2026-12-15-dynamic-updates-design.md`) is complete. **Every signed-in tab with scripts ticks**
(`resources/js/live_updates.js`, `window.ntrLiveTick`, `northtown_app`'s `liveTick` `JSignal<std::string, std::string>`
carrying `document.activeElement.id` and `ntrDialog.dirtyOpen()`, defined in the constructor and again in
`enableAjax()`, never a `JSlot`) on the period `<html data-live-period>` names (`ui::live_period_ms`,
`src/widgets/live_period.hpp`: 5000 on every board path `tasks::board_filter_from` accepts (a `/find/<q>` search included), on the account list and on a
task page (`/tasks/<id>` and its comment route, never `/tasks/<id>/archive`),
60000 on every other signed-in page, 0 signed out and before the upgrade, a new period counted from its change), only
while the page is visible (a tab shown again past its due time sends one tick, never a burst), and never while a tick is
in flight, any request of the tab's own is pending (a count over `XMLHttpRequest.prototype.send`, Wt's server-push long
poll included) or a drag is active; a skipped tick is tried again a second later. **A tick is an event**: `live_tick`
re-checks the sign-in first (ended: retired, as a press), then `ui::live_tick_step_for` (`live_tick.hpp`) decides: the
current route's verdict changed for this viewer (`ui::route_verdict_for`, `src/widgets/live_access.{hpp,cpp}`: the route's
gates and an access variant — `admin::access_of` on every `/admin` path, the board's own `tasks::permissions_for` bits on
`/tasks`, `may_view_changes` (`src/admin/review_access.hpp`) only on the comment route — the check `try_admin_path`,
`try_tasks_path` and `try_notifications_path` start from) or another user: `navigate` (`handle_path` for the same path);
only the member area's shape changed (`ui::member_area_shape_of`, which `populate_member_area` and `refresh_badge` draw
every link and the bell's task half from): rebuild the member area alone, never the content; anything else (a grant the
screen does not draw, such as "Changing their own name"): record it, redraw nothing. Then `live_refresh_header()` (the
bell's and the mail icon's `header_panel::live_refresh()`, and the Documents link, each only when its counters moved) and
the current `ui::live_screen`'s `live_update()` (a screen registers with `render_context::show_live(this)`, must be a
`Wt::WObject`, reads the tick's facts through `current_live_facts()`, and is forgotten by `retire_content`). **What a tick
never does**: move the focus (except a focused card's or row's control following it, through
`ui::focus_in_place_if_lost`, or to its column heading or the table caption when it left), scroll, close a popup, panel
or menu, or touch typing. **The board in place** (`board_view`): `tasks::board_revision_now()`
(`src/tasks/board_revision.hpp`, in memory, one per process, raised after the commit of every write a card or column
shows — create, a title, type, end date or assignee edit, move, archive, unarchive, blockers, type create, rename,
recolor and delete, an assignment purge, a review's moves, a display name, every checklist write (the card's count) — never a description, start date, comment,
watch or notification; read **before** the load) against what it drew; it reloads under its own filter and redraws only
what `tasks::diff_board` (`board_diff.hpp`, pure: removed, moved by the fewest cards, added, changed by the card's
fingerprint, which leaves out the checklist count: a count change alone is set in place, untinted) finds, each redrawn card `.board-card-updated` (an outline in the `board-updated` role, no transition, taken
off by the browser after 2 s); the tab that made a change tints nothing; a focused card that changed column is said as a
toast, "<title> moved to <column>.", one that went "<title> was archived." (one only filtered out says nothing); it waits
while a "⋯" menu is open or the New task popup holds typing. **The quick look is told, never redrawn**
(`quick_look::live_check()`, from the board only; the timeline has no ticks): a task version past the editor's
`loaded_version()` shows "This task was changed since you opened it. Reload it to see the change." once in
`#quick-look-changed` with `#quick-look-reload` (asking "Discard what you've entered?" first when there is unsaved work,
then drawing the task again in the open popup, the old holder retired into `m_retired`); archived or gone, "This task was
archived since you opened it." in `#quick-look-archived` with a Close that is a close request. **Accounts in place**
(`accounts_view`): `auth::accounts_revision_now()` (`src/auth/accounts_revision.hpp`, in memory, raised after the commit of
every write the list or Manage shows — create, delete, role, a claim with a password or Google, a Google link or unlink,
a password removed, a claim or reset link, a display name, an email set, confirmed or removed, an attendance number, each
per-person grant — never a sign-in or token refresh), redrawing only what `admin::diff_accounts` (`accounts_diff.hpp`)
finds under the search and chip in force, each row's cells tinted `.account-row-updated` (an inset shadow in the
`account-updated` role) for 2 s; a focused Manage button follows its row, else `#accounts-caption`. **An open Manage**
(`account_manage::live_update`) redraws every part that holds no typing (the role row with Change role moved and the
number row typed in or focused are kept), keeps the focus by id, else its heading, and points its close back at the
redrawn row; it waits while its confirm or name popup is over it and catches up at the first tick after
(`live_pending()`); a deleted account says "This account was deleted." with a Close; a claim link still shown once the
account is set up elsewhere says "This link has been used." (`#claim-link-used`, static text, and a toast once per link, since Manage's body is redrawn at each tick). **A board card is never lifted while a tick's answer is still to come** (`window.ntrLive.inFlight()`, read by `board_drag.js`; a lost answer holds lifts back at most 30 s); the other lists on `drag_gesture.js` do not wait, because no tick redraws them, and **a list a tick ever redraws must wait the same way** (a checklist's items do: `checklist.js`'s `ready()`). **`NORTHTOWN_E2E_LIVE_PERIOD_MS`** is
test-only, like `NORTHTOWN_E2E_GOOGLE_BASE`: a ceiling (500–600000 ms) on both periods, honored only alongside
`NORTHTOWN_SIGNIN_MAX_PER_HOUR`, said on stderr; the e2e suite does not set it. `docs/known-issues.md`, "Dynamic updates",
has the limits (a visible tab keeps its Wt session, the XHR wrapper to re-check on a Wt upgrade, the in-memory revisions,
a navigating tick on a redirecting route pushing a history entry, the per-tick reads).

Checklists (spec `2026-12-17-checklists-copy-search-design.md`, Part 1) are complete. **Storage**: `task_checklist` and
`task_checklist_item` (tasks v3; an item carries its task's id too, and every read joins the item to its own checklist and
task, so a stray row is never counted); a name is 1–80 code points, an item one line of plain text 1–200, at most 20
checklists per task and 200 items per checklist, a multi-line paste all or nothing, and text that draws nothing (only
spaces or invisible characters) is blank (`src/tasks/checklist_rules.{hpp,cpp}`, pure). **Every write is per row**
(`task_db::add_checklist` … `apply_ticks`, `uncheck_all`), each through `checklist_write`: `db::begin_immediate`, a refusal
rolled back, `raise_board_revision()` after the commit and only when something was written, and **never the task's
`version`**, so a tick never makes the quick look's "changed since you opened it" note or the task form dirty (the panel
is `data-dirty-ignore`). An item edited or deleted since it was drawn, a move whose neighbours drawn either side have gone
(`list_order::place_in_list`), and a Delete checklist… whose name or item count differs from what the question showed are
refused with "This checklist changed since it was shown." (moves: `list_order::stale_list_sentence`) and redrawn, the
typing kept. **An added item waits for the task's Save changes** (spec `2026-12-19-checklist-polish-design.md`): it is
drawn at once with a "Not saved" tag and its own Remove (`#checklist-pending-<n>-remove`), said as the toast "Added." with
the note "Save changes to keep it.", and handed to the editor through `pending_count()`, `pending_changed()`,
`commit_pending()` (a `pending_commit`: what was added, the refusals, and whether the task had closed) and
`discard_pending()`; the editor names them in its status ("Unsaved changes: Title and 2 checklist items."), and keeps **one
server mark** for the form and the quick look's popup, `task_editor::sync_server_mark()` (`ui::mark_changed` /
`unmark_changed` and `ui::mark_popup_work`), due while items are pending, the assignees differ from those loaded
(`assignees_changed()`, so a chip added then removed is no change) or a stale save's row was adopted, and withdrawn
otherwise, Revert sending it last; Save runs `update_task`
first, then `add_items` per checklist (a Save holding only items skips `update_task`; fields saved but items refused say
"Saved the task's fields."), Revert removes them, and a checklist deleted meanwhile, a task closed or the panel turned
read-only keeps their words in the note ("These items weren't added: …"); deleting one's own checklist takes its
pending items, which its question counts. Ticks, edits, deletes, moves and every checklist operation stay immediate.
Adding, renaming and deleting a checklist are Activity events that notify nobody; ticks and
item edits are not history. **`tasks::checklist_panel`** (`src/tasks/checklist_panel.{hpp,cpp}`, in `task_editor`, on the
task page and in the quick look) re-derives `edit_details` at every press; an archived task's checklists are drawn
read-only and a review task has none. Each item is a `ui::form_checkbox` box (`#checklist-item-<iid>-box`) with its
"ticked by <name> · <when>" (`ui::short_when`, `auth::removed_member_name`), Edit (one edit open at a time; a refused edit's
words go to "Add an item", said in the note), Delete (immediate) and Move up / Move down; a checklist's "⋯"
(`#checklist-<cid>-more`, `ntChecklistMoreOutside`, its signal owned by a child with no fixed id, so a quick look's
retired panel never shadows it) holds Rename…, Move up, Move down, Uncheck all… and Delete checklist…
(asked through the screen's `confirm_popup`); "+ Add checklist" (`#checklist-add-open`). **Without JavaScript** the "⋯"
actions are plain buttons in the header (the same ids), the questions are in place (`add_inline_confirmation`), the add
form is drawn open, a box's change writes nothing, and **Save ticks** (`#checklist-<cid>-save-ticks`) writes only the boxes
that differ from what was drawn (`apply_ticks`), so a box left as drawn never undoes another's tick; because Wt posts
every box with any press, another press's redraw keeps the boxes as posted (`m_posted_ticks`) and writes none, and Uncheck
all or Delete forgets them. **Items drag within their checklist** (`resources/js/checklist.js`, a `drag_gesture.js`
configuration `checklist`, `keyboard: true`, the documents' geometry): a grip (`#checklist-item-<iid>-grip`, scripts only,
two or more items, in the quick look too, its Move up / Move down a stacked pair, `resources/scss/_move_stack.scss`, the mixin the Documents, Pages and
Sponsors lists' stacks share) reports `window.ntrChecklistDrop(checklistId, itemId, index, build)` to
`checklist_drop_bridge` (one per panel, under Wt's own id and the class `checklist-drop-bridge`, so a quick look's
retired editor's bridge never shadows the new one), and a drop is the Move buttons' own path.
**Live**: a task page ticks every 5 s; `task_editor` is its `ui::live_screen` (`ctx.show_live(editor)`), and the board's
quick look calls `task_editor::live_checklists` from `quick_look::live_check(facts)`. `checklist_panel::live_update` reads
the checklists once per tick and redraws only what differs (a tick elsewhere set in place); it never redraws an add field,
a row in edit mode or an open rename, holds a checklist while its "⋯" menu or its question is open and catches up after,
keeps a block deleted elsewhere while it holds typing, shows a reader's hidden empty section once a checklist exists,
turns read-only when the task is archived or `edit_details` is lost (and never back without a reload), moves the focus
only through `focus_in_place_if_lost`, and says nothing. **The board card** shows `☑ done/total`
(`span.card-checklist[role="img"]`, "Checklist: N of M done", only with items), from `task_db::checklist_totals()` read once
per load; **a change of count alone updates the card in place, with no outline** (the count is left out of the fingerprint
`diff_board` compares), so a tick never flashes cards on other boards. `copy_checklists_locked` is the copy's (below) and `checklist_text()` Part 3's hook.

Copying a task (spec `2026-12-17-checklists-copy-search-design.md`, Part 2) is complete. **The write** is
`task_db::copy_task(copy_request, actor)`: one immediate write reading the source under its lock, copying the title and
column given, and, as asked, the type (only while it exists), the description, the checklists (unticked), the assignees
(only those in the caller's `eligible_assignees`, the `use_task_board` holders read at the press) and the live blockers
(`blocker_is_satisfied`: an archived or Done blocker is left out); never dates, comments, attachments, watches or the
archived flag, and never a write to the source. It records a "copied" event `{"copied_from", "", "<id>"}` that notifies
nobody (`notifies_watchers` skips it), read in Activity as "copied this from #12" (`copied_from_of`; the `#12` an
`a.activity-task-link` page link, a new tab in the quick look), and refuses `not_found`, `review_locked`,
`nested_transaction` and `failed`. **The `try` ends at the commit**: the board revision and the auto-watches (the creator
and each copied assignee, each in its own `after_review_commit`) run after it, so a failure there never answers a refusal
for a copy that exists. **The form** is `tasks::copy_task_form` (`src/tasks/copy_task_form.{hpp,cpp}`, `#copy-task-form`):
Title (`#copy-title`, "Copy of <title>"), Column (`#copy-column`, the first column, never the source's) and a
`ui::add_switch` per part the source has (`#copy-type`, `-description`, `-checklists`, `-assignees`, `-blockers`; on, on,
on, off, off, each label naming what comes with it), then Cancel, "Create copy and open", "Create copy". A press
re-checks the sign-in and `create_tasks` and calls `copy_task`; a form that made a copy ignores every later press
(`spent()`). **Copy…** (`#task-copy`) is first in the task page's and the quick look's "⋯" for `create_tasks`, on live and
archived tasks, never a review task, and drawn only with its popup, `#task-copy-dialog`, built in `task_editor`'s
constructor before the first draw and refilled per open (`#task-copy-summary`), the title focused and selected (Wt's
`setSelection` takes code points and converts them for the browser). "Create copy" closes it, says `Copied as “<title>”.`
and tells `popup_host::copied` (the quick look redraws its board); "Create copy and open" goes to `/tasks/<new id>`.
**Without JavaScript** Copy… is a link to `/tasks/<id>/copy` (`copy_task_page`, `tasks::copy_task_path`, exact; the 404
without `create_tasks`, for a missing task and a review task; an archived source copies), which after "Create copy" says
the same and draws a fresh form; it ticks on the 60 s period, gated by `create_tasks` in the route verdict.

Task search (spec `2026-12-17-checklists-copy-search-design.md`, Part 3) is complete. **The rules** are
`src/tasks/task_search.{hpp,cpp}` (pure): `search_text` / `search_query_text` (ASCII lower-cased, other letters as typed,
ASCII symbols, Unicode spaces and punctuation, the smart quotes and dashes included, read as spaces), `word_forms` (plain
plurals both ways; "ies" to "y" and less its "s"; "es" stripped only after s, x, z, ch, sh or o), `parse_query` and
`match_task` (every word, or a form, in the title, description or a checklist's name or item, `checklist_text()`; 3 per
word in the title, else 1), with `found_in_text`, `found_count_text` and `no_match_text`. **A query that parses to no
words is no search** for everything a person reads (no count, no "No matching tasks.", the Archive's own order), though
it stays in the box and the address. **The board** has `#board-search` (`tasks::search_box`,
`src/tasks/search_box.hpp`) filtering in place as typed, under its chips and Type, each column saying "No matching
tasks." when it has none, and a polite `#board-search-status` count; **the Archive** `#archive-search`, ranking by score,
then `task_db::archived_at()`, each result saying where it matched (`#archive-found-<id>`), `#archive-no-match`
otherwise. **The address** is `/tasks[/mine|/unassigned][/type/<id>]/find/<q>` (`board_filter::query`, `board_path`,
`board_filter_from`) and `/tasks/archive/find/<q>` (`archive_path`, `archive_query_from`), one spelling each, anything
else the 404, written with `setInternalPath(path, false)` on Enter and on blur, never per keystroke; a query with a `.`
or `..` segment filters in place and never reaches the address (`query_is_addressable`). An unchanged normalized query
redraws nothing. **Without scripts** each has a Search button, and `search_box::setFormData` takes any post whose box
text changed to the search address (Enter presses the page's first submit button, the header's mail icon or bell, so a
bell pressed after typing lands on the search). **A board `/find/` path ticks every 5 s, and a tick re-reads the board
whenever a query is in force** (a description edit raises no board revision); the Archive ticks at 60 s.

Attendance schedules and lettering (spec `2026-12-17-attendance-lettering-design.md`) is complete. **Storage**:
`attendance_schedule`, `attendance_meeting` and `attendance_schedule_student` (attendance v2), written by
`attendance::schedule_db` (a friend of `attendance_db`, sharing its connection; every write one immediate transaction that
re-reads what it depends on, a refusal rolled back); a student's assignments are deleted by `purge_user` and by
`on_role_change` away from Student (raw SQL on auth's session, guarded for an unmigrated domain), and `assign` re-reads every
role under its lock. **The rules** are pure: `src/attendance/lettering.{hpp,cpp}` (a meeting's credit is the overlap of the
day's visits from `derive_day`, the time after an unpaired arrival counting 0 and marking the meeting "Needs a sign-out";
a meeting has ended at `end <= now`; figures and standing in integers, so far and best possible rounded down and needs
rounded up, so 79.6% never reads 80%; standings No meetings, Can't reach, Close, On track, Met, Not met; **never "Lettered" or "letter" in anything a person reads**, since lettering weighs more than attendance (spec `2026-12-18-schedule-tabs-design.md`): after the end, credit at the threshold is Met, else Not met; "Behind" on the list is `is_behind`, Close, Can't reach and Not met)
and `src/attendance/schedule_rules.{hpp,cpp}` (names 1–80 characters, unique ignoring ASCII case; the threshold a whole
percent 1–100, 80 by default; overlap; `plan_pattern`, at most 366 days; 1,000 meetings a schedule; the sentences). **The
screens** are `/attendance/schedules[/new | /<id>[/dates | /edit | /meetings/new | /meetings/pattern | /meetings/<mid> |
/students/assign | /students/<uid>]]` for `view_attendance` (anything else the 404; nothing is mounted under them), the
**Schedules** tab after Team by day, built by `make_schedules_view` over `schedules_screen_base`
(`src/attendance/schedules_screen.{hpp,cpp}`: `may_write`, the press re-check through `check_schedules_press`, and `go_to`, the
in-session navigation with a carried notice, through `render_context::navigate`, which `northtown_app` sets to
`navigate_now`; a schedules screen built without it throws `std::invalid_argument`); a new sub-route goes in both of the factory's switches, so the no-zone screen
answers it too. A schedule's page (`schedule_page.{hpp,cpp}`) holds its name, facts, Edit and Delete schedule… above two tabs drawn by
`attendance::add_view_tabs` (the frame's own tab helper; the frame's Schedules tab then `aria-current="true"`): **Students**,
`/attendance/schedules/<id>`, the At risk table in `#attendance-at-risk-fold` (its summary the `h3` and a count pill per
standing present, in the order of `standing_counts`; drawn open only when someone is Close, `at_risk_drawn_open`) then the
students, never folded; and **Dates**, `/<id>/dates`, a `#attendance-meetings-<yyyy>-<mm>-fold` per month (open for the
current month, and the next when today plus six days reaches it, `month_drawn_open`, in the team's zone), a meeting today
tinted with the `timeline-today` role and tagged "Today", else a "Today — no meeting" row in its place. A fold the person
toggles is kept for the screen's life and never stored (`schedule_fold_bridge`, `window.ntrScheduleFoldToggle`, through
`section_drag.js`'s `FOLDS`), and every redraw builds the tab in a new container. Without scripts a meeting's or pattern's
page returns to Dates and a student's to Students; with scripts a popup's press redraws the tab it was opened on. The
threshold is a `type="number"` field, "Attendance required (% of scheduled time)", and the schedule forms' Save follows
`ui::track_dirty`. The page holds the at-risk table, the meetings
(one at a time, or a pattern in two steps with and without scripts: Next counts, Add re-plans under the lock and says what
it added and skipped) and the students (Assign students…, Change… the from date, Remove, each removal asked first). **The
coach's card** (`lettering_card.{hpp,cpp}`) follows the correction log on a student's record for `may_view_team`: figures,
the standing pill, a server-built chart (bars, the threshold, the running line as an SVG path, each bar's words visually
hidden) and Recent meetings with **Correct…** opening the record's own `#correct-dialog`; "Show all N meetings" is a closed
`ui::add_disclosure`. **The student's own record** ends with `#lettering`, a `ui::add_disclosure` "Lettering requirements"
drawn closed on every visit (never from the route, a toggle or the session), holding the same cards with no standing and no
Correct…, and `#lettering-note`; with no assignment nothing is drawn. **With the team zone unset** the schedules screens and
the cards show `add_no_zone`, never figures in UTC (confirmed with the coaches). Nothing about standing is mailed, put in the
bell or shown to parents; the schedules screens tick on the 60 s period and are never redrawn by a tick.

Extra credit (spec `2026-12-18-extra-credit-design.md`) is complete. **An extra-credit window** (`attendance::extra_credit`:
a date, a start and an end, wall minutes on one day as a meeting, `attendance_extra_credit`, attendance v3) belongs to one
schedule and **names no students**: every student assigned on its date (from date on or before it) earns their time in it
from the day's visits (`derive_day`, corrections included), **less the schedule's meetings that day and less earlier windows'
minutes** (start, then id), credited once the window has ended (`extra_results_for`, pure, over `credit_for` per remaining
piece; a forgotten sign-out credits 0). **It adds to credited time only** (`figures::extra_credited`, inside `credited`;
`figures_of(results, extras)`), never to `scheduled_so_far` or `still_to_come`, so so far can pass 100% and `standing_of`
is unchanged; nothing that sums meetings (`results_for`, `plan_pattern`, a schedule's first and last dates) ever sees a
window. The running line takes a window's credit at the first ended meeting on or after its day, else the last ended one.
`schedule_db::extra_credit_of` / `add_extra_credit` / `update_extra_credit` / `remove_extra_credit` refuse
`window_bad_times` (end not after start, or zero seconds at the spring change: `window_refusal`, the one check the
popup and the store share), `all_in_meetings` (wholly inside the
schedule's meetings, on wall minutes: `all_inside_meetings`), `too_many_windows` (`extra_credit_max`, 1,000, apart from
the meetings') and `window_gone`; a schedule's delete takes its windows. The reads (`risk_rows_for`, `cards_for`) cover
meetings **and** windows (`days_spanned`), so a window before the first meeting or after the last still counts. On the Dates
tab, "Add extra credit…" (`#attendance-extra-new-open`, the schedule's popup, or `/attendance/schedules/<id>/extra/new`
without scripts) and each window a row in its month (`attendance-extra-<eid>`, an "Extra credit" tag, Edit and Remove,
`/extra/<eid>` without scripts, "Inside a meeting: adds nothing" when meetings now cover it, and the Today tint and tag when dated today, so "Today — no
meeting" is drawn only with neither; rows and the focus after a remove follow one order, `dates_order`); a month's count
names both kinds, and a card with extra credit before any meeting has ended heads with "<hours> of extra credit so far". The card and the student's fold list ended windows with the time earned (no percentage), "Includes … of extra
credit." and the legend's "Includes extra credit"; Correct… on a window's row opens the day's correction
(`lettering-<sid>-correct-extra-<eid>`).

## Project-specific hazards

**`media/` is not in this repository and must not be committed.** It holds student photographs,
staff contacts, and alumni entries. Nothing renders images until you run
`./scripts/provision-media.sh media` and write `media/manifest.json` by hand — or, on a running
site, upload through `/admin/media` (JPEG, PNG, WebP or SVG; a photo up to 40 MB, or the server's request size less 2 MB
when that is smaller (the help text says which), made smaller in the browser first, shrunk and then held
to 8 MB, and an SVG 1 MB; no alt text asked, since each place that shows an image describes it
there; every camera detail stripped, an SVG rebuilt by `media::clean_svg`) and edit staff/alumni
through `/admin/media/people`, where each person's photo is described on their own row (Alt text,
Credit, Decorative; "Describe this photo, or tick Decorative." refuses a save of a photo with neither, a
photo's words follow its key, because words are for the photo they were written for: a new key empties
them (in the browser, `part_toggle.js`'s `data-key-clears`; without JavaScript at the save, when they
are still as drawn, refused with "Describe this image, or tick Decorative." and shown empty), so the same
words typed again or Decorative ticked again is accepted, the row's own key typed back brings its own
words back, the fields are hidden while the row has no photo, and a photo whose key the image list lacks
is asked nothing),
as each album photo is described in its album's editor (the page or robot showing the album: its photo popup, or its photo page without JavaScript). `/admin/media`'s library edits no words: an image's popup has its file, Used in, Replace file… and Delete…. The startup gate refuses only a malformed place (see the
descriptions paragraph below), dropping it with an error line; an image needs no alt text. A key that names nothing renders **nothing** on a public page (no
frame, no announcement), and so does a place with no words (no log line for that: an undescribed place
is not a missing image): `make_asset_image` returns null and logs `media: unresolved asset key
'<key>'` to stderr, the e2e suite fails on that line (`e2e/serial-after-all/unresolved-assets.spec.ts`,
reading the server's stderr from `/tmp/northtown-e2e/server-stderr.log`, which the webServer command
tees there and to the terminal; keys starting `e2e-` are a spec's own and skipped), and the admin
"Missing" worklist is where the team sees the gap.
`media/backups/` exists once the CMS has saved at least once: it
holds a timestamped copy of the manifest from before each write, and a takedown (deleting a person)
purges the whole directory, not only the backups that mention them — see `docs/known-issues.md` for
the tradeoff.

**Person-identifying text is tier 2, never tier 1.** Names, email addresses and photo
captions live in the gitignored manifest. `content/*.json` carries editorial copy only. The
one exception is the team's organisational address.

**An image's description is tier 2 too, and belongs to the place it is shown, never the image**
(alt text per use, spec `2026-12-07-alt-text-per-use-design.md`). A place's words
(`media::place_words`: alt text, credit, Decorative; `src/media/place.hpp`, header-only) live only in
`media/manifest.json` and its `media_db` mirror, never in `content/*.json`, `--export-content`, History
or a content table, because a description names the student in the photo. An album item, a coach and an
alumnus carry `"alt"`, `"credit"` and `"decorative"` on their own manifest entries (`words`); a content
place (a page section's own image, a robot's main photo, a sponsor's logo) is an entry in the
manifest's top-level **`"places"` array**, `{"place": "section:12", "image": "<key>", "alt", "credit",
"decorative"}`, keyed `section:<id>`, `robot:<id>` or `sponsor:<id>` (`media::to_string` /
`parse_place_key`; `media_db::find_place`, the `place` table). An image entry has no words of its own (an `"alt"` written on one by hand is ignored), and `serialise_manifest` always writes `"places"`, empty or not; a manifest without the key simply has no places. **The startup gate refuses only a malformed place**: a `"places"` entry with blank alt text and Decorative unticked, a key that does not read, or a second entry for one place, each dropped with an error line (the site boots; reconciliation is skipped as for any error), and **the CMS then refuses every image-list save** (an unreadable key at `manifest_writer::save`'s "cannot be read", a blank-alt or duplicate place at its validation) until the file is fixed by hand. A place with no entry, and an album item, coach or alumnus with no words, is undescribed and accepted.

**The dev run command needs its docroot allow-list**, or deep paths 404 before reaching the
app:

    --docroot "build/resources;/css,/js,/fonts,/wt-resources"

**Page slugs collide with paths Wt's httpd claims.** `seed_loader.cpp` reserves them and fails
loudly at seed time. `paths::claimed_prefixes` is the single list; add a line there when mounting a
resource or adding a static prefix. `paths::reserved_slugs` also holds the retired GoDaddy robot
paths (`paths::legacy_robot_paths`,
each a 301 mounted at its own path, so a page slugged `tim-16` would be shadowed). `claimed_prefixes`
currently holds nineteen entries: `asset`, `claim`, `verify`,
`robots`, `admin`, `tasks`, `attachment`, `theme`, `unlisted`, `attendance`, `account`, `notifications`,
`documents`, `document`, `oauth2callback`, `css`, `js`, `fonts` and `wt-resources`. `oauth2callback` is
Google sign-in's return address: our `google_callback_resource` and, under it, `/oauth2callback/finish`
(and, beneath it, the callback's 404 for any
other path, Wt's own `/wt` among them: its entry point is removed at startup), which must reach the app over the reverse proxy (the `Caddyfile`'s `handle @oauth`
block) and must never be file-served. `documents` is `/documents`, the team
documents page, routed before page lookup, and `document` is `/document/<id>`, a document's download, a
mounted resource: two first segments so that nothing is ever mounted under `/documents/` (the
`/attendance` trap), and `/document/` must reach the app over the reverse proxy and never be
file-served, like `/attachment/` (the `Caddyfile`'s own `handle /document/*` block): on every request
`document_resource` (`src/documents/document_resource.cpp`) reads the session cookie and the row fresh
(`documents::read_only_lookup`, which never migrates, so `main` opens `document_db` at startup), and
answers only `documents::may_open`, everyone else the ordinary 404 byte for byte, sending every kind,
an uncleaned SVG included, as `Content-Disposition: attachment` with `media::private_file_headers()`
(`src/media/download_headers.hpp`: the CSP, `nosniff` and `no-store, private` that `/attachment/` and
`/unlisted/` send too) and a name from `media::disposition_fallback_name` and `rfc5987_encode`, the one
filename rule. **`/documents` is `northtown_app::try_documents_path`**, dispatched before page lookup beside
`try_notifications_path`: signed in, any role, `documents::documents_view` (`src/documents/documents_view.cpp`:
one `h1` "Documents", `#documents-heading`; an `h2` per heading holding anything `documents::may_open`
lets the viewer open, `#documents-group-<id>`, each heading a `ui::add_disclosure` (`#documents-group-fold-<id>`), closed
at first, its summary that `h2` and the visible count of what the viewer may open (`#documents-group-count-<id>`,
" (3 documents)", through `ui::disclosure_suffix`), with a rule in the `border` role between one heading and the next (as on
`/admin/documents`); each file its title as a `ui::page_link` to
`/document/<id>` (a download, never a new tab), its description, "<type label>, <size>" through
`media::type_label` and `text::human_size` (a link instead its title through `ui::mark_external` and its host,
`documents::meta_line`), and for an `administer_site` holder whose own role is not
ticked, `documents::visible_to_line`; nothing to open, `#documents-empty` "There are no documents for you
yet."); signed out, and every address under `/documents/` (the bare `/documents/` too), the ordinary 404.
The bare `/documents` reaches the app only because nothing is mounted under `/documents/`, and nothing
may be (the `/attendance` trap). The member area's **Documents** link (`#member-documents`) is its first,
for every signed-in role (a parent's only one), and a rebuild refocuses it like the others
(`ui::member_area_focus`). `notifications` is `/notifications` and
`/notifications/before/<id>`, the notifications page, dispatched before page lookup
(`try_notifications_path`) and answering anyone without `use_task_board` with the ordinary 404; the
bare `/notifications` reaches the app because nothing is mounted under it, and nothing may be.
`account` is `/account/password` and `/account/name`, the no-JavaScript change-password and
change-name pages, dispatched before page lookup and answering a signed-out visitor with the ordinary 404. `theme` is
`/theme/<dark|auto|light>`, the no-JavaScript theme switch, answered
by a stateless resource before page lookup. `claim` and `verify` are reserved for the same reason
`robots` is: `/claim/<token>` and `/verify/<token>` are each dispatched before page lookup. `tasks`
and `attachment` are reserved the same way `admin` is: each is dispatched before page lookup, and a
signed-out or unprivileged visitor gets the site's ordinary 404, never a sign-in prompt or a 403.
`attachment` is `/attachment/<id>.<kind>`, task attachment downloads, gated on `use_task_board` —
and must reach the app over a reverse proxy in production, never be file-served directly the way
`/asset/img/*` is, or the membership check never runs; see `docs/known-issues.md`. `unlisted` is
`/unlisted/<img|pending>/<file>`, the admin-only preview of an image file no image-list entry names
(`src/media/unlisted_resource.cpp`), gated on `administer_site`, re-checked against a fresh read of
the manifest on every request, and served only when its bytes sniff as a JPEG, PNG, WebP or SVG (an
SVG uncleaned, inert under the media CSP) — and, like `attachment`, it must reach the app over the
reverse proxy and never be file-served. **`/unlisted/tray/<file>`** is the photo tray's half of the
same resource: a plain file name under `media/tray/`, contained by `media::resolve_within`, sniffed,
and served to a session holding `upload_photos`, `draft_content` or `administer_site`, re-checked on
every request (`img/` and `pending/` stay `administer_site`'s alone). It needs no prefix of its own,
and like the rest of `/unlisted/` it must never be file-served: a tray photo is what a student shot
and nobody has published. `attendance` is the third such **cutover blocker**:
`POST /attendance/terminal` is the door terminal's endpoint (`src/attendance/terminal_resource.cpp`,
a mounted resource answering before any session), authenticated by the terminal's key on every
request, so `/attendance/*` must reach the app over `reverse_proxy` (the `Caddyfile`'s catch-all
does) and must never get a `file_server` block. The screens under it (`/attendance/terminals`,
admin-only by role, and the coach and student views) are routed by `northtown_app` ahead of page
lookup, with the ordinary 404 for anyone else. **The coach table is `/attendance/`, with its
slash**: because a resource is mounted beneath it, Wt's httpd never hands a bare `/attendance` to
the application (it gets Wt's stock 404). Link to `attendance::table_root` / `table_path`, never
`paths::attendance_path`; the `Caddyfile` redirects the bare form. See `docs/known-issues.md`.

**A Google sign-in is never made in the Wt session that pressed.** A press (`auth::google_attempt`)
registers itself in the server-wide `auth::google_returns` under a public 16-hex handle and sets a one-time
nonce cookie named after it (`northtown_google_<handle>`, `__Host-` over HTTPS, ten minutes, `google_returns::lifetime`) in its own response.
Google's answer only hands the sign-in to the registry (`finish`), with the event baseline read **before**
the answer's sign-in (`auth::google_candidate_for`). `/oauth2callback/finish?press=<handle>`
(`google_finish_resource`) is the only place a session cookie is minted, only for a request carrying that
press's nonce, after `recheck_google_sign_in` (Google still signs that account in, and no sign-in-ending
event above the baseline) **in one immediate transaction with the mint** (`user_db::in_one_write`); it
lands in a new Wt session, with a one-shot server-side notice (`google_returns::tell` / `told`), never a
query string. Never call `changeSessionId()`, set a cookie or `on_signed_in` from a Google answer: without
JavaScript Wt runs it inside its own redirect endpoint, whose refresh is already written with the old id.
`/oauth2callback` is our `google_callback_resource`, and **it forwards a code, or acts on a cancel,
only for a request carrying the nonce cookie of the press its decoded state names**
(`google_returns::holds_from`; the state is captured through `service_type::encodeState`); anyone else goes
to `/members` and nothing is touched. The state alone is no proof: it is in the authorize address
anyone can be sent, and the process address it decodes to carries `?wtd=`, which any browser joins.
Wt's own forwarder is deployed at `/oauth2callback/wt` (`redirectEndpointPath`), because Wt insists,
and its entry point removed at once (`WServer::removeEntryPoint`), so that path is the callback's 404
(`google_callback_not_found`). **Wt does not verify the ID token's
signature or claims** (`OidcProcess::parseIdToken`): the TLS response of Google's token endpoint, called
with the client secret, is the authority, so the image needs Wt built with SSL and a CA bundle
(`verify-deployment.sh` checks both), and nothing may accept an ID token from anywhere else. **Anything from a request that names a cookie
or goes into a header is checked against a closed alphabet first** (`is_press_handle`: exactly
`[0-9a-f]{16}`), and every cookie a resource writes by hand goes through `set_cookie_header`, which refuses
anything outside RFC 6265, because neither `Wt::Http::Cookie` nor Wt's reply rejects CR or LF.
`/oauth2callback*` sends exactly `Referrer-Policy: no-referrer` (the `Caddyfile`'s `@oauth` / `@not_oauth`)
and must reach the app over the reverse proxy. **On any Wt upgrade re-check the five Wt internals**
listed in `docs/known-issues.md`, "The press, the registry and the finish step lean on Wt internals".
**Link and a claim's Google press are bound to the browser that loaded the page**: `google_attempt`'s
`browser` (`session_data::browser_id`) is recorded by `google_returns::begin`, and the callback carries a
code or a cancel on only for a request presenting that browser id cookie (`google_returns::holds_from`, which checks the nonce, then the browser, under one lock);
any other browser goes to `/members` with `auth::google_other_browser_sentence`, the press forgotten and its
nonce cleared (login CSRF by a post forged into the attacker's `?wtd=` session). The check is at the
callback because a Wt event handler cannot read its own request's cookies (`WEnvironment` holds the first
request's), and uses the browser id because it is Lax while the session cookie is Strict. Sign in with
Google is unbound. A refused finish hands the pressing tab's return page (`auth::tab_return`,
`auth::landing_for`, `src/auth/tab_return.hpp`) to the landing session through `google_returns::tell` /
`told` (`heard{what, back}`), never an address or a cookie value, re-checked with `paths::is_return_path`
and used only for the same account. A session answered with the same-site reload does not read the
Google notice cookie, so the reloaded page shows it.

**`wt_config.xml`'s `log-config` must leave out `Auth.OidcService` and `Http.Client`'s debug** (the
template's `* -debug -*:Auth.OidcService`): they log Google's answer, email and account id with it. Google
stays off otherwise (`auth::google_logging_is_quiet`); a custom log sink is not checked.

**A path whose first segment contains a dot never reaches the app** (the `Caddyfile`'s `@dotted`, a plain
404 with no session; `/sw.js` keeps its own block): junk requests (`/wp-login.php`, `/.env`) used to start
a Wt session each. A page slug or a new top-level path must never contain a dot (the seed loader and the
editors refuse one), and `/.well-known/*` and `/robots.txt` are Caddy's 404.

**`NORTHTOWN_E2E_GOOGLE_BASE` is test-only and never set in production**, like
`NORTHTOWN_SIGNIN_MAX_PER_HOUR`: it points Google's three endpoints at the suite's fake Google
(`e2e/fake-google.ts`, port 9123, `useGoogleIdentity` per browser context), is honored only for
`http(s)://localhost` or `127.0.0.1` (anything else turns Google off), and the server says on stderr
whenever it is set.

**`docs/attendance-terminal-protocol.md` is a contract with a separate project.** It is written for
the builders of the Raspberry Pi door terminal and must stand alone. A change to the endpoint's
request, reply, statuses, refusal reasons, limits or HTTP codes is a change to that document in the
same commit; `tests/test_terminal_resource.cpp` replays its worked Friday–Monday example, and
`e2e/specs/attendance-terminal.spec.ts` drives the endpoint as the document says to.

**Wt 4.15 cannot create `<details>`, `<summary>`, `<del>` or `<dialog>` in an Ajax update.**
`DomElement.C` emits `createElement('')` for a tag it has no name for, and the browser drops the
rest of that update, with no error on the server. A container that is itself new writes its whole
subtree as innerHTML, where any tag works, so build these once on a full render (`ui::modal_dialog`
is built in its screen's constructor and refilled through a fresh `div`, never rebuilt), or through
`ui::add_disclosure`'s template markup. Use `<s>` where you would use `<del>`.

**No `Wt::JSlot` for client-only behaviour.** A JSlot's function is defined when its widget is
first rendered; a page load renders plain HTML first and upgrades to Ajax after, and the
definition never reaches the browser (`Wt.sfNNN is not a function`). Every popup's Close, Keep
editing and Discard did nothing after a page load until they moved to `data-dialog-action`,
answered by one document listener in `resources/js/dialog.js`. Mark the element and delegate from
a required script. Tests reached by an Ajax link never see this: test after a `page.goto` too.

**`resources/js/history_path.js` wraps `history.pushState` on every page, and leans on Wt.js
internals.** Wt's history push encodes only `%`, `+`, space and `&` of an internal path
(`gentleURIEncode`), so a `?`, `#` or `\` in one (an Accounts search) cut the address bar short;
the wrapper finds Wt's gently encoded copy inside the pushed URL, using the raw path Wt passes as
the history state's `state` (`{state: path}`), and swaps in one with every segment encoded. **On
any Wt upgrade, re-check both**: `gentleURIEncode`'s exact output and the `{state}` shape. If
either changes the wrapper silently stops matching and the bug is back (pages still work);
`accounts.spec.ts`'s search test, which reloads and opens a copied link, is what notices.
`theme::safe_return` encodes a returned path's segments the same way for the no-JavaScript theme
switch.

**A handler that re-checks the actor returns at once on "signed out".** `admin::refresh_actor` and
`ui::actor_check` (`src/widgets/actor_check.hpp`) answer nullopt when the sign-in has ended or the
account is gone; by then `northtown_app::end_sign_in` has already navigated (`navigate_now`, so a
no-JS post gets a 302) and **retired** the screen, moving it to `m_retired`, cleared at the start of
the next event by the `notify` override, rather than destroying it. Writes to the screen's own
widgets are absorbed. Nothing app-level may follow the return: `setTitle`, an app `doJavaScript`,
`ui::focus_in_place` or `setInternalPath` still reach the response. The sign-out is not deferred to
after the event, because Wt renders inside the base `notify`. See `docs/known-issues.md`.

**Links a person may open in a new tab use `bookmarkUrl(path)`, never `url(path)`.** `url()`
adds this tab's `?wtd=` session id, which another tab is refused with a 403.

**Never construct a bare `Wt::WCheckBox`; use `ui::form_switch` (or, only where `tests/js/test_switch_system.mjs`
allows it, `ui::form_checkbox`)**
(`src/widgets/form_checkbox.hpp`). Without JavaScript, Wt's own checkbox silently ignores an
un-tick, so a ticked destructive or Published box acts against the visitor's choice. Every scripted
test passes either way; only a `javaScriptEnabled: false` test sees it. Any checkbox inside a `.field` is
drawn as a box beside its words (`_forms.scss`: `.field input[type='checkbox']` and
`.field label:has(> input[type='checkbox'])`); `admin.spec.ts`'s "checkboxes beside their labels" measures it.

**`media/pending/` holds uploads whose manifest entry is being written, outside git like the
rest of `media/`.** Created on first upload, served by nothing. An upload writes there, saves its
entry naming `pending/<file>`, publishes to `img/`, flips the entry, and removes the pending copy
(`src/media/media_store.hpp`); every step leaves a valid manifest. An entry still naming
`pending/` is an unfinished upload, finished at startup. Deleting an entry on `/admin/media` now
deletes its file too, unless another entry names it. See `docs/known-issues.md`. The pending save is
`manifest_writer::save(..., rescan_after::skip)`: the flip rescans, so an upload is one scan; a scan is one
transaction (`media_db::in_one_write`) and writes only rows that changed. Every listed raster's width and
height are on its manifest entry: uploads and adoptions record them, and `media::fill_in_image_sizes` (main, after the scan and the unfinished uploads) sizes any entry without, in one backed-up save.

**`img/<name>.800.<ext>` is an image's smaller copy** (`src/media/small_copy.hpp`), for a raster larger than
800 px on its long side, offered in the `<img>`'s `srcset`: made when the image reaches `img/`
(`finish_pending_upload` before its flip, so uploads and tray publishes; `adopt_file`), by the startup
fill-in for any listed image without one, and removed with its image (`remove_unnamed_file`,
`delete_unlisted_file`, `unlist_tray_photo`) through `media::refresh_small_copy` / `remove_small_copy`.
**A copy is offered only when the scan found it** (`asset_entry::small_copy`, database only, never the
manifest), so a missing copy is never in a srcset. A copy-shaped name is never an image: adoption refuses
one, and no copy is written, removed or offered over a path a manifest entry names.
`find_unlisted_files` hides a copy whose image is on disk. **Caddy file-serves these like the rest of
`/asset/img/`, so a new path that writes or deletes an `img/` file calls those two**, or a deleted student
photo leaves its copy on the web. Never hand-copy a file named `*.800.*` into `img/`. The first start
after images lack sizes or copies decodes each under the media write lock (`docs/known-issues.md`).

**`media/tray/` holds the photo tray's files (sub-project 14), outside git like the rest of
`media/`.** Created on first upload, never provisioned; served only through `/unlisted/tray/<file>`
(`upload_photos`, `draft_content` or `administer_site`), keyed by neutral names (`photo.<date>-<n>`)
and never by an uploaded file's name.

**`media/tray/` holds the photo tray, outside git like the rest of `media/`.** Created on first
upload; one `photo_tray` row each (domain `tray`, `media::tray_db`), with the uploader, the original
file name and the pixel size (0 × 0 for an SVG, which has none to read). Nothing public serves it:
only `/unlisted/tray/` above, and a publish moves a placed photo's file to `media/img/` through the
pending → publish → flip sequence and deletes its row. **Do not hand-copy files in or out**: a file
with no row is not in the tray, and a row with no file draws nothing. A photo a draft uses cannot be
deleted from the Photos tab. The key stays neutral on purpose: it ends up in History and in
`--export-content`, and a student's file name would put their name there for good.

**`media/documents/` holds the team documents' files, outside git like the rest of `media/`.** Created
on first upload, never provisioned; one `document` row each (domain `documents`,
`documents::document_db`; `documents::add_document` / `remove_document` in
`src/documents/document_store.hpp` write and remove the row and the file together), stored **byte for
byte** (no shrink, no metadata stripping, no SVG clean: a photo keeps its camera's location, which the
upload form says) under a **neutral name**, `<id>.<kind>`, never the uploaded name, which only the row
keeps (`display_name`). Never file-served: only the `/document/<id>` download, which checks the
document's roles. **Not site images**: no manifest entry, picker, tray, worklist, `/unlisted/`, History
or `--export-content` reads it (`find_unlisted_files` scans `img/` and `pending/` only; a test in
`test_media_store.cpp` and one in `test_image_picker.cpp` pin it). **Do not hand-copy files in or out**:
a file with no row is nobody's, and a row with no file downloads nothing. A link row has no file there.

**libvips 8.15's API only.** Raster uploads are decoded and re-encoded by libvips
(`src/media/image_shrink.cpp`: `vips_image_new_from_buffer` for the header and the 100-megapixel
bound, then `vips_thumbnail_buffer` with `export_profile` sRGB, which also applies the orientation,
then the format's own save). The Docker runtime is Ubuntu 24.04's 8.15 (`libvips42t64`) while a
development host may have newer, so, as with libxml2 2.9, nothing newer is called, and
`test_image_shrink` is run once in an `ubuntu:24.04` container before a release that touches it.
`media::init_vips()` (a `call_once`) runs in `main()`, and `shrink_image` calls it itself. The shrink
reads the uploaded bytes, not `strip_metadata`'s output, because stripping drops the orientation
and the colour profile it needs; the re-encode keeps no metadata anyway.

**`resources/js/form_dirty.js` guards a dirty editor form, and adds a history entry while it is
dirty.** A form marked `data-dirty-form` is dirty when **the server marked it** (`.mark`: a change
the browser did not type, an image picked, a chip added) **or a field's value differs from its
baseline**, and clean after the
server's `window.ntrFormDirty.clean(id)`. A control's baseline is its value just before the person
first touches the form (a focus, press, key or edit inside it; never a focus the browser moves while
`dialog.js` opens or closes a popup), so a value the server writes into an untouched field is never
a change, and is forgotten on every clean, settle and `mark_saved`; a field edited with no touch
first (autofill) counts as changed until the next clean. **A change undone is no change**: typed and
erased, a select moved back, a box unticked, an image key typed back. Controls inside
`data-dirty-ignore` and those of a nested form are not compared. An image key field's `changed()`
calls `ui::recheck_dirty` (`.check(id)`), which judges the fields again, so a typed key put back is
clean; a pick is marked (`add_choose_image_button`'s `on_picked`, which calls `mark_changed`), so a
picked key typed back stays dirty until a save. Controls naming the form in `data-dirty-for` take
their label and disabled state from it (the server renders the clean words, enabled, which a browser
without JavaScript keeps). While a form is dirty: a same-tab link is held in the capture phase
(before `in_session.js` and Wt's own handlers) and "Discard what you've entered?" is asked in the
site's own popup, `#leave-dialog` (built by `site_shell` on every page through
`ui::add_scripted_question`, a `confirm_popup` question's own structure and double-click guard under
the script's ids, and opened only by the script; `window.confirm` only as a fallback on a page
without the site shell: `leave-keep` focused, and Escape, Close or a click outside count as Keep
editing; `leave-discard`, which clicks the link again and lets that click through, or loads its
address when Wt redrew the link while the question was open), `beforeunload` asks the browser's own
question, and **a guard copy of the page's history entry** is pushed with the native `pushState`
(past `history_path.js`'s wrapper), so Back lands on the page's own entry and asks in the same popup
before Wt sees it (Keep editing pushes the guard again, Discard steps back). It is made for one step
back; Forward, a multi-step jump and the extra entry left after typing are `docs/known-issues.md`'s.
A form inside a `<dialog>` is marked, cleaned and followed like any other but pushes no guard, raises
no `beforeunload` and asks on no link: the popup asks its own question. **A drafted editor's form
(page, robot, sponsor, event) is not `data-dirty-form` but `data-working-copy`** (`ui::track_working`):
`resources/js/working_copy.js` stores it as the person goes (about 2 s after typing stops, at once on a
`change`) through `admin::working_form`'s `JSignal` (`window.ntrWorkingStore[<id>]`, defined again on
the Ajax upgrade; never a `JSlot`), and the server answers `ntrWorkingCopy.result(id, seq,
'stored'|'failed'|'stopped')`. `form_dirty.js`'s guard for such a form is only "a store pending or
failed": a same-tab link waits for a pending store (at most 10 s, then it asks as for a failed one) and is followed once it lands; after a failed store
it asks "Your last changes aren't saved yet. Leave anyway?" (answer "Leave") in the same
`#leave-dialog`; `beforeunload` asks only while a store is pending or failed; Back sends what is
waiting and asks nothing, with no guard entry. When everything is stored, leaving asks nothing. A new
editor that keeps unsaved typing uses one of the two, never a second listener, and sets its attributes
and calls through `src/widgets/dirty_form.hpp` (`ui::track_dirty`, `follow_dirty` for a Save button,
`follow_dirty_label` / `disable_when_clean` for any other control, `mark_saved`, `mark_clean`,
`recheck_dirty`, `mark_changed`, `settle_clean`; `track_working` for a stored-as-you-go form), never
by hand. `clean(id)` is
unconditional; `settle(id)` is ignored while the form holds an `input` since its last `change`
(typing the server has not been sent), so a server that found nothing unsaved after one field's
change cannot clean away a second field typed during that round trip.

**Working copies: the drafted editors save as you go** (spec `2026-12-08-working-copy-design.md`, over
`2026-12-03-preview-unsaved-design.md`). In a page, robot, sponsor or event editor what is typed is
stored as the person's **working copy**: one `unsaved_copy` row per person per item in the `draft`
domain (`admin::draft_db::store_working`, under BEGIN IMMEDIATE; the table keeps its old name). A store
re-checks the sign-in and the item's permission first (`draft_editor_frame::store_now`, a signed-out tab
retired as for a press), writes only when the payload differs from what is stored, and **a payload equal
to its base** (the form built over the draft, else live, through the same serializer) **writes nothing
and ends a copy**: opening an editor or pressing Preview with nothing changed never makes one. It runs
no Save-draft checks. A copy is **private to its owner** (never listed to others; the Photos tab says a
photo is "Used in someone's unsaved changes to the robot Tim" and a refused delete "Someone's unsaved
changes use it; it can be removed once they save or discard them.", naming nobody), has **no time
limit**, and reopening the editor shows it with "Your changes from <when> aren't submitted yet." A copy
**counts as a use of its images** (deletes, Unused, the tray, a takedown) **but never as Missing**
(`find_missing_images` skips `image_reference::unsaved_copy`), and a key its owner may not see is kept
in it but never counted. It ends on **Submit for review** (`#save-draft`, which hands it to the draft
through Save draft's checks, version-checked against the draft it loaded), **Publish…** (which asks about the
copy, described as the draft it will make (`describe_*`'s `pending`), and checks it as Submit does, but
hands it to the draft only at the question's Publish, then publishes; a cancelled question leaves the copy
private and the draft as it was; without JavaScript the confirm stores what it posts first), Unpublish…
(which, after its question, submits first), **Discard my changes…** (`#discard-mine`, asked first),
Discard draft… (whose question then says "Your changes that aren't submitted are discarded too."),
typing it back to its base, or the deletion of the item
or the account. **One "changed since" check**: each item has one revision (`draft_db::item_revision`,
table `item_revision`), raised by every draft save and discard and, after their write commits
(`raise_after_live_write`), every publish, unpublish, History revert and `repoint_references`; a copy
records it when first stored (`base_item_revision`), and Submit and Publish refuse a copy whose item has
moved on (`admin::stale_copy_refusal`, `draft_checks.hpp`: "This <kind> changed since you started
editing. Discard your changes to start again from the current version."), keeping it. **Two tabs**: a
copy carries a `copy_version`, issued by `copy_counter` so it never repeats after a copy ends; a tab
whose store finds another version stops storing and says "You're editing this in another tab or window.
Reload this page to continue here." (`other_tab_words`). **A person-photo takedown overrides copies**:
the key is stripped from every copy (`strip_key_from_unsaved`, which issues a new version) and from every draft's album base (`strip_key_from_drafts`), through `admin::strip_deleted_key`, which a delete on Media runs too, the rest
stays, and the owner's open editor is told at its next store (`store_outcome::photo_removed`: the key is
taken out of the typing, stored again and the form rebuilt with a note) or by the note on reopening. A
store that fails says "Your last changes couldn't be saved. They're still on this page; we'll try
again." (`status_region::alert` for a store nobody pressed for, so the focus stays in the field;
`report` for a press), is retried at the next change or on Try again (`#working-retry`), and is
withdrawn from the summary (`status_region::withdraw`, through `working_hooks::withdraw`) by the next
store that lands. **An entry
that cannot hold what was typed** (an event's date or time picker that does not read) is kept as text
beside the entry (`draft_payload::raw_fields`, stored with the copy and never in the draft, put back on
reopening), and Submit, Publish and Preview refuse while any is present, naming the field. **Without
JavaScript** nothing is stored as it is typed: every press in the form stores the form first. **Preview
stores the typing and opens `/preview`, which shows the person's own copy; leaving it asks nothing.**
The `unsaved_copy` discards never throw: they follow a write that succeeded, log a failure and answer
false.

**`media/tasks/` holds task attachment files, outside git like the rest of `media/`.** A second
directory alongside `media/img/` and `media/manifest.json`, created on first upload rather than
provisioned up front — a `media/` tree copied from elsewhere without it works until the first
attachment is added. **An image attachment goes through the site's image path**: anything that
sniffs as JPEG, PNG, WebP or SVG is `media::prepare_upload`'s (40 MB received, shrunk, 8 MB stored,
an SVG rebuilt by `clean_svg`, its notes said through `media::notes_sentence` on the new row), never
a copy of it in `src/tasks`, and is served under the media CSP; anything else is the allow-list
(`media::file_kinds`: PDF, Word, Excel, PowerPoint, CSV, Text, STEP, STL, F3D) up to Board settings' "Largest task attachment (MB)"
(`task_settings.max_attachment_mb`, 1 to `tasks::attachment_ceiling_mb()`, which is the running
server's `max-request-size` less 2 MB, `src/tasks/attachment_limits.hpp`), refused with "This file is
larger than the board's limit of N MB."; a file over `max-request-size` itself, which Wt refuses first
(`fileTooLarge`, a size and no name), says "That file is larger than the server accepts (N MB). Nothing
was attached." (`media::server_refused_sentence`, `src/media/request_limit.hpp`, which every upload
screen's `fileTooLarge` handler uses: "N MB" rounded down, "N KB" below 1 MB; the recorded size is
`media::set_max_request_bytes`, which tests set through `test_support::request_limit_guard`). The
help texts' image limits are `tasks::image_received_mb` and
`image_stored_mb`, from `media::max_received_bytes` and `max_upload_bytes`; the comment box's Attach a file states
them in the File field's circled "?" (`#attachment-file-help-button`, its words in the input's `aria-describedby`), never a
paragraph, and "File" is a `<label for>` beside it. Alt text stays optional.
**`/admin/media/tasks` is the only screen that removes one**
(`src/admin/attachment_review.cpp`, reached from `/admin/media`, not from the sub-nav): it lists
every attachment on the board newest first, archived tasks included, and a confirmed Remove takes
the row and the file together with no undo, recording the removal on the task's timeline. Nothing
in `/tasks` removes an attachment at all. `task_db` has two entry points for a reason —
`delete_attachment` is `comment_thread.cpp`'s mid-upload rollback and still refuses on an
archived task; `remove_attachment` takes an explicit `allow_archived` opt-in, and this screen is
its only caller. See `docs/known-issues.md` for what the screen deliberately does not do.

**Tier-1 content seeds only once.** Editing `content/*.json` on an existing database does
nothing — edit through `/admin` instead, and use `--export-content <dir>` to write the
result back to `content/`. **Do not delete `northtown.db` to re-seed**: the same file now
holds the team's entire task board — every task, its full edit history, the settings
change log, every comment and its edit history, every watch row, notification preference and
digest time, every notification and whether it was read, every attachment row, every blocker link, and every checklist and its items with who ticked each and when — alongside every
contact submission, every contact read mark, every account's email address and verification
state, every account's Google link, every member's Dates and times setting, every draft of a page, robot, sponsor and event, every
person's working copies of them (`unsaved_copy`), each item's revision (`item_revision`), and the photo tray's rows (without
which the files in `media/tray/` are nobody's), every team document's row and heading (without which
the files in `media/documents/` are nobody's), every document highlight, which role it reached when, and when each
person last opened `/documents`, the mail outbox, and attendance: every student's
attendance number and who held each number when (the history every terminal entry is credited
through), every entry the terminal sent and every correction to them, which forgotten sign-out
notices each student has seen, and the roster change log the door terminal syncs from, and every lettering schedule
with its meetings, extra-credit windows and assigned students.
None of it is reproducible from `content/*.json`, and re-seeding discards all of it at once.

**`tasks`, `documents` and `attendance` are at version 3; `media`, `draft` and `auth` are at version 2; every other domain is at its baseline.** A fresh database gets every table
from `createTables()` (`db::open_domain`: connect, map, then `db::migrator::run`) and is stamped at the
domain's newest version. `media`'s one delta (`media::media_migrations()`) adds `alumni.ordinal` under a
`pragma_table_info` guard, and the startup scan fills it. `draft`'s adds `draft_submission` and `draft_sent_back`,
`tasks`' v2 adds `task_review` and `task_review_settings` and its v3 `task_checklist` and `task_checklist_item` (each under a
`sqlite_master` guard; `tests/task_migration_fixture.hpp` builds a v2 database for the v3 test), `attendance`'s v2 adds
`attendance_schedule`, `attendance_meeting` and `attendance_schedule_student` (`attendance_migrations()`, each under a
`sqlite_master` guard, its indexes `idx_attendance_schedule_name_key`, `idx_attendance_meeting_schedule_day`,
`idx_attendance_schedule_student_pair` and `idx_attendance_schedule_student_user` made in the opener) and its v3
`attendance_extra_credit` (under a `sqlite_master` guard, its index `idx_attendance_extra_credit_schedule_day` made in the
opener), and `auth`'s sets every
parent holding the drafting grant to upload-only (`auth::auth_migrations()`), and `documents`' adds
`document.highlighted_at` / `highlight_until` (each under a `pragma_table_info` guard), `document_highlight_role` and
`document_seen` (each under a `sqlite_master` guard), and its v3 `document.url` (`text not null default ''`, under a
`pragma_table_info` guard; a fresh database's `url` has no default, so a raw insert such as `e2e/document-fixtures.ts`
always names it); a first start after the draft review
release takes up to three backups, one per domain. **A database stamped above what the build knows
is refused**: `migrator::run` throws, naming the domain and both versions, and `main` fails with `fatal: …`
and exit 1. So **rolling back a release that migrated means restoring the backup its upgrade wrote**: before the first
migration (or `adopt_untracked_schema`) that would change a populated database, `migrator::run` calls
`db::back_up_before_upgrade` (`src/db/upgrade_backup.hpp`), which copies the file with `VACUUM INTO` to
`<approot>/backups/northtown-<YYYY-MM-DD-HHMMSS>-before-<domain>-v<from>-to-v<to>.db` (0600), once per file per
process, and says so on stderr; a copy it cannot make throws, so nothing migrates and `main` fails with `fatal: …`.
None is taken for a fresh or up-to-date database. Roll back by stopping the site, putting that file back as
`data/northtown.db` and deploying the previous release (README, Deploying); the backups are never pruned. A later
migration also meets a populated `northtown.db`: a new column needs a `pragma_table_info` guard and a new table a
`sqlite_master` one, and the migrator's backup is taken first (`docs/known-issues.md`). A test that migrates a
database file keeps it in a directory of its own, or the backup lands in the shared temp directory's `backups/`. Indexes are made in each store's opener (once per thread), since
`createTables()` makes none: `auth::user_db` builds the unique
`idx_auth_user_username`, `idx_auth_user_display_name_key` (the taken-name check) and
`idx_auth_user_google_sub` (over non-null `google_sub`; names in `src/auth/auth_schema.hpp`), `draft_db`
`idx_unsaved_copy_owner_item`, `idx_item_revision_item`, `idx_copy_counter_item`, `idx_draft_submission_item` and
`idx_draft_sent_back_item`, `task_db` `idx_task_review_task`, `idx_task_review_item`, `idx_task_checklist_task`,
`idx_task_checklist_item_checklist` and `idx_task_checklist_item_task`, `media_db`
`idx_place_place`, `document_db` `idx_document_highlight_role_doc_role` and `idx_document_seen_user`, and `task_db` (the rest), `contact_db` and `attendance_db` theirs. `db::migrator` (`run`,
`adopt_untracked_schema`, `current_version`, `migration`, `sql_migration`) runs each domain's
migrations (`media`'s first is above); the next one meets a populated `northtown.db` too, with the same guards,
and the migrator backs it up first. Event JSON without the three flag keys (`content/events.json`, a
hand-written fixture) gets its flags from `content::derive_event_flags` through
`content::read_event_flags` (`content/event_json.hpp`), never false; snapshots, drafts and working
copies always carry them and `entity_snapshot.cpp` reads them directly. `content::event_end` is when an
event ends (its end time; else the end of its last day). The `published` flag is Live / Not on site:
every public read filters on it (`find_robot`, `load_sponsors_by_tier`, `load_upcoming_events`,
`load_events_by_season`, each with `published_only = true` as the one form; an admin or preview read
passes false), a new item starts false, a hand-written fixture without the key reads as true, and a
History revert keeps the row's current value (a restored deleted item comes back false). **The e2e
fixture's image places are keyed by the ids a fresh seed assigns** (`e2e/global-setup.ts`), and
`e2e/global-setup-hook.ts` fails the run, listing each mismatch, when seeding no longer gives those ids.

**`src/qr/` is our own QR encoder, and its scope is deliberately narrow.** Byte mode,
error-correction level M, versions 1 through 10 — not all 40 versions and not all four EC
levels, because it has exactly one caller (the claim link in `/admin/accounts`' Manage) and every extra table
row is data with no test behind it. `qr::encode` **refuses** an input that does not fit version
10 (`encode_error::too_long`) and `qr::svg_for` then renders nothing at all: it never truncates,
never silently grows past the ceiling, and never emits a partial image. A truncated URL still
scans — into a broken link — and the person holding the phone cannot tell. The live claim URL is
100 bytes against version 6's 106, six bytes of headroom; `docs/known-issues.md` has what a
longer host name costs. The rendered SVG is literal black on white and must stay that way — a
theme token inherited onto it inverts the code. The unit tests check this encoder against our
own reading of ISO 18004; only the e2e decoder round-trip in `e2e/specs/accounts.spec.ts` checks
it against something that did not.

## Shared utilities — reach for these before writing a second copy

Sixty-nine headers (and one stylesheet entry, last) hold rules that used to exist, or would
otherwise exist, in two to twelve places each. The first eight were consolidated *because a copy
had already drifted*; the four after them were written once, for sub-project 9, and `clean_svg`
and `key_chooser` once for sub-project 10 (eight, four, two: fourteen), so that no second copy
gets written (`resolve_within` had two older copies, in `media_resource` and
`attachment_resource`, which now call it). The fifteenth, `form_checkbox` (sub-project 12), replaced a bug
every copy shared. The sixteenth and seventeenth, `date_format` and `disclosure` (the attendance
display follow-up), were written once for the attendance screens so that the tasks, admin, mail
and schedule dates do not grow their own. The eighteenth to twentieth, `page_link`, `initials` and
`assignee_picker`, came with the layout overhaul: `page_link`
after the board's own links shipped carrying `?wtd=`, `initials` when a second screen (My account)
wanted the board's badge letters, and the picker so that the task page and the New task form ask
the same question. The twenty-first,
`outside_press`, was factored out of the notification bell when the board's "⋯" menu needed the
same close. The twenty-second, `scroll_region`, replaced five scrolling boxes that each had a
different subset of what one needs. The twenty-third, `actor_check`, came with the change-password
work, when the task board, the bell, the attendance sort and My account each needed the admin
editors' sign-in re-check at a press. The twenty-fourth and twenty-fifth, `content/needs_input.hpp`
and `section_heading`, came with the public pages' gap fixes, so that every public renderer asks
the same two questions. The twenty-sixth, `button`, with `_buttons.scss`, came with the button
system, when about a hundred and ten hand-built buttons had drifted into a dozen looks. The
twenty-seventh to twenty-ninth, `image_source`, `draft_publish` and `draft_db`'s `image_keys_of`, came
with drafts (sub-project 14), so that Part B's robots, sponsors and events reuse them rather than
copy them; `image_keys_of` replaced four derivations of "the keys a draft uses" that had already
started to disagree. The thirtieth, `dirty_form`, came with the admin polish, so that every Save
shares the page editor's rule.
The thirty-first to thirty-seventh came with drafts Part B, so that robots, sponsors and events are
not three more copies of the page editor: `draft_editor_frame` (extracted from the page editor
first), `draft_publish_steps`, `draft_item` with `draft_item_editor` and `placed_image_field`,
`album_draft_editor` (a page's gallery and a robot's), and `draft_subject`, which replaced the page-only
naming the worklists, Needs input and the Photos tab each did. The thirty-eighth, `draft_checks`, came
with previewing unsaved changes, so that every Save draft (now Submit for review) and Publish ask one
question per kind of item. The thirty-ninth, `confirm_popup`, came with confirmations
as popups, when about a dozen screens each asked "are you sure?" in a box of their own, some below the
fold. The fortieth, `header_panel`, was factored out of the notification bell when a mail icon
beside it needed the same button, panel, closes and focus. The forty-first, `focus`, took
`focus_in_place` and `focus_heading_in_place` out of `page_link` when the member area's rebuild
needed them, so that moving the focus has one home apart from links. The forty-second, `name_form`, came
with changing your own name, so that My account, Manage's override and the claim page ask for a name
the same way. The forty-third, `md_editor`, came with the editors group, so that every Markdown field
gets one toolbar, one link popup and the server's own preview, and the task page's Write / Preview
stopped being a copy of its own. The forty-fourth, `request_limit`, came with the editors leftovers,
so that every upload's "larger than the server accepts" sentence says the running server's limit
rather than a size written in. The forty-fifth, `file_types`, came with the team documents page, so that task attachments and the documents page share one list of file kinds, MIME types and labels. The forty-sixth, `download_headers`, came with
the documents' download, when `/document/` needed the headers `/attachment/` and `/unlisted/` each wrote
out and a download name. The forty-seventh, `lock_fault`, came with the deferred minors, when the tray's
delete needed the documents' test for a busy database. The forty-eighth and forty-ninth, `sign_in_methods`
and `set_cookie_header`, came with Google sign-in: one way to prove and make a sign-in change, and one
guard on every hand-written cookie. The fiftieth to fifty-third, `upload_send`, `gallery`,
`small_copy` and `gallery_display`, came with the test-drive feedback: one way to send an image, one gallery
for pages and robots, and one rule for an image's smaller copy. The fifty-fourth, `album_state`, came with the album editor, so that the editor, the preview and Publish read an album's draft one way. The fifty-fifth to fifty-seventh, `editor_anchors`, `picture_url` and `people_order`, came with people as cards, so that a Used in link and the editor it opens spell an anchor one way, a tile and a card find a picture one way, and the people screen, its drop and the public sections share one order. The fifty-eighth, `photo_choices`, came with the photo questions, so that Save asks about exactly the photos it will delete. The fifty-ninth, `form_switch`, came with switches, so that every on/off choice is drawn and announced one way. The sixtieth and sixty-first, `toast` and `page_order`, came with the toasts and drag batch, so that every confirmation is said one way and the Pages list, its drop and its Move buttons place a page one way. The sixty-second to sixty-fifth, `word_diff`, `md_runs`, `draft_changes` with `live_payload`, and `review_comment`, came with draft review, so that the changes view, its comment links and a comment's quote read one change model. The sixty-sixth and sixty-seventh, `list_order` and `list_move`, came with the Sponsors list, so that every list ordered live outside drafts stamps, places, records and withdraws one way. The sixty-eighth, `form_actions`, came with the forms polish, so that every form, popup and question puts its buttons in one order. The sixty-ninth, `lettering`, came with attendance lettering, so that the card, the at-risk table and the student's fold read a student's standing one way. Adding another copy of any of these is the specific mistake
they exist to prevent.

**`src/widgets/md_editor.hpp` and `resources/js/md_editor.js` — a Markdown field's editor.**
`ui::add_md_editor(field, id_prefix, site_url)` wraps a `WTextArea` already in a container (it takes
the field's place there, and its label names the tabs, the toolbar and the no-JavaScript button; the
`add_md_editor(parent, field, …)` form names the container), and
returns the `ui::md_editor`, whose `set_own_links` matches the preview's links to where the text is shown
(`own_links::new_tab` in a popup). The fields: a robot's description, specifications and awards, a page
section's body, the task description, the comment box and a comment's edit, and the archive reason; a new
Markdown field uses it, and a field that is not Markdown (a meta description, an event's description, the
contact form) does not. **The toolbar** (`<p>-toolbar`, `role="toolbar"`, one Tab stop with the arrows,
Home and End inside it) is eight icon buttons, `data-md-action` bold (`**`), italic (`*`, never `_`,
which is not emphasis inside a word), link, heading (`### `, a third
level, pressed again it goes), bullets, numbers, quote and code, and the shortcuts Ctrl+B, Ctrl+I and Ctrl+K
in the field only; **every press is typing**: the script works out the text (`window.ntrMd`'s `wrap`,
`toggleLinePrefix`, `insertLink`, `validAddress`, pure, `tests/js/test_md_editor.mjs`, ctest
`js_md_editor`) and puts only the changed part in through `execCommand('insertText')` (`setRangeText` and an
`input` event where that fails), so Ctrl+Z undoes it and `form_dirty.js` and `dialog.js` count it like
typing. Nothing else in the field is taken (the @name suggestions, `mention_suggest.js`, attach to the
same box and insert through `window.ntrMd.apply`). **The link
popup** is `#link-dialog`, a `ui::modal_dialog` built once on every page by `site_shell` (like
`#leave-dialog`, because a `<dialog>` cannot be made in an Ajax update), opened, checked and answered by the
script alone (closed without inserting, by Escape, Close or a click outside, it gives the focus back to
the field it was opened from, never the toolbar's Link button): Text (filled from the selection) and
Address, focus on the empty one, "Insert link"
(`data-link-action="insert"`) or Enter, and Cancel a `data-dialog-action` close request; an address that is
not `https://`, `http://`, `mailto:` or a path starting with one `/` is refused with "Enter a web address
(https://…), an email (mailto:…) or a page on this site (/…)." in `#link-address-error` (`role="alert"`),
which only helps the person: the renderer is the boundary. **Write / Preview** are tabs the script switches
(`data-md-tab`; `data-md-mode="preview"` on the editor hides the field and the toolbar); Preview hands the
field's text to the server through the editor's `JSignal` (its call is `window.ntrMdPreview[<p>-editor]`,
defined in the constructor and again on the Ajax upgrade), and the server draws `ui::render_markdown` into
`<p>-preview` (`.md-preview-body.prose`), or "Nothing to preview." (`.md-preview-empty`), and calls
`ntrMd.previewed`. **Never a preview drawn in the browser**: a second renderer is the copy that disagrees
with the public page. Without JavaScript the toolbar and tabs are hidden by CSS (`html[data-scripted]`) and
a "Preview" button (`<p>-preview-button`, built only then, through `ui::scripted_slot`) posts the form and
draws the preview below the field. The task page shows a description someone cannot edit as it reads
(`.task-description-preview`), with no field or toolbar.

**`src/widgets/name_form.hpp` — asking for a display name.** `ui::add_name_field(parent, id_prefix,
current)` is the field alone: the hint "Up to 40 characters. No @." (`<id>-hint`), the "Display name"
control (`<id>-field`, autocomplete and spellcheck off, no `required` or `maxlength`) and its
`aria-describedby` naming the hint and `<id>-field-error`; the claim page puts it in its own form, which
posts the password and the name together. `ui::name_form` is that field as a form of its own
(`<id>-form`, tracked by `dirty_form.hpp`, `<id>-summary`, `<id>-save`, `<id>-cancel`): **`submit` owns the
rules** (`user_db::set_display_name`, answering the stored name or a refusal's sentence), `stored` reads
the name as stored now at every press (the drawn-name rule above; nullopt, the account gone, goes to
`submit`), a refusal keeps
the typing and reports the sentence on the field and in the summary, and **`saved()` carries the
normalized name `submit` answered and is emitted last**, so a receiver may close the popup holding the
form; **`refused()` likewise carries a refusal's sentence, emitted last** once the form has shown it
(Manage, finding the account gone, closes `#account-name-dialog` and hands the account on as
`account_vanished`, both inside that close, which runs after `refused()` has been emitted last, with the
screen's `gone` hook sending that popup's focus to the status).
Cancel is `close_dialog` (a `data-dialog-action` close request, asking before discarding typing) or `link`
(to `cancel_path`). `signed_in` is the press's
re-check, run first. Ids are prefixed by the caller: `change-name`, `manage-name`, `claim-name`. A second
name field is the copy that drifts from the rules' hint.

**`src/widgets/ui_text.hpp` — every widget that carries text.** `ui::set_plain_text` sets
`TextFormat::Plain` **before** `setText()`, which is the ordering this branch has shipped
wrong five times by its own comments' count: `WText` sanitises *inside* `setText()` against
whatever format is current at that instant, so the reverse order escapes nothing. It was in
`admin/` and so invisible to `tasks/`, `widgets/` and `pages/`, which wrote the pair out by
hand 97 times between them. `add_text` / `add_block` / `add_paragraph` / `add_tagged` /
`add_heading` / `add_cell` / `add_row` / `add_row_header` / `add_header_cell` / `add_table`
build on it. **`add_table` requires a `<caption>`** — a table without one is announced to a
screen reader as "table with five columns" and nothing else, which is exactly what
`tasks/settings_view.cpp` shipped when it built its change log by hand.

**`src/widgets/status_region.hpp` — how a screen says what happened.** `report()` for a
failure (alert, shown, focused), `announce()` for a success (polite, and hides the summary),
`alert()` for a failure nobody pressed for (a working copy's background store: shown as an alert,
the live region cleared, the focus left where the person is typing), and `withdraw(message)`, which
silently hides the summary only while it still says `message` (a store that failed, then landed),
so a press's own refusal said since stays. **`announce(message, note)` raises the message as a
toast** (`ui::toast`, below) and keeps `note`, when given, in place: a polite region under the summary
(`<summary id>-note`, `note()`), empty and undrawn until used, holding what the reader must act on or
remember after the toast fades (a History revert's "N images on this page now need a description…", a
people Save or Delete that kept a photo, a publish that left a robot's gallery behind or found a newer
draft), until the screen next speaks. With JavaScript a note's words are not left to Wt's update: `set_note` has `toast.js` (`ntrToast.note`) empty it
at once, kept drawn through `.is-note-pending`, and write the same words again once the response has settled and no open
modal popup holds the page around it (at most 3 s), because the update may run while a popup it also closes still makes
the page inert, or into a region that is itself new; words written since are never overwritten. A note emptied while its words wait (`report`, `clear`, a success with none) sends `ntrToast.unnote`, ending that rewrite, so Wt's empty note stays empty. **A consequence or an instruction is a note, never only a toast.** `note_only(note)` says a note with no success or failure beside it (a press that moved the reader's typing elsewhere).
A no-JavaScript admin page carries both across its redirect (`render_context::carry_notice` takes an
`admin::carried_notice` with its `note`; `carried_note`), and `publish_result::note` is a publish's.
**The two clear each other**, and that is the whole point: `add_live_region` never hides its
element, so before this existed a failure following a success rendered both, reading as
though the action had worked and not worked. Twelve screens carried byte-identical
`report()`/`announce()` methods and eleven were missing the clearing line. `admin_shell`
exposes `attach_status()` / `report()` / `announce()`; `task_editor`, `settings_view`,
`members_section` and `account_manage` hold one directly.

**`src/widgets/toast.hpp` and `resources/js/toast.js` — every confirmation.** `ui::toast(message)` raises
one in the page's one `ui::toast_area` (`#toasts`, built by `site_shell` on the full render, never in an Ajax
update): a polite `#toasts-live` region and `#toast-list`, each toast an `aria-hidden` copy of the words and an
X (`.toast-dismiss`, "Dismiss notification"), at most `max_shown` (3), the same words moved to the end rather
than drawn twice; `clear_toasts()` (a sign-in ended) and `withdraw_toast(message)` take them down. A toast
raised before a path change in the same event is dropped with its path. **With JavaScript the server never
writes the live region**: it calls `ntrToast.say` / `unsay` after the response's DOM changes, and `toast.js`
empties the region, moves the area (a `popover="manual"` in the top layer, inside the innermost open modal
`<dialog>` when there is one, so a toast over a popup is above it, clickable and heard rather than said into the
inert page) and writes the words about 150 ms later; `toast_area::said()` is what it was last told. The script
owns the timers (about 5 s, about 2 s for older ones while several show), the pause on hover or focus, Escape,
and the X returning the focus. **Without JavaScript** a toast is drawn in flow before `<main>` and stays until
the next navigation, its X a post. Only a confirmation is a toast: a refusal, a field's error, a summary of
problems or a consequence stays in place (`status_region::report`, `alert`, the note above). Screen-reader
timing is checked by DOM order only; an NVDA or VoiceOver check before release is in `docs/known-issues.md`.

**`src/widgets/icons.hpp` — every icon, and every control that is only an icon.** `ui::icon` is the
catalogue (Lucide's `mail`, `eye`, `eye-off`, `bell`, `external-link`, `x`, `ellipsis`, `user`, pinned to
`lucide-static@0.460.0` and copied verbatim); `icon_svg` is its markup, `add_icon` a decorative icon
beside text, `add_icon_button` / `set_icon_button` an icon button (and its later icon, label or
count swap), `add_icon_link` an icon link whose tooltip may differ from its name. **Icon-only
controls are built only through these helpers** — a hand-rolled one is the copy that drifts.
**XHTML, never UnsafeXHTML**: `tests/test_icons.cpp` renders every drawing through Wt's filter and
checks each path, rect and circle attribute survives, which is what makes the safe format
sufficient. **No `title` attribute**: it never shows on keyboard focus and cannot be dismissed, so
the name is a `.visually-hidden` span, the tooltip an `aria-hidden` span that CSS shows
(`_icons.scss`, and for an icon button `_buttons.scss`)
on `:hover`/`:focus-visible`, and `resources/js/tooltip.js` dismisses it on Escape without
moving focus (inside a popup, Escape closes the popup instead; `docs/known-issues.md`, Popups). With scripts,
every icon button's and icon link's tooltip is placed `position: fixed` inside the viewport by `tooltip.js`'s `place()`
(as the help bubble is), so a scrolling region never clips it; `place()` sets only `left` and `top` (and `right` and
`bottom` to `auto`), so a stylesheet rule for such a tooltip never relies on `right` or `width: auto` to size it (the
bell's once spanned the viewport); without scripts the stylesheet's placement stands. A
label or count passed in is text and is HTML-encoded there; a `WPushButton` is not a
container, so `set_plain_text` has nothing to attach to.
**Help for a field is `ui::add_help_button(parent, field_id, field_name, help)`**, or
`ui::add_field_help(field, field_name, help)` for a `form_field` (right after its `<label>`): a circled "?"
(`icon::help`), `<field_id>-help-button` named "About <field_name>", `data-help-button`, shown on hover and
focus like any tooltip and **pinned open by a press** (a tap on a phone), `aria-expanded` saying which, until
it is pressed again, Escape (which closes the bubble before any popup), a press elsewhere, the focus leaving
or another help opening (`tooltip.js`; no server round trip, so nothing on the server connects to its
`clicked()`); the script places a shown bubble `position: fixed` inside the viewport, and one with room neither above nor
below on the roomier side, held to the viewport and scrolling inside. Its words are also
`<field_id>-help-text`, `aria-hidden`, named in the field's `aria-describedby`, so a screen reader hears them
with the field. Every page editor field, section field and place field has one, and so does Accounts' Set up
column header (labelled by its words through `aria-labelledby`). A field's help is this, never a `title` or a
second tooltip.

**`src/widgets/actor_check.hpp` — the re-check a press runs before it acts.** `ui::actor_check` is a
`std::function` returning the capabilities the account holds now, or nullopt when its sign-in has
ended (another tab changed the password, a claim or reset ran, the account was deleted or its token
expired); `ui::make_actor_check` builds one from the long-lived objects, never a `render_context`.
The task board, the bell, the attendance sort and My account use it, and the admin editors call
`admin::refresh_actor` directly, which is what it wraps; `present` from that says only that the
account is still there, so an admin write then tests `admin::content_write_refusal(session, verb)`
(or its screen's own capability rule) before it writes, and reports the sentence. The call site is `const auto held =
m_check(); if(!held) { return; }` first, with nothing app-level after (see the hazard above).
`admin::cause_of_sign_out` says whether the sign-in ended or the account is gone, and the return
path is remembered only for the same account. A second inline re-check is the copy that skips the
cause or the retirement.

**`src/links.hpp` and `src/widgets/external_links.hpp` — links to other sites.**
`links::is_external(url, site_url)` is the one rule: `http`/`https` (any case) or `//host`, and a
host other than `NORTHTOWN_SITE_URL`'s. `mailto:`, `tel:`, fragments, relative paths, the site's own
host written absolutely, and anything malformed are not external. The host is the one a browser
navigates to — after the last `@` of any userinfo, with extra slashes after the scheme repaired — so
`https://northtownrobotics.com:pw@evil.org/` and `https:///evil.org` are external. Pure, no Wt.
`links::host_for_display` is that host, lower-cased, for showing; `website_from` (a sponsor's website) is also the
team documents' address rule. The
rendering half: `ui::render_markdown(markdown, site_url)` is `content::markdown_to_html` plus
marking, and `ui::mark_external(anchor, text, site_url)` does the same for a `WAnchor`. A marked
link gets `target="_blank"`, `rel="noopener noreferrer"`, the `.external-link` class, and the
`external-link` icon with a hidden " (opens in a new tab)" and the tooltip "Opens in a new tab",
built by the icon helpers. **Render a link a visitor might follow off the site through one of
these**, never a bare `markdown_to_html` or a hand-set `target`. Note that `WLink::operator==`
ignores the target, so `setLink()` with the same URL and a new target does nothing; `mark_external`
clears the link first for that reason. **A link inside a popup that must not lose the popup is
marked with `ui::mark_new_tab(anchor, text)` (any link) or `ui::render_markdown(..., ui::own_links::new_tab)`
(`links::is_own_page` then counts the site's own pages as well as other sites')**; never a
hand-set `target`.

**`src/text.hpp` — strings, no Wt, no project headers.** `trim` (view in, view out; a temporary gets
an owning copy, a literal gets a view), `trim_copy`, `is_blank`, `to_lower`, `iequals`,
`istarts_with`, `join`, `join_with`, `join_and` ("A, B and C", no serial comma), `slugify`,
`read_file`, and `decode_utf8` (one strict UTF-8 unit: an overlong form, a surrogate or a bad byte is
`valid == false` over one byte; `ui::initials_of` and `auth::display_name_rules` both decode with it,
and a third decoder is the copy that drifts). All ASCII and locale-independent on purpose — the nine call sites this replaced went
through locale-dependent `std::tolower`/`std::isspace` while every one of them was asking an ASCII
question. `paths::slugify` forwards here, and so does `media::filename_for`, which used to carry its
own copy under a comment claiming the rule was "narrower" when the two loops were
character-for-character identical. **`read_file` returns `std::optional`** so a caller can tell a
missing file from an empty one; five of the six copies it replaced could not.

**`src/auth/display_name.hpp` — `auth::removed_member_name`.** One spelling of "this id no
longer resolves". Seven widgets each had their own `user.has_value() ? user->display_name :
"a removed member"`, and the admin history screen said `"(deleted user)"` instead — one rule,
eight implementations, two answers. `auth::display_name_for(users, id)` (in `user_db.hpp`) is
the lookup; `display_name_or_removed(optional)` is for widgets given an injected resolver,
which is why the vocabulary lives in a header that does not drag in the database.

**`src/db/collect.hpp` — `db::collect(results, project)`.** The twelve-times-repeated
`vector` + range-for + `push_back(to_entry(row))` tail of every `load_*`. **It stays a
hand-written loop.** `Wt::Dbo::collection` is not a `std::ranges::input_range` — its
`const_iterator::operator*()` is non-const and returns by value while `reference` says `C&`,
so `std::indirectly_readable` fails twice over. No `views::transform`, no `ranges::to`, not
now and not after any standard-library progress, because the obstacle is in Wt. Plain
`std::vector`s elsewhere in the tree *are* ranges and do use `std::ranges::`.

**`src/db/shared_connection.hpp` — a store's connection.** A store opens nothing of its own:
`db::shared_domain` lends it the current thread's `Wt::Dbo::Session` for (database, domain), opened once
per thread by the store's opener and kept for the thread's life, so connections are threads × domains,
never sessions (the live site ran out of open files with one set per session). Use `dbo()` / `conn()`,
never a member session. **Nothing (a `Dbo::ptr`, a query, a collection, an open `Transaction`) may
outlive the call it was made in**: the next event on that thread may be another visitor's.
**`db::settle_this_thread()`** discards what a failed write left unflushed (through `rollback_and_forget`: a new object a
failed flush queued behind the failing one is in the session's dirty set, where `discardUnflushed()` alone never reaches
it) and any unused immediate request; a store's own catch drops a failed write's queue through `db::forget_failed_write`
(`immediate_transaction.hpp`), never a bare `discardUnflushed()`; it runs at the start of `northtown_app::notify` (and its constructor), at the top of every
mounted resource's `handleRequest` that reaches a store, and before each mail thread tick. A new entry
point that reaches a store calls it first; never call it from `get()` (Dbo transactions begin lazily). A
read-only store has its own key and never migrates; `":memory:"` stays private to its object. A new
store is one more key and opener.

**`src/db/open.hpp` and `src/db/immediate_transaction.hpp` — the two ordering rules.**
`db::open_domain(session, conn, domain, map, migrations)` connects, maps, then migrates, in
that order: `migrator::run` calls `createTables()` itself on a brand-new database and stamps
the baseline, so creating tables first leaves the domain **permanently at version 0** and it
silently never receives another migration. Seven constructors did this by hand and five
repeated that warning verbatim. `db::begin_immediate(conn, session)` returns
`std::optional<immediate_transaction>` — `std::nullopt` when a transaction is already open,
which each caller turns into its own refusal. Nine sites wrote the guard out by hand, and
omitting it does not fail: it leaves a read-compare-write running deferred, which is the
lost-update window `immediate_sqlite3` exists to close. **A `Wt::Dbo::Transaction` commits when it
goes out of scope with no exception in flight**, and so do these: a refusal found after a write, or
an exception caught inside the guard, must call `rollback()`, which undoes the writes in the database
and in the session's cache (a rolled-back `modify()` would otherwise be written by the session's
next transaction); in `read_then_write`'s nested case it ends the caller's transaction too.

**`src/widgets/modal_dialog.hpp` and `resources/js/dialog.js` — every popup.** (`ui::mark_popup_work(anchor, due)` is
the server's mark on the popup holding `anchor`, one owner per popup; it is JS on the anchor, so it runs after the
dialog's own `mark_clean()` in the same response, and an owner that cleans sends its final mark last.) `ui::modal_dialog`
is a native `<dialog>`, opened modally, labelled by its own heading, with a visible Close as well
as Escape; below 48rem it fills the viewport (`_dialog.scss`). **The server and the browser keep
one open/closed state between them**: a close the browser does itself arrives as a `JSignal`
carrying the open's sequence number, so a stale report for an earlier open is ignored, and
`closed()` / `on_next_close()` fire exactly once per open however it closed. Focus returns to the
opener unless `return_focus_to()` (called **after** `open()`, which forgets any earlier one) names another target — which a handler must, when the row the
opener sat in is being removed. A hand-rolled overlay gets none of that, and the focus rule is
the part that drifts. A screen owns its popups, built in its constructor, each cleared and refilled
per use, never rebuilt: a `modal_dialog` for its forms and a `ui::confirm_popup` (below) for its
questions. `set_wide(true)` gives it
`.modal-dialog-wide` (the task quick look; `set_wide(false)` for the next use). **A popup may open
inside a popup** (the quick look's archive confirmation, every `confirm_popup` question):
`dialog.js` hands every event to the innermost `<dialog>` holding its target, so an inner Escape,
typing or focus is never the outer one's, and a focus target created in the same Ajax update is
looked for once more after it. **Closing a popup with work in it asks "Discard what you've
entered?" in a popup over it**: every `modal_dialog` builds, in its constructor, a nested
`<dialog id="<id>-confirm" data-dialog-question>` (heading `<id>-confirm-q`, `<id>-keep` "Keep
editing", secondary, first and focused, then `<id>-discard` "Discard", destructive) after its
`:scope > .modal-dialog-body`; Keep editing or Escape closes only the question, Discard both.
**`dialog.js` judges "work" as `form_dirty.js` does**: a mark (`ntrDialog.dirtyFrom(id)`, for a
choice made with buttons such as the
assignee picker's chips; cleared by `mark_clean`) or a field whose value differs from its baseline
(taken at the first touch inside the
popup, forgotten on open, clean, discard and close), so a title typed and erased closes without the
question, and a box ticked and unticked too. A field marked `data-dialog-ignore` (a search box, a
must-type field, the attachments page's removal reason) never counts. **What a field holds and whether
it differs is one module, `resources/js/field_value.js`** (`window.ntrFieldValue`: `hasValue`,
`valueOf`, `baselines(key)`, and `quietly` / `isTouch`, which keep the focus a popup's own open or
close moves from taking baselines in the middle of a response), loaded before `dialog.js` and
`form_dirty.js`; each caller keeps only its rule for which controls count and its own baselines, and
a third copy of the value rule is the one that drifts. `tests/js/test_field_value.mjs` (ctest
`js_field_value`) checks it, and `test_confirm_rules.mjs` (`js_confirm_rules`) `confirm.js`'s two
rules, `window.ntrConfirmRules`.

**`src/widgets/confirm_popup.hpp` and `resources/js/confirm.js` — every "are you sure?".** A question is
a `ui::confirmation` (`question`, the heading; `explanation`; `safe_label`, "Cancel", "Keep it", "Keep
changes"; `action_label` and `action_kind`, destructive for anything that loses something; `id`; optional
`must_type`, `on_confirm(typed)`, `on_cancel` and `details`, a builder for more than sentences, such as
the re-point's list of places), asked with JavaScript in a **`ui::confirm_popup`**: `ask(c, opener)`
refills its one `<dialog>` and opens it, over whatever popup is already open (Manage, a review, the
quick look); `close()` is a server close that calls no `on_cancel`; `is_open()`; `is_asking(id)` (open and asking that question, never a flag of the caller's own); `return_focus_to(target)`
for an `on_confirm` that removes the opener's row, and **`focus_after(status, fallback)`** for the usual
case of it (the screen's error summary when it is showing, else `fallback`, a heading; nothing when the
popup is not open). Every close empties the popup, so a closed one holds no name, and the popup is
described by its explanation (`<id>-explanation`, `aria-describedby`). Ids are `<id>-safe` then `<id>-action` (and
`<id>-typed`, `<id>-typed-error`); **the safe button comes first and takes the focus**, so Enter never
acts, and **a double click on the opener never answers**: `confirm.js` drops, in the capture phase, a
click on either answer (`data-confirm-action`, `data-confirm-safe`) that is a burst's second (`detail >=
2`) or whose press began before its popup opened (`ntrOpenedAt`, stamped by `dialog.js`), and `dialog.js`
ignores such a press on the backdrop too, for every popup. The safe button, Escape and Close each
call `on_cancel` once (an Escape's may
not ask again: the dialog is mid-close); the action calls `on_confirm`, then closes unless it asked the
next question. **A long-lived screen builds its popup in its constructor** (the board, the timeline, the
task page's shell, Board settings, Accounts, the dashboard, Media, Photos, People, the attachments page,
the inbox, Terminals, My account), **never in an Ajax update** (see the `<dialog>` hazard), and hands it
by pointer to widgets built later (`task_editor`, `comment_thread`, `account_manage`). Without
JavaScript, **`ui::add_inline_confirmation(parent, c, focus)`** draws the same question, words and ids in
place (`role="group"`, labelled by `<id>-question`), or on a page of its own where one exists; the caller
removes it once answered, and `ui::inline_focus::safe` focuses its safe button as the popup does (without JavaScript by `autofocus`, since `setFocus` writes nothing into a plain page; the focus scroll keeps it
clear of a sticky bar's `scroll-padding-bottom`).
`must_type` asks for exact text (the username, Delete account)
in a field labelled "Type <text> to confirm.": `confirm.js` keeps the action disabled until the field
holds it, and the server checks **`ui::typed_matches`** (surrounding ASCII whitespace ignored, else
exact) on the press regardless, refusing with "What you typed does not match." under the field
(`aria-invalid="true"`, and `"false"` once it matches), never the label's sentence again, which the
error, describing the field, would have read twice. **A screen that confirms any other way is the copy**: the
drafted editors' frame and Archive task keep the popups they had (spec non-goal); nothing new joins
them. A question only a script opens and answers (`#leave-dialog`) is built by
**`ui::add_scripted_question`**, the same dialog, body and buttons under the script's own answer ids.

**`src/widgets/outside_press.hpp` — a press outside an open panel or menu closes it.**
`ui::outside_press` is one capture-phase `pointerdown` listener on the document, sent with
`doJavaScript` by `arm(inside)` when the thing opens and removed by `disarm()` on every other close
route and by its destructor; a press inside `inside` is ignored, any other removes the listener and
emits `pressed()` (a `JSignal`, so the server keeps the open/closed state) once. Focus stays where
the press put it. One `window_key` per kind of thing that opens: the bell (`ntNotifOutside`), the
mail icon (`ntMailOutside`), the
board's move menus (`ntMoveOutside`, one open at a time) and the task page's "⋯" menu
(`ntTaskMoreOutside`, the quick look's included). The site's phone menu is the exception: its state
lives only in `resources/js/nav.js`, so its outside-press close is there. A hand-written copy is the one that
forgets the disarm on some close route.

**`src/widgets/scripted_slot.hpp` — a control that only works with JavaScript.** `ui::scripted_slot`
holds the control for a visitor whose browser runs scripts and a sentence saying what to do
instead for one whose browser does not — never both, and never a button that cannot work.
Progressive bootstrap makes even a scripted visitor's first response plain HTML, so the control
is built on the Ajax upgrade; checking `environment().ajax()` once at construction instead
builds the sentence for everyone. Give the sentence `.script-needed` so `html[data-scripted]`
hides it.

**`media::resolve_within` (`src/media/resolve_within.hpp`) — containment for a path from outside.**
The canonical file a relative path names, only when it lies strictly inside `media/<subdir>`
after every symlink and `..` is resolved. `/unlisted/`, the dashboard's delete and adopt, and the
`safe_resolve` of `media_resource` (`img`) and `attachment_resource` (`tasks`) use it; a delete
removes a symlink itself, never what it points at. It has its own file so a resource that only
serves links it without `media_store.cpp`'s manifest writer; `media_store.hpp` includes it. The
next thing that serves, rewrites or deletes a file by a path it was handed uses this, not a second
copy. (A file an entry names needs only `store_file`'s lexical rule, because `validate_manifest`
already holds.)

**`src/admin/key_chooser.hpp` — the key an image is added under.** A `<select>` of every missing
key (labelled with where it is used, via `admin::describe_uses`), "Choose a key…" first and
"Another key…" last, which reveals a text field. `key()` is the chosen key, `focus_target()` /
`focus_field()` what a refusal reports against. The dashboard's unlisted-file review uses it, and
the picker's adopt step is its second caller: add another key `<input>` there and the two forms
stop asking the same question.

**`src/admin/upload_form.hpp` — the image upload form.** `/admin/media`'s "Add an image" and the
picker's Add tab are the same fields, copy and `accept_upload` rules (JPEG, PNG, WebP or SVG,
40 MB received and 8 MB stored after shrinking, no alt text asked (an image has no words of its own:
each place that shows it is described there, and `adopt_unlisted_file` asks none either), camera details
stripped) through
`add_upload_rules` / `add_upload_form` /
`submit_upload`. Two upload forms are two places for those rules to drift apart in. What an SVG
lost to the cleaner reaches every success through `notes_out` and
`media::notes_sentence` ("Removed from the SVG: an embedded picture."; `admin::notes_sentence` names it
too, and a task attachment uses it) as its note (`status_region::announce(message, note)`), never only words in the
toast; the Photos tab says a line per file (`media::accept_tray_upload`'s own `notes_out`), and the picker's announce is
an `admin::announce_hook` (message, note) — an upload or adoption
that announces without it is the silent loss the cleaner's notes exist to prevent. The preview of
chosen files is `add_upload_preview` (one item per file, drawn by `resources/js/upload_preview.js`)
and `clear_upload_preview`; the Photos tab is its third caller, and a fourth upload control uses it
rather than a second preview.

**`src/media/svg_clean.hpp` — `media::clean_svg`, the SVG allow-list rebuild.** Reached only
through `media::strip_metadata`, which `media::sniff` dispatches; never called around them.
libxml2 (**2.9's API only** — the Docker runtime is Ubuntu 24.04's 2.9) with `XML_PARSE_NONET`
and no `NOENT`/`DTDLOAD`/`DTDATTR`/`HUGE`/`NOBLANKS`; any DOCTYPE refused on the raw bytes before
parsing; errors captured per call, never printed. Refuses over 1 MB (`max_svg_bytes`), 20,000
elements, depth 64, style rules (`@media`/`@supports`/`@keyframes`) nested past 16, a non-SVG
root, script anywhere, any `on*` attribute, and output with nothing drawable. Verified against
2.9.14 in an ubuntu:24.04 container: identical results to 2.15 on the corpus and refusal inputs.
Its CSS tokeniser is the only place CSS is read — `u\72l(` and `url/**/(` are `url(` — and a
second one is the copy that drifts. **It is not the security boundary**: the media
CSP is, and the cleaner is never a reason to weaken it.

**`src/widgets/form_switch.hpp` and `resources/scss/_switch.scss` — every on/off choice.** `ui::form_switch` is a
`form_checkbox` (so without JavaScript a switch left out of a post reads off) with `role="switch"` and the class
`form-switch`, drawn as a track and knob with a ✓ or ✕ in the knob (colours from the `switch-*` roles and their
pairs; under `forced-colors` the browser's own checkbox); `ui::add_switch(parent, id, label, on)` is a
`div.switch-row` holding it and its `<label for>`. In a form it saves with the form's Save or Submit and counts as
a change like any field; where a change saves at once (My account's task notifications, "Show read
notifications", Manage's Permissions, a person's "On the site") it carries `data-dialog-ignore` (and
`data-dirty-ignore` inside a tracked form), re-checks at the press, and a refusal puts it back: said with
`status_region::alert` and the focus kept on the switch while the rebuilt screen still draws it, else `report()`.
Manage's Permissions and "On the site" are switches only with scripts (`ui::scripted_slot`); without, the Yes / No
and Allow / Remove buttons and Publish / Unpublish stay. `tests/js/test_switch_system.mjs` (ctest `switch_system`)
fails on a plain `form_checkbox` outside its short list (the assignee picker's no-JavaScript list, the people
editor's photo-question boxes, and a checklist item's box, `checklist_panel`, which is a box and not a setting).

**`src/widgets/form_checkbox.hpp` — every checkbox.** `ui::form_checkbox` is a `WCheckBox`
whose `setFormData` reads "nothing posted" as unticked when Ajax is off. Wt's own box changes
state only when a value is posted, and a plain HTML form post omits an unticked box entirely, so
without JavaScript a box the server built ticked **could not be unticked**: "Also delete their
photo" deleted the photo anyway, and an unticked Published saved published. Plain mode posts the
whole page form on every submit, which is what makes "absent" mean "unticked"; with Ajax on it
defers to Wt unchanged. `docs/known-issues.md` has what it does not cover.

**`src/attendance/lettering.hpp` — a student's standing against a schedule.** `attendance::credit_for` (a meeting's credit from
the day's visits), the figures (scheduled, credited, to come, so far, best possible, needs) and `standing_of`, all in
integers and pure, with the words a person reads (`standing_text`, `needs_text`). The card, the at-risk table, the schedules
list and the student's fold read it, and the card's pill and percentages are drawn by `lettering_card.hpp`'s helpers for
both the card and the table. **A second calculation is the copy that disagrees with the card.**

**`src/display/date_format.hpp` — every date and time a person reads.** `display::long_date`,
`plain_date`, `date_range`, `bell_date`, `clock` and `date_time` take a `display::date_format`
(`{order, clock_24h}`), which `northtown_app` builds per session from the member's saved choice
(`auth::display_prefs`) or the browser's `Accept-Language` (`date_order_for`, our own partial table:
no header is month first, an unrecognised one day first) and hands to widgets as
`render_context::formats`. `weekday_name` is for a table of weekdays, `short_weekday_name` ("Mon")
for a narrow column (the timeline's day headers), and `month_name` /
`short_month_name` for a month on its own (the chart's and the calendar's month labels). **Never
`std::format` a `%A`, `%B` or `%b`, or a hand-written weekday or month name, in a screen**: a
weekday or month in a sentence is the copy that ignores the member's setting, and a name on its own
belongs here too. `short_date` is a card's "Dec 4" (with the year when asked), and
`short_date_time(at, format, zone, this_year)` an instant's "Nov 19, 12:20 pm" in `zone`, the year
only when it is not `current_year(zone)`: the task page's Activity (`tasks::activity_time` is only
its `WDateTime` adapter), the board settings' change log and the admin overview's Recent changes.
**A stored UTC `Wt::WDateTime` reaches it through `src/widgets/date_text.hpp`**: `ui::short_when(at,
format, zone)` (short_date_time with this year) and `ui::full_when` (date_time, the inbox message's
"Received"), empty for an invalid time; a screen passes `attendance::team_zone().value_or(nullptr)`,
never the raw UTC value. `display::` (directly, or through that adapter) formats every date and time
a person reads: attendance, the task board's cards, the task page, board settings, the timeline,
notifications and the bell, My account, the admin screens, the public schedule (an event's
`starts_at` is the wall time its editor typed: its date as is, no zone; its line is `display::event_when`,
"Sat, Mar 14 · 9:00 am – 3:00 pm", with the year on a day outside the team's current year ("Sat, Jan 9,
2027"), as `short_date_time` does, through `src/display/event_when.hpp`, the adapter from an
`event_entry` that keeps `date_format.cpp` free of Wt) and both mail digests. **Upcoming Events places
each event by `content::phase_of`** (`event.hpp`: upcoming, happening, ended, by `content::event_end`
against the team's wall clock, UTC's with no zone): `load_upcoming_events` returns the events not yet
ended, and when any has started they are drawn under "Happening now" above "Coming up", so no started
event sits under an "upcoming" heading; with none on, the list keeps the old heading rule. The season
schedule keeps ended events and has no "Happening now".
**One deliberate exception:** the admin Events list's Starts and Ends columns
(`event_editor.cpp`'s `list_start` / `list_end`) print `2026-03-12 08:30`, `2026-03-12, all day` (an
all-day event's), `2026-03-12` (a timed event's later end day with no end time) or `17:00` (an end on the
start's day), the same text the editor's date and time pickers take, so what is
listed can be typed back as is. The editor is native `<input type="date">` / `type="time"` pickers with
three `ui::form_checkbox`es (All day, Has an end time, Ends on a later day); a box that turns its part off
hides it by CSS (`html[data-scripted]` and `:has(:checked)`, `_admin.scss`) and clears its fields through
`resources/js/part_toggle.js` (`data-part-clears`), and marks the fields a part needs `aria-required`
while it is on (`data-part-requires`: Starts at, while All day is unticked), set by the script alone on
every holder as it reaches the page; without JavaScript every field shows, none is marked required (the
refusal names the field) and an unticked box's field is ignored. A mail has no browser: the task digest uses its
recipient's saved setting (`user_db::display_prefs_of`, carried as `task_digest_recipient::formats`)
and the contact digest, sent to a team address rather than one account, the default
(`display::date_format{}`, month first, 12-hour). Machine-readable values stay ISO: `datetime`
attributes, date `<input>` values, stored strings and file names. Month and weekday names stay
English.

**`src/widgets/disclosure.hpp` — a collapsible section.** `ui::add_disclosure` builds a
`<details>` from template markup, because Wt 4.15 cannot create one in an Ajax update (see the
`<details>` hazard above). Its class name is written into that markup unescaped, so it must match
`[a-z0-9-]+` or the call throws `std::invalid_argument`. A tooltip on a link that is not an icon
(a calendar square, a chart bar) is `ui::add_tooltip_link` in `icons.hpp`, not a `title`; one on
words that are not a link or control is `ui::add_tooltip_beside`, and help for a field or a column header
(Accounts' "Set up") is the circled "?" of `ui::add_help_button` / `add_field_help`, both in `icons.hpp`.
`add_disclosure` takes an optional `hidden_suffix`, plain text in a `.visually-hidden` span in the summary
(the page editor's ", Text, section 1 of 3"). `ui::disclosure_summary(body)` is the summary's words, for a heading with an id
(a document heading's `h2`), and `ui::disclosure_suffix(body)` the suffix shown rather than hidden (`/documents`' count; `disclosure_suffix_box` for a
suffix that holds more than text, the schedule's at-risk count pills); a control never goes inside a summary.

**`src/widgets/page_link.hpp` — a link to one of the site's own paths.** `ui::page_link(path)` is
`WLink(LinkType::Url, ui::bookmark_url(path))`, which is `bookmarkUrl` with a `#` encoded too (Wt
leaves it, and it would end the path): a document load that works in a new tab, bookmarked and
without JavaScript, and never carries this tab's `?wtd=` (see the `bookmarkUrl` hazard above). An
`InternalPath` link does carry it in a session without cookies, which is what the board's filter
chips and "+ Add" links shipped with. The admin tabs, the board's links (card titles and the no-JavaScript
"Move…" included), the task sub-nav, the notification list's task links, the task page's
breadcrumb and blockers, the settings and Accounts no-JS links, the worklist tiles, the bell's rows,
`/tasks/archive`, `/admin/media/tasks`, the inbox, the admin list screens' row links and the
attendance table's and record's links use it. **Use
it for any in-app link a person may open, share or follow without scripts**; an `InternalPath`
link is for a navigation that must stay inside this session's Ajax update (the member area's Admin
link, which `admin.spec.ts`'s mid-session demotion test relies on). A link that appends a
fragment (the attendance sort headers, the calendar's and chart's day links, "Back to …'s record")
builds on `ui::bookmark_url(path)` and adds `#…` to its result, never on a bare `bookmarkUrl`.
**A page link that changes only what is below it keeps the scroll with `ui::in_session(anchor,
path, focus_fallback)`** (same header): it marks the anchor `data-in-session`, and
`resources/js/in_session.js` answers a plain unmodified primary click by emitting the app's
`inSession` `JSignal` (`window.ntrInSession`, defined by `northtown_app` once the session runs
scripts); `northtown_app` checks the path (`ui::is_in_session_path`: one of this site's own paths,
nothing else) and calls `setInternalPath(path, true)`, which does not scroll, then focuses the
pressed control again by its id, or `focus_fallback` when the update removed it. A modified or
middle click, or no JavaScript, follows the href. An `InternalPath` link or a page load would put
the reader at the top (`Wt.scrollHistory()` answers an internal-path click's history push with
`scrollTo(0, 0)` once Wt has recorded the page's scroll, 100 ms after scrolling stops — a test that
presses sooner misses it). Accounts' role chips, the attendance tabs, "Show this school year", the
admin tab bar and the task sub-nav use it. `ui::in_place(anchor)` is for a link a server handler
answers in place (the attendance sort headers): the script stops only the plain click's page load,
and the handler ignores a modified click (`WMouseEvent::modifiers()`), so Ctrl-click opens a tab.
**A control rebuilt under the focus is refocused with `ui::focus_in_place({id, …})`
(`src/widgets/focus.hpp`, with `ui::focus_heading_in_place`), never `setFocus`**: when the focused
element is removed, Wt.js focuses the last element of its own focus history still on the page (a link at
the top pressed to get there), and `setFocus` arrives after that jump. Measure a jump in a test with
`e2e/scroll-watch.ts`, which also catches one put back within a frame.

**`src/widgets/focus.hpp` — moving the focus in the response that rebuilt what held it.**
`ui::focus_in_place({id, …})` focuses the first of those ids on the page, without scrolling, from
inside the update; `ui::focus_heading_in_place(container_id)` focuses the first `h1` inside that
element (the site's `main-content`), or the element itself, made focusable with `tabindex="-1"`, never
`<body>`, for a control that has gone with nothing standing in for it; and
`ui::focus_selector_in_place(selector)` focuses an element that cannot keep an id (a `<summary>` drawn in
template markup). `ui::focus_in_place_if_lost` and `ui::focus_heading_in_place_if_lost` do the same only while the
focus is lost (on `<body>`), for a tick, which must never take a focus the person has moved since. Never Wt's `setFocus` for
any (see the `page_link` entry above). The member area's choice between them is
`src/widgets/member_area_focus.hpp` (`move_focus`).

**`src/content/needs_input.hpp` — text a visitor may see.** `content::is_shown_text(text)`: not
blank, and not a NEEDS-INPUT marker (`is_needs_input`: the text, trimmed, starts with
`content::needs_input_marker`, which `admin::needs_input_marker` aliases so the overview's count is
the same spelling). **Every field a public page prints asks it first**: a body, heading, caption,
season, an event's location and description, a sponsor's url, a person's role, note or email is
dropped alone; a field that identifies its item (an event's title, a sponsor's or a person's name)
drops the whole item. A page titled with a marker, or a robot named with one, is the ordinary 404
(`content::is_for_visitors`; an administrator still previews such a page), and `nav::build` leaves
out a page whose title or nav label is one. A marker later in real
prose is not one, because hiding that body would hide real text. `e2e/specs/no-needs-input.spec.ts`
sweeps every published route's whole document (`textContent`, hidden elements included) and its
`<title>` for the text.

**`src/widgets/section_heading.hpp` — a public section's heading and the levels under it.**
`ui::add_section_heading(container, section)` draws the `h2` when the heading is shown text and says
whether it did; `ui::child_heading_tag(has_heading, depth)` is the tag `depth` levels below it, one
higher when there is no heading, so a section with its heading cleared (Sponsors, Upcoming Events,
Resources, Schedule, Alumni, whose page title is the same words) never leaves its tiers, event titles
or names a level too deep. A hero, text or cards section with nothing shown under its heading, and a
gallery with no photo that resolves and no body, is not rendered at all (`render_section` returns
null). A section's own image is looked up once per render (`section_image`), and every decision about
it uses that one result: two lookups with an admin's delete between them handed Wt a null widget.

**`src/widgets/initials.hpp` — the letters in a person's badge.** `ui::initials_of(name)`, pure
and header-only: the first letter of each of the first two words that have one, upper case.
Leading punctuation and a bracketed aside are skipped ("(Coach) Rivera" is "R", unless the aside is
all there is), a letter is a whole grapheme cluster (combining marks, Indic vowel signs and
conjuncts, Thai marks, Hangul jamo), decoding is strict UTF-8 (an overlong form or a bad byte is
skipped, never emitted), and only our own partial letter table counts, so no emoji is a letter.
**An empty result means "no letter", and the caller draws `ui::icon::person` instead**, never "("
or half an emoji. The letters are always `aria-hidden` with the name in text beside them. The
board's cards and My account's header card use it, and a third badge must too.

**`src/tasks/assignee_picker.hpp` — who a task is assigned to.** `tasks::assignee_picker` is one
widget for the task page and the New task form: with JavaScript, chips with "Remove <name>" and an
"Add a person…" field matching display names (never usernames: `auth::capability_holder` carries
none); without, a checkbox per person inside a closed `ui::add_disclosure`. It holds the choice
only: each `assignee_option::may_change` comes from its host's permission rules, and **the host
re-checks them at the press**, because a forged post can tick a disabled box. A removed member is
kept as `auth::removed_member_name` so a save cannot drop them silently. **The picker marks nothing itself**: its host
decides whether its popup holds work (the task editor's `sync_server_mark`; the New task form while anyone is chosen).
A second assignee field
is the copy that asks the question differently.

**`src/widgets/header_panel.hpp` — an icon in the site header with a count and a panel under it.**
`ui::header_panel` is a container holding an icon button (`<id_prefix>-toggle`, `aria-expanded`, its
visually-hidden name and tooltip, an `aria-hidden` numeral when the count is not 0) and a panel
(`<id_prefix>-panel`) opened under it, configured by a `ui::header_panel_config` (`id_prefix`, `glyph`,
`outside_key`, `name_for(count)`, `fill(panel)`, `count()`, `check`). A press re-checks the sign-in
(`check`, an `actor_check`) and opens nothing when it has ended; the button again or an outside press
(`ui::outside_press` under `outside_key`) closes it where the press left focus; Escape and `close()`
close it and return focus to the button; `refresh()` closes it **without** moving focus, then asks
`count()`, `name_for()` and `fill()` again, so the numeral, the name and the rows come from one load.
The constructor asks the host nothing (a subclass's members are what the callbacks read), so the host
calls `refresh()` once its sources are ready. `refresh()` overrides `Wt::WWidget::refresh()`, which Wt
itself calls on a page reload of a live session or a locale change, so it must stay cheap and must not
move focus. **`live_refresh()` is a tick's**: it asks the config's `fingerprint` (a few counters, never rows) and, only
when it differs from what was drawn, calls `load` and redraws the numeral and name where they changed; **it never
collapses an open panel or moves the focus** (an open panel's rows are redrawn at its next open, a closed one's at once;
a renamed task or actor reaches the rows at the next navigation). Both read the fingerprint before the load. The
Documents link is written only when its count moved, and the highlights are read once per event for the link and the
bell (`northtown_app::document_counts_now`). `tasks::notification_badge` is built on it (prefix
`notification`, `ntNotifOutside`), **for every signed-in role**: its sources are the task notifications (read only
for a `use_task_board` holder; without it `task_db` is never asked and `#notifications-view-all` is not drawn, since
`/notifications` is their 404), the attendance notice (a student's) and the **document notice** (`documents_source`, the
unseen count from `documents::highlights_for`; one row, `#notification-documents`, "Documents: N highlighted since your
last visit", a page link to `/documents`, after the Attendance group and before the task rows,
`widgets/document_notice.hpp`), and so is `contact::mail_badge` (prefix `mail`, `ntMailOutside`). A
third header icon with a panel uses it, never a copy of the bell. The bell's `refresh()` loads nothing
while `set_authorized(false)` holds (Wt's reload refresh never asks the host). The one exception to
"never moves focus" is the mail icon hiding with the focus inside it (its toggle, or a row or View
inbox in its open panel): its `focus_away` (from
`northtown_app`) sends it to the bell's toggle when the bell is shown, else to the page's `h1`
(`ui::focus_after_mail_hides`, then `ui::move_focus`), never `<body>`. **A rebuild of the member
area (sign-in, sign-out, a demotion found at a navigation) with the focus in one of its controls**
(a member link, `#member-tasks`, `#member-attendance` or `#member-admin`, the mail icon or the bell,
or a row of their open panels) gives it to the same control in the new header when it is shown; a
mail icon the rebuild drops follows its own hiding rule (the bell, else the `h1`); anything else goes
to the page's `h1`; focus elsewhere stays put. The decisions are `src/widgets/member_area_focus.hpp`
(`control_holding`, `focus_after_rebuild`), unit-tested without the app; `move_focus` ends in
`ui::focus_in_place` or `ui::focus_heading_in_place("main-content")` (`src/widgets/focus.hpp`). Each
badge loads in its constructor, so `handle_path` skips its own refresh in the event that rebuilt the
member area. The member area's two rebuild rules sit side by side: `ui::member_area_freshness`
(`src/widgets/member_area_freshness.hpp`: which refresh to skip) and `ui::member_area_focus`'s
functions (`src/widgets/member_area_focus.hpp`: where the focus goes).

**`src/widgets/scroll_region.hpp` — wide content that scrolls sideways.** `ui::add_scroll_region(parent,
labelled_by, style)` and `ui::add_scrolling_table(...)` (add_table's two forms, in a region named
by the table's caption): `role="region"`, `tabindex="0"` (axe's scrollable-region-focusable) and
`aria-labelledby` naming visible text, with `.scroll-region` (`_base.scss`) giving `overflow-x:
auto` and **`position: relative`**, so a `.visually-hidden` caption or header cell inside is
clipped with the content rather than placed against the page at its unscrolled x — the trap that
made the admin tabs and Accounts scroll the whole page sideways. **A `<table>`'s own `overflow-x`
does nothing**; the timeline and every admin listing table relied on it. The calendar and Team by
day's chart are the exception that stays static (their tooltips are placed against a frame outside
the box), and pin the hidden names inside to that frame's corner instead.
`e2e/specs/no-sideways-scroll.spec.ts` visits every signed-in route at 390 and 1280 and fails on
any page that scrolls sideways or any box that scrolls outside a named region; a new signed-in
route goes in its list.

**`src/widgets/button.hpp` and `resources/scss/_buttons.scss` — every button.** A button whose
visible word is shorter than its full name keeps the name through `ui::set_button_label`
(the visible word, then the rest as `.visually-hidden`). A button is built
with `ui::add_button(parent, label, kind, id, size)` (or `make_button`, `style_as_button` for a link
drawn as one). **Three kinds**: `primary` (ink on brand, the one action a screen is for),
`secondary` (raised fill, link text, brand outline, the default for the rest) and `destructive` (red
words and a red 2px outline on the raised fill, never a red slab; `$pair-danger-raised` holds in
both palettes). Every delete, remove and revoke is destructive, and so is the button that opens its
confirmation and the one that confirms. `button_size::small` is the compact size for a row of
actions. A bare `.button` has no colours of its own, so a button without a kind is unstyled by
design. **The families are looks that are not button kinds** and keep their own shapes: filter chips
(`style_as_filter_chip`, a link), menu items (`add_menu_item`), tabs (`tab_underline`,
`tab_folder`), toggles (`toggle`, `toggle_header`), text buttons (`text_danger`), `add_link`,
`option` and `tile` (all `button_family`, through `add_family_button` or `style_as_family`; `tile`,
a picture and its words, through `add_container_button`, the one place a container gets the
`<button>` tag), and icon buttons (`icons.hpp`, `mute_icon_button` for the quiet look). **A family
control carries no class of its own**: its layout rule selects it by its id or its container
(`.picker-grid > li > button`, never a family class, which only `_buttons.scss` may name), and a test
finds it the same way or by its role and name. A plain-kind button may still carry a hook class.
**Two buttons that are two sides of one choice** (All / None) are `ui::add_button_pair(parent, group_label, first,
second, id_prefix)`: a `role="group"` named by `group_label`, `<prefix>-first` / `-second`, the same size and sharing a
border; the gate follows its buttons only when bound as `auto [a, b] = ui::add_button_pair(...)`.
**A new button goes through `ui::add_button`**; never `new WPushButton`, never
`setHtmlTagName("button")`, never a class name in a string. `tests/js/test_button_system.mjs` (ctest
`button_system`) fails the build on a kind or family class written outside `button.cpp` (`icons.hpp`
for `icon-button*`; a class list, a format string's text and a `class="…"` inside markup are all
read), a `WPushButton` constructed outside those two, the button tag outside `button.cpp`, a
stylesheet selector for any of them outside `_buttons.scss`, and a component stylesheet painting a
button through its hook class or the `button` element (color, background, border, padding, font or
text-decoration on a selector whose subject is a class a call site added to a button, or `button`
itself; size and layout stay with the hook). A `::before`/`::after` of a hook is a drawing: it may
draw a border in `currentColor` and nothing else of those. It also fails on any class added to a
control a family helper built (`add_family_button`, `add_menu_item`, `add_icon_button`,
`add_container_button`, `style_as_family`, `style_as_filter_chip`, `mute_icon_button`, or a file's own
wrapper returning what one built, such as `image_picker.cpp`'s `add_tab`), whether by
`addStyleClass`, `setStyleClass` or `setAttributeValue("class", …)`; a wrapper declared in a header
and called from another file is not followed. The hooks are collected from C++ by a
static approximation documented in the test, which follows a hook handed in as a parameter to the
literals that function's calls pass, and fails when it cannot.

**`src/widgets/form_actions.hpp` and `resources/scss/_form_actions.scss` — where a form's buttons go.**
`ui::add_form_actions(parent)` is the row under a form, a popup's body or a question (`div.form-actions`, wrapping,
aligned right): **Cancel, Back or the safe answer first, the act last**, the act `primary` (or `destructive`) and every
other button `secondary`; a question keeps its safe answer first and focused. A destructive button that is not a
question's answer (Delete…, Remove from album, Stop highlighting) goes in `ui::form_actions_start(row)`, the row's
far left; what-next links after a done step (Create another account, Manage this account) are
`add_form_actions(parent, …, actions_align::start)` (`.form-actions-next`, left, a wider gap). A sticky bar keeps its
status at the left and its buttons at the right. `tests/js/test_form_actions.mjs` (ctest `form_actions`) fails on a
`secondary` button after a `primary` one in such a row. A new form's buttons go in this row, never a wrapper class of
its own.

**`src/widgets/dirty_form.hpp` — when a Save is enabled, and what it says.** `ui::track_dirty(form, id)`
marks a form for `form_dirty.js` (the id must match `[A-Za-z0-9_-]+` or it throws
`std::invalid_argument`), dirty while the server marked it or a field differs from its baseline (a change
undone is no change: see the `form_dirty.js` hazard); `ui::follow_dirty(button, id, ...)` makes a Save
button disabled while the form is clean; `follow_dirty_label` / `disable_when_clean` do the same for
any other control (the task page's
`#task-unsaved` line follows the form this way, "Unsaved changes." / "No unsaved changes.", so it and Save
never disagree; the server only names the fields, "Unsaved changes: Title and End.");
`mark_saved` shows `saved_label` ("Saved ✓") until the next change, `mark_changed` and `mark_clean`
set the state from the server (`unmark_changed` withdraws a mark alone, leaving typed fields judged), and `recheck_dirty` asks the browser to judge the fields again after the
server heard of one typed (an image key typed and left; `mark_changed` there would keep the key typed back
dirty). A pick is `mark_changed`, through `add_choose_image_button`'s `on_picked`. `settle_clean` is
the clean for "a field's change left nothing unsaved"
(the task page's revert): the browser ignores it while typing since the last change is unsent; after
a save or a discard use `mark_saved` / `mark_clean`, which always clean. A field that must not count
as typing (the task page's Status select,
Blocked by, assignee search and comment composer) is `data-dirty-ignore`. **A new Save button goes
through these helpers**, never a hand-set attribute or a second listener. A form inside a `<dialog>`
follows the labels and disabled state but gets no history guard (see the `form_dirty.js` hazard).
`ui::track_working(form, id)` is the other kind: a drafted editor's form, stored as the person goes by
`working_copy.js` and never compared with a baseline; it follows none of the above.

**`src/media/image_source.hpp` — where a renderer's images come from.** Every section renderer takes
an `image_source`: `live_images` (the image list, for visitors), `draft_images` (a draft's overlay:
its tray photos at `/unlisted/tray/`, the words written for each placement, its album states) and
`withholding_images` (a drafter's preview: a key outside `drafter_visible_keys` drawn as words with
no picture and no alt text, its album rows without captions or words). That is why a preview is the
public page's own code. **A renderer never reads `media_db` directly**, or the preview stops being what
a visitor will see, and a drafter's preview starts showing what they may not read. The robot page and
the sponsors section take one too (their placements are `robot-hero` and `sponsor-logo`), which is how
`/admin/robots/<id>/preview` and `/admin/sponsors/<id>/preview` are the public renderers' own code.
**Every image is drawn with its place's words, never the image's**: `make_asset_image(images, key,
words)` (and `resolve_image`) take a `std::optional<media::place_words>`, draw nothing for none or one
not `described()` (no frame, and no `media: unresolved asset key` line: an undescribed place is not a
missing image), `alt=""` for Decorative, else the place's alt text; a withheld key is its stand-in
whatever the words. A content place's words come from **`images.words_for(place_key, image_key)`**
(`section:<id>`, `robot:<id>`, `sponsor:<id>`, and the key of the image about to be drawn there):
`live_images` reads `media_db::find_place`, `draft_images` answers the draft's placement for that place
(`section:<id>`, `section:new-<n>` for id -n, and `robot-hero` / `sponsor-logo` only for the drafted
item it was built with, so another sponsor showing the same logo keeps its own words) over its base,
and `withholding_images` forwards. **Words are only for the image they were written for**: a place
whose stored `image_key`, or a placement whose key, differs from `image_key` has none (nullopt, drawn
as nothing, no log line), so a History revert, a re-point or a draft that changes the image with no
placement never draws the old image's words. An album
photo, a coach and an alumnus pass their entry's own `words`, and `draft_images::load_album` draws the
draft's album state merged with the live album, each photo with its state's words. `words_for` is pure virtual, so a new decorator cannot
forget to forward it.

**`src/admin/draft_publish.hpp` — publishing a draft.** `publish_page_draft`, `publish_robot_draft`,
`publish_sponsor_draft` and `publish_event_draft` (and an `unpublish_*` each) are the only paths from a
draft to the live site, and each is a kind's `publish_kind_ops` handed to the one sequence below: re-check
the sign-in and `publish_refusal`, refuse a draft with an image place no placement describes, the place's
live words for its image counting as one (`places_refusal` over `with_live_words`, Submit for review's own
check as the editor seeds it, so an old draft or working copy with an undescribed place is refused with "Nothing
was published: Section 1's image <key> has no description. Describe this image, or tick Decorative."; an
album add likewise, naming the photo and album, with "… photo …"; undoing an album removal asks for no
words), list the draft's tray photos
in the image list (media, no words of their own), record History (a publish it cannot record does not
happen, and the media step is undone), apply the snapshot (content, one immediate transaction; a failure
undoes the media step and leaves the History entry), the kind's `after_content` (a robot's album move),
**write the draft's places' words** (`write_place_words`, one image-list save: a page's image sections
under the ids the content write gave them, so `section:new-<n>` becomes `section:<id>`, and a section
the publish deleted or left without an image losing its place; a robot's or sponsor's own
`robot:<id>` / `sponsor:<id>`, never another item's showing the same image), apply album states (`apply_album_states`, each photo with the caption and words its state holds), then delete the draft at the version published.
**One place, one set of words: nothing rewrites an image's words, or another place's.** An image key is
listed before any content naming it is live. A place-step failure is `places_failed` (content and
History kept, the draft rewritten to hold its placements under the live ids). With no draft, an item
Not on site is published as it stands (`from_live`, how an Unpublish is undone; it writes no words).
Each kind's `describe_*` (the confirmation's summary and lists) takes an optional `pending` payload: the
person's working copy, which the confirm submits before it publishes, described as the draft it will make.

**`src/admin/draft_publish_steps.hpp` — the one publish sequence.** `run_publish(ctx, kind, id,
expected_version, hooks, ops)` and `run_unpublish(ctx, kind, id, ops)`; a kind supplies only what is
its own through `publish_kind_ops` (`read`, `field_refusal`, `used_keys`, `history`, `write_content`,
`live_json`, optional `image_places`, `places` and `after_content`, and `publish_words`) and
`unpublish_kind_ops`. The media step (`plan_media`, `media_step`), the place step (`place_write`,
`write_place_words`: only the places given, an empty `image_key` removing one) and the
album step (`apply_album_states`) live here and depend on no kind. `after_content` runs once the content is live and **before** the album step,
and never throws past: a failure is a sentence in the message. A new kind is a new set of ops, never
a second copy of the sequence.

**`src/admin/draft_editor_frame.hpp` — every drafted editor's chrome, and its working copy.** The draft
banner (with "Preview the draft", `/preview/draft`), the working copy's note (`add_unsaved_note`,
`#unsaved-note`), the Live / Not on site pill, the bottom bar (the save status `#editor-bar-status` and
Try again `#working-retry`, Discard my changes… `#discard-mine` while a copy is stored, Discard draft…,
Preview, Submit for review `#save-draft`, Publish… or "Publish draft…"), the "This <kind>" block
(Unpublish…, Delete <kind>…) and the confirmation host (a `ui::modal_dialog` with JavaScript, the
inline `#editor-confirm` box without, Keep editing `autofocus`ed, the same ids either way). Its form is an `admin::working_form`
(the store `JSignal`), handed with `working_hooks` (owner, kind, id, `may_store`, `payload`, `rebuilt`,
`report`, `alert`, `withdraw`). Every store goes through `store_now()`, which re-checks first and handles each
`store_outcome` (`other_tab` stops the frame; `photo_removed` takes the key out of the typing, stores
again and rebuilds; `failed` is said through `alert` for a background store, `report` for a press, and withdrawn by the next
store that lands);
`loaded(base, copy)` after every build takes the base payload and the item's revision, and
`stale_sentence()`, `discard_refusal()` and `end_copy()` are Submit's, Discard my changes' and the
end's. A kind differs only in its `frame_words`: `kind_noun` is spelled into the delete ids
(`delete-<kind>`, `delete-<kind>-confirm`) and the sentences, while `publish_id` and `this_id` are
fields the caller fills (`publish-<kind>`, `this-<kind>` by convention). The page editor and
`draft_item_editor` use it; every press stores first; every rebuild after a press goes through the
editor's `rebuilt()`, so `mark_clean` (which resets `working_copy.js` for the new form) follows
`add_bar` in the same rebuild; the base a copy is measured against is the form built over what is saved
(built twice when a copy is loaded).

**`src/admin/draft_item.hpp` and `draft_item_editor.hpp` — one editor for robots, sponsors and events.**
`item_traits<Entry>` says what each kind is to the drafts code (kind, noun, list screen, whether it
shows an image, find / update / erase / parse, its name, `describe_change`, its image key);
`draft_item_editor<Entry>` is the editor's whole lifecycle over them (the working copy, Submit for
review version-checked, Discard my changes, Discard draft, Publish…, Unpublish…, Delete, and an event's
raw fields), and a kind supplies only its fields
(`reset_fields`, `build_fields`, `form_state`, `form_placements`, `valid`, and `payload_for` when its
draft carries more, a robot's album states). Its ids are spelled from the noun
(`<noun>-editor-form`, `<noun>-editor-live`, …). **A fourth kind is one more specialisation**, never a
copy of an editor. **`placed_image_field`** (`placed_image_field.hpp`) is an item's single image, placed:
Choose image… (the picker with the tray), and the place's fields under it for every image the viewer
may see, so any image can be described without JavaScript; a drafter may save only a key they may see
(or the one already kept), and every image needs a description or Decorative. **`admin::place_fields`**
(`add_place_fields`, same header) is those fields, in this order: "Decorative only" (a `ui::form_checkbox`
with a `<label for>` beside it, never a `WCheckBox` given text, which would put the id and
`aria-describedby` on a wrapping `<label>`; its row marked `data-part-clears` / `data-part-requires` for
`part_toggle.js`) with the hint "Screen readers skip this image here." (`<prefix>-decorative-hint`), then
"Alt text" with the hint "Describe what this image shows here." (hidden by `_admin.scss` while the box is
ticked), then "Credit", outside that group; ids `<prefix>-decorative`, `-decorative-hint`, `-alt`,
`-alt-hint`, `-credit` in `<prefix>-placement`; the page
editor's section images and the album's no-JavaScript add use it too, and the picker's placement step
uses its `add_decorative_box`. **An editor starts each image place from its own live words**
(`with_live_words`, `draft_checks.hpp`, over `image_source::words_for`, so only words written for the
image the place shows), never another place's; with no draft those are also in the base a store
compares with, so an untouched form is no change.

**`src/admin/album_draft_editor.hpp` — an album edited inside a working copy.** The album as the person's copy
(else the draft, else live) has it, from a fresh read of the image list: a grid of tiles (one
`ui::scripted_slot`, always rebuilt inside a new container: Wt cannot create a `button` in an Ajax update), each
with its number, caption (else key), "Added, not on the site yet" or "This image was deleted" as its
`aria-describedby`, a drafter's withheld key a blank "Photo not shown to you"; the drag (`album_drag.js`, the
grid's `data-album-editor` and `data-drag="on"|"off"`); the photo popup (`#album-photo-dialog`, built by the
host screen, refilled per photo: picture, key, the position sentence and strip, the four moves keeping the
focus, Caption and `place_fields`, Remove asked through the host's `confirm_popup`, Done); the photo page
without JavaScript (`fields_only()` on the robot editor); the removed line with Undo; and "Add image to this
album". Every change is a store of the working copy and announces itself. A page's gallery section and a
robot's gallery are its two callers. **Its host's `write` is a store like any other and runs no Submit
checks**: Submit and Publish ask them (`album_states_refusal`), so an album change cannot get round them.

**`src/diff/word_diff.hpp` and `src/diff/md_runs.hpp` — what changed in a field's words.** `diff::word_diff(before,
after)` is runs of `same` / `removed` / `added` over `tokens` (words and the spaces between), the common head and tail
trimmed first and the comparison capped at 4,000,000 cells, past which the rest is one removed run and one added run
(a coarse answer, never a slow page). A shared stretch between two changes is folded into them (removals before
additions, repeated until stable, never at either end) when it is only whitespace or ASCII punctuation, or when twice
its length in code points is at most the longer side of the change on each side of it, so a sentence rewritten around a
few common words is one removal and one addition while a one- or two-word edit stays precise (`raw_word_diff` is the diff before folding, where a shared word
counts 2 and a space 1; `md_diff` takes its format notes from it and shows `word_diff`'s folded runs, so a fold never
hides a link's new target or a word made bold); `whitespace_only` is "Spacing changed". `diff::md_diff` reads both sides through
cmark and compares the words a reader sees, each with its styles, so a word made bold is `made bold` and a link's
target change is `link changed from X to Y`, a list whose items hold only another list is named by the words inside it
(`the list around “b” made a numbered list`), with a catch-all "formatting changed" when the sources differ and no word
did, and always when a thematic break, an HTML block, a list's start or spacing, or an image with no alt text differs
(an image with no alt text whose address changed says `image changed from X to Y`). Pure, no Wt. A second diff is the copy that disagrees with the changes view.

**`src/admin/draft_changes.hpp` and `src/admin/live_payload.hpp` — the change model.** `admin::compare(kind, live,
draft, listed)` is every difference between two payloads: `section_changes` (added, removed, moved, its fields),
`field_change`s with their runs and format notes, `photo_change`s (Added, Removed, Replaced, Words changed, each with
`before_words` / `after_words`) and `album_changes` (cards in album order, `moves`, `unchanged`, and `left_out`: keys
the draft adds that the image list lacks, which Publish would leave out). Ids follow the header's table and never hold
an image key (`album_photo_id` hashes it). `live_payload(ctx, kind, id, &draft)` is live in the editors' own payload
form, loading every album the draft names; pass the draft, and a `listed` that counts the draft's tray photos, or the
view disagrees with Publish. The changes view (`draft_changes_view.cpp`, `changes_for_view`) and the comment quotes
read the same model.

**`src/admin/review_flow.hpp` and `src/admin/review_comment.hpp` — a draft's review on the task board.** `submission_for`
is the record Submit hands to `draft_db::save` (one transaction with the draft); `after_submit` makes or moves the
review task (none for a coach's own submit), `send_back` marks the draft sent back first, then moves the task and posts
the note as the coach, and `close` archives the task with `Published`, `Draft discarded` or `Deleted`; each looks for the
draft again after its task write and closes the task when it has gone, so a review never outlives its draft. Only
`send_back` re-checks the sign-in; the callers re-check before the others. `review_comment` is "Comment on this
change": `comment_targets` (the ids the view hooks, each with its quote), `comment_path` and `review_comment_prefill`,
a quote that names a photo only by position and writes every `@` followed by U+2060, so a quoted name mentions nobody. `admin::site_link` makes the comment's and the review description's links absolute (relative with no site address).

**`src/admin/album_state.hpp` — an album as a draft holds it.** `album_state` (`album`, `base`, `photos`, each
`album_photo` a key, caption and words), its JSON (`{"albums": …}`) and the old array form
(`read_album_json`, `states_from_legacy`), `merge_album_state` (Publish's `apply_album_states` and the
preview), `move_photo`, `position_sentence` ("Position 4 of 8 — after “…”, before “…”") and
`prune_album_states`. A second reading of an album's draft is the copy that disagrees with Publish.

**`resources/js/drag_gesture.js` — every drag in a list but the board's.** `window.ntrDragGesture` is the one
gesture (a mouse or pen lift after 6 px, a touch long press after 450 ms, the copy, auto-scroll, the drop bar from
`slotAt` / `barBetween`, Escape, blur and `pointercancel` cancelling, the click that ends a lift swallowed, a lift
cancelled with its pointer down waiting for that pointer's release); `album_drag.js`, `people_drag.js`,
`section_drag.js`, `documents_drag.js`, `pages_drag.js`, `sponsors_drag.js` and `document_headings_drag.js` are
configurations of it (what lifts, the list, the geometry, the report), required after it by `site_shell` (`pages_drag.js`,
`sponsors_drag.js` and then `document_headings_drag.js` after `documents_drag.js`, whose drop geometry they reuse). Three options a configuration may take: **`lists`** (a drop may land in any of several lists and
reports `{list, index}`; an empty list shows a drop zone while a drag is under way) and **`keyboard: true`** (Space or
Enter on the handle lifts, Up / Down move the bar, across lists too, Enter drops, Escape cancels, each step announced
politely), and **`inDialog: true`** (a list that may stand in a modal popup: the copy, the bar and `#drag-status` are
drawn inside the innermost open `<dialog>`, and the popup closing mid-drag cancels it; the checklist's). Another list that drags is another configuration, never a copy (`tests/js/test_drag_gesture.mjs`).
The board's `board_drag.js` is its own (columns, the phone's drop bar).

**`src/admin/editor_anchors.hpp` — the id a Used in link lands on.** `section_anchor(id)` (`section-<id>`,
`section-new-<n>`), `robot_hero_anchor`, `robot_gallery_anchor`, `sponsor_logo_anchor` and
`person_card_anchor(staff, index)` (an index, never a name). Each editor draws its element under this spelling and
`use_anchor` links to it, so the two cannot drift.

**`src/admin/picture_url.hpp` — an image's address for a tile or card.** `picture_url(asset, small)`: the public
path, the 800 px copy when the scan found one, empty for an unfinished upload. The library's tiles and the people
cards use it.

**`src/admin/photo_choices.hpp` — what a person's Save offers to delete.** `choices_for_save(saved_key,
new_key, chain, uses, listed)` answers `previous` (the saved photo, listed, changed and used once) and `replaced`
(each upload in the chain, listed, unused, neither key, once, in order); pure, no Wt. The people editor's Save
question asks exactly these, and its confirm deletes no other.

**`src/admin/people_order.hpp` — the people's order and its sentences.** `staff_order`, `alumni_groups`,
`group_alumni`, `target_of`, `move_staff` (ordinals only), `move_alumnus` / `move_alumnus_to_year` (within or to
the end of a year), `alumni_insert_at` and the Position sentences; pure, no Wt. The people screen, its drop and the
public sections use it.

**`src/list_placement.hpp`, `src/admin/list_order.hpp` and `src/admin/list_move.hpp` — a list ordered live, outside
drafts.** The neutral header (namespace `list_order`, no Wt, which `src/documents/` includes) holds `list_stamp` /
`parse_list_stamp`, `stale_list_sentence` and `place_in_list` (where a moved item goes among the current items, given the list as drawn; nullopt
when the neighbours drawn either side of the drop are gone or swapped), the stale and not-saved sentences, and History's
reorder summaries, **one array, `admin::reorder_summaries`** ("Reordered the pages", "Reordered the sponsors"):
`is_reorder_summary` and `latest_revision_id`'s filter both read it, such a row offers no Revert, and it is the only row
`revision_db::withdraw_reorder` removes, so a new list's summary is added there alone. `run_list_move` is the one
sequence: plan, record History, plan again and write under the lock, withdraw the row when the order is not written.
Pure but `run_list_move`. `page_order.hpp` (`page_list_stamp`, `parse_page_stamp`, `place_page`, the live-page sentence)
and `sponsor_order.hpp` (`sponsor_tables` and the Sponsors list's words) are each list's own forwards and words; the
Pages and Sponsors lists, their drops and their Move buttons use them. A third such list is another configuration, never
a copy.

**`src/admin/draft_subject.hpp` — what a draft is a draft of.** `admin::subject_of(draft, content)`
names any kind's draft: its title (the name the draft holds, else the live row's, else "Untitled
<kind>"), `draft_label` ("Draft of the FRC page", "Draft of the robot Tim", "Draft of the sponsor
Acme", "Draft of the event Kickoff"), its editor's path and whether the live row is on the site; null
when the row is gone. The image worklists (`collect_draft_references`), Needs input, the drafts list
and the Photos tab's "Used in a draft" all ask it, and a list that names a draft asks it too.

**`admin::image_keys_of` (`src/admin/draft_db.hpp`) — the image keys a draft uses.** A page draft's
image sections (`content::section_asset_key_is_image`: never a gallery's album name), a robot draft's
hero and a sponsor draft's logo (as the snapshot names them, placed or typed), every placement's key,
and every photo in an album state's `photos`; a photo only in its `base` is not a use. Its `unsaved_copy` overload is the
same rule over a person's working copy. The worklists (`collect_draft_references`, which adds one
reference per item and key for every copy, marked `unsaved_copy` and labelled without its owner), the
Photos tab's "Used in a draft" and the tray's key uniqueness reads `draft_db::keys_in_use`, which is `keys_named_by` (the same, plus every key an album state's base holds), over
every draft and every copy. `tray_keys_in_use` is a different question (tray placements only, drafts
and copies both) and stays separate. Name a draft by `admin::subject_of` (`draft_subject.hpp`, above): the
title the draft holds, so a renamed or new item is called what its editor shows.

**`src/admin/draft_checks.hpp` — Submit for review's checks, with no form.** `page_draft_refusal(ctx, state,
placements, base)` and `item_draft_refusal<Entry>(…)` (a robot, a sponsor or an event) say what a draft
of that kind may hold: the slug, title or name and the kind's own fields, then every image key (a
drafter only a key they may see, or one already kept) and **every image place's description**
(`places_refusal(placements, places)` over `page_image_places` / `item_image_places`: a placement for
the image the place shows whose words are `described()`, else "Describe this image, or tick
Decorative.", standing alone, marked on the place's Alt text; a kept image a drafter may not see is not
theirs to describe, and Publish asks it again; **a place whose key names nothing**, neither an image-list
entry nor a tray photo, has nothing to describe and is not asked: every caller hands `places_refusal` the
places through `places_with_images(ctx, places)`).
Each answers a `draft_refusal`: `sentence` without a lead, `stands_alone` for the one that is its own
sentence, and `marks` naming the fields at fault; `led("The draft was not saved")` punctuates it as the
editors always have. Each editor builds the base (`page_draft_base`, `item_draft_base<Entry>`) from what
it loaded, and `complete_item_draft` is what a passed write stores (a sponsor's bare domain completed to
https://). `stale_copy_refusal(drafts, copy, kind_noun)` is the working copy's one "changed since"
check (its `base_item_revision` against the item's revision now), and `stale_copy_sentence` its words.
**The page editor and the three item editors ask these at Submit, at Publish…'s press and again at its
confirm (where the copy is submitted, then published), and at the Submit Unpublish… runs after its
question**, and only mark their own fields around the answer, so every kind refuses the same
things in the same words; a second copy of a check is the one that drifts.

**`src/media/request_limit.hpp` — the server's request limit, and the sentence about it.**
`media::server_refused_sentence(nothing_was)` is "That file is larger than the server accepts (N MB).
Nothing was <uploaded|attached>.", built from the running server's `max-request-size`, which
`media::set_max_request_bytes` records as each session starts (`media::max_request_bytes()` reads
it; tests set it through `test_support::request_limit_guard`). The size is whole MB rounded down, or
KB from 1 KB, and bytes below that ("1 byte", "512 bytes") (`request_limit_text`). Header-only, no Wt. The four `fileTooLarge`
handlers (`/admin/media`'s upload form, the picker's Add tab, the Photos tab, and a task attachment)
use it, and so does `tasks::attachment_ceiling_mb`. **A fifth upload's refusal uses it**, never a
size written into a sentence. `media::stated_upload_limit_bytes()` (`image_shrink.hpp`) is the size every
image upload's help text states: the smaller of the shrinker's 40 MB and `max-request-size` less
`media::request_margin_bytes` (2 MB).

**`src/media/file_types.hpp` — the one list of file types.** `media::file_kinds` (pdf, docx, xlsx, pptx,
csv, txt, step, stl, f3d) and `image_file_kinds` (jpeg, png, webp, svg), with `is_file_kind`,
`is_served_kind`, `file_kind_for_name` (the last extension of a client's name, any case, only for a
non-image kind: an image is judged by its bytes, never its name), `mime_for_kind` (the three Office
kinds their real types; CAD and anything unknown `application/octet-stream`) and `type_label` ("Word",
"Excel", "PowerPoint"…), `kind_list(kinds, last)` (the labels in order, "JPEG, PNG, WebP or SVG": every
sentence saying what is accepted, the documents form's hint and refusal and the task attachments' among
them, is built from it) and `is_image_extension` (an image kind's extension or "jpg", any case: a name
claiming an image the bytes are not). Header-only, no Wt. Task attachments (`accept_attachment`,
`attachment_resource`) and team documents read it; growing the list is one deliberate edit here, never a
second table or a sentence written out by hand.

**`src/media/download_headers.hpp` — what a member's file is served with, and its download name.**
`media::private_file_headers()` is the media CSP, `nosniff` and `Cache-Control: no-store, private`, set
on every response of `/attachment/`, `/unlisted/` and `/document/`, refusals included.
`media::disposition_fallback_name` is the quoted `filename="…"` from a name someone else chose (`"` and
`\` to `_`, every control character, CR and LF included, dropped, each non-ASCII character `_`, cut to
200 bytes; empty is the caller's to default), and `media::rfc5987_encode` the `filename*=UTF-8''…` value
that keeps the real name. Header-only, no Wt. **A resource serving a member's file, or offering a
download name, uses these**, never its own header list or sanitizer.

**`src/db/lock_fault.hpp` — `db::is_lock_fault`, whether a write failed for want of the lock.** A
`Wt::Dbo::Exception` carries no SQLite code, so this reads the words SQLITE_BUSY and SQLITE_LOCKED put in
its message ("database is locked", "database table is locked"), which is how a screen tells "try again in
a moment" from any other fault. Header-only. `document_db`'s `write_under_lock` and the tray's delete
(`media::delete_tray_photo`) ask it; **a third write that must say "busy" asks it too**, never a third
substring match.

**`src/widgets/sign_in_methods.hpp` — a change to how someone signs in.** `ui::offer_for` is what the card
offers in the account's current state (Change password while `password_set`, never `has_password`), and
`ui::prove` / `ui::judge` are the proof: a `proved_mark` made at the press that typed the password (the
field emptied in that press), judged `good`, `other_sign_in` or `expired` at the confirm or Google's
answer, and the `user_db::*_proved` write compares it again inside its transaction. A new sign-in method
change goes through these, never a password held between presses.

**`set_cookie_header` (`src/auth/session_cookie.hpp`) — every cookie a resource writes by hand.** It
answers nullopt for a name that is not an RFC 6265 token or a value or path outside the cookie-octets, and
the resources add a cookie only through `add_cookie`, which skips a refused one. A header built from
request data any other way is the copy that lets CR LF through.

**`src/widgets/upload_send.hpp` and `resources/js/upload_shrink.js` — what happens while an image is
sent.** `ui::shrink_before_upload(group, submit)` binds the script to a file control's stable group: a
JPEG, PNG or WebP over 1 MB whose header (read before any decode, `readSize`) declares at most 100
megapixels is drawn at 2400 px on its long side in the browser and re-encoded in its own type (kept only
when smaller and the same type), one file at a time, and a press of `submit` waits for it; SVG, HEIC, small
files, an unreadable header and anything the browser cannot decode are sent as is. **The server's checks
and shrink are unchanged: it is the boundary** (`prepare_upload` still runs `strip_metadata` as the raster
gate, discarding its bytes, then shrinks the original). `ui::upload_progress` is the bar (from
`WFileUpload::dataReceived()`, `aria-hidden`) and a polite status, no `role`, that says "Sending…" at the
press and "Sent." at `uploaded()` (empty at `fileTooLarge`), never each percent. `/admin/media`, the
picker's Add tab, the Photos tab and a task attachment use both; a team document never (stored byte for
byte). `site_shell` loads the script with every page (never inside an Ajax response). Pure logic is
`window.ntrUploadShrink` (`tests/js/test_upload_shrink.mjs`, ctest `js_upload_shrink`). `shrink_before_upload(group, submit,
progress)` writes the server's limits on the group as `data-shrink-*`, so the script holds no copy of
them; a held press says "Preparing…" and sends the files as they are after 60 s. A fifth image
upload uses these.

**`src/widgets/gallery.hpp` and `src/content/gallery_display.hpp` — every gallery.** `ui::gallery_photos`
and `ui::add_gallery` draw a page's gallery section and a robot's gallery alike, through
`draw_asset_image` (the only place an image is drawn, keeping `make_asset_image`'s withheld, undescribed
and logging rules, plus the `srcset` of `small_copy.hpp`). `content::gallery_display` is the section's
Display, "automatic" (also any missing or unknown value), "grid" or "strip". A gallery whose heading is cleared names its strip by the page title and a hidden "Photos" / "Photos N"
(`section_numbering`, kept by `content_page`; `add_section_heading` returns the heading it drew), and
`gallery_strip.js` drops a track's role, name and tab stop while it has nothing to scroll. A second gallery layout is the
copy that drifts.

**`resources/scss/_variables.scss` — colour roles, `v.role(name)`.** Every colour a
component paints is a role (`v.role(text)`, `v.role(surface)`, `v.role(plaque)`), which is a
`var(--color-*)` custom property, never a palette colour: `$roles-light` and `$roles-dark`
hold the same keys (a key in one and not the other is a Sass `@error`), emitted light on
`:root`, dark under `prefers-color-scheme: dark` unless `data-theme="light"`, and dark again
under `data-theme="dark"`. **No hex, `rgb()` or named colour outside `_variables.scss` and
`_contrast.scss`** — `ctest`'s `scss_no_raw_colour` fails the build on one. A text, ring or
border colour drawn on a fill is a **contrast pair** in `$contrast-pairs`, declared once per
palette (a light name needs its `dark-` twin), and `contrast_css` re-measures every pair from
the compiled CSS (and refuses a colour with a fractional channel: `ensure-contrast` rounds each step, because a browser
rounds and a 4.5:1 that is really 4.48:1 fails axe): 4.5:1, or 3:1 when the name has the word `large`, `ui` or `focus`. A role
painted on several fills takes its value through `shared-fg(...)`, which stops the build if
any one pair needed a different colour. A new colour on a new fill is therefore four edits —
the role in both maps; the `$pair-*` plus its `$contrast-pairs` entry in both palettes; the
name in `LIGHT_PAIRS` in `tests/js/test_contrast.mjs`; and the component — and skipping the
pair ships a combination nobody measured in one of the two themes. The QR code is the exception:
`svg.cpp` paints literal black on white and no role may reach it.

## Testing

`ctest --test-dir build` covers unit tests plus the compiled-CSS contrast gate. `cd e2e && npm test`
runs Playwright, including axe-core with zero exclusions (a `posted` state's snapshot leaves out
only Wt's keep-alive `<meta http-equiv="refresh">`, a known issue, below).

**The axe gate is two sweeps, and the second one is the one you have to maintain.**
`e2e/specs/a11y.spec.ts` scans every published route. `e2e/specs/a11y-states.spec.ts` scans a
registry of named page *states*, because the route sweep alone missed five controls in a row —
each rendering on a route it *did* visit, in a state it never put the page into (a form gated on
mail being configured, a QR that exists only after a mint, a confirm box nobody clicked). **If
you add a control that only appears after a click, a toggle, a mint, an upload, or a
configuration flag, add an entry to that file's `states` array** — a name, the session it needs,
a `reach()`, and a `present[]` of selectors that must be VISIBLE before the scan counts. That is
the whole procedure; it is not covered by the route its page lives on already being swept, which
is exactly the reasoning that failed five times. Axe reports nothing at all about an element
that is not on the page, so a green scan of a state you did not reach is indistinguishable from
a green scan of one you did. A state only a browser without scripts reaches is `scripted: false` (scanned as a
script-free snapshot); one reached by a plain form post is also `posted: true`, which takes Wt's
`content="200"` keep-alive refresh, and nothing else, out of that snapshot (`docs/known-issues.md`).

**Every axe scan runs in both palettes.** The two sweeps run once per colour scheme; a screen
scanned only inside its own spec (the admin surface, the task board's screens, the claim pages)
goes through `scanBothSchemes(page, what)` in `e2e/axe-scan.ts`, which scans light, switches the
device to dark, checks the page really went dark, and scans again. A new scan is that call,
never a bare `new AxeBuilder(...).analyze()`, which is light-only and lets a dark regression
pass.

**Five Playwright projects in `npm test`, and two opt-in, against one server with eight workers**
(about 20 minutes; the server is not the limit, the longest worker's queue is). They run in three
phases. `setup` comes first, alone: the groups tagged `@setup` (`a11y-states.spec.ts`'s and
`admin.spec.ts`'s fixture accounts, which other workers of the same file need at once); a failed
setup test reports everything after it as not run. Then `long`, `webkit-iphone` and `main` run side
by side: `long` is the files named in `LONG_SPECS` (`playwright.config.ts`), queued first (a file
whose tests take over about three minutes belongs there; one missing from it is still correct, only
slower), and `main` every other spec in `e2e/specs/`. Last, `serial-after-all` (`e2e/serial-after-all/`)
depends on `long` and `main` (not `webkit-iphone`), so it runs once they have finished, and is skipped
when one of their tests fails. A spec file's tests run in one worker in order unless the file says
otherwise: **the state sweep is split into lanes** (`a11y-states.spec.ts`, `Lane`), which run in
parallel, and **a new state takes the lane of the states that touch what it touches** (the same
working copy, tray photo, image, account or page), because a lane promises that nothing in another
lane changes what its states read; two parts of `admin.spec.ts`'s editing cycle (pages, tabs and the
inbox; albums and the library) run in workers of their own. **Running one file**: name it with no
`--project` (`npx playwright test specs/members.spec.ts`; `--project=main` does not find a `LONG_SPECS`
file), and add `--no-deps` for any file but `a11y-states.spec.ts` and `admin.spec.ts`, or the whole
`setup` project runs first (a dependency project ignores the file and `-g` filters); a
`serial-after-all` file cannot be run alone (README, "Running one file").
`serial-after-all` holds states global to the shared server: today the empty-inbox axe
scan, whose setup deletes only messages from the suite's `@example.invalid` senders and fails on
any other, and the empty `/documents` scan for a parent (`empty-documents.spec.ts`), whose setup removes
only documents under the suite's "E2E …" headings and fails on any other. Specs that need a document
already in place seed it straight into the server's database and `media/documents/`
(`e2e/document-fixtures.ts`) and remove it when done; `documents-admin.spec.ts` uploads, edits and
deletes through the Documents tab itself. The admin overview with no tiles ("Nothing needs attention right now.") cannot be
reached on the shared server at all, so
`e2e/specs/glance-empty.spec.ts` starts a second server of its own, on port 9121.
`webkit-iphone` runs the four drag specs (`board`, `album`, `people`, `section`) again in WebKit (Safari's
engine), with their own accounts, touch synthesised in the page (`finger`), and WebKit launched without a
snap VS Code's GTK/GIO paths (`webkitEnv`); see `docs/known-issues.md`, Board drag and drop. It needs
`npx playwright install webkit`.
Two more, `webkit-dialogs` and `firefox-dialogs`, exist only under `NORTHTOWN_E2E_ENGINES=webkit` or
`=firefox`, which defines that engine's project alone (never `main` or the others; any other value
is an error), and are run by hand before a release, one per invocation: the popup Escape and
Revert-focus tests in WebKit and Firefox (`docs/known-issues.md`, "Popups in WebKit and Firefox",
has the command).

**A document highlight reaches every account of a ticked role**, on the one server every worker shares, and other
specs assert students', coaches' and admins' bells exactly. So a highlight dated now (made through the Documents tab,
or seeded with `seedDocument({ highlight })`, `e2e/document-fixtures.ts`) ticks only Parents or Mentors, and only in a
spec whose readers are its own accounts: `document-highlights.spec.ts`, which asserts its parents' bells exactly once
they have opened `/documents`. Any other highlight either ticks no role (the coach's side alone:
`documents-admin.spec.ts`, the admin a11y states) or is dated long ago (`a11y-states.spec.ts`'s `LONG_AGO`), which
reaches only a reader who has never opened `/documents`. `seedDocument` refuses a highlight dated now that ticks any
other role. A student's highlights are therefore unit-tested only (`test_document_highlight.cpp`).

The suite runs **mail-configured** (`playwright.config.ts`'s `webServer.env` sets
`NORTHTOWN_SMTP_HOST`), which is what makes the mail-gated controls exist for it at all. It also
sets `NORTHTOWN_SIGNIN_MAX_PER_HOUR` (2000), because one run signs in from 127.0.0.1 more than the
default per-address cap of 100 an hour; that is e2e-only and never set in production (README).

Widgets *can* be unit-tested despite needing an application context — use
`Wt::Test::WTestEnvironment`, as `tests/test_staff_section.cpp` does. Several rounds of this
project shipped tests that passed against broken code; when adding one, delete the code it
covers and confirm the test fails before trusting it.

**`data-scripted` is set by `nav.js` as a page loads, before Wt's upgrade**: before pressing a scripted control, wait for
the control itself (a `scripted_slot`'s button), not that attribute.

**Every signed-in page ticks** (dynamic updates), the board and Accounts every 5 s: a test that needs a page to stay
stale against another browser's write calls `holdLiveTicks(page)` (`e2e/wt-helpers.ts`), or makes the other write while
this page holds a drag (no tick is sent during one); a test of the catch-up calls `hurryLiveTicks(page, ms)` for its own
page only. Cross-context writes go through the server, never into the database: the board and accounts revisions are in
memory.

**Two e2e races that look like flakes.** Wt's `setFocus` runs on a 10 ms timer after the response,
so after an action whose response focuses something (a popup's first field) wait for that focus
with `toBeFocused()` before focusing or typing anywhere else (`openNewTaskPopup` does), or the
timer takes the focus back mid-typing. And the task board is shared by every spec running in
parallel: a test that measures the board's layout or scroll works on a view only its own account
changes (`/tasks/mine` with its own coach), never the whole board. In app code, a focus return made
from a `<dialog>`'s `close` event (which fires a task after the close) leaves the focus alone if it
has moved on since (`md_editor.js`'s link popup).

**A test's scratch file or directory is named by `test_support::unique_temp_path(stem)`**
(`tests/temp_path.hpp`), never a fixed name under `temp_directory_path()`. ctest runs each
`TEST_CASE` as its own process, concurrently, so a fixed name is shared by every case that picks it
and one case's `remove_all` deletes the tree another is reading: two seed-loader cases sharing
`ntr-content-partial` failed 3 runs in 30 under `ctest -j16`, presenting as a regression in whatever
branch was being tested. The helper adds the pid and a serial, and removes what it handed out when
the process exits, **with every file named after it** (the path followed by `.` or `-`: a caller's `+ ".sqlite3"`,
SQLite's `-journal`), and removes the same set before handing a name out: a reused pid once met a stale database left
under its name, and an insert the test expected to succeed failed.

**`touch` a source file after restoring it, before rebuilding.** Restoring a mutated file
with an older mtime makes `make` skip the rebuild, so a clean `git status` can still be
running the mutated binary — which produces false "KILLED" and false "survived" readings
alike, breaking the rule above in both directions. Reproduced: a backdated source containing
literal garbage built with exit 0 and zero files compiled. `docs/known-issues.md` has the
detail under "Testing traps".

**The C++ is formatted by clang-format 21 with `.clang-format` (`ColumnLimit` 115), and `ctest`'s
`clang_format_check` fails on any file under `src/` or `tests/` that is not** (`scripts/format.sh
--check`; skipped, not failed, without clang-format 21). On a branch, format only the lines you change
(`git clang-format`, or `scripts/format.sh FILE...` on a file the branch adds); never reformat code the
branch does not otherwise touch. A tree-wide reformat (a new clang-format major, a changed option) is a
commit of its own with nothing else in it, listed in `.git-blame-ignore-revs`. The pre-commit hook is
turned on with `git config core.hooksPath .githooks`.
