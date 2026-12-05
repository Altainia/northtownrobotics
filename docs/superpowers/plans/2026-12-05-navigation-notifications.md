# Navigation and Notifications Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build group 3 of the partner's list:
- the admin bar's Content row;
- a mail icon for contact messages, shown only when contact is in use;
- tinted new messages in the inbox, with an explanation when contact is not set up;
- notifications at `/notifications`.

**Architecture:**
- The bell's panel machinery is extracted into one shared widget, `ui::header_panel`. The bell and the new mail icon are both built on it.
- The admin tab table (`admin_screens`) gains a group per screen, and `admin_shell` draws two rows from it.
- The notifications page keeps its code and moves address. The old address redirects inside the app's routing.

**Tech Stack:** C++23, Wt 4.15, Catch2 under ctest, SCSS with the contrast gate, and Playwright with axe.

**Spec:** `docs/superpowers/specs/2026-12-05-navigation-notifications-design.md`

## Global Constraints

- Build with `cmake --build build -j8`, never a bare `-j`. JS and SCSS changes also need the `copy_resources` target.
- Run e2e one spec at a time (`cd e2e && npx playwright test <spec>`, port 9120). Never `pgrep -f` or `pkill -f` on a pattern that appears in your own command line. The controller runs the full suite at the end.
- Wt 4.15 cannot create `<dialog>`, `<details>` or `<del>` in an Ajax update. Never use a `Wt::JSlot`.
- Buttons and icons:
  - Buttons go through `ui::add_button` and the button families.
  - Icon-only controls go through `icons.hpp`. The mail icon is `ui::icon::mail`.
- Text and links:
  - Text goes through `ui_text`, in American spelling.
  - Own-site links go through `ui::page_link`.
  - A tab that changes only what is below it goes through `ui::in_session`.
- An outside press closes a panel through `ui::outside_press`. The mail panel's `window_key` is `ntMailOutside`.
- A press re-checks the actor with `ui::actor_check` first, and does nothing app-level after a "signed out" return.
- Every new color is a role in `$roles-light` and `$roles-dark`, with its contrast pairs in both palettes and in `LIGHT_PAIRS` (`tests/js/test_contrast.mjs`).
- Accessibility and layout coverage:
  - Every new visible state is an entry in `e2e/specs/a11y-states.spec.ts`, scanned in both palettes.
  - Every new signed-in route goes into `e2e/specs/no-sideways-scroll.spec.ts`.
- When a task changes a documented rule, the same commit updates CLAUDE.md and `docs/known-issues.md`.
- TDD: watch every behavior test fail before you implement.
- End every commit message with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **Contact flips on or off while a coach's page is open.** A contact page is published or unpublished, or the last message is deleted. The mail icon appears or disappears at the next header refresh, with no error and no stale panel left open (Task 2).
2. **Someone who may only upload photos, or only draft.** An uploader's top row is Content alone, since `may_open` gives them only `/admin/photos`. Their Content row shows only Photos, and Content leads to `/admin/photos`. A drafter's top row is Overview and Content. Their Content leads to Pages, and their row has no Media or People (Task 4).
3. **Old notification links without JavaScript.** `GET /tasks/notifications/before/<id>` answers a 301 to `/notifications/before/<id>`. An Ajax tab whose internal path becomes `/tasks/notifications` lands on `/notifications` (Task 5).
4. **A press on the mail icon after the sign-in ended in another tab.** It follows the sign-out path like the bell, with no panel opened and nothing after the return (Task 2).
5. **A new message that is already handled.** It is tinted with full-strength text, tagged New and Handled, and muted once opened (Task 3).
   Superseded 2026-12-05: a handled message is never New (see the spec).

---

### Task 1: One header-panel widget, the bell built on it

**Files:**
- Create: `src/widgets/header_panel.hpp`, `src/widgets/header_panel.cpp`
- Modify: `src/tasks/notification_badge.hpp`, `src/tasks/notification_badge.cpp`, the CMake source lists, and CLAUDE.md's shared-utilities section (a fortieth entry)
- Test: `tests/test_header_panel.cpp` (new), `tests/test_notification_badge.cpp` (unchanged and still passing)

**Interfaces:**
- Produces: `ui::header_panel`, a `Wt::WContainerWidget` holding:
  - an icon button with a count;
  - a panel opened under it;
  - closing on an outside press, Escape or the button, with focus back on the button;
  - the visually-hidden name and the tooltip;
  - an `actor_check` run at each press.
- It is configured by a struct of:
  - `id_prefix` (the bell keeps `notifications`, so its ids are unchanged);
  - the `ui::icon`;
  - `outside_key`;
  - `name_for(count) -> std::string`;
  - `fill(Wt::WContainerWidget* panel)`, which the host uses to draw its rows;
  - `count() -> std::size_t`.
- Methods: `refresh()` and `close()`.
- The builder may rename fields. Task 2 consumes whatever this task's report names.

- [ ] **Step 1:** Write `tests/test_header_panel.cpp` with `Wt::Test::WTestEnvironment`. Name the cases:
  - "a count of 0 shows no number and names the panel plainly";
  - "a count of 3 shows 3 and name_for(3)";
  - "a press opens the panel and fills it";
  - "close() empties it and returns focus to the button";
  - "a press whose actor_check answers signed-out opens nothing".
- [ ] **Step 2:** Run `ctest --test-dir build -R header_panel`. Expected: FAIL, because the file does not compile yet.
- [ ] **Step 3:** Implement `ui::header_panel` by moving the bell's generic parts into it, then rebuild `notification_badge` on it. The bell's ids, words and behavior stay identical, and so does its contact group at this stage.
- [ ] **Step 4:**
  - Run `ctest --test-dir build -j8`. Expected: all pass, `notification_badge` and `header_panel` among them.
  - Run `cd e2e && npx playwright test specs/notifications.spec.ts` (or whichever specs drive the bell; grep for `notifications-`). Expected: PASS.
- [ ] **Step 5:** Commit `refactor(widgets): one header-panel widget; the bell is built on it`.

### Task 2: The mail icon, and contact leaves the bell

**Files:**
- Create: `src/contact/mail_badge.hpp`, `src/contact/mail_badge.cpp`, `src/contact/contact_in_use.hpp`, `src/contact/contact_in_use.cpp`
- Modify:
  - `src/tasks/notification_badge.*`: remove the contact group.
  - `src/widgets/contact_notice.hpp`: delete it if nothing else uses it.
  - `src/northtown_app.cpp`: build and refresh the mail icon beside the bell.
  - `resources/scss/` for its placement.
  - CLAUDE.md, which mentions the bell's contact group.
- Test: `tests/test_mail_badge.cpp`, `tests/test_contact_in_use.cpp`, `tests/test_notification_badge.cpp` (contact cases rewritten), `e2e/specs/admin.spec.ts` or a new `e2e/specs/mail-icon.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Consumes: `ui::header_panel` (Task 1); `contact::contact_db::new_count_for(user_id)`, `newest_new_for(user_id, limit)` and `submission_count()`; `content::content_db::load_pages(true)` and `load_sections(page_id)`.
- Produces: `bool contact::contact_in_use(content::content_db&, contact::contact_db&)`. It is true when a live page has a `contact_form` section, or `submission_count() > 0`. Task 3 uses it.
- Produces: `contact::mail_badge`, with ids prefixed `mail` (`#mail-button`, `#mail-panel`, `#mail-view-inbox`, following the bell's pattern).

- [ ] **Step 1:** Write the unit tests:
  - `contact_in_use`:
    - "false with no live contact form and no messages";
    - "true with a live page holding contact_form";
    - "false when that page is Not on site";
    - "true with one handled message and no form".
  - `mail_badge`:
    - "named 'Contact messages' at 0";
    - "'Contact messages: 2 new' at 2";
    - "the panel lists the newest new messages, each linking to its message in the inbox, then 'View inbox'";
    - "with none new: 'No new messages.' then 'View inbox'".
  - `notification_badge`: "a new contact message adds nothing to the bell's count or panel".
- [ ] **Step 2:** Run `ctest --test-dir build -R "mail_badge|contact_in_use|notification_badge"`. Expected: FAIL.
- [ ] **Step 3:** Implement:
  - `contact_in_use`;
  - `mail_badge` on `header_panel`;
  - the bell without its contact group;
  - `northtown_app` builds the mail icon only for `administer_site`, and only when `contact_in_use`, re-asking on every header refresh. When the answer turns false, the icon goes away and any open panel closes.
- [ ] **Step 4:** Write e2e tests:
  - a coach sees the mail icon once a contact message exists;
  - the panel opens, lists it and closes on Escape;
  - "View inbox" reaches `/admin/inbox`;
  - a student never sees it;
  - the bell's count does not change when a message arrives;
  - **(Review Focus 4)** with the sign-in ended in another tab, pressing the icon goes to `/members`.

  Add these a11y states:
  - "the mail panel, open, with new messages";
  - "the mail panel, open, with none new".
- [ ] **Step 5:**
  - Write a unit test for Review Focus 1: "a refresh after contact_in_use turns false removes the icon and closes its panel".
  - Run the unit tests and the e2e specs you touched. Expected: PASS.
- [ ] **Step 6:** Commit `feat(contact): a mail icon beside the bell, shown when contact is in use`.

### Task 3: The inbox: new rows tinted, and "contact isn't set up"

Superseded 2026-12-05: a handled message is never New (see the spec).

**Files:**
- Modify:
  - `src/admin/inbox_view.cpp` (the rows around 129-160, and the empty state);
  - `resources/scss/_variables.scss`, `_contrast.scss` and the inbox stylesheet;
  - `tests/js/test_contrast.mjs` (`LIGHT_PAIRS`).
- Test: `tests/test_inbox_view.cpp`, `e2e/specs/admin.spec.ts` (inbox tests), `e2e/specs/a11y-states.spec.ts`, `e2e/serial-after-all/empty-inbox.spec.ts`

**Interfaces:**
- Consumes: `contact::contact_in_use` (Task 2).
- Produces: the color role `inbox-new` and its pairs. No new code interface.

- [ ] **Step 1:** Write unit tests:
  - "a row the viewer has not opened has class inbox-row-new, its subject in bold, and a 'New' tag in the Status cell, not in the Subject cell";
  - "a new handled row has inbox-row-new and not inbox-row-handled; once opened it has inbox-row-handled";
  - "with contact not in use the page shows the explanation, a link to Content › Pages, and no Handled/Unhandled toggle".

  The explanation's exact copy is:

  > Contact isn't set up yet. Visitors can't send messages because no page on the site has a contact form. Add a contact form section to a page and publish it, and messages will appear here.

  The link is the words "Add a contact form section to a page".
- [ ] **Step 2:** Run `ctest --test-dir build -R inbox_view`. Expected: FAIL.
- [ ] **Step 3:** Implement:
  - The rows and the explanation.
  - The `inbox-new` role and its pairs in both palettes: normal text on the tint, the New tag on the tint, and the Unhandled and Handled tags on the tint. No muted text is ever drawn on the tint.
- [ ] **Step 4:**
  - Update the empty-inbox serial spec. Its setup leaves no messages; decide whether a live contact form exists then. Whichever the shared server holds, assert the matching state.
  - Add the a11y state "the inbox with contact not set up" (on its own server if the shared one cannot reach it, as `glance-empty.spec.ts` does).
  - Add the a11y state "an inbox with a new, handled row".
- [ ] **Step 5:**
  - Run `ctest --test-dir build -j8`, including `contrast_css` and `scss_no_raw_colour`.
  - Run the touched e2e specs.
  - Expected: PASS.
- [ ] **Step 6:** Commit `feat(inbox): new messages tinted, and an inbox that says contact isn't set up`.

### Task 4: The admin bar: six tabs and a Content row

**Files:**
- Modify: `src/admin/admin_routes.hpp` (`screen_info` gains `group`), `src/admin/admin_shell.hpp/.cpp`, the admin stylesheet, CLAUDE.md (the tab bar sentence in the layout-overhaul paragraph)
- Test: `tests/test_admin_shell.cpp`, `e2e/specs/admin.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts`, `e2e/specs/a11y-states.spec.ts`

**Interfaces:**
- Produces:
  - `enum class admin::tab_group { top, content }`, with `screen_info::group` set for each screen. Pages, Robots, Sponsors, Events, Photos, Media and People are `content`; the rest are `top`.
  - `std::optional<std::string_view> admin::content_landing(admin_access)`: the first content screen in table order that this viewer may open, or none.
- The content row's order is Pages · Robots · Sponsors · Events · Photos · Media · People. Reorder `admin_screens` if needed, and fix its comment.

- [ ] **Step 1:** Write unit tests:
  - "the top row is Overview, Content, Accounts, Terminals, History, Inbox for an admin";
  - "on /admin/robots the Content tab is current and the second row shows Robots current";
  - "on /admin/robots/<id>/preview Content and Robots are current";
  - "on /admin/media/people People is current";
  - **(Review Focus 2):**
    - "an uploader's top row is Content alone, and Content links to /admin/photos";
    - "a drafter's Content links to /admin/pages and its row has no Media or People";
  - "on /admin/accounts there is no second row";
  - "the Inbox tab keeps its badge and its accessible name".
- [ ] **Step 2:** Run `ctest --test-dir build -R admin_shell`. Expected: FAIL.
- [ ] **Step 3:** Implement:
  - The two rows, each in its own `ui::add_scroll_region`, named "Site admin" and "Content". Each tab is a `ui::page_link` with `ui::in_session`.
  - Content's own tab links to `content_landing(access)`.
- [ ] **Step 4:**
  - Update the e2e helpers that press admin tabs by name. Grep for `tablist`, `admin-tabs` and the tab labels. A content tab is now reached in the second row, after Content.
  - Add a11y state "the admin bar inside Content".
  - Confirm that `no-sideways-scroll` passes at 390 and 1280 on a content screen and a top screen.
- [ ] **Step 5:**
  - Run the unit tests, then `admin.spec.ts`, `no-sideways-scroll.spec.ts`, `page-drafts.spec.ts` and `robot-drafts.spec.ts`.
  - Expected: PASS.
- [ ] **Step 6:** Commit `feat(admin): six tabs, with Content as its own row`.

### Task 5: Notifications at /notifications

**Files:**
- Modify:
  - `src/tasks/tasks_routes.hpp`: `notifications_root` becomes `"/notifications"`, `notifications_before_prefix` becomes `"/notifications/before/"`, and the screen list loses the notifications entry.
  - `src/tasks/tasks_shell.*`: the sub-nav drops Notifications and "(N unread)", and `set_unread` goes if nothing else uses it.
  - The notifications view: built without `tasks_shell`, with an `h1` "Notifications".
  - `src/northtown_app.cpp`: route `/notifications`, and redirect `/tasks/notifications` and `/tasks/notifications/before/<id>`.
  - `src/paths.hpp` / `.cpp`: add `notifications` to `claimed_prefixes`, making sixteen.
  - The bell's "View all notifications" link.
  - CLAUDE.md (the notifications paragraph, the claimed-prefix count and list) and `docs/known-issues.md`.
- Test: `tests/test_tasks_shell.cpp`, `tests/test_notifications_view.cpp`, `tests/test_paths.cpp` (or wherever `claimed_prefixes` is tested), `e2e/specs/` (grep for `tasks/notifications`), `e2e/specs/no-sideways-scroll.spec.ts`, `e2e/specs/a11y.spec.ts`

**Interfaces:**
- Consumes: `notification_badge` (Tasks 1 and 2).
- Produces: `tasks::notifications_root == "/notifications"`.

- [ ] **Step 1:** Write tests:
  - "claimed_prefixes holds notifications (16 entries)";
  - "a seed page slugged notifications fails at seed time";
  - "the tasks sub-nav is Board, Timeline, Archive, Settings with no unread count";
  - "the notifications page has h1 Notifications and no tasks sub-nav".

  Write e2e tests:
  - "GET /tasks/notifications with JavaScript off answers 301 to /notifications";
  - **(Review Focus 3):**
    - "/tasks/notifications/before/<id> answers 301 to /notifications/before/<id>";
    - "an Ajax tab sent to the internal path /tasks/notifications shows /notifications";
  - "the bell's View all notifications goes to /notifications";
  - "a parent signed in gets the ordinary 404 at /notifications".
- [ ] **Step 2:** Run them. Expected: FAIL.
- [ ] **Step 3:** Implement.
  - The redirect lives in the app's routing, never in a resource mounted under `/tasks/`. One mounted there would stop Wt's httpd handing a bare `/tasks` to the app, the `/attendance` trap.
  - A document request answers 301. An internal path in a running session is replaced with `setInternalPath`.
- [ ] **Step 4:**
  - Update every e2e spec and helper that opens `/tasks/notifications`, and every one that reads the sub-nav's "(N unread)". The bell's count is the one left.
  - Add `/notifications` to `no-sideways-scroll.spec.ts` and the a11y route sweep.
- [ ] **Step 5:**
  - Run `ctest --test-dir build -j8`.
  - Run the notifications specs, `tasks.spec.ts`, `a11y.spec.ts` and `no-sideways-scroll.spec.ts`.
  - Expected: PASS.
- [ ] **Step 6:** Commit `feat(notifications): their own page at /notifications`.
