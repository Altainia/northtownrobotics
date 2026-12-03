# Quick fixes (group 1 of the 2026-12-03 list)

Approved 2026-12-03. The first of five groups from the partner's list of 22 items; the others are
confirmations as popups, navigation and notifications, accounts (display names, Team Captain), and
editors. This group is the items with one sensible way to do them.

## Why

Each is a small friction the partner hit while test-driving: a layout that implies a relation that
isn't there, a notice that confuses, controls too close together, a menu that won't close, an upload
that can be repeated by accident.

## Approaches

One sensible way for each; no alternatives were weighed beyond the ones noted.

## Decided

1. **Manage popup** (`account_manage.cpp`, `_admin.scss`): the Permissions block gets the same divider
   above it as the links row has (`border-top: 1px solid v.role(divider)`). The attendance record link
   and the "New claim link" control each sit on their own line, not one flex row.
2. **"Show read notifications"** (`notifications_view.cpp`): saving as it changes announces nothing;
   a failure is still reported through `status_region::report`. The no-JavaScript Save is unchanged.
3. **The bell** (`notification_badge.cpp`): a "View all notifications" link at the bottom of the
   panel, a `ui::page_link` to the notifications page (its path may move in group 3; use the route
   constant, not a literal).
4. **My account's header card** (`members_section.cpp`, `_members.scss`): Sign out sits apart from
   Site admin / Manage accounts, at the far end of the row; when the card wraps on a phone it takes
   its own line below them.
5. **Attaching a file to a task** (`comment_thread.cpp`): the file control first, Alt text (optional)
   below it.
6. **Outside press closes menus**: the task page's "⋯" menu (`task_header.cpp`) and the site's phone
   menu toggle (`site_shell.cpp`) close on a press outside them. The task menu's state is the
   server's, so it uses `ui::outside_press` (its own `window_key`), disarmed on every other close
   route; the phone menu's state lives only in `resources/js/nav.js`, so the close is there.
7. **The Photos tab** (`photo_tray_view.cpp`, `resources/js/upload_preview.js`): after an upload the
   file control is cleared, so Upload does nothing until files are chosen again. Before uploading,
   every chosen file shows as a thumbnail with its name, drawn in the browser
   (`URL.createObjectURL`), by extending the existing preview script to several files; the single-file
   forms that use it keep working. No preview without JavaScript.

Every change has a test; a new visible state (an open menu, the preview) gets an
`e2e/specs/a11y-states.spec.ts` entry.

## Left to the builder

- Exact markup and classes, within the button system and the colour-role rules.
- How the file control is cleared in Wt (a fresh `WFileUpload` is acceptable).
- The preview's file-name text and the layout of several thumbnails.
