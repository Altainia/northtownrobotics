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

## Dragging, after the draft changes work (2026-12-14)

Asked for on 2026-12-14, to be built once the draft changes and review work (spec
`2026-12-14-draft-changes-review-design.md`) has shipped.

**Sponsors reordered by dragging, as Documents are.** The Sponsors list gets a grip in its own first cell
and stacked Move up / Move down icon buttons, a configuration of `resources/js/drag_gesture.js` with
`lists` (a sponsor may be dragged to another tier) and `keyboard`, and a stale-list refusal checked inside
the write lock as `document_db::move_document` does. Sponsors are drafted items, so decide in the design
whether an order change is live at once (as the Pages list's menu order is, kept out of drafts) or part of
a sponsor's draft.

**Document headings collapsible and draggable.** On `/admin/documents`, each heading's section collapses
and opens as a page's sections do in the page editor (`ui::add_disclosure`, its state kept across a
rebuild), and headings are reordered by dragging their bar (another `drag_gesture.js` configuration) as
well as by Move up / Move down.

## Backups of the live site

Everything the team adds lives only in the server's `~/northtown/data` (`northtown.db`, `content/`,
`wt_config.xml`) and `~/northtown/media` (photos, documents, task attachments, the image list), and git
can rebuild neither. Waiting on the head coach to choose where copies go. Then: `scripts/backup.sh`, run
nightly from cron, taking the database with `sqlite3 … ".backup"` (never a copy of the live file), packing
it with `media/`, `data/content` and `data/wt_config.xml` (which holds secrets: the destination must be
private) into one dated archive, sending it off the server, keeping a set number of days, and the restore
steps in the README, tried once on a scratch server.
