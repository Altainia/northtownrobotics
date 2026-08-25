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

Sub-projects 1 (the public site), 2 (accounts and roles) and 3 (admin CMS) are complete and
merged — sub-project 3's Part A (tier-1 editing, history and export) and Part B (the contact
inbox, tier-2 editors, and media upload) both. Sub-project 4 (team ops) is two halves: task
tracking, and attendance. Task tracking is merged — Part A (the board) and Part B (comments,
watching, notifications, mentions, attachments) both, plus the archiving UI (the editor's
Archive button and the `/tasks/archive` screen) that Part A and Part B each left as
data-layer-only. Attendance remains unspecced and deferred; see `docs/known-issues.md`.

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
attachment is added.

**Tier-1 content seeds only once.** Editing `content/*.json` on an existing database does
nothing — edit through `/admin` instead, and use `--export-content <dir>` to write the
result back to `content/`. **Do not delete `northtown.db` to re-seed**: the same file now
holds the team's entire task board — every task, its full edit history, the settings
change log, every comment and its edit history, every watch row and notification preference,
every read mark, and every attachment row — alongside every contact submission. None of it is
reproducible from `content/*.json`, and re-seeding discards all of it at once. The `tasks`
domain also carries this project's first real schema migration (`db::migrator`, version 2):
a fresh database gets Part B's tables from `createTables()`, but an existing one is upgraded in
place, which is exactly the path that matters for a database you must not delete.

## Testing

`ctest --test-dir build` covers unit tests plus the compiled-CSS contrast gate.
`cd e2e && npm test` runs Playwright, including axe-core with zero exclusions.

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
