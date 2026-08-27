# Northtown Robotics — Claude Guidelines

Coding style, git workflow, dependency locations, and build/run commands follow the same
conventions as the sibling `altinf` project and are stored in Claude's project memory files.

## Read before changing anything

- `README.md` — build, run, test, and how to add a page or a robot
- `docs/known-issues.md` — what the test gates do *not* cover, and the operational
  behaviours that will otherwise be discovered the hard way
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

Sub-projects 1 (the public site), 2 (accounts and roles) and 3 (admin CMS) are complete and
merged — sub-project 3's Part A (tier-1 editing, history and export) and Part B (the contact
inbox, tier-2 editors, and media upload) both. Sub-project 4 (team ops) is two halves: task
tracking, and attendance. Task tracking is merged — Part A (the board) and Part B (comments,
watching, notifications, mentions, attachments) both, plus the archiving UI (the editor's
Archive button and the `/tasks/archive` screen) that Part A and Part B each left as
data-layer-only. Attendance remains unspecced and deferred; see `docs/known-issues.md`.
Sub-project 5 (outbound email) is complete and merged, Parts A–D: the outbox and sending
thread, the contact digest, optional verified account email, self-service password reset, and
the per-member task digest. **Mail is optional throughout** — with no `NORTHTOWN_SMTP_HOST`
every one of those degrades to the site's pre-Part-A behaviour, which is a supported way to
run and not a degraded one.
Sub-project 6 (the claim-link QR code) is complete and merged: `src/qr/`, and a QR beside the
claim link on `/members`.
Sub-project 7 (task attachment review) is complete and merged: `src/admin/attachment_review.cpp`,
the `/admin/media/tasks` screen, and `task_db::all_attachments` / `remove_attachment` under it.
Sub-project 8 (task blocking) is complete and merged: the `task_blocker` join table, the
board's "Blocked by N" badge and border, and the task editor's "Blocked by" fieldset.

## Project-specific hazards

**`media/` is not in this repository and must not be committed.** It holds student
photographs, staff contacts, and alumni entries. Nothing renders images until you run
`./scripts/provision-media.sh media` and write `media/manifest.json` by hand — or, on a
running site, upload through `/admin/media` (JPEG/PNG, 8 MB, alt text required, every camera
detail stripped) and edit staff/alumni through `/admin/media/people`. An asset with empty alt
text is refused at startup — that is the accessibility gate, not a warning. `media/backups/`
exists once the CMS has saved at least once: it holds a timestamped copy of the manifest from
before each write, and a takedown (deleting a person) purges the whole directory, not only the
backups that mention them — see `docs/known-issues.md` for the tradeoff.

**Person-identifying text is tier 2, never tier 1.** Names, email addresses and photo
captions live in the gitignored manifest. `content/*.json` carries editorial copy only. The
one exception is the team's organisational address.

**The dev run command needs its docroot allow-list**, or deep paths 404 before reaching the
app:

    --docroot "build/resources;/css,/js,/fonts,/wt-resources"

**Page slugs collide with paths Wt's httpd claims.** `seed_loader.cpp` reserves them and
fails loudly at seed time. `paths::claimed_prefixes` is the single list; add a line there
when mounting a resource or adding a static prefix. It currently holds eleven entries: `asset`,
`claim`, `verify`, `robots`, `admin`, `tasks`, `attachment`, `css`, `js`, `fonts` and
`wt-resources`. `claim` and `verify` are reserved for the same reason `robots` is:
`/claim/<token>` and `/verify/<token>` are each dispatched before page lookup. `tasks` and
`attachment` are reserved the same way `admin` is: each is dispatched
before page lookup, and a signed-out or unprivileged visitor gets the site's ordinary 404,
never a sign-in prompt or a 403. `attachment` is `/attachment/<id>.<kind>`, task attachment
downloads, gated on `use_task_board` — and must reach the app over a reverse proxy in
production, never be file-served directly the way `/asset/img/*` is, or the membership check
never runs; see `docs/known-issues.md`.

**`media/tasks/` holds task attachment files, outside git like the rest of `media/`.** A second
directory alongside `media/img/` and `media/manifest.json`, created on first upload rather than
provisioned up front — a `media/` tree copied from elsewhere without it works until the first
attachment is added. **`/admin/media/tasks` is the only screen that removes one**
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
digest time, every read mark, every attachment row, and every blocker link — alongside every
contact submission, every account's email address and verification state, and the mail outbox.
None of it is reproducible from `content/*.json`, and re-seeding discards all of it at once.

**Two domains carry real migrations, and the `tasks` one is at version 4.** A fresh database
gets every table from `createTables()`; an existing one is upgraded in place by
`db::migrator::run`, which is the only path that matters for a database you must not delete.
`tasks` has version 2 (Part B's seven tables), version 3 (`task_user_prefs.digest_at_minutes`)
and version 4 (`task_blocker`); `auth` has one (version 2, the account email columns and the
verification-token table). **Every `tasks` migration must be idempotent** — version 2 generates
its SQL from today's `persist()` definitions, so it already emits columns that later migrations
add, and version 3 needs a `pragma_table_info` guard because of it. Version 4 creates a table
rather than adding a column, so it cannot collide with what version 2's generated SQL already
produced, and its guard is on `sqlite_master` (`select count(*) from sqlite_master where
type='table' and name='task_blocker'`) rather than `pragma_table_info`. See
`docs/known-issues.md`; the next field added to a Part B record will need the
`pragma_table_info` guard, and the next new table will need the `sqlite_master` one.

**`src/qr/` is our own QR encoder, and its scope is deliberately narrow.** Byte mode,
error-correction level M, versions 1 through 10 — not all 40 versions and not all four EC
levels, because it has exactly one caller (the claim link on `/members`) and every extra table
row is data with no test behind it. `qr::encode` **refuses** an input that does not fit version
10 (`encode_error::too_long`) and `qr::svg_for` then renders nothing at all: it never truncates,
never silently grows past the ceiling, and never emits a partial image. A truncated URL still
scans — into a broken link — and the person holding the phone cannot tell. The live claim URL is
100 bytes against version 6's 106, six bytes of headroom; `docs/known-issues.md` has what a
longer host name costs. The rendered SVG is literal black on white and must stay that way — a
theme token inherited onto it inverts the code. The unit tests check this encoder against our
own reading of ISO 18004; only the e2e decoder round-trip in `e2e/specs/members.spec.ts` checks
it against something that did not.

## Testing

`ctest --test-dir build` covers unit tests plus the compiled-CSS contrast gate.
`cd e2e && npm test` runs Playwright, including axe-core with zero exclusions.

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
a green scan of one you did.

The suite runs **mail-configured** (`playwright.config.ts`'s `webServer.env` sets
`NORTHTOWN_SMTP_HOST`), which is what makes the mail-gated controls exist for it at all.

Widgets *can* be unit-tested despite needing an application context — use
`Wt::Test::WTestEnvironment`, as `tests/test_staff_section.cpp` does. Several rounds of this
project shipped tests that passed against broken code; when adding one, delete the code it
covers and confirm the test fails before trusting it.

**`touch` a source file after restoring it, before rebuilding.** Restoring a mutated file
with an older mtime makes `make` skip the rebuild, so a clean `git status` can still be
running the mutated binary — which produces false "KILLED" and false "survived" readings
alike, breaking the rule above in both directions. Reproduced: a backdated source containing
literal garbage built with exit 0 and zero files compiled. `docs/known-issues.md` has the
detail under "Testing traps".
