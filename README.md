# Northtown Robotics

A C++/Wt recreation of [northtownrobotics.com](https://northtownrobotics.com), the public
website of FIRST Team 5098 STING-R (North Kansas City High School), replacing the team's
current GoDaddy Website Builder site.

The site is server-rendered with progressive bootstrap: every route returns real markup on
the first request (crawlable, works with JS disabled), then Wt upgrades the page to its
widget tree in the browser.

## Status

Committed but not deployed. `Dockerfile` and `Caddyfile` are deployment stubs, deliberately
unwired to any host — the cutover happens when the team is ready to take the domain over
from GoDaddy, not before. See [Where this is going](#where-this-is-going).

## Prerequisites

- Wt 4.13.1
- CMake >= 3.16
- A C++23 compiler
- [Dart Sass](https://sass-lang.com/dart-sass/) (`sass` on `PATH`)
- libcmark
- Node 22 (for the Playwright e2e suite)

## Media is not in this repository

`media/` is gitignored on purpose. It holds student photographs, and person-identifying
text — staff contacts, alumni names — lives there too, in `media/manifest.json`, rather
than in git. Nothing about that is accidental: it is the whole reason the media store is a
separate, uncommitted directory instead of living under `content/`.

After cloning:

```bash
./scripts/provision-media.sh media
```

This pulls the current site's assets into `media/img/` and writes
`media/manifest.partial.json`. Turn that into `media/manifest.json` (shape:
`{"assets": [...], "media_items": [...], "alumni": [...]}`) and write **real alt text** for
every entry.

**Nothing renders images until you do this.** And it isn't optional once you do: an asset
with empty alt text is **refused at startup** — `media::scan` logs it and the app will not
serve it. That's the accessibility gate, not a warning to clean up later.

Swapping a logo or photo later needs no rebuild: drop the file in `media/`, update the one
manifest line pointing at it, done.

**The manifest is authoritative.** `media::scan` reconciles the database against it on every
start: removing a staff, alumni, asset, or media-item entry from `manifest.json` and
restarting removes that entry from the site, not just from future scans. This is what makes a
takedown request actionable — a mentor or alumnus asking to be removed is handled by deleting
their entry and restarting. Reconciliation only runs when the scan reports zero errors, so a
manifest with a typo in it is never mistaken for "everyone consented to be removed"; the store
is left untouched and the error is printed instead.

Setting `"published": false` instead of deleting the entry does the same thing for rendering
(the person disappears from the site) while keeping the data on hand — preferable when the
data may be wanted again later, since deleting the entry outright means re-adding it from
scratch.

## Build

```bash
cmake -S . -B build
cmake --build build -j
```

A clean checkout with no `media/` directory present builds and passes its test suite —
if a unit test needed media to pass, it would be testing the wrong thing.

## Run

`--approot` is where the SQLite database lives and where the app looks for `content/`
(`<approot>/content/pages.json`, etc.) — it is not the repo checkout, so a fresh scratch
directory needs the fixtures copied in once:

```bash
mkdir -p /tmp/ntr-dev
cp -r content /tmp/ntr-dev/content
./build/northtown --approot /tmp/ntr-dev \
  --docroot "build/resources;/css,/js,/fonts,/wt-resources" \
  --media-dir media \
  --http-address 0.0.0.0 --http-port 9110 \
  --config wt_config.template.xml
```

(`--media-dir media` points at the real media store from [above](#media-is-not-in-this-repository);
run from the repo root, or use an absolute path.)

The `--docroot` allow-list has four entries, all directories under `build/resources/`:

- `/css`, `/js`, `/fonts` — this site's own compiled assets.
- `/wt-resources` — Wt's own bundled resources (theme stylesheets, the CSS3-transitions
  stylesheet `WApplication` requests on every page load). Wt's default prefix for these is
  `resources/`, which collides with this site's own published `/resources` page, so
  `wt_config.template.xml` moves Wt's prefix to `wt-resources/` and CMake populates it from
  the Wt install at build time (the `copy_wt_resources` target in `CMakeLists.txt`). Leave
  this entry out and every page 404s on its transitions stylesheet.

Photos and other media are served separately, from outside the docroot entirely, at the
`/asset/` prefix (`paths::media_prefix` in `src/paths.hpp` — not `/media/`, which is the
site's own published Media gallery page).

## Accounts

There is no public registration. The first administrator is created from the
command line, and everyone else is created by a coach or admin from the
Members page. Nobody's password ever passes through someone else's hands:
account creation mints a single-use claim link, and the member chooses their
own password when they open it.

```bash
./build/northtown --approot /tmp/ntr-dev --create-admin coach1
```

This prints a `/claim/<token>` path and exits. Open it on the running site to
choose a password, then sign in at `/members`. The link works **once** and
expires after 7 days; if it lapses, create a new one — an existing username is
refused, so re-run with a different name or press **New claim link** on that
account's row on the Members page.

That button is also the password reset: there is no way to change a password
from inside the site, so a member who forgets theirs is handed a fresh link by
a coach or admin. A new link invalidates any earlier one, and — like every
claim link — it is displayed exactly once, because only its hash is stored.

Roles are `student`, `parent`, `mentor`, `coach`, `admin`. Only `coach` and
`admin` can administer accounts. Mentors deliberately hold nothing: being a
mentor is not by itself grounds for creating accounts or changing someone's
role.

**Password rules follow NIST SP 800-63B**: at least 8 characters, no
composition requirements, and no expiry. That is deliberate — required symbols
and forced rotation are known to produce weaker passwords, not stronger ones.

**Removing an account removes it.** The user row and every token belonging to
it are deleted; the audit trail survives but references people by id only, so
nothing of the person's name remains. This is the account-side equivalent of
removing someone from `media/manifest.json`, and a takedown request will
usually mean doing both.

## Test

```bash
ctest --test-dir build --output-on-failure
cd e2e && npm ci && npm test
```

`ctest` runs every Catch2 suite — including account creation, claim-link
redemption, sign-in, and role changes (`tests/test_user_db.cpp` and friends) —
plus the CSS contrast gate (`tests/js/test_contrast.mjs`). The e2e suite
(`npm test`, Playwright) drives every route, checks the 11 legacy robot-URL
redirects, exercises the claim and sign-in flows and the admin account panel
(`e2e/specs/members.spec.ts`), and runs axe-core accessibility scans — with no
rule-tag filter — across the whole site, signed-in states included.

## Accessibility is enforced, not reviewed

Three independent gates, each closing a gap the others can't see:

1. **`ensure-contrast()`** (`resources/scss/_contrast.scss`) — runs at SCSS compile time.
   Every color pair produced through `emit-contrast-pairs` is checked against WCAG contrast
   ratios before the CSS even exists; a failing pair breaks the build.
2. **`tests/js/test_contrast.mjs`** — re-verifies the *compiled* CSS as a ctest step, so a
   pair that passed at compile time but got clobbered downstream still gets caught.
3. **axe-core**, run across every route in the e2e suite — catches everything the first two
   structurally cannot: a raw hex value written directly into a component rule, bypassing
   `emit-contrast-pairs` entirely, is invisible to gates 1 and 2 because neither ever sees
   that rule. Axe inspects rendered, computed color, so it closes that gap.

Full detail, the palette, and the derived contrast-safe pairs: [`docs/style-guide.md`](docs/style-guide.md).

## Adding content

Tier 1 fixtures (`content/*.json`) seed the database only once, the first time it is empty —
`content::seed_from_directory` checks `page_count() > 0` and no-ops otherwise, so a
populated database is authoritative and re-provisioning never duplicates rows. **This means
"add a row, no C++ changes" is only true against a fresh database.** Editing a fixture against
an already-seeded one seeds nothing, and the app says so at startup.

**On a database that already has content, edit it through `/admin`, not through the
fixtures.** That is what the admin CMS is for. **Do not delete `northtown.db` to re-seed** —
that instruction used to live here, and it was always a data-loss instruction: the same file
holds every contact submission, which `docs/known-issues.md` identifies as the only
irreplaceable data on the site.

To get changes made in the CMS back into `content/` as reviewable JSON:

    ./build/northtown --approot <dir> --export-content content

This runs and exits without starting a server. It writes the four fixture files in a
deterministic order, so re-running it on an unchanged database produces byte-identical
output and `git diff` shows only what actually changed. The `/admin` dashboard has an
**Export content** button that does the same thing, writing to `<approot>/content`. Nothing
else is exported: accounts, contact submissions and the tier-2 media store are not part of
a fixture, by design.

**A mistyped `--approot` refuses rather than destroying the destination.** Two guards, both
of which exit 1 and write nothing. The command refuses if there is no `northtown.db` under
`--approot` at all — `content_db` would otherwise *create* an empty one and export it. And
`export_content` itself refuses to write zero pages over a `pages.json` that currently
describes some, which also covers the dashboard button and an `--approot` holding the wrong
database. Exporting an empty database into an empty or new directory is untouched: that is
how the fixture format gets bootstrapped, and `content/events.json` is exactly that.

Exported files carry an `"entity_kind"` key that the hand-written fixtures do not. It is
the discriminator `admin::to_json` stamps on every snapshot; `seed_loader.cpp` reads a fixed
named list of fields per entity and ignores everything else, so it is inert on the way back
in.

**A page:** add a row to `content/pages.json` and a row to `e2e/routes.ts`. No C++ changes,
on a database that has not been seeded yet.

**A robot:** add a row to `content/robots.json` and an entry to `e2e/routes.ts`.

**Reserved slugs:** `asset`, `robots`, `css`, `js`, `fonts`, `claim`. The seed loader
(`src/content/seed_loader.cpp`) rejects a page using one of these as its slug at startup,
because Wt's httpd claims a whole path prefix for the matching mounted resource or static
directory before a request ever reaches the app — a page slugged e.g. `asset` would be
permanently, silently unreachable behind the media resource.

**A logo:** drop the file in `media/`, update the matching manifest line. No rebuild.

## Content gaps: `NEEDS-INPUT`

`content/` currently carries 35 `NEEDS-INPUT` markers (`grep -rn NEEDS-INPUT content/` to
find them all — mostly in `robots.json`, plus a few in `pages.json` and one in
`sponsors.json`). These are not placeholders left by accident; they record specific things
the *live* site does not publish — robot specs and awards absent from the source pages,
one robot page's content unreachable behind a members-only login, a sponsor URL that looks
like a copy/paste error on the live site — so the recreation doesn't quietly invent facts
to fill a gap. Each marker explains what's missing and why in plain English at the point of
use. Resolving one means going back to whoever has the real information (a mentor, a team
records archive) and replacing the marker with real content — not guessing.

## Where this is going

This is sub-project 1 of four. Sub-project 2, accounts and roles, is complete and merged too.
The remaining two are a self-serve admin CMS (3) and team ops — badge-in attendance and task
tracking (4). Each gets its own spec, plan, and implementation cycle; deployment and cutover
happen when the team is ready to take the domain, not as a numbered stage.

- [`specs/2026-07-30-public-site-recreation-design.md`](docs/superpowers/specs/2026-07-30-public-site-recreation-design.md) — sub-project 1, and why this is four projects rather than one
- [`specs/2026-08-01-accounts-and-roles-design.md`](docs/superpowers/specs/2026-08-01-accounts-and-roles-design.md) — sub-project 2
