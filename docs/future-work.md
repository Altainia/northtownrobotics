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
is designed yet.

**Claiming: the new password twice.** The claim page (`src/pages/claim_page.cpp`) asks once. Ask twice,
as Change password already does (`change_password_form`), a mismatch refused on the second field with
the typing kept, without JavaScript too. `e2e/claim-flow.ts`'s `claimAccount` then fills both.

**A gallery's Strip: Previous and Next beside what they move.** Today they sit together under the strip
(`gallery.hpp`, `resources/js/gallery_strip.js`). Put Previous at the strip's start and Next at its end,
perhaps as small controls laid over the strip's edges, keeping `aria-disabled` at an end, the
scripts-only rule and the strip's contrast in both palettes.

**Documents tab: "+ Add document" under each heading.** A document only ever goes under a heading, so
each heading's section (`src/admin/documents_admin.cpp`) gets its own Add, opening `document_form` with
that heading chosen; the one Add at the top, and its "Add a heading first.", go.

**Documents form: room for the upload note and the file name.** "This file can't be previewed here; it's
checked when you upload it." and the chosen file's name below it are squeezed into a narrow column;
let them take the form's width.

**Documents form: the title from the file name.** Choosing a file fills an empty Title with its name less
the extension (in the browser; a title already typed is left alone).

**Documents form: "Everyone" for "Who can open it".** One control that ticks (and unticks) all five role
boxes, with and without JavaScript, the five boxes staying what is saved.

**File types by content as well as name.** `media::file_kind_for_name` (`src/media/file_types.hpp`) judges
a non-image file by its extension alone, so a Linux text file with no `.txt` is refused. Look at the
browser's MIME type and the bytes too (a text file is valid UTF-8 with no NULs; PDF and the Office files
have signatures). The type a browser sends is the client's word, never the boundary: whatever decides the
kind must still decide what the file is served as, and the download keeps `Content-Disposition:
attachment` and `media::private_file_headers()`. Task attachments share the rule.

**Claim links: a Copy button.** Beside the claim link in Manage and after Create account
(`src/admin/account_manage.cpp`, `accounts_view.cpp`): copies the address and says "Copied." in a polite
status; the link itself shown on one line (scrolling, or shortened visibly) rather than wrapping across
three. Scripts only (`ui::scripted_slot`); without, the link stays selectable as now.

**Create account: what was created, not the form again.** After Create, the popup shows the QR and the
link but empties Username and Display name and leaves them and Role editable, with no buttons. Show the
created account's username, display name and role as plain text above the link instead.

**Manage: columns that hold still, and Change role only for a change.** The grid's columns shift when the
role changes, because the Permissions rows offered differ by role; give the grid fixed column widths. The
Change role button follows `ui::follow_dirty` (disabled until another role is chosen), as every Save does.

**Yes / No settings as switches.** The Permissions block's "Yes" / "No" with an Allow / Remove button, and
similar settings across the site, as one toggle control. It needs a new family in the button system
(`src/widgets/button.hpp`, `_buttons.scss`, the `button_system` gate), `role="switch"` with
`aria-checked`, a contrast pair for each state in both palettes, and a no-JavaScript form that still posts
(never a bare `WCheckBox`: `ui::form_checkbox`'s un-tick rule).

## GitHub Actions off Node.js 20

The v1.0.0 deploy run (2026-12-10) warned that `actions/checkout@v4`, `docker/build-push-action@v6`,
`docker/login-action@v3` and `docker/setup-buildx-action@v3` target Node.js 20, which GitHub is retiring
and already runs on Node.js 24 in their place. Move `.github/workflows/build.yml` and `deploy.yml` to the
first versions of each that target Node.js 24 (and check `appleboy/scp-action` / `ssh-action`, which run
in Docker), then confirm with a Build run and the next release that the warning is gone.

## Backups of the live site

Everything the team adds lives only in the server's `~/northtown/data` (`northtown.db`, `content/`,
`wt_config.xml`) and `~/northtown/media` (photos, documents, task attachments, the image list), and git
can rebuild neither. Waiting on the head coach to choose where copies go. Then: `scripts/backup.sh`, run
nightly from cron, taking the database with `sqlite3 … ".backup"` (never a copy of the live file), packing
it with `media/`, `data/content` and `data/wt_config.xml` (which holds secrets: the destination must be
private) into one dated archive, sending it off the server, keeping a set number of days, and the restore
steps in the README, tried once on a scratch server.
