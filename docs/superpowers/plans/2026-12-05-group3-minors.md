# Group 3 deferred minors — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Close the minors deferred from navigation and notifications (group 3, merged at 97dfd09).

**Architecture:** Small, independent fixes across the mail icon, the bell, the admin bar, `contact_in_use` and the inbox.

**Tech Stack:** C++23, Wt 4.15, Catch2 under ctest, SCSS, Playwright.

**Spec:** `docs/superpowers/specs/2026-12-05-navigation-notifications-design.md`

## Global Constraints

- **Build:** `cmake --build build -j8`. SCSS needs `copy_resources`.
- **Running tests:**
  - Run a test binary directly; `ctest -R` matches case names, not binaries.
  - Run e2e specs one at a time.
  - Never `pgrep -f` or `pkill -f` on a pattern your own command line contains.
- **Wt rules:** no `Wt::JSlot`. Wt 4.15 cannot create `<details>`, `<dialog>` or `<del>` in an Ajax update.
- **Test first:** a behavior fix needs a test you watched fail.
- **Docs:** when a documented rule changes, update CLAUDE.md and `docs/known-issues.md` in the same commit.

## Review Focus

- **Focus when the mail icon hides:** it must land on a visible control, never on `<body>`, and never move when the icon was not focused.
- **A page titled with a NEEDS-INPUT marker** must stop counting as contact in use. A real contact page must keep counting.

---

### Task 1: The minors

**Files:**
- `src/contact/mail_badge.*`, `src/contact/contact_in_use.*`, `src/content/content_db.*`
- `src/tasks/notification_badge.*`, `src/widgets/header_panel.hpp`
- `src/admin/admin_shell.*`, `resources/scss/_admin.scss`
- `src/admin/inbox_view.cpp`, `src/contact/contact_db.*`
- `src/northtown_app.cpp`
- Tests: `tests/test_mail_badge.cpp`, `test_contact_in_use.cpp`, `test_admin_shell.cpp`, `test_notification_badge.cpp`, `test_inbox_view.cpp`

**What:**
1. **One refresh on a rebuild.** On a member-area rebuild (sign-in or demotion), the mail badge is refreshed once, not twice: once in its constructor and again in `handle_path`. Do the same for the bell if it has the same double.
2. **Focus when the mail icon hides.** If the mail icon hides while its toggle has focus, focus goes to the bell's toggle when it is shown. Otherwise it goes to the main content's heading, through `ui::focus_in_place`. When the toggle did not have focus, nothing moves.
3. **A marker title is not contact in use.** `contact_in_use` no longer counts a published page whose title or nav label is a NEEDS-INPUT marker. Such a page is the ordinary 404 to visitors (`content::is_for_visitors`).
   - Keep the count cheap. Fetch the few published pages that hold a `contact_form` section, with their titles, in one query, then test them in C++.
   - Remove the sentence about this from `docs/known-issues.md` and from the header comment.
4. **One source for the Content link.** `admin_shell` takes the viewer's access when it is built, so the Content tab's link is set once. Remove the re-point from `set_viewer` if nothing else needs it. Keep every caller compiling, including any test that builds a shell without a viewer.
5. **A sturdier second-row selector.** In `_admin.scss`, the second row's spacing selects `.admin-nav-content` instead of `.admin-nav-row + .admin-nav-row`.
6. **Terminals test.** Add an `[admin_bar]` unit test: the Terminals screen has no second row, and Terminals is marked `aria-current="page"`.
7. **The bell, once access is gone.** When Wt calls `refresh()` on a page reload while the bell is unauthorized, it must not load the member's rows. Add a guard, with a test.
8. **The inbox's read marks in one query.** The inbox list reads the viewer's read marks for the listed messages in one query (a `contact_db` function returning the set of read ids), not with `is_read_by` once per row.
9. **The Ajax redirect's Back loop.** Investigate whether a running session can replace, rather than push, the history entry when it redirects `/tasks/notifications` to `/notifications`. One way is `doJavaScript` with `history.replaceState`, given how `resources/js/history_path.js` wraps `pushState`. If it can be done safely:
   - do it;
   - write an e2e test: Back from `/notifications`, reached by the old internal path, leaves the page rather than looping;
   - remove the known-issues entry.

   If it cannot, say why in the report and leave the entry.
10. **Includes.** Remove the redundant `<Wt/WSignal.h>` include in `header_panel.hpp`, but only if the file still compiles without it.

**Testing:**
- Write a failing test for each behavior item (1, 2, 3, 6, 7, 8, 9). For item 1, count the queries or refreshes through a hook or a counter the test can read.
- Run the full ctest.
- Run the e2e specs touching the mail icon, the inbox, the admin bar and notifications: `tasks.spec.ts` (mail section), `admin.spec.ts`, `notifications.spec.ts`, `sign-out-elsewhere.spec.ts` and `no-sideways-scroll.spec.ts`. Run each on its own, with the long ones in the background.

**Commits:** One commit per item, or a few grouped commits by area, each ending with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
