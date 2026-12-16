# Future work

Things the partner has agreed should be built, deliberately left out of the work that found them.
Each says where it came from and what it involves. Remove an entry when it ships; anything still
here is not done.

## Replying to a contact message from the site

Today (spec `2026-12-02-admin-polish-design.md`) "Reply by email" opens the coach's own mail app. The
next step, if the team wants a shared record of who answered and what they said: a reply box on the
message, sent through the outbox from `NORTHTOWN_SMTP_FROM` with a `Reply-To` of the team address
(the mail layer has no `Reply-To` yet), stored in a new contact table under the message (once the site
is live, a contact migration guarded on `sqlite_master`), shown to every inbox reader, and marking the message handled.
Offered only when mail is configured. Inbound mail threading was considered and rejected: new
infrastructure and spam handling for little over this.

## The partner's findings of 2026-12-10

Found on the last look before going live, and put off so the site could launch. Each is small; none
is designed yet. (The accounts and documents items shipped: spec `2026-12-10-accounts-documents-followups-design.md`.)

**File types by content as well as name.** `media::file_kind_for_name` (`src/media/file_types.hpp`) judges
a non-image file by its extension alone, so a Linux text file with no `.txt` is refused. Look at the
browser's MIME type and the bytes too (a text file is valid UTF-8 with no NULs; PDF and the Office files
have signatures). The type a browser sends is the client's word, never the boundary: whatever decides the
kind must still decide what the file is served as, and the download keeps `Content-Disposition:
attachment` and `media::private_file_headers()`. Task attachments share the rule.

## Backups of the live site

Everything the team adds lives only in the server's `~/northtown/data` (`northtown.db`, `content/`,
`wt_config.xml`) and `~/northtown/media` (photos, documents, task attachments, the image list), and git
can rebuild neither. Waiting on the head coach to choose where copies go. Then: `scripts/backup.sh`, run
nightly from cron, taking the database with `sqlite3 … ".backup"` (never a copy of the live file), packing
it with `media/`, `data/content` and `data/wt_config.xml` (which holds secrets: the destination must be
private) into one dated archive, sending it off the server, keeping a set number of days, and the restore
steps in the README, tried once on a scratch server.

## Dynamic site updates

Found by the partner on 2026-12-15 with two sessions open: a notification, a new contact message or a
claim link used in one did not show in the other until it was clicked. That is by design today. Nothing
on the site is pushed: there is no server push (no `WServer::post`, no `enableUpdates`), so the bell, the
mail icon and their counts, the task board, and every list update at the tab's next navigation or press
(`render_context::refresh_notifications`, the member area's refresh), and an idle tab shows what it showed
when it was drawn (`docs/known-issues.md`, "An idle tab learns at its next click").

The next step is Wt's server push for the places where waiting for a click misleads: the bell's and the mail
icon's counts and panels; the task board (a card moved, added or archived by someone else); and the coach's
`/admin/accounts`, whose "Signs in with" and Not set up should change when a claim link is used. Each
session that wants updates calls `enableUpdates(true)`; a write that changes what another session shows
posts to each affected session (`WServer::post` with its session id, which needs a server-wide registry of
live sessions by account and by screen, kept under a lock and emptied as sessions end), and that session
redraws only what changed, then `triggerUpdate()`. Never a redraw that moves the focus, scrolls, closes an
open popup or panel, or discards typing: an update arriving while someone types in the task page or a
drafted editor must wait or touch only the counts.

Costs and risks: each pushed session holds a long poll (or a WebSocket) open to the server, so the number
of open connections and file descriptors grows with open tabs, on a server that has already run out of
open files once (`2026-12-11-shared-connections-design.md`); the posted function runs in the target
session's own event, on whatever thread Wt gives it, so it must take the stores through
`db::settle_this_thread` and the shared connections like any other event, and must never hold another
session's widgets. Caddy must pass the long poll through without buffering or a short timeout. The e2e suite
would need two-context tests for each pushed screen, and the screen reader checks (a count changing under
the reader, said politely or not at all) before release.
