# Public Site Recreation — Design

**Date:** 2026-07-30
**Status:** Approved
**Sub-project:** 1 of 4

## Context

`https://northtownrobotics.com/` is the site of FIRST Robotics Team 5098 "STING-R" at
North Kansas City High School. It runs on GoDaddy Website Builder 8.0, which cannot
support the functionality the team now needs. The site is being taken over and rebuilt
in C++ on the Wt framework (4.13.1, installed at `/usr/local`).

### Why this is four projects, not one

The full target is a platform with four largely independent subsystems:

1. **Public site** — the 19 existing pages, recreated in Wt. *This document.*
2. **Accounts & roles** — Wt::Auth for students, mentors, parents, admins.
3. **Admin CMS** — self-serve content editing, so the team edits pages instead of
   editing C++.
4. **Team ops** — attendance logging driven by a physical badge-in device via an HTTP
   API, and kanban/timeline task tracking ported from the `altinf` project.

Each gets its own spec, plan, and implementation cycle. They are sequenced 1 → 2 → 3 → 4:
the site establishes the layout shell, style system, and build/deploy skeleton that every
later subsystem renders inside, and accounts must exist before the CMS or ops tooling has
anyone to authorize.

### Relationship to `altinf`

`/home/altainia/code/altinf` is an existing C++/Wt project by the same author, using
Wt::Dbo, SCSS, Playwright e2e, and Docker + Caddy deployment. It is the reference
architecture for this project. Two components port directly:

- `resources/scss/_contrast.scss` — a WCAG contrast-enforcing SASS function, ported in
  this sub-project.
- `src/org/widgets/kanban_board_widget.*` and `gantt_view_widget.*` — ported in
  sub-project 4.

`altinf/src/api/post_api_resource.*` (a `Wt::WResource` JSON endpoint) and
`altinf/src/db/migrator.*` establish the patterns sub-project 4's badge-device API and
this project's seed loader follow.

## Goals

Recreate all 19 public pages of the current site as a Wt application, plus three new
pages the current site lacks (contact, season schedule, alumni), with:

- A documented style guide derived from the live site.
- WCAG 2.0 AA conformance as a build- and test-enforced constraint, not a review step.
- A DB-backed content model that sub-project 3 extends with an editing UI rather than
  replaces.
- No images and no student-identifying content committed to git.

## Non-Goals

Explicitly deferred, with the sub-project that owns them:

- Member accounts, login, roles — sub-project 2. `/members` renders a placeholder.
- Outbound email, including contact form notification — sub-project 2, once there are
  accounts to notify. Submissions are stored, not delivered, in this sub-project.
- Admin CMS and content editing UI — sub-project 3. Contact submissions and alumni
  entries are database-only until an authenticated admin view exists.
- Attendance API, badge device integration, kanban/timeline — sub-project 4.
- Inventory, scouting data, parts/tools checkout — not planned for any current
  sub-project.
- Live deployment. A Dockerfile and Caddyfile land, modeled on altinf's, but are not
  wired to a real host.

## Current Site: Extracted Facts

Established by inspecting the live site.

**Platform:** GoDaddy Website Builder 8.0.0000. All assets served from `img1.wsimg.com`.

**Routes (19):**

| Group | Paths |
|---|---|
| Core (7) | `/`, `/frc`, `/ftc-1`, `/media`, `/resources`, `/sponsors`, `/upcoming-events` |
| Gated (1) | `/members` |
| Robots (11) | see below |

**Robot pages (11)**, with their navigation labels:

| Path | Nav label | Year |
|---|---|---|
| `/robbie-14` | Robbie '14 | 2014 |
| `/guido-15` | Guido '15 | 2015 |
| `/tim-16` | Tim '16 | 2016 |
| `/dennis-copperbottom-17` | Dennis Copperbottom '17 | 2017 |
| `/king-scott-18` | King Scott '18 | 2018 |
| `/tim-v2-19-1` | Tim V2 '19 | 2019 |
| `/heckroot-copperbot-20` | Heckroot Copperbot '20 | 2020 |
| `/ritter-critter-22` | Ritter Critter '22 | 2022 |
| `/win-nguyen-23-1` | Win-Nguyen '23 | 2023 |
| `/louis-the-xvi-v-24-1` | Louis The XVI.V '24 | 2024 |
| `/unnamed-robot-25-1` | Unnamed Robot '25 | 2025 |

There is no 2021 robot — the COVID season, consistent with the media page grouping
2020–2021 together. The `Robot` model must therefore not assume a contiguous year range.

`/members` is backed by GoDaddy's `/m/account` and `/m/create-account`.

### New pages (3)

Three pages the current site lacks are in scope for this sub-project. Each ships with
`published = false` by default, so building them costs nothing if the team decides not to
use one — the `Page.published` flag already gates navigation and routing.

| Path | Purpose | Notes |
|---|---|---|
| `/contact` | Public contact form | Needs a form section type and a submission path — see Contact Form |
| `/schedule` | Season schedule | Likely supersedes `/upcoming-events` — see below |
| `/alumni` | Team alumni | Person-identifying; tier 2 content — see Content Model |

**Schedule vs. Upcoming Events.** `/schedule` is expected to supersede
`/upcoming-events`. Both are views over the same `Event` table, differing in filter and
presentation: `/upcoming-events` shows only future events as a list, `/schedule` shows a
full season grouped by season with past events retained. They are not separate data.
Ship both, publish `/upcoming-events` at cutover for continuity, and unpublish it once
`/schedule` proves out — at which point `/upcoming-events` becomes a 301 to `/schedule`
rather than a 404, since it is an existing indexed URL.

**Typography:** Titillium Web (headings), Open Sans (body).

**Palette:**

| Role | Value |
|---|---|
| Brand purple | `#957acc` |
| Purple tints | `#ac98d8`, `#ded7f0` |
| Near-black | `#161616` |
| Off-white | `#f7f7f7` |
| White | `#ffffff` |

**Content shapes observed:** homepage hero + welcome + about + FRC season block; media
page grouped by year (2025, 2024, 2023, 2022, 2020–2021, 2019, …); sponsors page tiered
into Business / Foundations & … / Education.

## Design

### Architecture

A single binary `northtown`, served by Wt's built-in `wthttp`, backed by SQLite via
`Wt::Dbo`.

**Progressive bootstrap.** Wt defaults to a JS-driven single-page application where
`/frc` is an internal path. `wt_config.xml` sets `progressive-bootstrap` so Wt renders
plain server-side HTML on first request and then upgrades to the interactive widget tree.
This yields real URLs, crawlable markup, and a site that works without JavaScript —
necessary for a public school site and for screen-reader compatibility. Later subsystems
still get full interactivity after upgrade.

**Source layout**, following altinf so the two repositories stay navigable together:

```
src/main.cpp
src/northtown_app.{hpp,cpp}
src/paths.hpp
src/db/            entities, migrator, seed loader, media scanner
src/pages/         one controller per route
src/widgets/       shell (header/nav/main/footer), section renderers
src/media/         MediaResource
resources/scss/    _contrast.scss (ported), _variables.scss, ...
resources/fonts/   self-hosted WOFF2 (committed)
content/           git-diffable editorial fixtures (no images)
media/             gitignored media store (see Media)
docs/style-guide.md
scripts/provision-media.sh
tests/             C++ unit tests
e2e/               Playwright specs
```

**Build:** CMake ≥ 3.16, C++23, `find_package(Wt REQUIRED)`, linking
`Wt::Wt Wt::HTTP wtdbo wtdbosqlite3`. A custom command compiles
`resources/scss/northtown.scss` → `resources/css/northtown.css` via the `sass`
executable (1.99.0 present) and copies `resources/` into the build directory. This
mirrors altinf's CMakeLists.

### Content model

Two tiers, split on whether the content is safe and useful to commit.

#### Tier 1 — editorial copy, in git

JSON fixtures under `content/`, seeded into the DB by the migrator on an empty database.
Diffable, reviewable, and the same tables the sub-project 3 CMS will edit — so the CMS is
additive rather than a migration.

Contains no images and no student-identifying text.

| Entity | Fields |
|---|---|
| `Page` | slug, title, nav_label, nav_order, published, meta_description |
| `Section` | page_id, ordinal, type, heading, body (Markdown), asset_key |
| `Robot` | year, name, slug, season, description, specs, awards, asset_keys |
| `Sponsor` | name, tier, url, logo_asset_key |
| `Event` | title, starts_at, ends_at, location, description, season, kind |

`Section.type` is one of `hero`, `text`, `cards`, `gallery`, `contact_form`, `schedule`,
`alumni` — extended by adding a renderer, not by changing page controllers. The last
three are data-driven sections rather than authored copy: they render from `Event`,
`Alumni`, and the form handler respectively, and carry no `body`.

`Event.season` (e.g. `2026`) groups the schedule view; `Event.kind` distinguishes
competitions, meetings, and outreach so the schedule can filter. `/upcoming-events`
filters to `starts_at >= now`; `/schedule` groups by `season` and retains past events.

The 11 robot pages are a single controller over `Robot`. Adding the 2026 robot is a
fixture entry, not a code change.

#### Tier 2 — media and person data, never in git

Every image, plus its alt text and caption, lives in a media store at a configurable path
(default `./media/`, gitignored). A manifest file resides *in the media directory*, not
in the repository.

This covers student photos and their captions (privacy), and the FRC/FTC/FLL marks and
sponsor logos (swappable without a commit or rebuild — FLL is expected to change its mark
within the year).

The same rule extends to text that identifies a person. **Alumni entries and staff contacts name real
individuals, so they are tier 2, not tier 1** — they are provisioned alongside the media
manifest and never enter version history. Contact form submissions are runtime data and
likewise never leave the database.

| Entity | Fields |
|---|---|
| `Asset` | key (unique), path, **alt_text NOT NULL**, width, height, credit |
| `MediaItem` | year, album, caption, asset_key, ordinal |
| `Alumni` | name, grad_year, team_role, note, asset_key (nullable), published |
| `Staff` | name, role, email, ordinal, published |
| `ContactSubmission` | name, email, subject, body, received_at, source_ip, handled |

Fixtures reference images only by stable **asset key** — `logo.site`, `logo.frc`,
`robot.sting-r.hero`. The `Asset` table maps key → file. Swapping a mark is dropping a
file and editing one manifest line.

`Asset.alt_text` is `NOT NULL`: content physically cannot enter the database without alt
text. Accessibility enforced by schema, not by discipline.

### Data flow

Request → `northtown_app` resolves the internal path → the page controller loads its
entities in one `Dbo::Transaction` → the shell widget (header, nav, `<main>`, footer)
wraps an ordered list of section widgets, one per `Section`.

A `SectionRenderer` factory maps `Section.type` to a widget. Navigation is built from
`Page` rows where `published` is true, ordered by `nav_order` — nav cannot drift out of
sync with the pages that exist.

`Section.body` is stored as Markdown and rendered through `WText` in `XHTMLText` mode
after conversion, so sub-project 3 can hand editors Markdown rather than raw HTML.

### Media serving

A `MediaResource` (`Wt::WResource`) mounted at `/media/*` reads from the configured media
directory, which lies outside Wt's docroot. The directory path is a command-line option
with a default of `./media`.

In production, Caddy serves `/media/*` directly from disk and the request never reaches
the application.

### Contact form

The only page in this sub-project that accepts input, which makes it the only one with a
meaningful attack surface. It is otherwise a `Section` like any other, rendered by a
`contact_form` renderer.

**Submission path.** Submissions are written to `ContactSubmission` and are readable
only through the database until sub-project 2 provides an authenticated admin view. This
deliberately avoids adding outbound email to sub-project 1: SMTP configuration,
deliverability, and credential handling are real work, and a form that silently fails to
deliver is worse than one that visibly stores. Email notification is a sub-project 2
follow-on, once there are accounts to notify.

**Abuse controls**, because this is a public unauthenticated endpoint:

- A honeypot field, hidden from sight and from assistive technology, rejected if filled.
- A minimum time-to-submit, rejecting submissions faster than a human could type.
- Per-IP rate limiting on submission.
- Length caps on every field, enforced before the row is constructed.
- Submitted text is stored raw and escaped at render. It is never rendered as Markdown or
  HTML — the only untrusted content in the system, so it never touches the
  Markdown → `XHTMLText` path that Tier 1 copy uses.

**Accessibility**, since forms are where accessibility most often fails:

- Every control has a real `<label>`, not a placeholder standing in for one.
- Errors are reported in text next to the field, associated by `aria-describedby`, and
  never signalled by color alone.
- The error summary receives focus on failed submission so screen-reader users learn the
  submission failed.
- Successful submission produces a confirmation announced via an ARIA live region.
- The form works without JavaScript, consistent with progressive bootstrap.

### Style guide

`docs/style-guide.md` is a deliverable of this sub-project. It documents the palette with
**measured contrast ratios**, the type scale, spacing scale, component patterns, and the
accessibility rules below. It is derived from the extracted facts above plus screenshots
of the live pages.

#### The contrast problem

Measured against WCAG 2.0:

| Pair | Ratio | AA body text (4.5:1) | AA large / UI (3:1) |
|---|---|---|---|
| `#957acc` on `#ffffff` | 3.54:1 | fail | pass |
| `#ffffff` on `#957acc` | 3.54:1 | fail | pass |
| `#957acc` on `#f7f7f7` | 3.30:1 | fail | pass |
| `#161616` on `#957acc` | 5.11:1 | pass | pass |
| `#ac98d8` on `#ffffff` | 2.55:1 | fail | fail |
| `#161616` on `#ffffff` | 18.10:1 | pass | pass |
| `#ded7f0` on `#161616` | 13.00:1 | pass | pass |

Purple links on white and white labels on purple buttons — both present on the live site
— are non-compliant. Resolution:

- **`#957acc` remains the brand color** for surfaces, fills, borders, and large display
  type, where 3.54:1 clears the 3:1 bar.
- **`#8565c4` (`brand-ink`)** for body-size purple text on light backgrounds — 4.51:1,
  same hue, visually near-identical.
- **Text on purple surfaces is `#161616`, not white** — 5.11:1. This is the most visible
  departure from the current site and is intentional.

`#ac98d8` fails at every text size and is restricted to non-text decorative use.

#### Enforcement

`_contrast.scss` ports from altinf. Its
`ensure-contrast($text-size, $bold, $text-color, $bg-color)` returns a (text, bg) pair
guaranteed to meet the WCAG 2.0 ratio for that size and weight, adjusting lightness only.
`_variables.scss` derives all text/background pairs through it at compile time, so **the
build fails if a declared pair cannot meet its target**. Contrast cannot regress
silently.

### Accessibility beyond contrast

- Semantic landmarks: `<header>`, `<nav>`, `<main>`, `<footer>`.
- Exactly one `<h1>` per page; heading levels in order, no skips.
- Skip-to-content link as the first focusable element.
- Visible focus indicators at ≥ 3:1 against adjacent colors.
- `prefers-reduced-motion` honored for any transition or animation.
- Mobile navigation disclosure fully operable by keyboard, with correct
  `aria-expanded` / `aria-controls`.
- Alt text guaranteed by the `Asset.alt_text NOT NULL` constraint.

### Error handling

| Condition | Behavior |
|---|---|
| Unknown internal path | 404 page rendered inside the site shell, not a Wt exception trace |
| Fixture fails to parse | Migrator aborts naming the file and key; database left untouched |
| Fixture references an unknown asset key | Logged at startup by the media scanner; startup proceeds |
| Unresolved asset key at render | Accessible placeholder rendered, warning logged; the page still renders |
| Contact form validation failure | Field-level messages, focus moved to the error summary; entered values preserved |
| Contact form abuse control triggered | Generic failure message that does not reveal which control fired; logged with the reason |
| Uncaught application error | Logged server-side; generic error page shown. Wt's default in-browser stack trace is disabled, since this faces the public |

Assets are absent at build time by design, so there is no build-time asset check. The
hard gate moved to e2e (below).

### Testing

Three layers, mirroring altinf.

**C++ unit tests** (CTest): the Dbo model, seed loading and its idempotency, slug
routing, nav ordering and the published filter, the media scanner, the
Markdown → HTML path, the `Event` filters behind `/upcoming-events` and `/schedule`, and
every contact form abuse control — honeypot, minimum submit time, rate limit, and length
caps each get a test asserting rejection.

**Playwright e2e**: a route table drives a sweep of all routes, so a new page is covered
automatically without a new spec. Asserts correct `<h1>`, nav present, no 404s on
referenced assets, and that the mobile nav opens and closes by keyboard. The table marks
each route published or unpublished; unpublished routes are asserted to 404 and to be
absent from navigation, so the `published` flag is verified rather than assumed.

The contact form gets its own spec: successful submission, validation failure with focus
landing on the error summary, and submission with JavaScript disabled.

**Accessibility gates, two independent ones**:

- axe-core run across every route in Playwright — catches structural problems.
- the compile-time SASS contrast assertion — catches palette problems before anything
  renders.

E2e additionally asserts **zero unresolved asset keys** against a provisioned dev media
directory. This is the hard gate that replaces the build-time asset check.

### Asset acquisition and dev bootstrap

`scripts/provision-media.sh` pulls current assets from `img1.wsimg.com` at full
resolution (stripping the `/:/rs=w:…` resize directives in their URLs) into the local
media directory, and generates a starter manifest with alt text left blank to be filled
in by hand. It is a dev convenience, run once per checkout. Its output is never
committed.

Fresh checkout setup is: clone → run `provision-media.sh` → build.

**Committed to git:** the WOFF2 fonts for Titillium Web and Open Sans. They are a fixed
dependency of the type scale rather than swappable content, and carry no privacy
dimension.

**Flagged, not decided here:** the FIRST FRC/FTC marks are trademarks used under team
terms and carry over as-is. Any photograph of a student warrants a consent check before
entering even the un-committed media store. The provisioning script prints an inventory
of everything it pulls for review.

## Milestones

1. Repository, CMake, SCSS pipeline, `wthttp` serving an empty shell.
2. Asset and content extraction into `content/` fixtures and the media manifest.
3. `docs/style-guide.md` and the SCSS variable system.
4. Shell: header, navigation, footer, skip link, mobile nav.
5. Section renderers and the 7 core pages.
6. `Robot` template and the 11 robot pages.
7. The three new pages: `/schedule`, `/alumni`, then `/contact` with its abuse controls.
8. Test suite and accessibility gates green across all routes.

Milestone 7 comes after 5 and 6 so the new pages are built on proven renderers rather
than alongside them. `/contact` is last within it — it is the only page accepting input,
so it carries the most that can go wrong.

## Migration Note

GoDaddy currently owns `/m/account` and `/m/create-account`. Existing member accounts
there will not migrate; sub-project 2 starts accounts from scratch. This matters before
any GoDaddy service is cancelled.

## Open Questions

- **Robot slugs.** Current slugs carry GoDaddy artifacts (`-1` suffixes, e.g.
  `/ftc-1`, `/tim-v2-19-1`). Cleaning them to `/robots/tim-v2-2019` reads better and is
  the natural time to do it, but breaks inbound links. Deferred to implementation, where
  the decision is one fixture field plus optional redirects. Recommendation: clean slugs
  with 301 redirects from the old paths.
- **Where contact submissions go.** Stored to the database in this sub-project, with no
  outbound notification. Whether sub-project 2 adds email, an admin inbox view, or both
  is that sub-project's decision.
- **Alumni sourcing and consent.** The alumni list does not exist yet and has no source
  on the current site; the team must supply it. Because entries name real people, each
  needs the same consent consideration as a photograph. The page ships unpublished until
  that list exists.

## Decisions Made

| Decision | Choice | Rationale |
|---|---|---|
| Content storage | DB-backed from day one | Sub-project 3 adds an editing UI rather than migrating every page |
| Visual fidelity | Same brand, cleaner rebuild | Recognizable to returning visitors; maintainable SCSS instead of reverse-engineered GoDaddy CSS |
| Accessibility | WCAG 2.0 AA minimum, enforced | Stated top priority; enforced at schema, build, and test |
| Page scope | All 19 existing pages, plus `/contact`, `/schedule`, `/alumni` | The 11 robot pages share one template and are cheap once the pattern exists; new pages ship unpublished so building them costs nothing if unused |
| Schedule vs. events | One `Event` table, two views | `/schedule` supersedes `/upcoming-events` by filter and presentation, not by duplicating data |
| Contact submissions | Stored to DB, no email in this sub-project | A form that silently fails to deliver is worse than one that visibly stores; SMTP waits for accounts in sub-project 2 |
| Alumni data | Tier 2, never in git | Entries name real people, so the same rule as student photographs applies |
| Scaffolding | Copy altinf structure, port selectively | Familiar shape for the kanban port in sub-project 4; no unrelated code to delete |
| Testing | C++ unit + Playwright e2e + a11y gates | Mirrors altinf; accessibility needs automated protection |
| Assets | Self-host; images out of git | Privacy for student photos; logo swaps without a commit |
| Deployment | Local-only, deploy config stubbed | Cutover is premature until the site is ready to take the domain |
