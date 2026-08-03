# Admin CMS — Design

**Date:** 2026-08-03
**Status:** Approved
**Sub-project:** 3 of 4

## Context

Sub-project 1 recreated the public site and put its content in the database from day one,
specifically so this sub-project would add an editing UI rather than a migration.
Sub-project 2 added accounts, roles and capabilities, so there is now someone to authorize.

This sub-project makes the team self-sufficient: a coach edits the site from a browser
instead of editing JSON fixtures, hand-writing `media/manifest.json`, or reading contact
submissions out of SQLite with a database client.

### What the earlier specs parked here

Both prior designs deferred work to this one, and all of it is in scope:

- **Content editing over the tier-1 tables** — sub-project 1's stated reason for making the
  content model DB-backed from the start.
- **An authenticated view of contact submissions.** Sub-project 1 parked this in
  sub-project 2; sub-project 2 moved it here, on the grounds that it is a
  content-administration screen and belongs with the admin shell this sub-project builds.
- **An `edit_content` capability**, anticipated by sub-project 2's authority model. What
  ships is one capability named `administer_site` — see **Authority**.
- **A real fix for "tier-1 content seeds only once"**, named in `docs/known-issues.md` as
  something sub-project 3 owns.

### What this sub-project is not

- **Outbound email.** Still deferred, still the strongest candidate for the next piece of
  work after this one. The inbox makes submissions readable; it does not deliver them.
- **Attendance, badge-in, task tracking.** Sub-project 4.
- **Member-visible content behind the gate.** `/members` remains the member's own account.
  This sub-project adds an *administrative* surface, not a members' area.
- **Deployment and cutover.** Unchanged: it happens when the team is ready to take the
  domain. But see **The Caddyfile is now load-bearing** — this sub-project adds a
  deployment-time trap that did not exist before.

## Goals

- A coach or admin edits every tier-1 entity — pages, sections, robots, sponsors, events —
  from `/admin`, with history and revert.
- Tier-2 people data and images are editable from the browser without weakening a single
  privacy guarantee the media store currently makes.
- Contact submissions are readable, markable, and deletable by someone with authority,
  rather than only through the database.
- The "delete `northtown.db` to re-seed" instruction is retired, because it was always an
  instruction to destroy every contact submission.
- Every new route passes the same accessibility gates as the rest of the site — and the
  tier-2 renderers that have *never* passed them finally do.

## Authority

One new capability, `administer_site`, held by `coach` and `admin`.

| Role | Capabilities after this sub-project |
|---|---|
| `student` | none |
| `parent` | none |
| `mentor` | none |
| `coach` | `manage_users`, `administer_site` |
| `admin` | `manage_users`, `administer_site` |

`capabilities_for()` gains it in two arms. Nothing else in the codebase learns about roles;
that function remains the only mapping from what someone is to what the code permits.

**One capability, not four.** An earlier draft split this into `edit_content`,
`publish_content`, `manage_media` and `view_submissions`. They collapse to one because
exactly two roles hold them and those roles hold all four identically — the split would
have documented a distinction the code could not demonstrate and no test could exercise.
This is the same call sub-project 2 made when it shipped one capability and said so
plainly. Splitting later is one edit to `capabilities_for()`, which is the property that
authority model was designed for.

**Mentors hold nothing, unchanged.** An earlier draft gave mentors the ability to edit but
not publish, which would have forced a draft/approval workflow. Mentors editing site copy
was rejected: being a mentor is not by itself grounds for changing what the public sees,
the same reasoning sub-project 2 used to keep `manage_users` away from them.

**`coach` and `admin` are now capability-identical, in both sub-projects.** This is a real
consequence and is recorded rather than glossed: today nothing in the code can tell the two
roles apart. They stay distinct because they describe different jobs, and because
sub-project 4 is the likely place they diverge — attendance administration is a coach's
concern, deployment and site configuration an admin's. Until then, the distinction is
descriptive, not enforced, and no test asserts otherwise.

## Design

### Routing and the admin shell

`/admin` is a code-owned route tree, dispatched in `northtown_app::handle_path` through a
new `try_admin_path`, alongside the existing `try_claim_path` and `try_robot_path`. It is
not a tier-1 `Page` row: the surface is large, needs its own sub-navigation, and has no
business appearing in the public nav model.

| Path | Screen |
|---|---|
| `/admin` | Dashboard: unhandled submissions, unresolved asset keys, `NEEDS-INPUT` count, export |
| `/admin/pages` | Page list; `/admin/pages/<slug>` edits the page and its sections inline |
| `/admin/robots` | Robot list and editor |
| `/admin/sponsors` | Sponsor list and editor |
| `/admin/events` | Event list and editor |
| `/admin/media` | Assets, media items, staff, alumni — the manifest-writing screens |
| `/admin/inbox` | Contact submissions |
| `/admin/history` | Revisions across all tier-1 entities, with revert |

**Anything under `/admin` without `administer_site` renders the 404 page**, not a
"forbidden" page. A signed-out visitor probing `/admin` learns nothing about whether the
surface exists. This is the same reasoning as the claim page's single "no longer valid"
response for unknown, expired and spent tokens.

**`admin` joins the reserved-slug list**, and the list itself gets fixed.
`docs/known-issues.md` records that `seed_loader.cpp`'s reserved set is hand-maintained,
duplicates the `--docroot` allow-list which appears in four places, and **has already
drifted once** — `wt-resources` was missing until final review caught it. This sub-project
adds the fourth entry to that list, which is the right moment to stop hand-maintaining it:
`paths.hpp` gains a single declared table of application-claimed prefixes, and the seed
loader derives its reserved set from that table rather than from literals. A unit test
asserts the derived set covers every prefix in the table.

### Preview of unpublished pages

Unpublished pages currently 404 for everyone, which is what lets `/contact`, `/schedule`
and `/alumni` ship dark. A viewer holding `administer_site` instead sees the real page at
its normal slug, with a persistent "Not published — only administrators can see this"
banner rendered above the content.

The e2e assertion that unpublished routes 404 stays valid, because it runs anonymous. A new
assertion covers the signed-in case, so the bypass is tested rather than assumed.

### Module layout

New `src/admin/`, following the shape of `src/auth/`.

| File | Responsibility |
|---|---|
| `admin_shell.{hpp,cpp}` | Sub-navigation, the capability gate, the shared page frame |
| `page_editor.{hpp,cpp}` | Page fields plus its ordered sections |
| `robot_editor.{hpp,cpp}` | Robot fields, specs, awards, asset keys |
| `sponsor_editor.{hpp,cpp}` | Sponsor fields |
| `event_editor.{hpp,cpp}` | Event fields, including the date range |
| `media_editor.{hpp,cpp}` | Assets and media items |
| `people_editor.{hpp,cpp}` | Staff and alumni — tier-2, manifest-backed |
| `inbox_view.{hpp,cpp}` | Contact submissions |
| `history_view.{hpp,cpp}` | Revision list and revert |
| `revision_db.{hpp,cpp}` | The only file that touches `content_revision` |
| `manifest_writer.{hpp,cpp}` | The only file that writes `media/manifest.json` |
| `upload_guard.{hpp,cpp}` | Type sniffing, size caps, metadata stripping |
| `content_export.{hpp,cpp}` | DB → `content/*.json` |

**One hand-written editor per entity type, not a generic CRUD engine.** Two alternatives
were considered. A table-driven engine over field descriptors would be less total code, but
the nine entities are dissimilar enough — a robot has specs and awards, an event a date
range, a staff row an email — that the descriptor language would grow until it was a worse
form library than the `form_field.cpp` this project already has, and `form_field.cpp` is
where the label/`aria-describedby`/error accessibility pattern already lives. A raw JSON
editor would be nearly free to build, but the justification for this entire sub-project is
that a coach should not have to edit JSON.

The chosen shape is more files, but each is small, each maps to one entity, and each is
independently testable under `Wt::Test::WTestEnvironment` — which is what the project's
existing "one renderer per section type" idiom already does.

### Tier-1: the database is authoritative

This is already how the code behaves — `seed_from_directory` returns early on
`page_count() > 0`, and sub-project 1's spec says "a populated database is authoritative".
What changes is the documentation and the tooling, not the seeding logic.

**`--export-content <dir>`**, plus an **Export** button on the dashboard, writes the current
database back out as `content/*.json` in exactly the shape the seed loader reads. A team
that wants a reviewable, diffable snapshot commits one deliberately. This closes the round
trip: fixtures seed the database, the CMS edits it, export produces fixtures again.

**The "delete `northtown.db` to re-seed" instruction is retired** from `README.md` and
`docs/known-issues.md`. It was always a data-loss instruction: it destroys every contact
submission, which `docs/known-issues.md` itself identifies as the only irreplaceable data on
the site. With an editor and an export, nothing needs it.

`content/*.json` stays in the repository as bootstrap fixtures. Deleting it was considered
and rejected: a fresh checkout would have no content, the e2e suite would lose its seed, and
the 35 `NEEDS-INPUT` markers recording what the team still owes would lose their home.

### Revisions

One table, `content_revision`, generic over tier-1 entities:

| Column | Meaning |
|---|---|
| `entity_kind` | `page`, `robot`, `sponsor`, `event` |
| `entity_id` | The row it describes |
| `revision_no` | Strictly increasing per (kind, id) |
| `snapshot_json` | The entity's full state at that revision |
| `actor_id` | Who saved it — id only, never a name |
| `created_at` | When |
| `summary` | Short human-readable description of the change |

**A revision is a whole-entity snapshot, not a field diff.** For a page that means the page
row *and* its sections as one unit, because "revert this page" is the operation a coach
actually wants — reverting a section independently of the page that orders it produces
states that never existed. Snapshots are cheap here: the site's entire tier-1 content is
well under a megabyte.

**Revert writes a new revision** whose snapshot is the old content, so history is
append-only and reverting a revert is just another revert. There is no way to remove history
from the UI.

`actor_id` references `user` by id only, matching the `auth_event` convention from
sub-project 2 — a deleted user's revisions render as "(deleted user)" and retain nothing of
who they were.

**Deleting a tier-1 entity keeps its revisions.** Tier-1 carries no person-identifying data
by the tier rule, so retention is safe. This is precisely why tier-1 can have history and
tier-2 cannot.

Revisions were kept even though no role can edit-without-publishing, so nothing *forces* a
draft workflow. They are justified independently: moving content authority off git-diffable
fixtures gives up history, attribution and revert, and this table restores all three.

### The section-type registry

`Section.type` is currently a string dispatched through a chain in `section_renderers.cpp`,
with the known types listed only in a header comment — which will drift the moment someone
adds a renderer and forgets the comment.

The editor needs to *enumerate* types and know which fields apply, because `schedule`,
`upcoming`, `alumni`, `staff`, `sponsors`, `contact_form` and `members_gate` render from
their own tables and use `heading` alone — they have no `body` and no `asset_key` to edit.
So the list becomes a declared table that the renderer dispatches from and the editor reads.
Same "one declared table" move as the reserved slugs, for the same reason.

**The table declares each field's meaning, not merely its presence**, because one type
overloads a column: `gallery` uses `asset_key` to name an **album**, which it passes to
`media_db::load_album`, not to identify a single asset. An editor that labelled that field
"Asset key" would be actively misleading, and a coach typing a real asset key into it would
get an empty gallery with no error. So the registry carries a per-field label and help text,
and the `gallery` row labels it "Album".

`cards` needs no nested editor: its items come from the Markdown body, exactly as
`render_cards`'s existing comment anticipated.

**A related trap in the sponsor editor.** `sponsors_section.cpp` hardcodes the three tiers
in display order — `Business`, `Foundations`, `Education` — while `Sponsor.tier` is free
text in the fixtures. A sponsor whose tier does not match one of those three strings renders
nowhere, silently. The sponsor editor therefore offers a picker over the declared tiers
rather than a text field, and the tier list moves next to the section-type registry so the
widget and the editor read the same one.

### Editing UX and the no-JS position

The core works without JavaScript, matching progressive bootstrap and both existing forms.
Create, edit, save, delete, reorder and publish are plain form posts. Section reorder is an
ordinal field. Preview is a server-rendered route through `content::markdown_to_html`, which
already exists.

Enhancements layer on where JavaScript is available: live preview and drag-to-reorder. Body
editing is a `<textarea>` of Markdown. There is no WYSIWYG editor.

### Tier-2: the manifest stays authoritative

`media/manifest.json` remains the source of truth. `media::scan` continues to reconcile the
database against it on every start, which is what makes a takedown request actionable. The
CMS becomes a better editor for the file people already hand-edit; it does not replace it.

The alternative — flipping authority to the database and making the manifest an import-only
bootstrap — was rejected because it retires the documented takedown mechanism and moves
minors' data into a store nobody can review by hand. A split model, where the manifest owns
identity and the database owns editable fields, was rejected as two sources of truth for one
row: the exact shape of the "silently did not apply" failure the current design exists to
prevent.

**`manifest_writer` is the only thing that writes the manifest, and it can never write one
that fails to scan.** This matters more than it first sounds. A single error anywhere in the
manifest disables reconciliation for *every* category — so a CMS capable of writing a broken
manifest would be a CMS capable of silently disabling takedowns. A save therefore runs the
full scan validation against the candidate document **in memory**, and refuses with
field-level errors if it would not come back clean. The file is never where a bad document
is discovered.

The write sequence:

1. **Re-read and compare.** If the file changed underneath since the editor loaded it —
   hand-editing is documented, so this is expected rather than exotic — refuse and offer a
   reload. Never clobber an edit made outside the CMS.
2. **Back up.** Copy the current file to `media/backups/manifest-<timestamp>.json`, inside
   the gitignored store, on the same side of the privacy boundary as the manifest itself.
3. **Write atomically.** Temp file in the same directory, `fsync`, `rename` over the target.
   A crash mid-write leaves the old manifest, never a truncated one.
4. **Re-scan.** Run `media::scan` immediately so the derived database and the editor agree
   before the screen redraws.

Output is pretty-printed with stable key ordering, so hand-diffing a backup against the live
file stays readable. **Hand-applied formatting is lost on save** — the accepted cost of
letting the CMS own writes.

Writes are serialised by a mutex. The deployment is single-process, matching the existing
rate limiters' assumption.

### Takedown, and why tier-2 has no revision history

Tier-2 gets **no revision history**. A revision retains what a row used to say, which for
tier-2 means retaining a student's name, an alumni entry, or a photo caption after they have
asked to be removed — quietly breaking the guarantee `README.md` makes in as many words. The
timestamped manifest backups provide rollback without creating a second permanent retention
surface.

**Deleting a person purges the entire backup directory.** Not only the backups naming them —
all of them. A selective scrub is one missed field away from an incomplete takedown with
nothing to make the failure visible, whereas a whole-directory purge cannot fail partially.
The cost is real: rollback for unrelated recent edits is discarded too. The confirmation
dialog says exactly that before the delete proceeds.

The full takedown sequence is: rewrite the manifest without the entry → re-scan, which prunes
their database rows → purge `media/backups/`. Setting `"published": false` remains available
and unchanged for the case where the data may be wanted again.

### Upload

`upload_guard` enforces, in order:

- **Type by magic bytes, not extension.** A `.png` that is not a PNG is refused.
- **A size cap**, applied to the stream, before the file is written.
- **A filename generated from the asset key**, never taken from the client.
- **Alt text required in the same form** — non-empty, not merely non-null. `Asset.alt_text`
  is `NOT NULL`, but `NOT NULL` accepts `""`, and an empty alt is refused at startup by the
  scan. Requiring it at the point of entry means the accessibility gate is never the thing
  that discovers the problem.

The file is written before the manifest entry, so a failure never leaves an entry pointing at
a missing file. An orphaned file with no entry is harmless and is surfaced on the dashboard.

**Metadata stripping.** Phone photos carry GPS coordinates, timestamps and camera serial
numbers. Publishing a student's photograph with home-address-precision GPS attached would be
a worse privacy failure than anything the tier split was built to prevent, and making upload
easy makes it likelier. Uploads are therefore stripped by **copying only image-critical
segments**: JPEG keeps SOI/SOF/DHT/DQT/SOS and drops every APPn; PNG keeps
IHDR/PLTE/IDAT/IEND and drops ancillary chunks.

This is hand-rolled rather than delegated to an image library. Adding libvips or ImageMagick
would strip metadata as a side effect of re-encoding and would enable thumbnails later, but
it is a heavyweight dependency for a project whose entire list is Wt, OpenSSL and libcmark,
and re-encoding loses quality on every upload. The cost of hand-rolling is that it parses
untrusted binary, so it gets fuzz-style unit tests over truncated, malformed and adversarial
inputs — see **Testing**.

### SVG, CSP, and the Caddyfile

SVG remains uploadable, served with a restrictive Content-Security-Policy rather than
sanitised or rejected.

The exposure is narrower than it first appears. `asset_image` renders SVG through
`<img src>`, and SVG loaded that way does not execute script in any current browser. The
real vector is a direct navigation to `/asset/<key>.svg` as a top-level document. Every media
response therefore carries:

```
Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; sandbox
X-Content-Type-Options: nosniff
```

**These headers must be set in two places.** In production, Caddy serves `/media/*` directly
and the request never reaches the application, so a header set only in `media_resource`
would cover development and vanish at cutover. `Caddyfile` gains the same headers.

**The Caddyfile is now load-bearing**, and it is an unwired stub that has never been
exercised — as is the Dockerfile, which `docs/known-issues.md` records as never having been
successfully built. Before this sub-project, a mistake there was a deployment inconvenience.
After it, a Caddyfile that ships without these headers turns an uploaded SVG into a stored
XSS vector on the live domain. This is written into `docs/known-issues.md` as a cutover
blocker, and an e2e test asserts the header is present on an SVG response so the
application-side half cannot regress silently.

The alternatives were rejected as follows: sanitising SVG would make this the only
untrusted-markup parser in the codebase, and XML sanitisers against a script vector are a
well-known way to be almost right; raster-only would have been the narrowest option but
forecloses logo management through the CMS, which is a real use.

### Contact inbox

List, view, mark handled, delete.

**This is the only screen rendering genuinely attacker-controlled text**, and there is a
specific, documented way to get it wrong here. `docs/known-issues.md` records that
`WText::setText()` before `setTextFormat(Plain)` shipped **four times** during sub-project 2:
`WText` defaults to XHTML, so calling them in that order parses the string and runs it
through Wt's XSS filter while still in XHTML mode, silently dropping flagged content from the
*stored* text rather than merely from the render. The inbox is the fifth chance to make that
mistake and the first where the input is hostile by assumption rather than by accident.

Every submission field therefore renders through **one helper that sets the format before the
text**, and a test pins it with a submission containing an actual `<script>` tag, verified to
fail if the ordering regresses.

Submissions are never rendered as Markdown, consistent with sub-project 1's decision that the
only untrusted content in the system never touches the Markdown → XHTML path.

Deleting a submission is a hard delete. It is the same takedown logic applied to the same
kind of request: someone who wrote in asking to be removed should not have their message
retained.

### Transactions

`docs/known-issues.md` names sub-project 3's admin UI as the likely tripwire for a known
defect: the `BEGIN IMMEDIATE` guard on `change_role` and `remove_user` is a one-shot flag
rather than reentrant, so calling either from inside an existing `Wt::Dbo::Transaction` on
the same session silently degrades to a deferred transaction and leaks the flag into the next
call. It fails toward weaker locking rather than a crash, which is what makes it easy to miss.

The CMS wraps multi-entity saves in transactions, so this stops being theoretical.
**Making the guard reentrant is in scope**, rather than relying on a convention that every
future caller remembers to stay top-level.

### CSRF

Unchanged from sub-project 2: protection rests on the session cookie's `SameSite=Strict`.
The admin surface is where state-changing forms concentrate, so the discipline is stated
explicitly — **every mutation is a POST, and nothing destructive is reachable by GET.**

### Accessibility

All seven `/admin` routes join the axe sweep in their **populated** state, signed in as a
coach fixture. As sub-project 2 established for the auth UI, test accounts are not real
people, so they can be created freely in `global-setup.ts` and the tier-2 coverage problem
does not apply to the admin screens themselves.

**The tier-2 coverage hole finally gets fixed.** `docs/known-issues.md` records that staff
cards, alumni cards, the event list with its `<time datetime>` and h3/h4 season nesting, and
gallery `<figure>`/`<figcaption>` have **never** been through axe — they render their empty
state throughout the suite because real people cannot exist in CI — and that `/schedule` and
`/alumni` therefore have **zero** axe coverage. The recorded fix is to have
`global-setup.ts` provision two fixture alumni, two staff and two events, and to add the two
pages to the sweep via a published test-content copy, the pattern already used for
`/contact`.

Two things make this the right sub-project to do it in. This work builds the
manifest-writing machinery that makes provisioning fixture people straightforward. And
`docs/known-issues.md` says to do it *before publishing `/alumni`* — which, after this
sub-project, is a button a coach can press without asking anyone.

Also in scope from the same file: the two axe-found fixes currently pinned **only** by a full
Playwright run — the `members_gate` heading-order fix and the per-row `aria-label` on the
admin role `<select>` — get `WTestEnvironment` tests. The CMS adds many more markup-shape and
attribute-presence facts of exactly that kind, so the cheap C++-level pattern for pinning
them needs to exist first.

### Error handling

| Condition | Behavior |
|---|---|
| `/admin/*` reached without `administer_site` | 404, identical to an unknown path; existence is not disclosed |
| Page slug collides with a reserved prefix | Refused at save with a field-level message naming the prefix |
| Manifest changed on disk since the editor loaded it | Save refused; reload offered; nothing written |
| Candidate manifest would fail validation | Save refused with field-level errors; file untouched |
| Crash during manifest write | Old manifest intact — the write is temp-file-plus-rename |
| Upload fails type sniffing or the size cap | Refused with a message naming the rule; no file written |
| Upload with empty alt text | Refused at the form, before the asset is created |
| Metadata stripping hits a malformed image | Upload refused; the partial file is removed |
| Asset file exists with no manifest entry | Harmless; surfaced on the dashboard as an orphan |
| Revert to a revision whose entity was deleted | Recreates the entity and says so; a new revision records the recreation |
| Export to an unwritable directory | Fails loudly with the path; nothing partially written |
| Two admins editing the same entity | Last write wins, but the losing edit is recoverable from history |

Concurrent tier-1 edits are deliberately last-write-wins rather than locked: at a team of
this size simultaneous editing is rare, and the revision table makes the loss recoverable,
which is the property that actually matters.

## Testing

**C++ unit tests** (Catch2, `:memory:` databases):

- Revision snapshot and revert round-trip, including revert-of-revert.
- Revert of a page restores its sections and their ordering as one unit.
- Export → seed → export is idempotent.
- `manifest_writer` refuses a document that would fail validation, leaving the file untouched.
- Atomic replace: a simulated failure mid-write leaves the previous manifest readable.
- Concurrent-modification detection refuses a save when the file changed underneath.
- Takedown purges the backup directory.
- Metadata stripping over valid, truncated, malformed and adversarial JPEG and PNG inputs —
  it parses untrusted binary, so this is the most important test group in the sub-project.
- Upload type sniffing rejects extension/content mismatches.
- Reserved-slug derivation covers every prefix in the `paths.hpp` table.
- The transaction guard is reentrant and does not leak its flag.
- `capabilities_for()` gains `administer_site` for exactly `coach` and `admin`.

**Widget tests** via `Wt::Test::WTestEnvironment`, following `tests/test_staff_section.cpp`:
each editor renders only with `administer_site`; the inbox renders submission text as plain
text with a `<script>` tag present in the fixture; the section-type registry drives which
fields the page editor shows, and a `gallery` section's `asset_key` field is labelled
"Album"; the sponsor editor offers exactly the tiers `sponsors_section.cpp` renders, so a
tier that would display nowhere cannot be entered. Plus the two retroactive pins named above.

**Playwright e2e:**

- Full cycle: sign in as coach → edit a page → publish → verify the public route.
- Upload → the image renders on a public page.
- Takedown: delete a staff entry → the person is gone from `/frc` without a restart, because
  the write re-scans immediately. The survives-a-restart half is a unit test over
  `media::scan`, since restarting the server mid-suite is not worth the fixture complexity.
- `/admin` 404s for a signed-out visitor and for a signed-in mentor.
- An unpublished page 404s anonymous and renders with the banner for an administrator.
- Media responses carry the CSP and `nosniff` headers, asserted on an SVG response.
- The core editing flow with JavaScript disabled, matching the existing contact-form spec.

**axe-core** across all seven `/admin` routes populated, plus `/schedule` and `/alumni` with
the new fixture people and events.

**Per `CLAUDE.md`, every test above is verified by deleting the code it covers and confirming
the test fails.** That instruction exists because earlier rounds of this project shipped tests
that passed against broken code. This sub-project's manifest writer and metadata stripper are
places where a test that passes against broken code costs a privacy guarantee, not a bug.

## Documentation deliverables

- **`README.md`** — how to reach `/admin` and what it can do; the export command; removal of
  the "delete `northtown.db` to re-seed" instruction; a note that hand-editing
  `media/manifest.json` still works and that the CMS will detect it.
- **`docs/known-issues.md`** — retire the tier-1 re-seed entry, the tier-2 axe-coverage hole,
  the reserved-slug drift entry, the `BEGIN IMMEDIATE` reentrancy entry, and the two
  axe-only-pinned fixes. Add: the Caddyfile CSP requirement as a cutover blocker, the
  backup-purge tradeoff, last-write-wins on concurrent edits, and anything this sub-project
  defers.
- **`CLAUDE.md`** — the reserved-slug list gains `admin`, and the note that the list is
  hand-maintained is replaced by a pointer to the declared table.

## Milestones

1. Admin shell, `/admin` routing, `administer_site`, reserved-slug derivation, reentrant
   transaction guard.
2. Section-type registry; page and section editor; `content_revision` and revert.
3. Robot, sponsor and event editors; `--export-content` and the dashboard export.
4. Contact inbox.
5. `manifest_writer`, tier-2 editors, backups, takedown purge.
6. Upload: type sniffing, metadata stripping, CSP headers in `media_resource` and the
   `Caddyfile`.
7. Tier-2 axe fixtures, full e2e and axe coverage, documentation.

Risk lands late on proven foundations. Milestone 1 establishes the gate before there is
anything behind it worth reaching. Tier-1 editing (2–3) comes before tier-2 (5–6) because
tier-1 mistakes are recoverable from revisions and tier-2 mistakes are privacy failures.
Upload is last of the functional work because it is the only place the system accepts a file
from a browser.

## Open Questions

- **Whether uploading should record a consent affirmation.** Sub-project 1 flagged that any
  photograph of a student warrants a consent check before entering even the uncommitted media
  store, and browser upload makes that step easier to skip than the current
  `provision-media.sh` inventory does. A required affirmation on the upload form, recorded in
  the manifest entry, is cheap. Whether it is meaningful — or just a checkbox people tick —
  depends on how the team actually handles consent, which is not known from here.
- **Whether `/upcoming-events` should be retired by the CMS.** Sub-project 1 planned for
  `/schedule` to supersede it, with `/upcoming-events` becoming a 301 rather than a 404 since
  it is an indexed URL. The CMS makes unpublishing a page a button press, so a coach could do
  the first half without the redirect. Whether the editor should refuse to unpublish a page
  with inbound links, or merely warn, is a decision to make when the redirect table is next
  touched.
- **How many revisions to keep.** Unbounded is correct at this scale and simplest to reason
  about. If the table ever needs pruning, pruning by age is safe precisely because tier-1
  carries no person-identifying data — but nothing here needs to decide that now.
- **`--create-admin` still has to run on the host**, unchanged from sub-project 2, and the
  Dockerfile is still unverified. This sub-project makes that more visible rather than less:
  everything it builds is reachable only by someone who already has an account.

## Decisions Made

| Decision | Choice | Rationale |
|---|---|---|
| Scope | Tier-1 editing, tier-2 editing, upload, and the contact inbox, in one spec | They share one shell, one capability and one set of accessibility gates; splitting would design all three twice |
| Capability | One, `administer_site` | Exactly two roles hold it and they hold it identically; a four-way split would document a distinction no test could exercise |
| Mentors | Still hold nothing | Being a mentor is not grounds for changing what the public sees, the same line sub-project 2 drew for `manage_users` |
| Admin surface | Code-owned `/admin` route tree | A large surface with its own sub-nav has no business in the public page model; in-place editing would put admin code on every public route |
| Unauthorized `/admin` | 404, not 403 | Existence is not disclosed, matching the claim page's single-response design |
| Tier-1 authority | Database, with fixtures as bootstrap plus an export | Makes explicit what the code already does; retires an instruction that destroyed contact submissions |
| Tier-2 authority | Manifest stays authoritative; the CMS writes it | Every documented privacy and takedown guarantee survives unchanged |
| Editor construction | One hand-written editor per entity | A generic engine would become a worse form library than `form_field.cpp`, where the accessibility pattern already lives |
| Revisions | Whole-entity snapshots, append-only, tier-1 only | Restores the history, attribution and revert that moving off git-diffable fixtures gives up |
| Tier-2 history | None; timestamped manifest backups instead | A revision table would retain a removed person's data and silently break the takedown guarantee |
| Takedown backups | Purge the whole backup directory | A selective scrub is one missed field from an invisible failure; a whole-directory purge cannot fail partially |
| Section types | A declared table | The editor must enumerate them and know which carry a body; the header comment would drift |
| Reserved slugs | Derived from one table in `paths.hpp` | The hand-maintained list has already drifted once, and this sub-project adds the fourth entry |
| No-JS | Core works without it; enhancements layer on | Matches progressive bootstrap and both existing forms |
| Upload metadata | Hand-rolled segment stripping | GPS on a student photo is a worse failure than the tier split prevents; an image library is heavyweight for three existing dependencies |
| SVG | Allowed, with CSP and `nosniff` on every media response | `<img src>` does not execute SVG script; a sanitiser would be the only untrusted-markup parser in the codebase |
| Caddyfile | Now carries security headers, and is a cutover blocker | Caddy serves `/media/*` directly in production, so an application-only header vanishes at cutover |
| Concurrent tier-1 edits | Last write wins | Rare at this size, and the revision table makes the loss recoverable |
| Contact submissions | Hard delete | The same takedown logic as every other person-identifying record on the site |
