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

**A gallery's Strip: Previous and Next beside what they move.** Today they sit together under the strip
(`gallery.hpp`, `resources/js/gallery_strip.js`). Put Previous at the strip's start and Next at its end,
perhaps as small controls laid over the strip's edges, keeping `aria-disabled` at an end, the
scripts-only rule and the strip's contrast in both palettes.

**File types by content as well as name.** `media::file_kind_for_name` (`src/media/file_types.hpp`) judges
a non-image file by its extension alone, so a Linux text file with no `.txt` is refused. Look at the
browser's MIME type and the bytes too (a text file is valid UTF-8 with no NULs; PDF and the Office files
have signatures). The type a browser sends is the client's word, never the boundary: whatever decides the
kind must still decide what the file is served as, and the download keeps `Content-Disposition:
attachment` and `media::private_file_headers()`. Task attachments share the rule.

**Yes / No settings as switches.** The Permissions block's "Yes" / "No" with an Allow / Remove button, and
similar settings across the site, as one toggle control. It needs a new family in the button system
(`src/widgets/button.hpp`, `_buttons.scss`, the `button_system` gate), `role="switch"` with
`aria-checked`, a contrast pair for each state in both palettes, and a no-JavaScript form that still posts
(never a bare `WCheckBox`: `ui::form_checkbox`'s un-tick rule).

## Backups of the live site

Everything the team adds lives only in the server's `~/northtown/data` (`northtown.db`, `content/`,
`wt_config.xml`) and `~/northtown/media` (photos, documents, task attachments, the image list), and git
can rebuild neither. Waiting on the head coach to choose where copies go. Then: `scripts/backup.sh`, run
nightly from cron, taking the database with `sqlite3 … ".backup"` (never a copy of the live file), packing
it with `media/`, `data/content` and `data/wt_config.xml` (which holds secrets: the destination must be
private) into one dated archive, sending it off the server, keeping a set number of days, and the restore
steps in the README, tried once on a scratch server.
