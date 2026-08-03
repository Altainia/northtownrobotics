# Northtown Robotics — Claude Guidelines

Coding style, git workflow, dependency locations, and build/run commands follow the same
conventions as the sibling `altinf` project and are stored in Claude's project memory files.

## Read before changing anything

- `README.md` — build, run, test, and how to add a page or a robot
- `docs/known-issues.md` — what the test gates do *not* cover, and two operational
  behaviours that will otherwise be discovered the hard way
- `docs/superpowers/specs/2026-07-30-public-site-recreation-design.md` — the design, and why
  this is four sub-projects rather than one
- `docs/superpowers/specs/2026-08-01-accounts-and-roles-design.md` — sub-project 2, and why
  this does not use the Wt::Auth widget stack

Sub-projects 1 (the public site) and 2 (accounts and roles) are complete and merged.
Sub-projects 3–4 (admin CMS, team ops) each get their own spec and plan.

## Project-specific hazards

**`media/` is not in this repository and must not be committed.** It holds student
photographs, staff contacts, and alumni entries. Nothing renders images until you run
`./scripts/provision-media.sh media` and write `media/manifest.json` by hand. An asset with
empty alt text is refused at startup — that is the accessibility gate, not a warning.

**Person-identifying text is tier 2, never tier 1.** Names, email addresses and photo
captions live in the gitignored manifest. `content/*.json` carries editorial copy only. The
one exception is the team's organisational address.

**The dev run command needs its docroot allow-list**, or deep paths 404 before reaching the
app:

    --docroot "build/resources;/css,/js,/fonts,/wt-resources"

**Page slugs collide with paths Wt's httpd claims.** `seed_loader.cpp` reserves them and
fails loudly at seed time. That list is hand-maintained and has drifted once — check it when
adding a static prefix. `claim` is reserved for the same reason `robots` is: `/claim/<token>`
is dispatched before page lookup.

**Tier-1 content seeds only once.** Editing `content/*.json` on an existing database does
nothing. Deleting `northtown.db` to re-seed also deletes every contact submission.

## Testing

`ctest --test-dir build` covers unit tests plus the compiled-CSS contrast gate.
`cd e2e && npm test` runs Playwright, including axe-core with zero exclusions.

Widgets *can* be unit-tested despite needing an application context — use
`Wt::Test::WTestEnvironment`, as `tests/test_staff_section.cpp` does. Several rounds of this
project shipped tests that passed against broken code; when adding one, delete the code it
covers and confirm the test fails before trusting it.
