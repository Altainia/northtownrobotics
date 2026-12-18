# Known Issues and Limitations

Started at the end of sub-project 1 (the public site recreation) and carried forward through
sub-project 2 (accounts and roles) and sub-project 3 Part A (the tier-1 admin CMS), each of
which added its own entries rather than starting a second file. Everything here is
deliberate, deferred, or unverified — nothing listed is a surprise, and nothing here blocked
a merge. The point is that the next person, including future-you, should not have to
rediscover any of it.

Entries are retired when the thing is actually fixed, not when it is planned to be. Three
retired in sub-project 3 Part A: the hand-maintained reserved-slug list, the non-reentrant
`BEGIN IMMEDIATE` guard, and "delete `northtown.db` to re-seed". Sub-project 3 Part B retires
three more: the tier-2 axe-coverage hole and the two axe-only-pinned fixes it names, and
"contact submissions have no admin view" — each is rewritten in place below to say what closed
it, rather than deleted silently. Sub-project 4 Part B retires two more the same way: the
assignment purge bypassing the version guard, and a no-op save bumping the version regardless.

Sub-project 7 (task attachment review) retires one and rewrites it rather than deleting it:
"there is no attachment takedown UI, and one attachment-holding member's departure leaves their
files on disk" — retired because the screen exists, and rewritten because the entry had named
the wrong subject. See "A takedown is about who is *in* a file" in the Attachments section.

The accessibility-gate work retires two more and rewrites both in place: "the standing
accessibility gate never renders this form" and "…never renders the digest control either". The
e2e suite now runs mail-configured, and a second sweep — `e2e/specs/a11y-states.spec.ts` — scans
named page *states* alongside the route sweep. Turning mail on for the suite also exposed — and this
branch fixes — a real no-JS defect on `/members`, whose entry stays open for the part
`formnovalidate` does not close. See "The state registry" and "Two forms, one HTML form" below.

Design rationale lives in commit messages and code comments rather than here; this file is
only the things that are *not* obvious from reading the code.

---

## What the accessibility gates do and do not cover

The README says accessibility is enforced by three gates. That is true, and the boundaries
are worth stating precisely, because a green suite is easy to over-read.

**Gate 1 — `ensure-contrast()` at SCSS compile time. It corrects; it does not fail.** This
file and `README.md` both said "a failing pair breaks the build" until this branch, and that
was never true. `resources/scss/_contrast.scss` contains exactly one `@error`, in `_to-px`,
for a size given in a unit other than `px`/`pt`. Nothing is ratio-triggered. When a pair
falls short, `ensure-contrast` binary-searches the smallest lightness change that clears the
threshold and returns *that* — and when even pure white or black cannot reach the ratio,
`_adjust-lightness` returns the extreme as a documented best-effort and compilation
continues. `docs/style-guide.md` §8 has always described this correctly; the two summaries
contradicted it.

Verified rather than reasoned about: dropping a tint below 4.5:1 compiled without complaint,
emitted a self-corrected `rgb(127.75, 76.84, 0)`, and `contrast_css` still passed — because
what reached the CSS was the corrected value, not the one that was written.

So what gate 1 proves is that no pair routed through `emit-contrast-pairs` reaches the
stylesheet below its ratio *unless the ratio was physically unreachable*. What it does not
prove: that the palette you wrote is the palette you got (a bad pair is silently repaired,
not reported), that an unreachable pair was caught (gate 2 catches that one), or that the
pair is applied to text of the size it was computed for.

**Gate 2 — `tests/js/test_contrast.mjs` over the compiled CSS.** Proves gate 1's output
survived compilation, and that the pair *set* has not silently shrunk. This is the gate that
actually fails a build over a ratio, and the only one that catches the unreachable-pair case
gate 1 lets through. It cannot see any rule that does not go through `emit-contrast-pairs`.

Gates 1 and 2 are only as strong as the discipline that no raw hex appears outside
`_variables.scss`. That currently holds — it was verified at merge — but nothing enforces it.
A `color: #957acc` written directly into a component rule tomorrow would be invisible to both.

**Gate 3 — axe-core across every route in the e2e suite, AND across a registry of named page
states.** This is what closes the raw-hex gap and the wrong-text-size gap, because it inspects
rendered, computed colour.

It is two sweeps, not one, and the split matters. `e2e/specs/a11y.spec.ts` scans every published
route; `e2e/specs/a11y-states.spec.ts` scans named *states* — a form that only renders when mail
is configured, a QR that only exists after a mint, an editor, an open dropdown. The route sweep
alone missed five controls in a row, each rendering on a route it did visit in a state it never
produced. Both sweeps assert something before the scan counts, because axe reports nothing at all
about an absent element — but they assert different amounts, and the difference matters:

- **Every route** asserts its own `<h1>` matches the heading `e2e/routes.ts` declares for it, so a
  route that quietly started 404ing, or resolved to the wrong page, cannot report a green scan.
- **`/members` alone, among the routes,** additionally asserts specific controls (`.reset-form`,
  `#reset-username`, its `label[for=…]`, `#reset-request`). No other published route has a
  control list; `requiredControls` exists so adding one is a line.
- **Every registered state** asserts its full control list, and asserts each is *visible*, not
  merely present.

What none of them assert is that a page has **content**: `/schedule` and `/alumni` render their
headings whether or not `global-setup` provisioned a single event or alumnus, so an empty tier-2
renderer still passes the route sweep. Populated scans exist for the admin and task surfaces
(`admin.spec.ts`, `tasks.spec.ts`); the public tier-2 routes are scanned as `global-setup` leaves
them. And gate 3 does not prove that any *unregistered* state is accessible at all; see "The state
registry — what it closes, and what it does not".

### The tier-2 axe-coverage hole — CLOSED by Task 17 (sub-project 3 Part B)

**Tier-2 rendering paths are now scanned axe-populated.** Tier-2 data — alumni, staff, media
items, events — still cannot exist in a *committed* fixture, because keeping it out of version
control is the entire point of the tier split; what changed is that `e2e/global-setup.ts` now
provisions fixture staff, alumni, media items and events into the scratch database each test
run builds, and separately stamps a published test-content copy in which `/contact`,
`/schedule` and `/alumni` are `"published": true` for that run only — the pattern this section
used to recommend, applied. Every renderer that used to scan empty now scans populated:

- the staff cards on `/frc` (`<h3>`, role, `mailto:` link)
- the alumni cards
- the event list, its `<time datetime>`, and the h3/h4 season nesting
- gallery `<figure>` / `<figcaption>`

`/schedule` and `/alumni` went from **zero** axe coverage to covered. **Zero violations were
found** once these renderers ran populated — the gap was coverage, not a defect that had been
hiding behind it.

**This closes the test-suite gap. It does not publish these pages.** The *committed*
`content/pages.json` still ships `/schedule`, `/alumni` and `/contact` with
`"published": false` (verified directly against the file as committed). The published state
axe scans exists only in the scratch content copy `global-setup.ts` writes under a temporary
`--approot` for the test run, discarded with the test database afterward. Whether to actually
publish `/schedule` and `/alumni` on the live site is still a content decision nobody has made.
`routes.spec.ts`'s unpublished-route assertion did not lose its subject when `/schedule` and
`/alumni` moved into the published sweep: a fixture page `e2e-draft-gate`, seeded
`"published": false` and used nowhere else, took over that role.

**One thing axe does not, and cannot, flag: `staff_section.cpp`'s `mailto:` link text is the
raw email address, not the person's name.** Found while populating these renderers for the
first time, and left deliberately — axe's `link-name` rule is satisfied by any non-empty link
text, so this is invisible to gate 3, and the rule for this task was to fix what axe flags
rather than expand scope. Still a real UX smell, listed here so it isn't rediscovered as new.

**Partial mitigation, unaffected by this closure:** `tests/test_staff_section.cpp`,
`test_alumni_section.cpp`, `test_sponsors_section.cpp` and `test_schedule_section.cpp` still
pin heading levels, ordering and link rendering at the C++ level, using
`Wt::Test::WTestEnvironment`. They still cannot see contrast, computed colour, or ARIA
validity — that is what the axe sweep is for, and it now reaches this code too.

**This does not extend to the auth UI**, unchanged from before: the account panel, the
per-row role picker, and the claim page render real, populated markup under axe because the
accounts that drive them (a claimed member, a coach) are test fixtures created for the suite,
not tier-2 data. `e2e/specs/members.spec.ts` signs in and scans those signed-in states
directly (and `e2e/specs/accounts.spec.ts` the account table and its Manage popup, which the
layout overhaul moved from `/members` to `/admin/accounts`).

**Nor did it, until now, extend to the admin CMS.** `/admin/media`, `/admin/media/people` and
`/admin/inbox` are all now in `e2e/specs/admin.spec.ts`'s axe sweep too, scanned populated by
the same fixtures — a filed submission for the inbox, the tier-2 fixtures for the two media
screens. Adding `/admin/media` found a real violation on first scan: see the upload-iframe
entry under [Tier-2 editing and media upload](#tier-2-editing-and-media-upload-sub-project-3-part-b)
below.

**The two axe-only-pinned fixes — CLOSED by Task 16.** Commit `7bc5425` promoted two sibling
headings from `<h3>` to `<h2>` — "Sign-in methods" in `members_section.cpp` and "Accounts" in
`user_admin_widget.cpp` — and a per-row `aria-label` was added to the admin role `<select>` in
the same widget. All three were real regressions axe caught during review, with no C++-level
test that would fail if any of them regressed again. All three are now pinned:
`tests/test_members_section.cpp` ("the account panel's sign-in methods heading is an h2, not
an h3") covers the first heading; `tests/test_user_admin_widget.cpp` covers both the second
heading and the `aria-label`. Each heading assertion checks that an `<h2>` is present *and*
that no `<h3>` appears anywhere in the render, not merely that some `<h2>` exists somewhere
else on the page. This entry stayed open until every half was pinned, deliberately — retiring
it after only one of the two headings was covered would have converted a known gap into an
unknown one. (The layout overhaul removed `user_admin_widget` and its test. The account list is
`/admin/accounts` now, whose one `h1` is "Accounts" and whose table has a caption; each Manage
popup holds one account's role select, labelled "Role", so the per-row `aria-label` went with the
rows. `tests/test_accounts_view.cpp` and `tests/test_account_manage.cpp` cover them, and the
signed-in sign-in heading is My account's "Signing in" card.)

**The skip link's `href` goes stale on internal navigation, and the residual is narrower than
that sounds.** `site_shell` builds it once per `WApplication`, as
`Wt::WLink{"#main-content"}` — but Wt does not emit that string. A `WLink` of type `Url` goes
through `WApplication::resolveRelativeUrl()` at render time, and in a served session that returns
a **fully resolved absolute URL** built from the address the SESSION STARTED at: load `/frc` and
the attribute reads `http://localhost:9120/frc#main-content`. `site_shell` is constructed once and
only `content()` is cleared and refilled, so after an internal navigation to `/sponsors` the
attribute still says `/frc`. Measured, in a browser, on this branch.

**What it does NOT do is send anyone to the wrong page**, and an earlier draft of this note said
it did. `resources/js/nav.js`'s `wireSkipLink()` calls `preventDefault()` and focuses
`#main-content`, and the anchor element itself survives internal navigation (same DOM id before
and after — measured), so the listener survives with it. Activating the link does exactly what it
should: URL unchanged, `document.activeElement` is `main-content`. **A session without JavaScript
is unaffected entirely** — every navigation there is a full page load that rebuilds the shell, so
the served href is always current. Nothing about the keyboard or screen-reader path this control
exists for is broken, which is why no accessibility gate sees it and why it is recorded here
rather than fixed under time pressure.

**The residual is copy-link and open-in-new-tab.** Both hand the browser the *attribute*, with no
click handler involved, so a scripted session that has navigated internally offers the address it
started at. That is the whole of the defect.

**Two fixes were attempted and both failed; the negative results are the useful part.**

1. *Re-resolve the same `WLink` on `WApplication::internalPathChanged()`.* Cannot work even in
   principle: `resolveRelativeUrl` resolves against a **per-session base URL** fixed at session
   start, so re-resolving inside one session always returns the same string. Confirmed by loading
   `/frc` directly (`.../frc#main-content`) versus reaching it internally (`.../#main-content`).
2. *Recompute the href from `bookmarkUrl(internalPath())` on every navigation.* This works under
   `Wt::Test::WTestEnvironment` — the rendered href becomes `frc#main-content` — and has **no
   effect in a served session**, by two different routes into it. Driven from a
   `WApplication::internalPathChanged()` connection made in `site_shell`'s constructor, the slot
   is **never called**: the connection is provably made (the application pointer is non-null and
   `connect()` runs for every session, both verified by instrumenting the constructor) and the
   signal is provably emitted (`northtown_app`'s own slot on that same signal is the whole of
   routing), yet the slot does not run. Driven instead from `site_shell::set_active()` — which
   `northtown_app` calls on every branch of every dispatch, so it definitely runs — the href
   still does not change. Why Wt behaves this way was not established.

So a fix is **not** the one-line change it looks like, and anyone picking this up should budget
for Wt-internals archaeology rather than an afternoon. A third route not yet tried: have
`nav.js` normalise the attribute to the literal `#main-content` once at startup, leaving the
browser to resolve it against `document.baseURI`, which does track `pushState` (verified: no
`<base>` element is emitted, and `document.baseURI` follows the internal path). That would fix
copy-link and open-in-new-tab for scripted sessions and change nothing for unscripted ones. It
would be wrong in Wt's *fragment*-based internal-path mode, where the path lives in the `#` slot
itself — a mode no current browser reaches here, since every session negotiates `htmlHistory=true`.

**Nothing tests any of this**, in either direction. The stale href was found only because
`admin.spec.ts`'s `adminLinkTargets` helper counted the skip link as a link into the admin
surface after an internal navigation; that helper now excludes it by class, which removes the
symptom from the test and leaves the defect exactly where it was.

---

## Operational behaviour worth knowing before you need it

**Every password hash has its own salt, and `BCryptHashFunction::compute` must never make one.**
Wt's `compute(password, "")` pads a short salt with `'A'`s, so every hash it made had the salt
`OSD/OSD/OSD/OSD/OSD/OO`: two people with the same password had the same hash, and a copy of the
database could be attacked all at once. Hashes go through `auth::hash_password`
(`src/auth/password_hash.hpp`): 16 bytes from OpenSSL's `RAND_bytes`, hashed by libxcrypt's
`crypt_gensalt_rn` / `crypt_rn`, which take the salt as bytes with a length (Wt's `compute` copies
it with `strncpy`, so a zero byte would end it). `verify` is still what checks one. A development
database from before this (2026-11-26) is recreated, not rehashed: the sign-in rehash is gone.

**Tier-1 content seeds only once.** `content/*.json` is read only when the database has no
pages. Editing a fixture and restarting does nothing on an existing database. The server says
so at startup (`content: database already seeded; fixtures not re-read`).

This used to end "the only way to re-seed is deleting `northtown.db`, which also deletes
every contact submission". **That is no longer the answer, and it never should have been
one:** contact submissions are the only irreplaceable data on the site. Edit content through
`/admin` on the running site, and use `--export-content <dir>` (or the dashboard's **Export
content** button) to write the result back to `content/`. The database stays where it is.

**An export is not a backup.** It covers tier-1 content only — pages, sections, robots,
sponsors, events. Accounts, contact submissions and the tier-2 media store are deliberately
not in it (a tier-2 export would put student names and photo captions in the repository,
which is the one thing `media/` exists to prevent). Backing up `northtown.db` is still the
only way to protect the contact submissions.

What is still true: a fixture edit made by hand, on a database that already has content, is
read by nothing. The fixtures are a seed and a snapshot format, not a live source. Editing
one on an existing database and expecting the site to change is the mistake this note is
about — the CMS is the live source now.

**The first `--export-content` run after this branch produces a huge diff that is almost
entirely formatting.** The exporter writes normalised JSON — its own key order, its own
indentation, and an `"entity_kind"` discriminator the hand-written fixtures never carried —
so diffing its output against `content/*.json` as committed shows nearly every line changed
even when no content did. Do not read that diff as content loss. The quick check is the
`NEEDS-INPUT` count: `grep -rc NEEDS-INPUT content/` before and after should agree (35
markers today). After the first export lands, subsequent exports are byte-stable and the
diffs are real.

**A sponsor's Website is stored only as a web address.** The public Sponsors page draws it as the
href of the sponsor's name, and Wt passes an href through as written, so a `javascript:` one would
run on the site's origin when a visitor clicked it (the production CSP allows `'unsafe-inline'`
script), and a bare `acme.com` resolved against this site and showed its 404. The editor now stores
`links::website_from` of what was typed: an http(s) address as is, a bare domain with `https://` in
front, nothing for nothing; anything else is a field error. The Sponsors page draws a link only for
`links::is_web_address`, so a value saved before the check shows the name without a link until it is
corrected. Markdown copy has its own guard (cmark's safe mode, below); this field never went through
it.

**A robot's slug and its Gallery move together.** The Gallery on `/robots/<slug>` is the media
album named by the slug, so renaming the slug used to leave every photo behind in the old album, on
no page, while the editor said "Saved." The robot editor's Save and a History revert now move the
album with the slug (`admin::move_robot_album`, after the robot is written), and refuse the change
first when the new slug's album already holds photos (`robot_album_move_refusal`), since moving in
would merge two galleries. The robot (`content_db`) and the album (the manifest) are two stores and
two writes: if the manifest cannot be saved after the robot was, the screen says the photos stayed
in the old album, and its page shows no gallery until its slug is changed back. (Media no longer
moves a photo between albums: the album editor removes it from one and adds it to another.)

**Upcoming Events compares wall time with wall time.** An event's `starts_at` is the wall time its
editor typed, with no zone, and the "upcoming" list used to compare it with UTC's clock: in Chicago
an evening event dropped off the list about five hours before it started. `make_schedule_section`
now turns "now" into the wall time in `attendance::team_zone()` before comparing. With no
`NORTHTOWN_TIMEZONE` set it compares with UTC's wall clock, as before, so that setting matters to
the public schedule too. An event leaves the list when it ends (`content::event_end`: its end time,
else the end of its last day), and between its start and its end it is under "Happening now". An
event with only a start time is "on" until midnight, since the schedule has nothing else to go by.

**Concurrent tier-1 edits are last-write-wins, silently.** Two administrators with the same
page open both save; the second save overwrites the first with no conflict detection, no
version check and no warning. This is a real risk at this team's scale only because "two
coaches editing during the same meeting" is exactly the usage pattern.

**The losing edit should be recoverable from `/admin/history`** — and be clear about which
half of that is verified. *Tested:* every save snapshots the whole entity before writing,
and reverting to a snapshot restores it; both have direct unit coverage. *Inferred, never
executed:* that the two compose, so that the specific snapshot taken by the winning save is
the losing edit's state and reverting to it recovers that edit. **No test opens the same
entity twice and races two saves, and the recovery has not been performed end to end even
once.** The composition is sound on inspection — the snapshot is of the pre-write state, so
it is by construction whatever the loser wrote — but the first person to need this will be
the first to try it.

Recovery is in any case a manual read-and-revert, not a merge: whoever notices has to read
the history and decide which version wins.

**Revisions are unbounded.** Nothing prunes `content_revision`; `revision_db` has no delete
path at all, only append and read. Every save of every page, section, robot, sponsor and
event accumulates forever. Harmless at this site's edit rate for years, and pruning by age
would be *safe* here in a way it usually is not — tier-1 snapshots carry editorial copy
only, no person-identifying data, and the actor is recorded by id — but nothing prunes
today, so treat unbounded growth as the current behaviour rather than an oversight someone
already handled.

**Creating content records no revision. Only saves and deletes do.** All four list screens —
**New page**, **New robot**, **New sponsor**, **New event** — write the row and return, with no
`revision_db::record` call anywhere in the create path. So `/admin/history` shows a robot's
first *edit* and never its creation, and the entity's oldest revision is a snapshot of the
generated placeholder ("Untitled robot", `new-robot`), not of nothing. Nothing is lost by
this — creation is the one operation whose "before" state is empty — but the history is not
the complete audit trail it reads as, and "who added this and when" is a question it cannot
answer.

**Deferred rather than merely absent**, and the reason is a real design question that was not
worth guessing at: *what does reverting a creation mean?* The honest answer is "delete the
entity", which is the one thing `admin::revert_to` deliberately refuses to do — it restores
content into an existing row and never removes one. So a
creation revision would either need a Revert button that deletes (a destructive action behind
a control whose whole promise is that it undoes destruction), or a permanently greyed-out row,
which is a history entry that exists only to say it cannot be used. Both are worse than the
gap until someone decides which. Deferred through Task 10 → Task 13 in sub-project 3 Part A
and never landed; this note exists because it was deferred three times without being written
down anywhere.

**A deleted page, robot, sponsor or event can be restored** from `/admin/history` (its **Restore**
button), under its original id, with a page's sections; the restore is itself recorded. The slug
rules apply as they do to a revert, and a deleted entity excludes nothing from the uniqueness check,
so if something took the slug after the deletion the restore is refused until that other content is
renamed. `revert_error::id_taken` is defence in depth: the content tables declare `AUTOINCREMENT`
and never hand a deleted row's id back out (which also means `delete_page`'s comment about orphaned
sections reappearing "under whatever page next takes that id" is wrong).

**Every kind has drafts (sub-project 14).** A page's, robot's, sponsor's or event's edits are a
saved draft until someone with `administer_site` publishes them, and an item that is Not on site is
the ordinary 404 (a robot), or left out of Sponsors, the schedule and Upcoming Events. A History
revert restores the content but keeps the item's current Live / Not on site, so it cannot put an
item back on the site; an item restored after deletion comes back Not on site. See "Drafts for
robots, sponsors and events" at the end of this file.

**A sponsor's order is the Sponsors list's, live and outside drafts** (spec
`2026-12-15-sponsors-drag-document-headings-design.md`, Part 1), as a page's place in the menu is the
Pages list's. A drag or Move up / Move down rewrites the tier's `sort_order` at once and records
"Reordered the sponsors" in History with no Revert; Publish and a History revert keep the stored order
(`content_db::update_sponsor` ignores the order it is handed), and a sponsor whose published or
reverted tier changes goes to the end of its new tier. A sponsor moves only within its tier: moving it
to another tier is still an editor change through review. An old draft or working copy that still holds
a `sort_order` has it ignored, so the order a sponsor showed before this change is kept, but a draft
saved before it and published after it no longer changes the order it named. A sponsor restored after
deletion comes back with the order its snapshot held, which may tie with another's (the name, then the
id, breaks the tie) until the list next moves a sponsor in that tier.

**A documents heading's fold is kept only for the open tab** (spec
`2026-12-15-sponsors-drag-document-headings-design.md`, Part 2). Every heading on `/admin/documents`
starts open; a heading folded in the browser is reported to the server and drawn folded by every
rebuild of that screen, but a reload, another tab or the next visit opens them all again (a non-goal:
nothing is stored). A heading added, moved by its Move up / Move down or receiving a document (a move,
or an edit that changes its heading) is drawn open even when it was folded; a dragged heading keeps its
fold. A folded heading takes no document dropped by a drag: the drag passes over it and the keyboard
skips it, so a document goes into it once it is opened, or by Move up / Move down. A heading's drag is
refused ("This list changed since it was shown. Nothing was moved.") only when the headings drawn either
side of where it was dropped were deleted or reordered since; headings added since refuse nothing.
Without JavaScript the folds still open and close (a native `<details>`), but nothing is reported, so a
post draws every heading open again. Two things a screen reader meets: the heading's controls (its grip,
Rename…, Delete…, Move up and Move down) come **before** its `h2` in reading and Tab order, because they
float beside the summary and a control may not sit inside it (each one's name carries the heading's title,
"Rename… Forms", so it is not anonymous out of context); and the `h2` sits inside the `<summary>`, which
some screen readers (VoiceOver, JAWS) expose as a button and may not list in their headings list, though
the section is still a region named by it. Both are in the screen-reader hand checks.

**Any manifest error blocks all tier-2 reconciliation.** Removing someone from
`media/manifest.json` removes them from the site — that is how a takedown is honoured. But
pruning is deliberately all-or-nothing: a single error anywhere (one asset whose file is
missing, say) disables reconciliation for every category, so a malformed manifest can never be
mistaken for "everything was removed". The server prints an explicit
`reconciliation SKIPPED …` line when this happens. **If you are processing a takedown request
and see that line, the takedown did not apply.** Fix the error and restart.

**CUTOVER BLOCKER: the media CSP/nosniff headers are set in two places and must stay in
step.** The media store accepts uploaded SVG, rebuilt by `media::clean_svg`, and serves it —
but sanitising untrusted SVG XML against a script vector is the well-known way to be almost
right, so the cleaner is not what keeps it safe. Every served SVG is made inert instead:
`Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; sandbox`
plus `X-Content-Type-Options: nosniff` on every media response — not only SVG ones, and not
only 200s. In development `src/media/media_resource.cpp` sets both headers as the first two
statements in `handleRequest`, before either of its two 404 early returns, precisely so that
"every response" includes the not-found path too; an earlier draft of this fix set them only
on the success path, which was safe only because the 404 body is the fixed literal
"Not found" and never reflects request input, and would have silently reopened the moment
that body became more informative. In production Caddy serves `/asset/img/*` straight from
disk — the request never reaches `media_resource` — so the `Caddyfile`'s
`handle_path /asset/img/*` block carries an identical copy, and Caddy's `header` directives
already apply regardless of status, so the file-served 404 was never affected by this gap.
A `Caddyfile` that ships without its copy turns an uploaded SVG into a stored XSS vector on
the live domain, the moment someone navigates to `/asset/img/<key>.svg` as a top-level
document rather than loading it through `<img src>`. **Not verified by any C++ unit test**:
`Wt::Http::Response`
in 4.13.1 (and unchanged in 4.15.0) exposes `addHeader()` but no reader, and its constructor is private and friended
only to `Wt::WResource` and `Wt::WebSession` — not to subclasses — so test code cannot even
construct one to inspect. `Wt::Test::WTestEnvironment` only fakes *incoming* request state
for widget tests, not outgoing resource headers. The application-side header is pinned at the
end-to-end layer instead: `e2e/specs/assets.spec.ts` asserts both headers, with their exact
values, on a real SVG **200 and a 404** — the 404 case exists specifically because an earlier
draft of the app-side fix set the headers only on the success path. **The `Caddyfile` copy has
no automated coverage at all** — Caddy is never started anywhere in this project's test suite
— so confirm it by hand after touching either file, and treat any change to the CSP string as
a change to both files in the same commit.

~~**The Dockerfile is unverified.**~~ **CLOSED: it builds, runs, and serves.** It had never been
built once; doing so found four defects, every one of which was fatal to a deployment and none
of which was visible by reading it:

- **There was no `.dockerignore`, so `COPY . .` copied `media/` — the student photographs —
  into the build stage**, directly contradicting the Dockerfile's own comment that the media
  store "is never baked into the image". It also copied the host's 860 MB `build/` tree, whose
  `CMakeCache.txt` records absolute host paths, which the container's `cmake` then refuses
  outright. The context is 26 MB with the file, ~950 MB without.
- **`libssl3` does not exist on Ubuntu 24.04.** The `t64` transition renamed it `libssl3t64`,
  so the runtime stage's `apt-get install` failed.
- **The image built the entire test suite.** `add_subdirectory(tests)` was unconditional and
  Ubuntu packages no Catch2 3, so configure cloned Catch2 from GitHub and the build produced
  sixty test binaries the runtime image never runs. `NORTHTOWN_BUILD_TESTS` (ON by default,
  OFF in the image) is the fix.
- **The deployed site served its 404 page for every URL, including `/`.** `main.cpp` reads
  fixtures from `<approot>/content` and there is no `--content-dir` flag, but the Dockerfile
  copied them to `/app/content`. Nothing ever seeded. Baking them into `/app/data/content`
  instead would not fix it either: the approot is a `VOLUME`, and a bind mount — the normal
  production choice — shadows whatever the image put there. `docker-entrypoint.sh` seeds the
  volume from a pristine `/app/content-seed` when, and only when, it has no content of its own.

Verified against a running container, not by inspection: `/` and `/robots/tim-2016` return 200,
`/css/northtown.css` returns 200, and **`/wt-resources/themes/default/wt.css` returns 200** —
the exact failure the Dockerfile's own comment warned about. A restart re-seeds nothing and the
database persists. `/contact`, `/schedule` and `/alumni` 404 correctly (they ship unpublished;
the e2e suite publishes them in its own copy), as does `/tasks` for a signed-out visitor.

**The image no longer runs as root — CLOSED.** It used to, and everything it wrote into a
bind-mounted volume came back owned by uid 0: `northtown.db`, the seeded `content/`, and every
upload, none of which the operator could back up, edit or delete without `sudo`. That included
the hand-editing of the auth and task databases this file documents elsewhere. The entry used
to say a `USER` line needed a uid matching the host's and so was a deployment decision rather
than a one-line fix. That was the right diagnosis and the wrong conclusion: the uid does not
have to be *baked in*, it can be *read* — `docker-entrypoint.sh` stats the directory mounted at
the approot and `gosu`es to its owner, so files come back owned by whoever owns the host
directory and the README's plain `docker run` is correct with no operator setup at all.

Three things about that are worth knowing before changing it:

- **A non-empty directory is never chowned.** Only an empty one is claimed, on the reasoning
  that an empty directory is a volume docker just created while a populated one is the
  operator's own tree — and `media/` in particular is a photograph store a coach provisions
  and edits by hand. If the target uid cannot write a populated mount, the container refuses
  to start and prints the `chown` to run. Booting anyway would surface the problem much later
  and much worse, as a manifest save that silently does not save.
- **A root-owned approot is ambiguous** and is resolved by guessing, loudly. A fresh
  docker-managed volume and a bind mount the operator created with `sudo` both `stat` as uid
  0; the entrypoint treats it as the former, falls back to uid 10001, and says so in the log
  rather than deciding it silently.
- **An existing deployment is not migrated.** Files already owned by root stay that way and
  the container will refuse to start until someone runs the `chown -R` it names. That is
  deliberate — the alternative is a container that rewrites ownership across an operator's
  existing tree on first boot.

`gosu`, not `su` or `sudo`: both of those fork, which would leave the app off pid 1 and no
longer receiving the signals docker sends it. `gosu` execs.

**`wt_config.xml` is the operator's file now, not the image's — CLOSED.** The Dockerfile used
to `COPY` the template to `/app/wt_config.xml` *inside the image*, which made having a
configuration file close to pointless: changing a setting meant rebuilding. The README papered
over it by saying credentials go in the environment "because the Dockerfile bakes that file into
the image — see `docs/known-issues.md`", which was a dangling reference: no such entry existed.

The template is now copied to `/app/wt_config-seed.xml`, outside the volume, and the entrypoint
seeds it into `$APPROOT/wt_config.xml` on first boot only — the same never-overwrite rule
`content/` already follows, and for the same reason: a file the image rewrote on every boot
would silently discard the operator's settings, which is worse than not having one.

SMTP settings may live in it, credentials included. `mail::config_from` already took an injected
reader, so the change is one composition: `mail::prefer_environment(getenv, readConfigurationProperty)`.

Three things about that are worth knowing:

- **The environment wins.** A deployment already passing `docker run -e` behaves exactly as it
  did; the file is the durable store for anyone else. Both sources combine per setting, so
  keeping the password in the environment and everything else in the file works.
- **A blank environment value counts as unset** and falls through to the file. `getenv` cannot
  distinguish "set to empty" from "not set" through this reader, and treating blank as a real
  value would let `-e NORTHTOWN_SMTP_HOST=` silently disable mail while the file plainly
  configures it.
- **The seeded file is mode 600**, owned by the app uid, because it may hold the SMTP password
  and it sits in a bind mount whose other contents are deliberately readable.

Handing a credential to `readConfigurationProperty` was checked rather than assumed: the only
property Wt ever writes to a log is `appRoot`, on a name collision (`Configuration.C`'s
`LOG_WARN`), and these names never collide with it.

**Nothing here tests the image automatically.** No CI builds it, and `ctest`/Playwright never
start a container. `scripts/verify-deployment.sh` is the gate instead: it builds the image,
stands it up behind a real Caddy using the real `Caddyfile`, and checks twenty-six things —
including, since the privilege drop above, that the app process is not uid 0, that a file it
writes on a bind mount comes back owned by the invoking user, that an operator's own `--user`
is not overridden, and that an unwritable media mount refuses to start instead of booting —
and, since `wt_config.xml` moved out of the image, that the seeded config is mode 600, that an
operator's edit to it survives into the container, that re-seeding does not overwrite it, and
that SMTP settings work from the file with no environment at all. Run it
by hand after touching either deployment file, `CMakeLists.txt`'s install/copy targets, or the
base images.

### The `Caddyfile`'s CSP broke every interaction on the site

**`script-src` was missing `'unsafe-eval'`, and the site was completely dead behind the proxy.**
Wt delivers every server-driven UI update as JavaScript the client EVALUATES —
`WApplication::doJavaScript` and the whole ajax update path — and `'unsafe-inline'` does not
permit `eval`. The `Caddyfile`'s own comment asserted that `'unsafe-inline'` was what Wt's
bootstrap needed. It is necessary and it is not sufficient.

What makes this worth writing down at length is how well it hid. Behind the original CSP:
every page returned 200, the bootstrap COMPLETED (the browser fetched Wt's script and made its
session POST), and every header and status-code assertion passed. Then signing in with a wrong
password produced **no response at all** — no error message, no round trip — against the same
build that answers correctly with no proxy in front of it. Measured both ways back to back, on
the same image. That is sign-in, the task board and the admin CMS, all of it.

**The fix costs something real, and the tradeoff is stated rather than buried.** `'unsafe-eval'`
removes CSP's protection against string-to-code injection, so the site-wide policy no longer
mitigates an XSS that reaches a page. What it still buys: `default-src 'self'` and
`img-src 'self' data:` continue to block third-party loads and the tracking-pixel case in a task
description, and the `/asset/img/*` and `/attachment/*` blocks keep their own far stricter
policies — which is where untrusted uploaded bytes actually live. Short of not using Wt there is
no alternative; if that trade is ever judged wrong, the answer is a different UI framework, not
a different header.

**Two questions the file flagged as unverified are now settled by measurement, not reasoning:**

- **`header_down` does beat the site-wide `header {}` block.** `/attachment/*` comes back with
  the hardened `default-src 'none'; …; sandbox` policy, not the permissive site-wide one, so
  Caddy's fixed canonical directive order does not decide this after all — the worry the file
  was written to flag is closed.
- **`/asset/img/*` really is answered by Caddy from disk and never reaches the app** (zero app
  log lines for it), while `/asset/manifest.json` really does fall through to the app and get
  refused there (the app's own `Not found` body, and a log line). The tier-2 invariant holds
  independently at both layers, as the file claims.

**The `Caddyfile` could not be run at all as written**, which is why none of this was known: the
bare `northtownrobotics.com` site address makes Caddy provision a certificate over ACME, so any
local run needed a forked copy — and a fork verifies the fork. Three env overrides with
production defaults (`NORTHTOWN_SITE_ADDRESS`, `NORTHTOWN_UPSTREAM`, `NORTHTOWN_MEDIA_ROOT`) make
the shipping file runnable. Production sets none of them.

**The verification script's interaction check is the load-bearing one.** Every other check in it
passed against the broken CSP. Only pressing a button and watching for a response found the
defect, which is why it drives a real sign-in through a real browser rather than stopping at
status codes — and why removing it would make the script agree that a dead site is healthy.

**Existing GoDaddy member accounts will not migrate.** GoDaddy currently owns `/m/account` and
`/m/create-account`; sub-project 2 started this site's accounts from scratch rather than
importing them. Confirm that before cancelling any GoDaddy service.

**The auth database is inspected and hand-edited directly, in lieu of an admin UI for anything
beyond create, change-role, and remove.** `user_db.cpp`'s `authenticate()` says as much in its
own comment and points here. A truncated or corrupted `password_hash` row is handled — sign-in
fails closed with a logged warning instead of an uncaught exception reaching a widget click
handler — but the timing-parity guard that hides whether a username exists does not extend to
that path: a corrupted hash fails fast, at native `verify()` speed, rather than paying the
dummy hash's bcrypt cost like every other failure. Only reachable by someone who already has
write access to the database file, so not a remote oracle — worth knowing before you conclude
a slow sign-in response means something it doesn't.

---

## By design

Deliberate rules and accepted limits, not debt: nothing here is owed. Each would only become work if
the reason it names stopped being true.

### `user_db`'s transaction rules

- **`change_role`/`remove_user` refuse when called from inside another transaction**, with
  `admin_error::nested_transaction`. The write lock cannot be taken before the last-manager
  read from inside someone else's transaction, so the call does not act at all rather than
  acting without the lock. Call these at the top level; the refusal is a guard rail, not a
  supported mode. `user_db::transaction_scope` is the supported way to compose several
  `user_db` calls atomically, and it will make these two refuse.
- **`user_db::transaction_scope` is deferred, does not nest, and rolls back unless committed.**
  Three things a reader of `Wt::Dbo::Transaction` will assume wrongly. Its transaction is a
  plain deferred `BEGIN`, so whatever writes the scope performs take SQLite's write lock only
  at the first write, not at `BEGIN` — it composes calls atomically, it does not confer
  `change_role`/`remove_user`'s locking, and those two refuse inside it. Destroying a scope
  without calling `commit()` rolls back, deliberately inverting `Wt::Dbo::Transaction`, whose
  destructor commits. And constructing one while a transaction is already open on that
  connection throws `std::logic_error` rather than nesting: Wt's `Transaction::commit()` is a
  no-op that leaves an inner transaction active, so an inner scope would report success and
  then discard the outer scope's entire transaction on destruction.

### One database connection per thread, shared by every session on it

Since the shared-connections design (`2026-12-11-shared-connections-design.md`), a store object
(`content_db`, `user_db`, … ten of them, made per Wt session) opens nothing: it borrows its
thread's `Wt::Dbo::Session` for its domain (`src/db/shared_connection.hpp`), opened the first time
that thread asks and kept for the thread's life. Measured: 500 cookie-less sessions held 110 open
database files on an 11-thread server, the same as 101 sessions did. What follows from it:

- **Nothing may outlive the call it was made in**: a `Wt::Dbo::ptr`, a collection, a query or an
  open `Transaction` kept from one event to the next is used by whichever visitor's event runs on
  that thread next. Likewise an exception that leaves modified objects in the session without a
  `rollback()` (see `db/immediate_transaction.hpp`) is flushed by the next transaction on that
  thread, which may be another visitor's.
- **Two store objects of one domain on one thread are one connection.** A guarded write through
  one inside the other's open transaction refuses as nested, and a second `transaction_scope`
  throws, where each used to wait on a second connection's lock and fail with SQLITE_BUSY.
- **A flag the connection holds is the thread's** (`last_transaction_was_immediate`,
  `transactions_opened`): a test that writes on one thread reads it there.
- **`":memory:"` is not shared**: a store made on it keeps a database of its own, as every test
  relies on.
- **A database file replaced under a running thread** is noticed only when a store is next
  constructed on that thread (the file's device and inode are compared then). Production never
  replaces it; a test that deletes and recreates its file gets the new one at its next store.

### Sign-in rate limiting

**Sign-in rate limiting is per-process and in-memory**, like the contact form's. Sufficient
for this single-process deployment; a shared store becomes necessary only if the site is ever
run multi-process.

### A link from another site, and the Strict session cookie

**The session cookie stays `SameSite=Strict`, and a link from another site costs one reload.** Strict
is the CSRF defence the accounts spec chose, but the browser also leaves the cookie off a top-level
link another site started: a digest's `/tasks/42` or `/admin/inbox` opened in webmail (Gmail, Outlook
on the web) arrived signed out, and a signed-in member got the 404. A desktop or phone mail app hands
the browser a navigation with no initiator, which carries the cookie, so it was only ever webmail and
web chat. Now, when the first request carries no session cookie, says `Sec-Fetch-Site: cross-site`
and asks for a path whose page depends on the sign-in (`paths::is_signed_in_path`: `/tasks`,
`/admin`, `/attendance/…`, `/account/…`, `/members`), `auth::needs_same_site_reload` says so and the
app answers "Opening this page…" with a meta refresh to the same address and a Continue link. The
site's own page starts that navigation, so it is same-origin and carries the cookie, and a
same-origin request is never answered with a second reload. A meta refresh rather than a 302,
because a redirect inherits the cross-site start and arrives without the cookie again.

- **A signed-out visitor following such a link** sees the notice for a moment, then the ordinary
  404 (or the sign-in form on `/members`): one extra request, nothing disclosed that the 404 did not.
- **A browser that sends no `Sec-Fetch-Site`** (Safari before 16.4) gets the page at once, as before:
  for its webmail readers the link still shows the 404 while signed in.
- **`/attachment/<id>` is a resource, not the app**, and still answers a webmail link with the 404;
  nothing mails one today.
- `e2e/specs/tasks.spec.ts`, "a link from another site", serves a fake webmail page with `page.route`
  on a host of its own and follows its link, with and without JavaScript; `a11y-states.spec.ts` holds
  the notice still with a 204 for the reload and scans it.

### Team documents

- **A document file whose removal fails** after its row is deleted is only logged to stderr; nothing in
  Site admin shows the leftover file. Members cannot reach it (no row names it, and `/document/<id>` serves
  only a row's file). Listing such files in Site admin would be new UI, which a file nobody can open does
  not earn.
- **A locked database is recognised by SQLite's message text** ("database is locked", "database table is
  locked") in `document_db`, because Wt's SQLite errors carry no code. A reworded message would answer
  "That could not be done, so nothing changed." instead of "Try again in a moment." (the rollback is the
  same either way). It stays until Wt exposes the SQLite result code.
- **A highlight saved with an end more than a year away cannot be saved again unchanged.** Until now refuses a
  day past a year from today ("Choose a date within a year."), and a span reopens as Until its last day, so a
  highlight whose end was already that far (saved before the limit, or by a hand-written row) is refused
  when Highlighted… is saved as it opened. Indefinitely, a nearer end or Stop highlighting still save, and
  the highlight stays as it was until then. No such highlight can be made now, so it is left.
- **A link's "Who can open it" only hides it.** The site does not serve the page a link points to, so a role
  not ticked never sees the link on `/documents` or in the Highlighted section, but anyone given the address
  opens the page; the form says so beside the address (`#documents-url-note`). Nothing checks that a link
  still works (a non-goal of the links design). `/document/<id>` for a link is the ordinary 404, byte for
  byte. Rolling back past documents v3 means restoring `backups/northtown-…-before-documents-v2-to-v3.db`.

### Alt text per use

- **People: a row's own key typed back is restored from the server** (`people_editor.cpp`, `follow`): the
  browser empties the words, then the server's reply fills in the row's own words, so words typed into Alt
  text within that one round trip are overwritten. The browser does not hold the row's saved words to
  restore them itself (putting them in an attribute is a second copy of tier-2 text on the page), and what
  overwrites the typing is that photo's own saved words, which the person was returning to.
- **Leftover places**: a section deleted by a publish whose place step failed, and then republished, keeps
  its `section:<id>` entry. None draws, since a section id is never reused; removing it would need the
  publish to remember the ids it dropped across a failed step, which is more machinery than a harmless
  entry is worth.

## Hand checks before release

What no automated test can show, checked by a person before a release.

- **Enter submits the sign-in form.** Both fields' `enterPressed()` run the same handler as the
  button (a named, shared handler, so the three entry points cannot drift), unlike the contact form,
  which deliberately does not submit on Enter. The test proves Enter produces what the button
  produces; whether the flow feels right to real keyboard users is a person's check.
- **A real phone's long press on the task board.** See "Board drag and drop", below.
- **A real phone's long press on an album photo.** See "The album editor and the media library",
  below.
- **A real phone's long press on a page section's bar.** On a real iPhone and an Android phone: a
  450 ms hold on a section's bar in the page editor lifts it with no text selection or callout, the
  orange bar shows where it lands, a quick swipe still scrolls the page, and a tap still opens or
  closes the section. `section-drag.spec.ts` runs in Chromium and, as `webkit-iphone`, in WebKit with
  synthesised touch, which reaches `drag_gesture.js`'s logic but not iOS's own gestures.
- **A real phone's long press on a documents heading's grip.** On a real iPhone and an Android phone:
  a 450 ms hold on a heading's grip on `/admin/documents` lifts it, documents and all, with no callout,
  and a tap on the heading's bar still folds and opens it. `documents-admin.spec.ts` drags it with a
  mouse and the keyboard in Chromium only.
- **A documents heading's bar is read sensibly.** With NVDA (Firefox or Chrome) and VoiceOver (Safari) on
  `/admin/documents`: each heading's grip, Rename…, Delete… and moves are read before its name and are
  understandable there (their names carry the title); the heading is announced as expandable with its
  state and ", N documents"; and whether VoiceOver and JAWS list the `h2` inside the `<summary>` in their
  headings list (if not, the section's region still carries the name). No automated check reaches this.
- **A toast is heard, over a popup too.** With NVDA (Firefox or Chrome) and VoiceOver (Safari): a
  save's toast is read once; one raised while a popup is open (Manage's switches) is read and the popup
  stays open; its X returns the focus; and a note kept in place (a History revert that leaves images
  undescribed) is read after it. `toasts.spec.ts` checks only that the words reach `#toasts-live` after
  the region has moved into the popup, not what a screen reader says. Inside the people editor's popup
  the note's region is rebuilt in the update that fills it, so it may be shown but not read there.

## Tier-2 editing and media upload (sub-project 3 Part B)

**Deleting a person purges every manifest backup, not only backups that mention them.** The
takedown flow in `people_editor` calls `manifest_writer::purge_backups()`, which empties the
whole `backups/` directory — including backups of unrelated edits saved minutes earlier by
someone else. Deliberate: a selective scrub (find and remove only the backups that reference
this person) is one missed field away from an invisible, incomplete takedown, and there would
be no way to prove after the fact that a selective scrub actually found everything. The
whole-directory purge fails closed and is checked (`backups_dir_is_empty()`, called after every
purge) so an incomplete purge is at least reported rather than silently assumed complete — but
the tradeoff is real: a takedown destroys the rollback for anything else recently edited too.

**Hand-editing `media/manifest.json` still works, and the CMS detects the edit rather than
clobbering it — but it does not merge.** `manifest_writer::save()` re-reads the file at write
time and compares it, whole-file, against what the screen loaded. If it changed underneath —
someone edited it by hand, or another admin saved first — the save is refused with a message
naming the conflict, not silently overwritten and not merged. Whoever loses reloads and
reapplies their edit by hand. **Formatting from a hand edit is lost on the next CMS save
regardless of whether a conflict was detected**: every successful save re-emits the *whole*
document through the writer's own pretty-printer, with its own key order, so a hand edit's
formatting survives only until the next time anyone saves through the CMS.

**That whole-file guard does not catch a concurrent edit to a field you are not looking at, on
either tier-2 editor screen.** `manifest_writer::save()`'s conflict check compares the file
against `expected_on_disk_text` — but `people_editor`'s and `media_editor`'s `apply()` both
reload the manifest fresh at the START of every click and hand that same-instant read straight
back as `expected_on_disk_text`, moments before `save()` re-reads and compares it again. The two
reads are microseconds apart, so the comparison almost never disagrees — which defeats the guard
for the exact case a coach would expect it to catch. Concretely: another admin corrects a staff
member's email; this coach, with that person's row already open, edits only the role and saves.
The mutate lambda writes every field of that row back from this coach's own (now-stale) form
controls, including the email field neither this coach nor this click ever touched, silently
reverting the other admin's correction — and reports "Saved.", as if nothing were lost. (The same
shape once existed on `/admin/media`'s gallery entry rows; those rows are gone, and an album photo's
words now change only through a draft, whose Publish merges with the live album.) Catching this needs a PER-ROW baseline — what did this specific
row look like when this screen last rendered it, not what does the whole file look like right
now — which is a real design change, not a one-line fix, so it is recorded here rather than
patched.

**A person's page, and a drag, refuse once the list has changed under them.** Without JavaScript
a person is addressed by their index in the manifest (`/admin/media/people/staff/<n>`), and every
post from that page checks that the index still holds the identity the page was drawn with; if a
person was added, removed or regrouped before them since, the post changes nothing and the page
says "This list changed since the page was opened." with only the way back. A drag's drop is
checked the same way, and more strictly: the whole grid must still hold the same rows, by index and
name, in the same order, or "This list changed since it was shown. Nothing was moved." (A coach's
role edited meanwhile does not count, so two admins working on different coaches do not refuse
each other's drags.) Both are deliberate: a reload shows the list as it is, and the move is made
again from there.

**A "Used in" landing is not run again.** `scroll_to_use.js` scrolls to the place a Used in link
names and outlines it once, after the editor is drawn. It stops re-scrolling as soon as the person
scrolls, presses or types, and the outline fades after about two seconds and is not shown again:
scrolling away and back, or the editor rebuilding the section, does not bring it back. Reload the
address to see it again. An anchor naming a section deleted since does nothing.

**A duplicate alumni identity is uneditable and undeletable through `/admin/media/people` until
corrected by hand.** `validate_manifest` has no uniqueness rule for alumni the way it does for
staff, so two rows sharing `(name, grad_year)` save and scan cleanly. `people_editor` refuses to act
on either row once that happens — deliberately; guessing which of two identical-looking rows a
coach meant would risk silently mutating the wrong one, the exact failure this refusal exists to
prevent — and says so plainly, naming the real cause (two entries share this name and graduation
year) rather than blaming a concurrent edit that did not happen. "+ Add alumnus" (and "+ Add
coach") refuse a duplicate at Add, so adding is no longer a way in. Two remain. A coach can still
reach it through the CMS alone, by editing one alumnus's name and graduation year to match
another's — that save is not refused, because the guard checks the identity the row had when the
screen rendered (which was still unique), not the one it is being changed to, and it locks both
rows immediately once the save lands. And a hand edit of `media/manifest.json` that copies an
existing row is a duplicate for as long as the copy's name and graduation year are unchanged.
**The consequence that matters**: if one of the two graduates involved later asks to be removed,
that takedown cannot be completed through `/admin/media/people` at all — the one screen built to
honour exactly that request. The remedy is a hand edit: open `media/manifest.json` and change the
name or the graduation year on one of the two rows to make them distinguishable, then use the CMS
normally from there.

**SVG uploads are cleaned, but the cleaner is a second layer — the CSP is the boundary.**
`media::clean_svg` (`src/media/svg_clean.cpp`, reached only through `strip_metadata`) parses an
uploaded or adopted SVG with libxml2 and rebuilds it from a fixed allow-list: script and `on*`
attributes are refused outright, off-document references and editor metadata (Inkscape's
`sodipodi:docname` and `inkscape:export-filename`, which carry a local path with a username) are
dropped. An XML sanitiser standing between untrusted input and a script vector is still the
well-known way to be almost right, so **nothing may weaken the CSP/`sandbox` header above on the
grounds that SVGs are now cleaned** — the header, on every media response and in the `Caddyfile`,
is what makes a served SVG inert, cleaned or not. What else to know:

- **A hand-placed SVG is served uncleaned until it is adopted.** A file put in `media/img/` on the
  server never went through the cleaner. `media_resource` serves it as it is, and `/unlisted/`
  previews it as it is — both under the CSP, which is what makes that safe. Adopting it from the
  dashboard runs the cleaner and rewrites the file, so every **listed** image has been through
  `strip_metadata`; a file listed by editing `media/manifest.json` by hand has not.
- **What a person would see is missing is reported, never silent.** An embedded `<image>`, a
  `<foreignObject>`, an animation, a font (`<font>`, `<font-face>`, CSS `@font-face`) and a link
  (`<a>`, whose children stay) are dropped with a note, shown as "Removed from the SVG: …" beside
  the upload's or adoption's confirmation, a note that stays once the toast has faded (on the
  Photos tab, a line per file; on a task attachment, on its row). Every Illustrator export carries a `<foreignObject>` holding
  Illustrator's own editing data inside a `<switch>`, so it is reported as "embedded web content"
  although the browser never drew it.
- **SVG elements the allow-list does not name are dropped silently with their contents**
  (`<view>`, `<cursor>`, `<mpath>` and the like) — nothing a logo draws. The list is the spec's
  plus DOMPurify's `svgFilters`, `<filter>`, `<switch>` and `<textPath>`; widening it is an edit to
  `is_kept_element`, with a test.
- **Style rules are refused past 16 nested grouping blocks** (`@media`, `@supports`,
  `@keyframes`). The CSS cleaner recurses into those blocks, and without the limit a megabyte of
  `@media a{` overflowed the stack and took the whole site down with one upload. Each level's
  block is rescanned once, so the bound also keeps the scan linear. A CSS string that an unescaped
  newline ends is ended there, as a browser ends it (the bad-string rule), so a `url()` after
  the newline is seen and removed. Newlines are normalised first, as CSS Syntax §3.3 does (CRLF,
  a lone CR and FF all become LF), so a backslash before `&#13;&#10;` is one escaped newline and
  the cleaned CSS carries LF only.
- **Any DOCTYPE is refused, checked on the raw bytes before the parser runs**, so no entity
  declaration ever reaches libxml2. The text `<!DOCTYPE` inside a comment refuses the file too.
- **libxml2 2.9's API only.** Ubuntu 24.04, the Docker runtime, ships 2.9; a development machine may
  have a far newer one, where 2.9-era calls (`xmlSetStructuredErrorFunc`, `xmlSaveToBuffer`) still
  build. Anything newer would build locally and fail in the image.

**`strip_jpeg`/`strip_png` are metadata strippers, not covert-channel guards.** Both re-emit an
image from its image-critical segments only, discarding markers/chunks that carry metadata —
but a byte smuggled inside JPEG's entropy-coded scan data, or inside a chunk that is *kept*,
survives verbatim. Nothing here inspects pixel or scan data for a hidden payload, and nothing
claims to. JPEG's DAC, DNL, DHP and EXP markers are dropped silently along with everything else
non-essential rather than causing a refusal — refusing every JPEG carrying an obscure legal
marker would refuse real photographs for no privacy benefit, so this is a deliberate choice,
recorded here so "dropped silently" isn't later mistaken for "inspected and rejected."

**Exif Orientation is applied, not kept, so an upload is upright but its original is gone.** A
phone held sideways records the true orientation in the Exif APP1 segment; `strip_jpeg` drops APP1
(to remove GPS), which on its own would render a portrait sideways. An upload (`/admin/media`, the
picker, adopting an unlisted file) now goes through `media::shrink_image`, which rotates the
pixels by the tag before the re-encode drops it, so the stored file is upright everywhere. The
strip alone is still what a file placed in `media/img/` by hand gets: such a file is stored as it
is, tag and all, until it is adopted. An SVG is rebuilt by `clean_svg` and untouched by this.

**An embedded ICC colour profile is converted to sRGB, then dropped.** A profile carries free-text
names (the device's maker and model among them), so none is kept. `shrink_image` converts the pixels
to sRGB through the profile first, so a Display P3 phone photo keeps its colours rather than
shifting desaturated. Limits: an image with no profile is assumed to be sRGB; a file hand-placed in
`media/img/` is not converted until it is adopted; an SVG's colours are its own. What *is* kept by
the strip is colour data with no room for text: JPEG's Adobe APP14 marker, rebuilt from its
transform byte alone (without it a CMYK or YCCK JPEG, typically a logo exported from Photoshop,
decodes with garbled colours), and PNG's `sRGB`, `gAMA`, `cHRM` and `cICP` chunks at their fixed
sizes (a chunk of the wrong size is dropped); the re-encode in `shrink_image` writes none of them.

**The manifest write's atomicity is implemented but not proven by any test.**
`manifest_writer` writes to a temp file, `fsync`s it, and renames it over the live manifest —
the standard crash-safe pattern — but proving that matters means killing the process between
the write and the rename, which nothing in the suite does. Mutating the atomic write down to a
plain `ofstream` over the live path leaves every existing test green: nothing currently
distinguishes "atomic" from "not atomic" except reading the code.

**The upload size cap is enforced twice, and neither enforcement is a stream cap.**
`Wt::WFileUpload` spools an upload's entire body to a temp file before any application code
sees it, so there is no hook to reject an oversized upload mid-stream. `<max-request-size>` in
`wt_config.template.xml` (`51200`, i.e. 50 MB) is what actually stops an oversized request —
Wt refuses it before the spooled file is handed to the app at all. `media::max_received_bytes`
(40 MB) is a second, independent check against the already-spooled file (a raster is then resized
by libvips and the stored result held to `media::max_upload_bytes`, 8 MB),
deliberately set under the Wt limit so a coach hits this project's own explaining message
rather than Wt's opaque request-too-large behaviour. "Applied to the stream, before the file is
written" is not achievable through `WFileUpload` at all — both checks are necessarily
after-the-fact.

**No longer reachable on `/admin/media`: the no-JavaScript upload path described below.** Since the
quick-fixes branch, `upload_slot` in `src/admin/media_editor.cpp` builds the upload form only
for a scripted visitor, and a visitor without JavaScript sees the `#upload-nojs` instructions
and no form at all, so the refusal and blank page below cannot be reached from that screen. The
paragraph stays as the record of why the form was withdrawn rather than repaired. The accepted
trade-off: the choice is made by `data-scripted` in `resources/js/nav.js`, so a scripted browser
whose Wt upgrade never lands sees neither the instructions nor the form. That state is judged
rarer and less harmful than offering a form that fails.

**Uploading an image needs JavaScript — the one admin flow that does — but not because the
collision check and metadata stripping are client-triggered. They aren't; both are plain
server-side C++ inside `accept_upload`.** With JavaScript disabled, `WFileUpload`'s fallback
(`WFileUpload.C:184`'s `setFormObject(!fileUploadTarget_)`) still posts the control as part of
the ordinary form submit, `uploaded()` still fires, and `accept_upload` still runs — the server
demonstrably receives the key and the file, observed two ways rather than assumed: the file,
because the refusal is `accept_upload`'s own "Give the image a key…" and not
`handle_uploaded()`'s earlier `file_upload->empty()` guard, which is the only thing standing
between an unspooled upload and that later check ever running at all; the key, because under
non-Ajax rendering `WFileUpload` renders a bare `<input>` inside the page's single outer `<form>`
rather than wrapping it in a nested `<form>` of its own the way the Ajax iframe path does (see
`file_group`'s comment in `media_editor.cpp` for the same distinction), so one ordinary browser
submit carries the key and alt fields in the same POST body as the file — there is no separate
request for the file that could deliver it without the rest of the form. What actually happens is
that the upload is refused
with "Give the image a key…", even though the coach supplied one, and a second attempt renders a
blank page. Why the key is lost across the non-Ajax post is not established — this is recorded
as what happens, not why, until someone traces it further. `/admin/media` says as much as is
known (`#upload-nojs`) and gives the manual alternative: add the file to `media/img/` and the
matching entry to `media/manifest.json` by hand, which the next restart — or the next save
through either editor screen — picks up via the ordinary scan. Every other admin screen works
with JavaScript off.

**The upload iframe's accessibility fix reaches into DOM that Wt builds and never exposes.**
`WFileUpload` under Ajax constructs a hidden `<iframe>` to receive the multipart response, with
no public API to set attributes on it — axe flagged it ("Frames must have an accessible name")
the first time `/admin/media` was added to the sweep (see the axe-hole entry above). The fix is
a `MutationObserver` scoped to the widget's own root, applying `aria-hidden` and
`tabindex="-1"` once the iframe actually appears (it doesn't exist at construction time; Wt's
async ajax-upgrade builds it afterward) and disconnecting once applied. This is inherently
brittle — it depends on markup shape Wt does not document or guarantee across versions — but it
is directly asserted rather than inferred from a passing axe run: the test strips the
`setAttribute` calls out of the observer and confirms the assertion fails before trusting it.

---

## The task board (sub-project 4 Part A)

`/tasks` ships Part A of the spec: the board, the editor, the timeline, and settings. What it
does not ship is Part B, and a few things the spec itself left open.

**Attendance is unspecced and deferred.** The design doc names it as a coach responsibility but
does not define a data model, a screen, or how it relates to tasks — there is nothing here to
build against yet. It gets its own spec when the team is ready to define it, not a guess bolted
onto this sub-project. *(Since specced and being built as sub-project 13; see
[Attendance](#attendance-sub-project-13).)*

**Comments, in-app notifications, task attachments, and drag-and-drop are Part B**, per the
spec's own split. `task_comment`, `task_comment_event`, `task_read_mark` and `task_attachment`
are named in the spec's data model but created by Part B's plan, not this one (`task_read_mark`
has since been retired: see [Notifications](#notifications)); moving a card
was the Move button and its menu (keyboard-operable, with focus that follows the card —
see the e2e suite's `tasks.spec.ts`); a pointer drag has since been added over it (see
[Board drag](#board-drag-and-drop)).

**A contended move or save is refused, not merged.** Every task carries a version number
(`task_record`'s Dbo version column); `move_task` and `update_task` both check it before
writing and refuse — rolling the transaction back, writing nothing — when it does not match
what the caller last saw. The board and the editor both re-read the current row on a refusal
and say what actually happened: the board's live region names who moved the card and where;
the editor's "What changed / Theirs / Yours" panel diffs field by field and lets a second Save
deliberately overwrite. Neither screen invents a merge of the two edits — see `task_editor.cpp`
and `board_view.cpp`'s `perform_move` for the exact wording each branch produces.

**Task descriptions can embed an external image. An earlier draft of this entry claimed nothing
stops the browser from loading it — that was checked against the app alone and is wrong; the
`Caddyfile` does, in production, as the spec assumed.** `content::markdown_to_html` (Task 8)
suppresses raw HTML and dangerous link schemes by not passing `CMARK_OPT_UNSAFE`, but that does
not touch ordinary CommonMark image syntax — `![alt](https://tracker.example/pixel.gif)` renders
to a real `<img src=…>`, and unlike `/admin/media`'s uploaded assets (served through
`media_resource.cpp`, which sets `Content-Security-Policy: default-src 'none'; …` on that
response alone), an ordinary page response carries **no** `Content-Security-Policy` header of
its own. That is not the whole picture, though: the `Caddyfile` carries a site-wide `header {}`
block — `default-src 'self'; img-src 'self' data:; style-src 'self' 'unsafe-inline'; script-src
'self' 'unsafe-inline'` — applied to every response the reverse proxy returns, task descriptions
included. `img-src 'self' data:` blocks exactly the tracking-pixel case above, so the spec's
external-image reasoning **holds in production as written**.

What is actually true instead: the `Caddyfile` used to be an unwired stub no test ever started,
and **the first time it was actually run, its CSP turned out to break every interaction on the
site.** The previous version of this note said the `script-src 'self' 'unsafe-inline'` line was
load-bearing because Wt's inline bootstrap needs `unsafe-inline`. That was right about the line
mattering and wrong about why — see "The deployment artifacts" below for what was measured.
`scripts/verify-deployment.sh` now runs the real file against a real Caddy.

~~**Archiving a task has data-layer support and no screen.**~~ **CLOSED by the archiving UI.**
`permissions::archive_tasks` and `task_db::set_archived` both existed and were unit-tested, but
no widget in `src/tasks/` ever called `set_archived` — there was no Archive button on the
editor, and no way to view an archived task once one existed. Both halves now exist: the
editor's `#archive-toggle`, gated on `archive_tasks` at render AND re-derived at write time,
and the `/tasks/archive` screen (`archive_view.cpp`), which every board user can reach —
archiving is a coach's write, but looking at what was archived is not. The e2e fixtures now
archive a task of their own through that button, so the axe scans cover a populated archive
rather than an empty one.

~~**The assignment purge bypasses the version guard.**~~ **CLOSED by Part B.**
`tasks::purge_assignments_on` (`task_db.cpp`) and `task_db::purge_assignments_for_user` used to
delete `task_assignee` rows directly and never touch `task_record` — so removing someone from
the site did not bump the version of any task they were assigned to, and wrote no `task_event`
either. Concretely, that meant a task editor already open across the removal kept a checked box
for the departed member (`task_editor.cpp` synthesises a row for an assignee id the current
picker no longer offers, labelled "a removed member") and, because the version still matched,
its next Save re-inserted the orphaned `task_assignee` row for an account that no longer
existed — and the task's history said nothing about a removal having happened.

`purge_assignments_on` now bumps the version of every affected task, and writes a `task_event`
of type `assignee_purged` for each one, inside the same raw-SQL pass that deletes the
`task_assignee` rows (it runs on the caller's own `Wt::Dbo::Session`, unmapped, for the same
one-connection reason `purge_assignments_for_user`'s header comment records). An editor already
open on one of those tasks now finds its version stale on the next Save and reloads instead of
resurrecting the assignment, and the task's history now names the event. Verified directly
against `task_db.cpp`: the version bump and the `insert into task_event` both happen inside the
loop that follows the `delete from task_assignee` statement.

~~**A no-op save still bumps the version, so its "What changed" is a heading over nothing.**~~
**CLOSED by Part B.** `update_task` used to call `row.modify()` on all five fields
unconditionally, so saving a form with no actual edits still dirtied the row and advanced its
version — even though `record_changes_locked` correctly wrote no `task_field_change` rows and no
event for a save where every field compared equal. The visible result was two people with the
same task open: one clicks Save without changing anything, and the other's next Save is refused
as `stale` — correctly, something did change the version — but the conflict panel's "What
changed" `<dl>` rendered with nothing inside it, because there was nothing to list. That passed
axe (`structured-dlitems` accepts an empty `<dl>`), so no gate caught it.

`update_task` now computes its full change set first — title, description, type, both dates,
and the assignee set, via the same `note(...)` helper `record_changes_locked` already used for
display — and when that set is empty, writes **nothing at all**: not the fields, not the
assignee rows, not an event, and therefore not the version either, because `row.modify()` is
what dirties a row and Wt::Dbo only bumps the version on committing a dirty one. A genuinely
unchanged save no longer advances the version, so it no longer manufactures a stale refusal for
the next person, and the "What changed" panel is never empty for a refusal this path caused.

---

## Comments, watching, notifications and attachments (sub-project 4 Part B)

Sixteen review cycles found the following, and each was deliberately left in place rather than
fixed. None of it is a surprise to the team that read the reviews; it is a surprise to nobody
except whoever encounters it next without having read this file first.

### Notifications

**A member assigned a task got no notification of the assignment — FIXED.** The new watcher's
watermark was seeded to "now", after the `created` or `edited` event that assigned them, so the
assignment never surfaced. There is no watermark now: assigning someone writes them an `assigned`
row (and removing them an `unassigned` one) in the edit's own transaction, whether or not they
watch (`task_db::notify_locked`).

**The backlog flood on the flip path — FIXED.** A watch flipped back on (an `@mention` after an
explicit unwatch) had no read mark, so the task's whole intervening history came back unread.
A watch now only decides who gets the next row; nothing is derived from history, so a re-watch
brings exactly the mention that caused it.

**A one-second blind spot at the start of an explicit watch — FIXED.** A comment landing in the
same second as a "Watch" press compared equal to the freshly seeded watermark and was swallowed.
The row is written with the comment itself, so there is nothing to compare against.

The per-task watermark itself (`task_read_mark`) is gone. `unread_for` and `unread_count` are one query
each over `task_notification`, built from one `where` clause.

`notification_badge`'s `refresh()` (called on **every page render**, not only `/tasks/*` —
`northtown_app::handle_path` runs it on every internal path change including the public home
page and the contact form) calls `unread_for(viewer, 0)` exactly **once** and derives both the
toggle's count and the panel's five-row preview from that single result, so the total and the
preview can never disagree. The task board's sub-nav no longer carries an "(N unread)" count
(notifications moved to `/notifications`, a page of their own): the bell is the one count.

### Mentions

**A typo'd mention resolves to nobody and fails silently.** `parse_mentions` (`mentions.cpp`)
requires an exact (case-insensitive) match against a roster display name at a word boundary;
`@Alice Ngyuen` when the roster holds "Alice Nguyen" matches nothing, writes no `task_mention`
row, and notifies nobody. The comment posts successfully regardless — there is no separate
validation step that could refuse it. **The only signal the author gets is negative**: every
posted comment renders a "Mentioned: …" line built from the resolved ids (see
`comment_thread.cpp`), and a typo'd mention simply has no such line beneath it. Nothing says
"this name did not match" at the point where a correction would be cheap.

**A comment edit mentions only the names it adds, and never takes one back.** `task_db::edit_comment`
takes the caller's fresh roster (`tasks::board_roster`, the holders of `use_task_board` at the
press) and resolves the new body by the rules above with the *editor* left out (a coach editing someone
else's comment can mention its author). Each account not already in the comment's `task_mention` rows
gets a row and one "mentioned" notification, in the edit's transaction. A name the edit removes keeps its
row and notification, so the "Mentioned:" line can name someone the text no longer does; a name removed
and typed back is not notified again.

**A comment's author is told when someone else edits or deletes it.** A deletion is `comment_deleted`
("deleted your comment"; the digest says it as "deleted your comment on ..."), written in the delete's
transaction with the deletion event's id, carrying nothing of the comment's text, and not sent when the
author deletes their own comment or no longer holds `use_task_board` (`task_db::delete_comment` takes the
fresh roster, as `edit_comment` does). A delete gives watchers no row, so the author's is the event's only
one. The rest of this entry is about edits: **once per edit.** `comment_edited`
("edited your comment"; the digest says it as "edited your comment on ..."), written in the edit's
transaction with the comment event's id as its `event_id`, so a second edit is a second row. The
editor is never told, and neither is an author who no longer holds `use_task_board` (not in the fresh
roster). At most one row per person per event, the most specific kind winning: an author the edit also
newly mentions gets `comment_edited` only (their `task_mention` row is still stored), and an edit writes
no ordinary watcher row. The post and the edit are two events, so a watcher already watching when the
comment was posted has its "commented" row from the post, and an edit that newly names them adds one
"mentioned" row of its own. A Save that changes nothing writes no event and tells nobody.

**Longest match wins, plus a word boundary — and a display name shared by two accounts mentions
both.** `parse_mentions` picks the *longest* roster display name that matches at each `@`, so
`@Alice Ngo` doesn't accidentally resolve to a shorter "Alice" if both are on the roster, and the
match must end at a non-alphanumeric boundary so `@Alex Smith` doesn't match the prefix of
"Alex Smithsonian's project." Deliberately not the first match: per the design spec, "picking
one silently would be a coin flip that reaches the wrong person" when two accounts share a
display name — both get mentioned rather than an arbitrary one. Mentions use display names
rather than usernames at all specifically because the roster `list_users_with_capability`
already exposes id and display name only; using usernames would mean handing every member on
the task board the site's complete login-name roster — the same account-privacy line
sub-project 2 already drew when it decided usernames stay unlisted (the design spec cites this
as commit `52a7dc0`: "fix(auth): gate list_users_with_capability on the actor, narrow what it
returns").

### Attachments

**Alt text is optional on a task attachment, unlike the media manifest's startup gate.**
`task_db::add_attachment` stores `alt_text` exactly as given, empty string included — no
refusal, no default text, nothing analogous to the accessibility gate that refuses to start the
server over an empty-alt manifest asset. State the cost plainly: a member who cannot see an
attached photograph gets the filename, the uploader's name, and the upload date — not the
contents. This is a real accessibility gap on a real surface, made deliberately rather than by
oversight (see `task_attachment_record`'s comment in `task.hpp` for the reasoning: task
attachments are member-to-member working files, not the public-facing content the manifest gate
protects), and it is recorded here explicitly so it is **not** read as precedent for loosening
the media manifest's own gate, which stays absolute.

**An image attachment is the site's image pipeline; the board's limit is for everything else.**
`tasks::accept_attachment` sends anything that sniffs as JPEG, PNG, WebP or SVG through
`media::prepare_upload`, the function `/admin/media` and the photo tray call, so an attachment
photo is shrunk, stripped and held to 8 MB stored, and an SVG is rebuilt by `clean_svg` and
served under the same CSP every media response carries (`attachment_resource::hardened_headers`).
What that does not cover:
- **The board's limit never applies to an image.** A 30 MB phone photo is accepted under a 1 MB
  board limit, because it is stored at no more than 8 MB; the 40 MB received limit is the site's,
  not the setting's.
- **The ceiling is read per session, not once.** `tasks::attachment_ceiling_mb()` follows
  `WApplication::maximumRequestSize()`, noted by every `northtown_app` constructor; until the first
  session it is the template's 51200 KB (`media::template_max_request_kb`, which
  `test_attachment_guard` checks against `wt_config.template.xml`). A test binary that builds a
  `northtown_app` under `WTestEnvironment` notes Wt's default 128 KB, a 1 MB ceiling, for the rest
  of that process; a test that asserts on the ceiling sets it itself.
- **Lowering `max-request-size` does not rewrite the stored setting.** A board limit saved above
  a later, lower ceiling is held to the ceiling at each upload (`effective_attachment_limit_mb`)
  and in the form's help text, but Board settings still shows the stored number until a coach
  saves a new one.
- **An upload over `max-request-size` is refused by Wt with no reason**; the form's
  `fileTooLarge` handler then says the server's limit (`media::server_refused_sentence`: "That
  file is larger than the server accepts (N MB). Nothing was attached.", or "uploaded" on the
  media, picker and Photos screens; N from the running server's `max-request-size`, whole MB
  rounded down, in KB below 1 MB), the
  limit that refused it. The signal carries a size and no file name, so it cannot tell an image
  from another file, and never names the board's limit, which applies to neither case there.

**`media/tasks/` is a second directory outside git, alongside `media/` itself.** Attachment
bytes land at `<media-dir>/tasks/<id>.<kind>` (`comment_thread.cpp`, `attachment_resource.cpp`);
`task_db` stores only the row, never the bytes, matching `media_editor_screen::delete_asset`'s
own established split. Provisioning a fresh environment needs this directory the same way it
needs `media/img/` — nothing creates it but `comment_thread.cpp`'s own
`create_directories(m_media_dir / "tasks", ec)` call at first upload, so a `media/` tree copied
from another environment without its `tasks/` subdirectory works until the first attachment is
added.

**A takedown is about who is *in* a file, not who uploaded it — and the screen that does it is
`/admin/media/tasks`.** This entry used to say that the gap was departed uploaders leaving files
on disk, and pointed at purging a removed account's attachments the way `purge_assignments_on`
purges its `task_assignee` rows. **That was the wrong fix, and it is superseded rather than
merely done.** The uploader is not the subject of a takedown request. A student who photographs
the intake and then graduates should not have that photograph deleted out from under the
teammates still building from it; account removal deliberately leaves `task_attachment` alone,
and `resolve_name`'s "a removed member" fallback (`comment_thread.cpp:143`, and
`attachment_review.cpp`'s copy of it) already degrades the byline so a departed member leaves a
legible trail rather than a dangling name. The real gap was narrower and worse: **nobody could
find or remove a specific file at all.** `task_db::delete_attachment` existed but was reachable
only from `comment_thread.cpp`'s mid-upload rollback paths, so honouring "please take that
photograph down" meant a hand-written `DELETE FROM task_attachment WHERE id = ?` against
`northtown.db` and a matching `rm` under `<media-dir>/tasks/` — after finding the id by hand,
with no screen anywhere that lists what exists. `/admin/media/tasks` closes that: every file
attached to any task, newest first, thumbnails for images, with the alt text, filename, uploader,
size, date and task link a reviewer needs to identify one, and a confirmed Remove that takes the
row and the bytes together and records the removal — with an optional reason — on the task's own
timeline.

**The review screen is unpaged, and lists everything.** This is a club-sized board and `/admin/media` lists
every asset too, so the decision is consistent rather than an oversight — but name the number so
whoever hits it knows it was a decision. `all_attachments()` reads every `task_attachment` row
and then does **one `task_record` lookup per row** to resolve the title and the archived flag
(`task_db_collab.cpp`, and its own comment says why it is a loop rather than a join). Those
sequential SQLite lookups are estimated to start costing real time in the **low thousands of rows
— roughly 5,000 and up**, adding tens to low hundreds of milliseconds to every load of the screen,
on top of rendering that many rows into one page. **That figure is estimated from the query shape,
not measured**: nothing in this repository benchmarks `all_attachments()`, no fixture puts more
than a handful of rows on the board, and the earlier "a few hundred" it replaced was a guess too.
Treat it as the order of magnitude to plan against and measure before relying on it. That is
roughly the point at which this needs paging, or a join, or both. **The number only grows**:
attachments on archived tasks are listed and retained forever by design — archiving freezes a
task, it does not clean up after it, and the only two things that ever delete an attachment are a
person pressing Remove on this screen and `comment_thread.cpp`'s mid-upload rollback, which only
ever removes a file whose own upload just failed. Nothing prunes, expires or garbage-collects.

**Two removal entry points exist in `task_db`, and both are meant to.** `delete_attachment` is
unchanged: it still **refuses** on an archived task, still records nothing, still ignores its
`actor_id`, and is called only by `comment_thread.cpp`'s two mid-upload rollback paths (a failed
`create_directories`, a failed write). Those callers have no actor decision to make and run on a
task that cannot be archived yet, so the refusal costs them nothing. `remove_attachment` is the
coach's act: it records an `attachment_removed` event with the filename and the reason inside the
same transaction as the row removal, and it takes an explicit `allow_archived` opt-in that every
caller names at the call site. The refusal is therefore **lifted per call rather than deleted for
everyone** — `/admin/media/tasks` is the only caller that passes `true`, because a takedown
request does not care that a task was archived and archived tasks are where the oldest
photographs are.

**Mid-session revocation is now checked, and here is exactly how far the check reaches.** The
history matters because the comments in this file were wrong twice. First, three comments in
`attachment_review.cpp` and one in its header claimed the permission was re-derived at write time
so that "a screen rendered before a coach's role changed must not act under the old rules"; it
could not do that, because the screen copied `ctx.session.capabilities` into a `std::uint32_t` at
construction and `permissions_for`'s only other input is the board settings, which do not mention
`take_down_attachments` at all — by design, since no toggle may make a takedown a student's.
Re-running the function over a frozen number returns the frozen number. Second, the correction that
replaced them said the screen held `auth::session_data&` by reference but still did **not** re-read
the actor's row, so a coach demoted by another admin kept the screen's authority until their next
page load, and named the real fix as "re-reading the actor's role at call time".

That fix now exists, in three parts:

1. **`auth::user_db::refresh_session(session_data&)`** re-reads the actor's row by `user_id` and
   overwrites `user_role` and `capabilities` in place. It is deliberately not
   `verify_session_token`, which re-hashes the raw cookie and re-checks expiry — a different and
   more expensive question. It answers only "what may this person do right now", leaves
   `username`, `display_name` and `user_id` where `load_session` put them, and leaves a signed-out
   session completely alone. It returns three answers, not two: **`account_gone` is not a
   refusal.** A caller that folded it into one would leave a tab signed in as a deleted account,
   merely unable to do the one thing it just tried.
2. **`northtown_app::handle_path` calls it first**, before the notification-badge re-check and
   before dispatch, so every screen renders under the account's current authority. That is what
   makes the window small: `reload-is-new-session` already closed it on a browser reload, and
   internal navigation is precisely the case that did not. An `account_gone` there deletes the
   session-token row, clears the cookie and empties the session — a sign-out, not a refusal.
3. **The destructive controls enumerated below re-check immediately before acting**,
   through `src/admin/revocation.hpp`. Each refuses, re-renders and says the access changed;
   nothing is destroyed, and a removed account is signed out instead. The controls themselves are
   also gated on the refreshed capability, so the next navigation stops offering them at all.

**This is the list, and it is a list rather than a count on purpose.** An earlier draft of this
entry said "the two irreversible writes", which was already false when it was written — the survey
behind it had gone looking for `content_db` calls and so missed the two *least* recoverable deletes
on the site. A maintainer trusts a sentence like that instead of re-surveying, so it is enumerated
here:

| Screen | Handler | What is destroyed | Recoverable? |
|---|---|---|---|
| `/admin/media/people` | `people_editor.cpp` `delete_staff`, `delete_alumni` | the person, then `purge_backups()` discards the **whole** backup directory | **No.** No revision, no soft delete, no undo — and it is minors' and staff PII |
| `/admin/inbox/<id>` | `inbox_view.cpp` `remove` | the contact submission | **No.** Hard delete; the screen's own copy says it cannot be recovered |
| `/admin/media/tasks` | `attachment_review.cpp` `remove_now` | the attachment row and the file on disk | **No.** The task's timeline is the only surviving record |
| `/admin/pages/<slug>` | `page_editor.cpp` `remove_page`, `remove_section` | the page (cascading to its sections), or one section | Yes — a revision is recorded first, revertible from `/admin/history` |
| `/admin/robots/<id>`, `/admin/sponsors/<id>`, `/admin/events/<id>` | `robot_editor.cpp`, `sponsor_editor.cpp`, `event_editor.cpp` `remove_*` | the row | Yes — same revision-first shape |

The people screen's photo questions destroy a third thing, the photo's file, with no undo:
`delete_staff` / `delete_alumni` with the Delete question's "Also delete their photo" ticked, and
`save_staff` / `save_alumni` answering the Save question ("Save <name>'s changes?") with "Also
delete their previous photo" or the replaced photos' box ticked. Both run `content_delete_refusal`
first — the Save only when its answer would delete something. See "Person photos (sub-project 12)"
below.

**Adding a new destructive control? Do these three things.** (1) Start the handler with
`admin::content_delete_refusal(...)` — or `refresh_actor` plus your own capability test, if the
capability is not `administer_site`, as `attachment_review` does for `take_down_attachments`.
(2) Gate the control's construction on the refreshed capability too, so the next navigation stops
offering it. (3) Write a test **for that file**, and verify it by deleting **that file's** guards
alone and watching the suite go red. A union mutation — deleting every guard at once — proves only
that the set is not entirely untested: `sponsor_editor.cpp` and `event_editor.cpp` were both
individually unguarded by tests while a union mutation still looked convincing.

**Reversible controls are deliberately left ungated**, and the line is drawn at "can this be undone
from a screen on this site?". `Save` on every editor records a revision before it writes, so a
demoted coach's worst Save is one navigation of bad content, revertible from `/admin/history`.
Publish/Unpublish on the people screen and Mark-as-handled in the inbox each undo with one more
press. **`/admin/media`'s own Delete controls** (`media_editor.cpp`'s `delete_asset` and
`delete_item`) are ungated for the same reason and are named here rather than left out: unlike the
people screen's takedown they purge no backups, the image file stays on disk, and the pre-write
manifest is still in `media/backups/`, so a deletion is recoverable by hand. They were missing from
both lists in the first draft of this entry — a control labelled "Delete" appearing in neither the
guarded table nor this paragraph is the same trust-the-sentence failure the table above exists to
prevent, which is why the heading now says "the controls enumerated below" rather than "every". `history_view.cpp`'s `delete_section` inside a revert is in the same class for the same
reason — `revert_to` records `to_json(current)` first, so the revert is itself revertible. None of
these are guarded, and that is the decision, not an omission.

**What remains open, and it is not implied closed.** `content_db` and `task_db` hold **no
capability knowledge at all**, by design — permission for the board lives in `tasks::permissions`,
and the content store has never taken an actor. Every capability decision for the CMS and the whole
task board is therefore made in a widget. So a `task_db` or `content_db` call is still reachable by
a **future caller that skips the widget guard**: a new screen, a new handler on an existing screen,
a CLI path, anything. The per-navigation refresh narrows the window for every existing surface; it
does not and cannot make the stores refuse. Reversing that design — pushing actor checks down into
the stores the way `user_db` has them — was considered and deliberately not done, so the guard
belongs at the call site and a new delete handler has to remember it. `revocation.hpp`'s
`content_delete_refusal` exists to make remembering it one line, and every existing handler starts
with that line so a handler missing it reads wrong.

**`handle_path`'s ordering is tested, and `ctest` is not what tests it.** The refresh runs before
`try_admin_path` and `try_tasks_path`, which is what 404s a demoted coach out of `/admin` and
`/tasks` at all; refreshing *after* them would leave the account's previous authority deciding
which screen it gets, and every widget test would still pass. Three things are true about that
now, and the third is a boundary rather than a gap:

- The sign-out half is no longer a second copy of the rule. `handle_path` calls
  `admin::refresh_actor` — the same helper every guarded delete control calls — with
  `northtown_app::forget_session` as its callback, and `forget_session` is now also the body of
  the members gate's `on_signed_out`. So "a removed account is signed out rather than refused"
  has one implementation, exercised by the widget tests.
- **The ordering is now covered, by one e2e test**: `e2e/specs/admin.spec.ts`, group *the
  authorization boundary, revoked mid-session*, test *a coach demoted mid-session gets the 404 on
  the next internal navigation*. Two live browser contexts against the real binary. `e2e-coach`
  mints `e2e-revoked-coach` with role Coach on `/admin/accounts/new` (`e2e/accounts.ts`); that
  account claims its link, signs in, and loads `/admin/pages` for real (the admin surface is
  asserted positively, so the 404 below cannot be measuring a screen that was never reached);
  `e2e-coach` then demotes it to Mentor on the account's Manage page, `/admin/accounts/<id>`,
  through its `role-select-<user_id>` / `apply-role-<user_id>` pair; and the demoted session
  **clicks the member area's Admin link** and gets the site's ordinary 404 — no admin tabs, no link
  into the surface, and still signed in, because what was revoked is the capability and not the
  session. (It clicked the sub-nav's `/admin/pages` link until the layout overhaul made every admin
  tab a page link, a document load, which is the navigation this test must not use; the member
  area's Admin link is still an internal-path link.)
- **That the navigation is INTERNAL is itself asserted, and it is the load-bearing part.** A
  reload builds a fresh `WApplication` and re-reads the session in the constructor, so a test that
  reloaded would 404 with the refresh deleted and would prove nothing at all — that is
  reload-is-new-session passing, not this. The test sets a sentinel on `window` before the click
  and re-reads it after: it survives an internal path change and cannot survive a document load.
  The sentinel is checked *before* the 404 assertions, so a full load fails the test on the reason
  it actually failed for.

**Verified by mutation, in both directions, and the mutation that was RUN was deletion.**
Deleting the `admin::refresh_actor` call from `handle_path` and rebuilding turns that one e2e test
red — `main h1` reads "Pages", i.e. the page editor rendered under the demoted account's previous
authority, exactly the bug — and leaves **every one of the 1094 unit tests green**. Note *where*
it goes red: the `window` sentinel assertion still **passes** under the mutation, which is the
proof rather than the argument that the navigation was internal. Moving the call to after the
dispatch follows by the same mechanism but was not measured, and is not claimed. So: **mutating the `refresh_actor` call inside `handle_path` alone still does not
turn `ctest` red.** That sentence is unchanged from the previous version of this entry and it is
still true. `ctest` is not the gate for this line; `cd e2e && npm test` is, and a CI pipeline that
runs only the unit tests reports green on a site that has lost mid-session revocation entirely.

**What is still not covered, precisely.** *(1)* There remains **no unit coverage**, because there
is still no test target that compiles `src/northtown_app.cpp` — nothing under `ctest` can
construct `northtown_app` or drive `handle_path`, and building such a target still means linking
essentially the whole of `src/`. That was recorded here rather than attempted, and the top-level
`CMakeLists.txt` comment that used to claim "several test targets compile site_shell.cpp and
northtown_app.cpp directly" has been corrected: exactly one test target compiles `site_shell.cpp`
and none compiles `northtown_app.cpp`. *(2)* The e2e test drives the **`/admin` half only**. It is
one `refresh_actor` call ahead of both dispatchers, so deleting it is caught (measured) and
moving it is caught by the same mechanism; a change
that refreshed for `try_admin_path` but not for `try_tasks_path` would not be. *(3)* It covers
**demotion, not deletion** — the `account_gone` sign-out branch of `refresh_actor` is exercised on
an internal navigation by nothing, only by the widget tests through the shared helper.

**The screen concentrates minors' photographs on one page, and that is inherent to it.** Every
image any member has ever attached to any task, live or archived, on a single scrollable screen
behind one capability. That concentration is exactly what makes it useful — it is the only way to
find the photograph somebody has asked to have removed — and it also makes it the highest-value
screen on this site for a compromised coach account, ahead of `/admin/media` (which holds the
photographs already published to the open web) and ahead of the accounts panel. **Not having the
screen would not reduce the exposure**: the files are served at `/attachment/<id>.<kind>` to
anyone holding `use_task_board` either way — every student on the board — and
`attachment_resource` hands them over one id at a time to any of them who asks. All that the
absence buys is that nobody can find one when asked to remove it. Recorded so the tradeoff is a decision on the record rather than something
discovered during an incident.

**The takedown reason is published board-wide and can never be withdrawn, and that asymmetry is
the opposite of what the design spec argued.** What a coach types into the confirm step's optional
reason is written as a `task_field_change` row against the task, and `task_editor`'s
`rebuild_history()` is unconditional — it runs in the editor's constructor for every viewer — so
**every holder of `use_task_board` reads "Reason: → \<what the coach typed\>"** on that task, not
only coaches. There is **no delete path for `task_field_change` or `task_event` anywhere in this
codebase**: no store method, no screen, no admin control. A comment, by contrast, soft-deletes.

So the reason is *more* permanent than the comment the design spec rejected in its favour. The
spec's rationale said a comment "would outlive the thing it describes in a more person-identifying
form than the timeline entry does"; on removability that is backwards, and the paragraph has been
corrected in place in `docs/superpowers/specs/2026-08-26-task-attachment-review-design.md` rather
than left to mislead. The practical hazard is specific: **a coach honouring a request about a
student will reach for that student's name here by reflex**, creating a new permanent disclosure
in the act of removing one. The mitigation shipped is copy, not code — the field's label now says
who reads it and that it cannot be edited or removed afterwards, and is unit-tested for that
wording. A real fix would need either a delete path for timeline rows or a coach-only field, and
neither exists.

**`media/tasks/` and the `task_attachment` table are now reconciled and reported, and nothing
cleans up.** `tasks::find_attachment_orphans` (`src/tasks/attachment_orphans.hpp`) lists both
directions — files under `<media_dir>/tasks/` with no row, and rows whose file is not on disk —
plus a third category, names under that directory that are not `<id>.<kind>` at all and which
`attachment_resource` would therefore refuse to serve. It surfaces on **`/admin/media/tasks`**,
above the attachment list and above its empty state, as one quiet sentence when the two agree and
a count with the specifics when they do not. Detection closed the half of this gap that was
invisible; the cleanup half is refused on purpose, below. Removal *through this screen* normally
keeps the two together — `remove_attachment` unlinks the file after committing the row removal —
but there are **three** ways to end up with an orphan, not one:

1. **A hand edit** to the database or the directory, which is precisely what an operator did
   before this screen existed.
2. **A failed unlink during a takedown.** The row removal is committed before the unlink is
   attempted, and the unlink can fail for reasons that have nothing to do with this code — a uid
   mismatch on a bind mount, a `media/` tree restored from a backup with different ownership, a
   read-only remount, `EBUSY`. The row is then gone and the file is not. **This is the worst
   orphan of the three**, because `attachment_resource::handleRequest` resolves
   `<media-dir>/tasks/<id>.<kind>` straight off disk and **never reads the `task_attachment`
   row** — so the photograph somebody asked to have removed is still served to every
   `use_task_board` holder, and the row that was `/admin/media/tasks`'s only way to *list* that
   file has just gone, so nobody can find it from the UI to try again. `remove_attachment`
   therefore returns a `tasks::takedown_result` rather than a bool, and the screen puts the full
   path and the system's error message in its error summary: finishing the job by hand is the
   only route left. Earlier in this branch it returned `true` and said "The file was removed",
   which was false in exactly the case that matters.
3. **`comment_thread.cpp`'s mid-upload rollback**, `delete_attachment`, which swallows the same
   error deliberately and still returns a plain `bool`. That is correct there and is pinned by a
   negative-control test: the row is that path's subject, the file it is unlinking is one whose
   own upload just failed, and neither of its two callers has anywhere to put a partial-failure
   report. Do not "fix" the inconsistency — the two entry points differ because a rollback and a
   takedown are different acts.

All three are now *reported*. **None of them is cleaned up, by this or by anything else**, and
that is a decision rather than an unfinished edge — pinned by a unit test that fails if a control
appears beside the orphan list, and stated in the screen's own copy so a coach reading a list of
problems is given an answer instead of a gap.

The reason is that the obvious precedent runs backwards here. `media::scan` **prunes database
rows** the manifest no longer names, and is right to: `media/manifest.json` is that store's source
of truth, the rows are derived from it, and deleting a person from the manifest is how a takedown
takes effect. Task attachments are the opposite direction — the `task_attachment` row is
authoritative and the file is derived from it, written at the name the row's own id and kind
dictate. Copying the media instinct would therefore mean deleting files because the database did
not mention them, and:

* `media/` is not in git and has no second copy anywhere. There is no soft delete and no restore
  for an attachment; the file is simply gone.
* **A database restored from a backup legitimately names files its rows have not caught up with,
  and a `media/` tree restored from a backup legitimately holds files whose rows are newer still.**
  An automatic delete would turn either restore into permanent loss — at exactly the moment
  somebody reached for this screen.
* Deleting the failed-takedown orphan (case 2) automatically would be the right outcome by luck
  and the wrong mechanism: nobody asked for it, nothing would record it, and the same code path
  would take the restore case with it.

So each line has to be settled by hand, on the server, by someone who knows which of the two sides
is right. If the team ever wants a cleanup control it is its own decision with its own confirm
step, on the model of the takedown itself — not a side effect of looking.

Three things the scan deliberately does *not* treat as faults or as errors. A **missing
`media/tasks/` directory** is normal, not a failure: CLAUDE.md records that it is created by the
first upload rather than provisioned, so a deployment that has never used attachments has none —
though every row is still reported as having lost its file, because with no directory that is the
truth. An **unreadable directory** reports the error and leaves *both* lists empty rather than
partially filled, following `media::scan_result::reconciliation_skipped`'s all-or-nothing rule for
the same reason: a half-read directory would report every row it never reached as missing, which
is indistinguishable from a store that really had lost everything. And a **file whose name is not
`<id>.<kind>`** is reported rather than skipped — it is inert, since the serving route refuses it,
but something nothing in this codebase wrote is in the folder, and silently ignoring that is how
the hand edit in case 1 went unnoticed in the first place.

One trap worth recording, because the first implementation had it. `std::filesystem::status(p, ec)`
does **not** leave `ec` clear for a path that simply does not exist: libstdc++ returns
`file_type::not_found` *and* sets `ec` to `ENOENT`. Testing `ec` before the returned status
therefore reports the ordinary "nothing has ever been uploaded here" as a hard failure. The status
is the answer; `ec` only distinguishes a real failure from it.

**No test covers the file really being gone in a deployed container.** The unlink is unit-tested,
and thoroughly — `tests/test_comment_thread.cpp`'s `removal_fixture` writes a real file at
`<media_dir>/tasks/<id>.<kind>` and asserts it is gone afterwards — but against a
`temp_media_dir` under the test process's own filesystem, not a bind mount. `scripts/verify-deployment.sh`
is where a real bind-mounted `media/` exists (it already checks that `/attachment/*` reaches the
app rather than being answered by Caddy, and that an unwritable media mount refuses to start);
a check there that a removal actually unlinks under the mount — where ownership and permissions
are the container's, not the test runner's — is worth adding and has not been.

**`/attachment/` is members-only, enforced in the application (`attachment_resource::authorized`
checks `use_task_board` on every request) — and therefore must never get an
`/asset/img/*`-style `handle_path` + `file_server` block in the `Caddyfile`.** That pattern is
deliberately not mirrored for this prefix: task attachments live "behind the members gate," in
the design spec's own words, contrasted explicitly with manifest images, which "go to the open
web." File-serving `/attachment/*` straight from disk the way `/asset/img/*` is served would
answer the request before it ever reached the app's session check, making that check
unreachable in production regardless of how correct it is in the code. The `Caddyfile`'s own
comment records that an earlier draft of the file added exactly that block, and it was removed
on review for this reason. This is a cutover blocker: `/attachment/*` must always reach the app
over `reverse_proxy`, the same as every other member-gated path.

**`/unlisted/` is administrators-only, enforced in the application, and is a cutover blocker in
the same way `/attachment/` is.** It previews an image file that no image-list entry names
(`src/media/unlisted_resource.cpp`), for the dashboard's thumbnails — and such a file may be a
student photograph nobody chose to publish. `unlisted_resource` answers only a session holding
`administer_site`, only for a path under `img/` or `pending/` that canonicalises inside that
directory, only for a file no entry names at that instant (the manifest is re-read on every
request, and one that does not parse refuses everything), and only with bytes `media::sniff`
recognises as a JPEG or PNG; anyone or anything else gets the ordinary 404. **`/unlisted/tray/<file>`**
is the photo tray's half (`media/tray/`, sub-project 14): a plain file name only, contained by
`media::resolve_within`, sniffed before it is sent, and open to a session holding `upload_photos`,
`draft_content` or `administer_site`, re-read on every request; `img/` and `pending/` stay
`administer_site`'s alone, so a drafter never sees an unlisted student photo. It adds no claimed
prefix and needs no `Caddyfile` change, and must never be file-served either. Every one of those
checks runs in the app, so `/unlisted/*` must reach it over `reverse_proxy` and **never** get a
`file_server` block. The `Caddyfile` gives it its own `handle` block with `header_down` for the
CSP, `nosniff` and `Cache-Control: no-store, private`, for the reason `/attachment/*` has one.
Not yet exercised against a real Caddy instance: `scripts/verify-deployment.sh` checks
`/attachment/*` and should check `/unlisted/*` the same way (reaches the app; hardened headers).

**`/document/` is members-only, enforced in the application, and is a cutover blocker in the
same way `/attachment/` is.** It is a team document's download (`src/documents/document_resource.cpp`):
on every request it reads the session from the cookie and the document's row fresh, and answers
only a signed-in session holding `administer_site` or a role in that document's set, only for a
file `media/documents/<id>.<kind>` contained by `media::resolve_within`; anyone or anything else
gets the ordinary 404, byte for byte. The files are stored exactly as uploaded, a photo with its
camera's location and **an SVG uncleaned**, so every kind is sent as
`Content-Disposition: attachment` (never inline) under the media CSP and `nosniff`. A
`file_server` block for `/document/*` would answer before any of that and serve those bytes to
anyone, so `/document/*` must reach the app over `reverse_proxy` and **never** be file-served; the
`Caddyfile` gives it its own `handle` block with `header_down` for the CSP, `nosniff` and
`Cache-Control: no-store, private`, for the reason `/attachment/*` has one. `/documents` (the page)
is the catch-all's, and nothing may be mounted under `/documents/` (the `/attendance` trap).
Not yet exercised against a real Caddy instance: `scripts/verify-deployment.sh` checks
`/attachment/*` and should check `/document/*` the same way (reaches the app; hardened headers).

**`/attendance/` is a cutover blocker in the same way.** `POST /attendance/terminal` is the door
terminal's endpoint (`src/attendance/terminal_resource.cpp`): every request is authenticated by
the terminal's key, in the app, before anything is recorded or the roster is sent. The `Caddyfile`'s
catch-all `handle { reverse_proxy … }` already carries it, and nothing may add a `file_server` or
`handle_path` block for `/attendance/*`. `scripts/verify-deployment.sh` does not yet check it; it
should, as it checks `/attachment/*` (a `POST` with no key must come back `401` from the app).

**`/unlisted/<filename>` URLs reach the access logs.** Like `/asset/img/<file>` and
`/attachment/<id>.<kind>`, the request path is the filename, and both Wt's access log and
Caddy's record it. An unlisted file's name can name a person (tier 2) — `jane-smith.png`,
`IMG_0412.jpg` from a phone that put a name in it — so filenames can land in logs that the
application's own key-free and filename-free log lines never would. Whether to strip or rotate
those logs is a deployment-level decision, not something the application can make.

**Neither Caddy block — `/asset/img/*`'s or `/attachment/*`'s — has ever been exercised against
a real Caddy instance.** This `Caddyfile` is an unwired stub no test in this project starts (see
the CSP correction above, and the CUTOVER BLOCKER entry on the media CSP/nosniff headers). The
`/attachment/*` path's CSP and `X-Content-Type-Options` are set with `header_down` on the
`reverse_proxy` block specifically so they are closed **by construction** — `header_down` is
unconditional and applies as the response is copied back from the upstream, so it wins
regardless of where Caddy's fixed directive-ordering places the site-wide `header {}` block —
rather than by verification against a running instance. Confirm both blocks by hand after
touching either the app's headers or this file; nothing here automates that check.

### Comment thread

**FIXED: every comment-thread action used to drop focus to `<body>`.** Each action rebuilds
the whole widget, which destroys the control that had focus, and nothing set it again, so a
keyboard or screen-reader user was thrown to the top of the page. This was recorded for
posting, and was also true of Edit, Save edit, Cancel, Delete and Add attachment.
`comment_thread::rebuild_focusing(id)` now rebuilds and focuses a named target: the new
comment after posting, the edit box after Edit or a refused save, the Edit button after Cancel,
the comment after a save or delete, and the new attachment after an upload. A target that is
not a form control gets `tabindex="-1"`: focusable by script, never added to the Tab order. A
target the rebuild did not produce falls back to the "Comments" heading. The test in
`e2e/specs/tasks.spec.ts` that pinned the bug with `test.fail()` now walks all six actions and
passes.

### The task board generally

**Save permissions writes only the boxes this screen changed.** Board settings' "Save permissions"
used to post every box's state, so a screen drawn before another manager's save put that save's
fields back at their old values and logged the revert as this manager's change. The screen now
keeps what it showed (`settings_view::m_shown`) and passes it as `update_settings`' `seen`: inside
the write's own `BEGIN IMMEDIATE`, a field whose box was not changed keeps what is stored now. After
a save the boxes redraw to what is stored, the other manager's changes included. Two managers
changing the **same** box still end with the later one's choice, which is what each asked for.

**The first migration has happened: `media` is at version 2; every other domain is at its
baseline.** A fresh database gets its whole schema from `createTables()` and is stamped at
`db::migrator::baseline_version`, and a database from an older development build is recreated, not
upgraded. The people-cards release gave `media` its first delta (`media::media_migrations()`,
`media_db.cpp`): `alter table alumni add column ordinal`, guarded by a
`pragma_table_info('alumni')` count so a database that already has the column (a fresh one, made
with it by `createTables()`, or a stamp rewound by hand) is only stamped. The startup scan fills the
column with each alumnus's index in the manifest's array, and `load_alumni` orders by
`grad_year desc, ordinal, name`. **Rolling that release back means restoring the backup**: the
previous image's migrator refuses a `media` domain stamped at 2, above anything it knows, so the
site would not start against the migrated file. **From that release on, the upgrade takes the
backup itself** (`db::back_up_before_upgrade`, `src/db/upgrade_backup.hpp`, called by
`migrator::run`): before the first migration, or the first `adopt_untracked_schema`, that would
write to an existing database, it copies the file with `VACUUM INTO` to
`<approot>/backups/northtown-<YYYY-MM-DD-HHMMSS>-before-<domain>-v<from>-to-v<to>.db` (mode 0600, the
directory 0700 when it makes it), once per database file per process, and says so on stderr; a copy
it cannot make throws, so nothing migrates and `main` stops with `fatal: …`. A brand-new database, or
one already at every newest version, is never copied. **To roll back a release that migrated**: stop
the site, put the backup that release's upgrade wrote back as `data/northtown.db`, and deploy the
previous release (anything written since the upgrade goes with it). **The backups accumulate and are
never pruned**; each is a whole copy of the database, deleted by hand. The same procedure holds for
every later migration: start the new binary once by itself, confirm `schema_version` moved, then
bring it up for traffic (two first requests at the same instant could otherwise both read the old
version). A new column needs a `pragma_table_info` guard and a new table a `sqlite_master` one. **A
test that migrates a database file keeps it in a directory of its own**
(`test_support::unique_temp_path`), or the backup lands in the shared temp directory's `backups/`.

**`db::migrator::run` stamps a migration's version inside the migration's own transaction**
(`migrator.cpp`): `stamp`'s `Wt::Dbo::Transaction` nests into a no-op scope, so the delta's DDL and
its stamp commit together and no crash can land one without the other. A delta that throws "already
exists" is taken as having landed and stamped forward (a database whose stamp was rewound by hand);
any other failure is rethrown. `tests/test_migrator.cpp` pins the single commit, the recovery and
the rethrow.

**Two first contacts with a fresh database no longer rewind each other's stamp.** On an empty
volume, `auth` is first opened lazily (a visitor's session, the mail thread's tick,
`--create-admin` run beside a live container), so two connections can both read version 0. The
loser's `createTables()` fails, and its catch used to **upsert** the baseline over the winner's
latest stamp; every delta then replayed against a current schema, and an unguarded
`ALTER TABLE … ADD COLUMN` threw "duplicate column name" on every later connection, until
`schema_version` was repaired by hand. Now the winner creates its tables and stamps in **one**
transaction, and the catch calls `db::migrator::adopt_untracked_schema`, which stamps the baseline
only when no version is stored and otherwise adopts the stored one. Its insert waits for the
winner's write lock, so it sees the winner's stamp; only a wait past the busy timeout (5 s) fails
the loser's own request, and then nothing is left behind for the next connection.

~~**Still no archiving UI.**~~ **CLOSED by the archiving UI**, after Part B. See the
sub-project 4 Part A note above for what landed. The axe fixtures now populate an archived task
too, created through the editor's own Archive button rather than a direct database write.

**Drag-and-drop shipped** (spec `2026-11-30-board-drag-design.md`; see
[Board drag](#board-drag-and-drop) below). Both conditions the deferral attached held: the move menu
stays canonical, and a drop goes through `perform_move`, so it makes the same live-region
announcement and puts focus back on the moved card's "⋯".

**Search scores every task in memory, on each keystroke and each 5 s tick while a query is in
force.** `#board-search` (spec `2026-12-17-checklists-copy-search-design.md`, Part 3) has no index:
each keystroke reloads the live board and reads every task's checklist text (`checklist_text()`, one
query), then `match_task` runs over each task in memory; and while a query is in force every tick
does the same, even when the board revision has not moved, because a description edit raises no
revision yet can change what the search finds. That is fine at a few thousand tasks; a board ten
times larger would want an index (or a revision for descriptions) before it wants anything else.
A side effect of the tick's read: while searching, a tick takes in a description edit made
elsewhere (`m_rendered`'s version), so a move after it is not refused as stale the way it is with no
search; the move never touches the description, so nothing is lost.

**A query with a `.` or `..` segment never reaches the address.** A browser removes a path segment
that is exactly `.` or `..` (`%2E` too) before it sends the request, so `/tasks/find/a/../b` would
reload as `/tasks/find/b`. `board_filter_from` and `archive_query_from` refuse such a query (the
404), and the box filters by it in place but writes the address, and links the chips, without the
query (`tasks::query_is_addressable`); without scripts, Search redirects to the board without it.

---

## The archiving UI (`/tasks/archive`)

**Archiving is now version-checked, and the signature changed twice.** It was the one task write
with no version guard: `set_archived(id, archived, actor_id)` returning `bool`, which would
happily archive a row someone else had just edited. It became
`set_archived(id, archived, expected_version, actor_id)` returning
`std::expected<task_entry, task_error>`, built exactly as `move_task` is — `BEGIN IMMEDIATE`
before the read, `nested_transaction` for a caller already holding one, `not_found`, `stale`,
and the post-write row for the caller to carry forward. It was then split into
`archive_task`/`unarchive_task` when the note became atomic (below), so `set_archived` is gone
from the public surface entirely. Anything outside this repository calling either older form
will not compile.

**The archive screen has no write controls, deliberately.** Archiving and unarchiving are the
editor's `#archive-toggle` and nothing else. Two screens that could both write this flag would
have to agree about what a refusal leaves behind, and the editor already owns the conflict
surface (`rebuild_conflict_detail`) that a refusal needs. `/tasks/archive` lists and links; that
is all it does.

**A refused archive reuses the editor's save-conflict panel, with its own wording.** Pressing
Archive against a stale version shows "This task was not archived: someone else changed it while
you had it open…" over the same "What changed / Theirs / Yours" panel a refused Save raises, and
advances the form to the current row — so a second press is a deliberate act on their version
rather than a permanent refusal. `save()` and `toggle_archive()` share `adopt_current_state()`
for that, so the two cannot drift apart.

**`requires_manage` is false for `/tasks/archive`, but that flag is not what gates the route.**
`render_tasks_screen` gates the settings screen with its own explicit capability check; the flag
is what `tasks_shell` filters the sub-nav on. Flipping it for the archive would hide the link
and still leave the URL reachable. This is recorded because a test asserting "a member can reach
the archive" passes either way and proves nothing on its own — confirmed by mutation; the flag
itself is pinned in `tests/test_tasks_routing.cpp`, which does fail when it is flipped.

**The archived task's read-only editor must be reached by a direct load in the axe scan, not by
clicking the archive's own link.** Doing it by the link reproduces exactly the FALSE axe
"region" violation on the site-wide skip-link that the comment-thread scan already documents:
an internal-path click trips it, a genuine `gotoSettled()` does not, and the skip-link has
nothing to do with the page being scanned. Reproduced directly here, not assumed — the first
version of that test failed on it. The link itself is exercised by a separate test that does
not scan.

**Unarchiving is covered end to end**, on a fixture task of its own (`Temporarily shelved`) —
never `Retired jig`, which three tests above it depend on staying archived. The test restores
the task and asserts the freeze lifts in place: the notice goes, Save and the comment form come
back, the title field is enabled again, and the task leaves the archive and reappears on the
board.

That test earned its keep immediately: it caught a defect the read-only work had introduced,
where `toggle_archive` relabelled its own button and left the notice, the disabled fields, the
missing Save button and the thread's forms all describing the task's previous state until a
reload. `task_editor` grew a real `rebuild()` for it.

**`notifications_view::verb_phrase` now has seven of its eight branches exercised**, up from
five. `"archived"` and `"unarchived"` were unreachable while archiving had no UI, and were
rendered by nothing — not the e2e suite and not a unit test. Group 3's fixture now has the
COACH archive and restore the task the student watches, which is what makes both reach a real
notifications screen: `unread_for` excludes a viewer's own actions, so a restore the student
performed themselves would produce nothing for them to read. `test_notifications_view.cpp`
pins the two sentences directly as well.

The eighth, `"created"`, stays unexercised and cannot be fixed by a better fixture: a task
event notifies the task's watchers as they stand inside its own transaction, and inside
`create_task`'s nobody watches the task yet (the auto-watch follows the commit), so a `created`
row is never written by a live path — the assignees get `assigned` instead. The sentence is kept
because a row with no sentence would render its raw token.

**An archived task is frozen, and the freeze is enforced at the data layer.** Archiving hides a
task from the board and the timeline (`list_tasks(include_archived=false)` is what both call)
and stops it changing: `update_task` and `edit_comment` return `task_error::archived`,
`post_comment` and `add_attachment` return their existing `0`, and `delete_comment` and
`delete_attachment` return `false`. The widgets stop offering the controls too — no Save, no
comment form, no attachment form, no per-comment Edit or Delete, fields and assignee checkboxes
disabled — but that is a convenience, not the guard: every one of those writes is refused even
when driven straight past the missing control, and there are tests that do exactly that.

`update_task` and `edit_comment` check archived **before** the version, so a task that is both
archived and stale is refused as archived — reporting stale would send the caller round a
reload-and-retry loop that cannot end in a write.

**Three writes are deliberately exempt** — two of them from the start, and a third added with
the attachment review screen. The archive-flag write itself, or Unarchive would be unreachable
and the freeze permanent. And `purge_assignments_for_user` (with `purge_assignments_on`, the
user-removal hook), because current state must not name someone who is gone — that is a system
write, not a person editing, and an archive that kept naming departed members forever would be
worse than the inconsistency. Both of those exemptions are pinned by their own test,
mutation-checked in the over-reach direction, which is the one that matters for an exemption.

The third is `remove_attachment` with `allow_archived` **true**, and it is shaped differently
from the other two on purpose: it is not an exemption the method grants itself, it is one the
caller has to name at every call site, and `/admin/media/tasks` is the only caller that names
it. `delete_attachment` — the same freeze, the same table — still refuses. So a takedown request
reaches an archived task's photographs and nothing else does; see the Attachments section above
for why archived tasks are exactly where the oldest photographs are. Pinned by its own tests in
both directions: refused without the opt-in (row and file both still there), removed with it.

**Watching an archived task is still allowed**, and is the one thing the freeze deliberately
does not cover. A watch is the viewer's own subscription rather than task content, and the thing
a watcher most wants to hear about an archived task is that it has been restored — freezing the
toggle would mean you could not ask to be told.

**The archiving reason and the archive are one atomic fact.** Archiving takes an optional
reason, written as an ordinary comment attributed to the archiver inside the archive's own
transaction, after the version check and before the flag flips. That order is forced rather than
chosen: `post_comment_locked` refuses an archived task, so a note written after the flip could
not be stored at all. Both roll back together, so a refused archive leaves no explanation
standing for something that never happened.

This was not true when the feature first landed — the editor posted the comment and archived in
two separate calls, and the refusal message had to apologise for the gap. Closing it took
splitting `post_comment` into `post_comment_locked` (everything inside the caller's transaction)
and `engage_watches_for_comment` (the part that must follow the commit, because `engage_watch`
opens its own transaction).

**`set_archived` no longer exists; `archive_task` and `unarchive_task` do.** Two functions over
one private helper, so that "unarchive with a note" cannot be written down — `unarchive_task`
has no note parameter to misuse. A note on unarchiving would have to be written AFTER the flag
flips, which is the opposite order and a different feature; rather than document that as a trap,
the signature removes it.

**A blank or whitespace-only reason posts nothing**, deferring to `post_comment`'s own
`is_blank` rather than second-guessing it — and the editor treats that refusal as "no reason
given", never as a failed archive. The reason field is not built at all on an already-archived
task: restoring one has nothing to explain.

---

## Testing traps

`CLAUDE.md` makes break-the-code verification a project rule: when adding a test, delete the
code it covers and confirm the test fails before trusting it. This section is the traps that
rule walks into.

**A lane is a promise that nothing in another lane touches what its states touch.** The e2e run's
wall time is its longest worker queue, not the server (README, "How a run is ordered"), so the
accessibility state sweep runs in lanes (`a11y-states.spec.ts`, `Lane`) and two parts of
`admin.spec.ts`'s editing cycle run in workers of their own. Lanes run at the same time, against
one server, as the same coach: two states in different lanes that type into the coach's working
copy of one item end with "You're editing this in another tab", two that upload to the coach's tray
break `uploadTrayPhoto`'s "exactly one photo added", and a state that types `fixture.svg` into a
copy takes it off the Unused list another lane is scanning. None of that fails every run; it fails
when two states happen to overlap. So a new state joins the lane of the states that share its
fixtures, and a test moved out of `admin.spec.ts`'s main queue must make everything it touches
itself, as the pages, inbox and album parts do. Moving a state to a shorter lane to save time is the
change to check against that list first.

**`tests/CMakeLists.txt`'s per-target source lists were hand-copied, and three bugs came
out of that before they were factored.** Recorded because the mechanism is not specific to
this file: a target's source list is not covered by any test, so a wrong one either fails to
link (loud, cheap) or silently changes what a test is measuring (quiet, expensive). All three
were the quiet kind:

- `attachment_orphans.cpp` and `attachment_resource.cpp` were each listed **twice** in
  `test_revision_db`, from a scripted edit whose second pass matched text its own first pass
  had inserted. CMake de-dupes sources *before* it generates anything, so this never reached a
  build file, never changed a link line and never turned a test red — it was visible only by
  reading the source of the build. **No inspection of the generated files could have found
  it**, which is worth holding on to: it is the reason the check below had to be added at
  configure time rather than derived from `DependInfo.cmake`.
- `test_site_shell` carried `-DBUILD_VERSION="test"` alongside a comment claiming it matched
  what the top-level `CMakeLists.txt` does. It did not: `build_version.hpp` is included after
  the command line and **redefines the macro**, so the assertion expecting 16 lowercase hex
  characters was passing against the real stamp while the build claimed to supply a
  4-character string. A "'BUILD_VERSION' redefined" warning fired on every build of that
  target and was routinely scrolled past.
- One feature grew the same seven-line `mail/*.cpp` block in **eight** targets at once.

**Now factored into six module groups**, at the top of `tests/CMakeLists.txt`:
`NTR_AUTH_SRC`, `NTR_TASK_DB_SRC`, `NTR_MEDIA_SRC`, `NTR_MAIL_SRC`, `NTR_QR_SRC`,
`NTR_ADMIN_CORE_SRC`, plus `NTR_ADMIN_SCREEN_SRC` composed from two of them. Adding a source
to one of those modules is **one edit**. Each group is an exact co-occurrence class derived
from what the targets already linked, not a taxonomy imposed on them, and **nothing any target
compiles or links changed**.

Verified by configuring the pre-change tree and the post-change tree into two scratch build
directories and diffing, for each of the **84 real test executables**, three generated files
rather than one:

| file | what it settles |
|---|---|
| `CMakeFiles/<t>.dir/DependInfo.cmake` | the resolved source list |
| `CMakeFiles/<t>.dir/link.txt` | objects, libraries and link flags |
| `CMakeFiles/<t>.dir/flags.make` | `CXX_DEFINES`, `CXX_INCLUDES`, `CXX_FLAGS` |

84 targets, zero differences on all three. **`flags.make` is the one that matters most here**,
and it was nearly left out: compile definitions do not appear in `DependInfo.cmake` or
`link.txt` at all, so a check built from those two would have been blind to exactly the
`-DBUILD_VERSION` class of bug this entry is about. That the comparison is not vacuous was
confirmed the way any other test here is — by putting the bug back: adding
`target_compile_definitions(test_site_shell PRIVATE BUILD_VERSION="test")` makes the diff
report `FLAGS test_site_shell`, and removing it returns the count to zero.

A first pass reported "112 targets". That number was padded: it counted the 28
`Continuous*`/`Experimental*`/`Nightly*` pseudo-targets `include(CTest)` creates, which have
empty `DependInfo.cmake` files and compare equal for free. The real coverage is 84/84.

**The configure-time guard has two limits, and they are written down rather than left to be
assumed.** It walks `BUILDSYSTEM_TARGETS`, which is **per-directory** — it sees the executables
declared in `tests/CMakeLists.txt` and nothing else, so a duplicate in the top-level
`CMakeLists.txt` would still pass unnoticed. And it catches a source listed **twice**, never a
source listed once and not needed: a target that pulls in a whole group for one file still links
the rest, and only a reader notices. That second one is the failure the 41 literal lists below
exist to avoid, and it remains a review question rather than something the build can answer.

**43 of the 84 targets use a group; 41 keep literal lists on purpose.** That is the part worth
not undoing. `test_password_rules`, `test_mentions`, `test_task_permissions`,
`test_manifest_document`, `test_media_db`, the four `mail/*` unit tests and the `qr/*` ones
below the top of the encoder stack each link a **strict subset** of a group. Pulling in the
whole group to shorten one of those lines would add sources a target does not use, which is
how link time and coupling grow without anybody deciding to grow them — and it would take away
the thing a reviewer reads a source list for. The file says this in its own header; the rule
is that a group is a set of files that travel together, never a convenient bundle.

The two halves are not exclusive, and an earlier version of this entry got that wrong by
naming `test_user_admin_widget` (since removed, with the widget, by the layout overhaul) as an
example of a literal target. It is not one: it uses
`${NTR_QR_SRC}` and `${NTR_AUTH_SRC}`, both whole, and writes out only what it does *not*
share with `test_members_section` (no `contact_guard.cpp`, no mail module). That is the
ordinary case — take the groups you fit entirely, write the rest by hand — and it is a
better illustration of the rule than a fully literal target is.

**Grouping introduced a new silent form of the duplicate bug, and there is now a guard.**
`${NTR_AUTH_SRC}` plus a literal `user_db.cpp` is the same mistake as listing a file twice,
wearing a disguise that is easier to write by accident — and de-duplication hides it just as
completely. The `SOURCES` target property, unlike anything under `CMakeFiles/`, preserves what
`add_executable` was handed *before* CMake de-dupes it, so the bottom of
`tests/CMakeLists.txt` now walks every executable in that directory and calls
`message(FATAL_ERROR ...)` on any repeated source. It is an error rather than a warning
because there is nothing downstream to notice: no build output differs.

Confirmed by reintroducing both shapes, per the project's break-the-code rule. Adding
`qr/galois.cpp` beside `${NTR_QR_SRC}` in `test_members_section` fails the configure naming
that file; so does re-adding the second `attachment_orphans.cpp` to `test_revision_db`, which
is the original bug exactly. Both restore to a clean configure when removed.

**A green `ctest` is not evidence about any of this.** A target that gained an unnecessary
source still passes; so does one carrying a `-D` that nothing reads; so did the duplicate, for
as long as it was there. What settles it is the three-file diff above and the configure-time
guard — not the suite.

**A restored source file with an older mtime does not get rebuilt, so a clean `git status`
can be running a mutated binary.** This is the one that matters, because it corrupts the
verification ritual in *both* directions: a mutation that was never compiled reads as a
false "survived", and a restore that was never compiled reads as a false "KILLED" on the
next test you run. The build is Unix Makefiles, which compares source mtime against object
mtime; `cp -p`, `git stash pop`, an editor that preserves timestamps, and any restore from a
copy taken earlier all hand back a file older than the object built from the mutation.

Reproduced mechanically rather than reasoned about: appending the line `this is not C++ at
all` to `src/admin/content_export.cpp` and then backdating it with `touch -d '2020-01-01'`
made `cmake --build build -j` exit **0**, having compiled nothing. `touch` on the same file
produced seven compiler errors. So the tree was, at that moment, a checkout whose sources do
not compile and whose test suite passes.

**Remedy: `touch` the file after restoring it, then rebuild.**

```bash
git checkout -- src/whatever.cpp && touch src/whatever.cpp && cmake --build build -j
```

`git status` is not evidence here and neither is a green `ctest`. The only thing that
settles it is a build that actually recompiled the file.

**`ctest -R <name>` silently matches zero tests when `<name>` is an executable name rather
than a Catch2 case name — and exits 0.** `catch_discover_tests` registers every CTest test
under its Catch2 *test-case name* (the string literal inside `TEST_CASE(...)`), not the name of
the binary that contains it. So `ctest -R test_contact_db`, or `ctest -R contact_db` — anything
built from the executable's own name — matches nothing, prints `Total Tests: 0`, and exits 0. A
verification step written that way reports success having run nothing: the same false-green the
mtime trap above produces, by a different route. Run the binary directly
(`./build/tests/test_contact_db`, optionally with a Catch2 tag filter) or run the whole suite
with a bare `ctest`. **The trap is not that `-R` never works — it's that `-R` with a
test-binary's name silently matches nothing.** A handful of tests are registered a different
way, with an explicit `add_test(NAME ...)` rather than through `catch_discover_tests`, and
`-R` with *their* name works exactly as it looks like it should: `contrast_css`, plus four
export-guard tests in `tests/CMakeLists.txt` — `export_guard_reset`,
`export_guard_make_approot`, `export_content_refuses_a_missing_database`, and
`export_content_refuses_a_missing_database_with_a_failing_exit_code` (lines 327, 333, 342 and
358 respectively). None of those five happens to collide with a Catch2 binary name, so the
specific "guess the binary name, get zero results" failure this entry warns about doesn't fire
on them in practice — but they are not evidence against the trap, they're just outside it,
registered a different way.

**Every `Wt::Test`-based executable used to abort under ASan — Wt's own defect, FIXED by the
Wt 4.15 upgrade.** `new-delete-type-mismatch`: allocation at `WebSession::WebSession`
(`make_unique<WUrlFavicon>`, 48 bytes, `WebSession.C:108`), deallocation at
`WebSession::~WebSession` through `unique_ptr<WFavicon>` (16 bytes, `WebSession.C:294`) — both
frames inside Wt 4.13.1's own source, fired from `WTestEnvironment`'s destructor. The cause was
that 4.13.1's `WFavicon` had no virtual destructor, so deleting a `WUrlFavicon` through it was
undefined behaviour. 4.15.0's `WFavicon.h` declares `virtual ~WFavicon() = default;`, and
`test_form_field` and `test_claim_page` built in `build-asan` against 4.15.0 pass with
`ASAN_OPTIONS` unset. **The `ASAN_OPTIONS=new_delete_type_mismatch=0` workaround is no longer
needed**, and should be dropped: it also hides genuine mismatches in this project's own code.

**Wt's `Dbo::backend::Sqlite3` leaks its handle when the database cannot be opened, and the
development machine runs a locally patched Wt to close it.** Both constructors throw on a
failed `sqlite3_open()` without the `sqlite3_close()` SQLite requires, so every failed open
leaks 1320 bytes in 8 allocations. Here it surfaces as the only ASan failure in the suite,
`test_members_section`'s "a failure while sending looks exactly like every other outcome",
which points mail at an unopenable database on purpose: `mail::service::send_now` →
`mail::queue` → `db::open_domain` → the Wt constructor. In production it costs that much per
mail attempt only while the mail database is unopenable (a permissions mistake), so it is a
real leak but not an urgent one. It is present in 4.13.1 too; it surfaced only now because the
favicon abort above used to end every `Wt::Test` process before LeakSanitizer's exit check ran.

Reported upstream as [Redmine #15003](https://redmine.emweb.be/issues/15003), with the fix and
a regression test in [emweb/wt#257](https://github.com/emweb/wt/pull/257). The same patch is
installed in `/usr/local` from branch `fix/sqlite3-open-leak` of the
`third_party/wt-4.15.0` clone. **Two consequences until a Wt release carries the fix:** the
Dockerfile builds stock 4.15.0, so the image has the leak; and an ASan run on a machine with
stock 4.15.0 fails that one test. Neither is a defect in this project. When the fix ships,
bump `WT_VERSION` and go back to a stock install.

**ASan cannot see an overread inside a `std::string`'s small-string buffer, and the plain build
is a required second gate for that reason, not an alternative to running ASan.** libstdc++
stores strings of 15 bytes or fewer inline (small-string optimisation); a one-byte overread
past such a string touches the object's own storage, which ASan has no way to flag — it only
tracks heap allocations. The identical overread against a heap-allocated buffer
(`make_unique<char[]>(4)`, say) is caught immediately. Every truncation fixture in
`tests/test_upload_guard.cpp` and its JPEG/PNG counterparts is 2–8 bytes — squarely inside the
blind spot — so an ASan run alone is not evidence that a bounds check holds on the inputs these
tests actually use; a fixture whose bounds ASan should police needs to be heap-allocated and
past the 15-byte threshold. Separately, the *plain* build (no `-DNDEBUG`) is where libstdc++'s
own `_GLIBCXX_ASSERTIONS` are live — confirmed on by default in this toolchain — and it is the
only build that catches the short-prefix cases a truncation loop over a binary parser is made
of, so it is a required second gate, not a fallback for when ASan isn't available. The validated
sanitiser configuration:

```bash
cmake -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
```

`RelWithDebInfo` defines `NDEBUG` (so this build cannot double as the plain-build gate above)
while keeping enough symbol information for a readable ASan report.

**`e2e/specs/contact.spec.ts:67` fails under CPU load.** Pre-existing, unrelated to the CMS
work, and deliberately left alone by it. It is the valid-submission test, which sits on a
`waitForTimeout(3500)` to clear the contact form's minimum-fill-time guard; under enough
concurrent load the subsequent click and its round trip miss the window the assertion
expects. **So the e2e suite as a whole is not loaded-green.** `admin.spec.ts` and
`members.spec.ts` were measured at 5 clean runs of 5 against 48 busy loops; the full suite
was not, and this test is why.

**The Wt e2e race is a long tail, and the structure is the mitigation, not any one fix.**
Four rounds of this work fixed four *distinct* sites. Wt exposes no "the widget tree is
stable now" signal, so every guard against the progressive-bootstrap race is a heuristic
about a specific interaction, and the next one will be somewhere nobody has looked. What
converged is structural, and it is worth preserving deliberately when editing these specs:

- **Coverage survives failures.** Assertions are spread across independent tests rather than
  chained through one long scenario, so a single flake costs one test, not ten — and the
  report still says which behaviours were verified.
- **Setup retries; assertions never do.** Getting into a state (claiming an account, signing
  in, opening an editor) is allowed to insist. The thing under test gets exactly one look. A
  retrying assertion measures the retry loop, not the site.
- **Save confirmations are read back from a server-rendered document, not the on-screen
  form.** The form is the thing racing; a fresh load of the same URL is not.

**A negative result, recorded because it looks like an obvious improvement and is not:**
making `claimAccount` retry into the already-rebuilt form on screen instead of reloading the
claim URL measured **2 clean runs of 5**, worse than the **4 of 5** it replaced, with every
attempt refused and the whole retry budget spent. Re-submitting into a claim widget that has
already refused once does not deliver the value; only a fresh page does. The reasoning that
a reload "re-enters the bootstrap race and must therefore be riskier" is exactly backwards.
The full note lives at the top of `claimAccount` in `e2e/claim-flow.ts` so nobody removes
the reload without reading it.

**The one failure the retry budget cannot recover, and what it looks like from six tests away.**
`claimOutcome` reports `pending` when a submission is never announced — which covers two different
facts: the post reached no handler (the link is untouched), or it reached one and the client missed
"password is set" inside the 8s poll. Only the second is unrecoverable by retrying, and it announces
itself on the next attempt as `spent`, because *our own* submission consumed the single-use link.

`e2e/specs/a11y-states.spec.ts`'s fixture is the suite's worst exposure to it — two single-use
claims, two browser contexts and a dozen Wt round trips, against one server shared with every
other worker. It now runs in the `setup` project (tagged `@setup`), before `long` and `main`, because the
sweep's lanes run in other workers at once and all need its accounts; so when it loses, **the run
stops there**: `long`, `main`, `webkit-iphone` and `serial-after-all` report as not run, within the first
minute. Before that it was **every state in that file failing with it**. Neither is a silently
vanishing gate (`retries: 0` there is deliberate), but the second used
to be an hour of investigation each time, because the six failures surfaced as an `ENOENT` raised
inside `browser.newContext()` for a missing storage-state file: a stack pointing at `openFor`,
naming a path, and saying nothing about the fixture that was supposed to write it. `openFor` now
checks for the file first and throws a message that names the fixture test and says this is a
consequence rather than the failure.

Two things deliberately NOT done. The gate is not made optional — a missing coach state still
fails every state that needs it. And `claimAccount` does not treat `spent` as success by default:
its contract includes leaving the page on the claimed screen, and `members.spec.ts` asserts
`password is set` on the line after it, being the spec that exists to test this flow. The recovery
is opt-in (`spentAfterPendingIsClaimed`) and taken only by the a11y fixture, which is provisioning
rather than testing the claim screen. It is sound rather than hopeful: `spent` following one of
this call's own `pending` attempts can only mean our post, carrying our password, succeeded —
`claim_page` validates before it redeems, so a refusal never consumes the link, which
`members.spec.ts` asserts directly. A recovered run logs that it recovered, and says the page is
not on the claimed screen.

**The e2e contact rate limiter is a shared budget the suite runs close to, and a
slow-confirmation retry can double-file a submission.** `contact::rate_limiter` defaults to 5
submissions per IP per hour (`max_per_ip_per_hour`); in a representative full-suite run the
contact-related tests were already at 4 of that 5 before the admin-inbox tests, which file
additional submissions of their own, had run at all. Separately, `submitContactMessage`'s retry
logic can genuinely double-file: `store.record()` and the limiter's `allow()` both run
synchronously in the click handler, before the confirmation text is set, so a slow confirmation
makes an already-accepted submission look like it needs retrying, and the retry files a second
row. The helper's own comment claims safety "because a rejected submission never reaches
`store.record()`" — true for a rejection, silent on the accepted-but-slow case that is the only
reason the retry exists at all. Tests that read a submission back by name use `.first()`
deliberately, tolerating a duplicate rather than being protected from producing one. Not a fix,
and not intended as one: raising the limit or adding a read-before-write path would blunt a real
abuse control for a testing convenience.

**A click followed immediately by a hard navigation is a race, and Wt 4.15 moved where it
falls.** `clickSettled` resolves once the click is *dispatched*, not once Wt's client has sent
it, and a `page.goto` right after cancels anything still unsent. Wt 4.15 reworked the client
event queue (`queueEvent` / `encodingEvent` in `Wt.js`), and it sends a click a few
milliseconds later than 4.13 did. That was enough to flip `tasks.spec.ts`'s comment-delete
fixture from always winning to always losing — but only with `a11y-states.spec.ts` running
first, so `tasks.spec.ts` alone stayed green and the failure looked like cross-spec
interference. Proven, not inferred: the identical commit built against Wt 4.13.1 passed the
same pair 42/42, and a Playwright trace of the 4.15 run showed the click producing **no request
at all** in the 35ms before the navigation. It also failed loudly as TWO unrelated-looking
tests, because the aborted `beforeAll` never reached its later account-deletion step, and the
notifications test then reported a missing "removed a departed member" sentence.

The rule, already followed by `saveTaskEditor`: after any click whose server effect a later
step depends on, wait for that action's **own** on-screen result before navigating — the live
region, an in-place rebuild — and only then reload to confirm. A human cannot click and
navigate within 35ms, so this is a property of the tests, not a defect users can hit. The next
site that clicks and then navigates without that wait will fail the same way.

**Under forced colours, axe reports a contrast failure the browser never paints — so a
forced-colours state can never go in the zero-exclusion state registry.** axe evaluates the
*authored* colours: emulate `forced-colors: active` on an open tooltip and it reads `#ded7f0` on
white and reports it, while the browser is actually painting `CanvasText` on `Canvas`. A
`states` entry for it would be red for a reason that is not real, and the registry has no
exclusion mechanism by design. So `a11y-states.spec.ts`'s forced-colours check is a plain
computed-style test outside the registry (`expectForcedColoursSafe`): the tooltip has a
non-`none` border, and each icon's stroke is the forced text colour and differs from what it
is drawn on. The second half has its own trap. Under forced colours **every page background
computes to `rgba(255, 255, 255, 0)`**, so "the nearest opaque ancestor's background" finds
nothing and a stroke-versus-background comparison passes vacuously against transparent. The
helper therefore resolves `Canvas` itself — a probe element with `background-color: Canvas`,
which the browser does resolve to an opaque colour — and asserts that the colour it compares
against is an opaque `rgb()` before comparing. The next forced-colours check needs the same
probe, not the ancestor walk alone.

**A Wt session that dies on "database is locked" looks like a lost click.** SQLite refuses to
upgrade a deferred transaction that has already read to a write while another connection holds
the write lock, and it answers `SQLITE_BUSY` at once instead of waiting out the busy timeout,
because waiting could deadlock. Wt::Dbo throws that exception. Wt treats an exception in an event
handler as fatal to the session, so the press does nothing: the summary stays empty, and the
test's next expectation times out. The server's stderr in the Playwright output shows
`Wt: fatal error: Sqlite3: ... database is locked`.

- **Where it happened.** A full run logged it on `user_db::redeem_claim` four times. It was also
  behind `attendance.spec.ts`'s create-student submit whose summary "stayed empty for 10 s".
- **What changed.** Every `user_db` write now opens with BEGIN IMMEDIATE through its
  `write_transaction`, and `redeem_claim` does its bcrypt before taking the lock. The other
  stores' write paths (`task_db`, `contact_db`, and the rest) were not audited for the same
  read-then-write shape. Read the server log for this line before calling a lost click a test
  race.
- **"Create and open" was the same thing, on `task_db`.** `a11y-states.spec.ts`'s fixture once
  saw "Create and open" create the task and leave a board with no popup and no editor. The task
  was committed; then its auto-watch (`consider_auto_watch` → `set_watching_seeded`, now
  `set_watching`, after the
  create's commit) read the watch row under a deferred BEGIN and hit `database is locked` on the
  insert, Wt ended the session, and the browser came back to a fresh board at `/tasks` showing the
  new card. Reproduced with four browser contexts at 4x CPU throttling doing Create and open in a
  loop (4 of 32 failed, every one logging `insert into "task_watch" ... database is locked`).
  After the fix the same loop ran 80 times with no failure and no lock error.
  `task_db`'s three check-then-insert writes — `set_watching_seeded`, `mark_read` and
  `set_prefs` — were fixed first (the first two since replaced by `set_watching` and the
  notification marks, which take the same lock); a review then found the same shape in `post_comment`,
  `delete_comment`, `add_attachment`, `delete_attachment`, `remove_attachment`, `create_type`,
  `update_type` and `purge_assignments_for_user`. All eleven now take the write lock first through
  `db::read_then_write` (`src/db/immediate_transaction.hpp`; `task_db::check_then_write` is its
  name there). `test_task_concurrency.cpp` holds another session's write open across each and
  checks it waits instead of throwing; every one of the eight added cases threw before. The rest
  of `task_db` is clear: its other writes either already opened with BEGIN IMMEDIATE
  (`update_task`, `move_task`, `archive_task`, `delete_type`, the blocker writes,
  `update_settings`, `edit_comment`) or write before they read (`create_task`, the constructor's
  indexes).
- **And on `content_db`, `contact_db` and `media_db`.** A later full run lost a session on
  `delete from "section" ... database is locked` under `admin.spec.ts`'s re-point test: a
  `content_db::transaction_scope` (an editor's save, a re-point, a revert) reads and then writes.
  Every scope now opens with BEGIN IMMEDIATE. The same audit found `contact_db::set_handled` and
  `remove_submission` (find, then write) and `media_db`'s four upserts and four prunes (find or
  list, then write); each now uses `db::read_then_write`. `test_content_writes.cpp`,
  `test_contact_db.cpp` and `test_media_db.cpp` reproduce the lock error without the fix
  (`tests/held_write.hpp` holds the other session's write). `attendance_db` was already clear:
  its read-then-writes open with BEGIN IMMEDIATE and its other write (`mark_seen`) writes first;
  `auth::user_db` and `revision_db` open their writes IMMEDIATE. `mail::queue`'s `mark_sent`,
  `mark_attempt_failed`, `mark_permanently_failed`, `set_digest_watermark` and `enqueue_digest`
  use it too (`test_mail_queue.cpp`): a `mark_sent` that failed after the SMTP send left the row
  pending, and the next tick sent the mail again. A digest is queued once for the same reason —
  see "A digest and its watermark are one write" under Part D.
- **A lock is waited for 5 s, not 1.** Wt's `Sqlite3` sets `busy_timeout` to 1000 ms
  (`Sqlite3.C`, `init()`), which a BEGIN IMMEDIATE waiting correctly could still outlast under a
  full run's load, and the throw is just as fatal to the session. Every connection is a
  `db::immediate_sqlite3` (`db::open_domain` makes one for a path), whose constructor sets
  `db::busy_timeout_ms` (5000); `test_media_db.cpp` reads it back from both. A write that waits
  longer than that still ends the session.

**The attendance bell checks self-skip on 1 and 2 August.** The forgotten sign-out notice covers
this season only (1 August onwards; see "The bell's Attendance notice is this season's only"), and
the e2e tests plant their forgotten day yesterday (`attendance.spec.ts`) or a day or two back
(`a11y-states.spec.ts`'s "bell with an Attendance notice"). On 1 August, and on 2 August for the
a11y state, that day is last season's, so there is no notice to reach: `attendance.spec.ts` skips
its bell assertions and the a11y state calls `test.skip`. A run on those days is green with the
bell's Attendance group unscanned. Run the suite with the clock moved, or on another day, before
trusting a bell change made then.

**An e2e test that opens a robot's editor must use `openSeededRobotEditor`
(`e2e/robot-editor.ts`), never the first robot link on `/admin/robots`.** The list is newest year
first, and admin.spec.ts's adopt test creates a robot dated this year — so it lists first — and
deletes it. A test that opened "the first robot" while that one existed opened a robot being
deleted under it. The failure restarted the Playwright worker, which re-ran global-setup and
re-published `e2e/.media` (removing `media/tasks/`) under every media test still in flight, so
one race showed up as half a dozen unrelated failures. The helper opens the last, oldest seeded
robot, which no test creates or deletes.

**The e2e suite outgrew the sign-in per-address cap, and the cap has a test-only override.** The
per-IP sign-in limiter (100 an hour, `contact::sign_in_max_per_ip_per_hour`)
is spent by the sign-in form, the forgot-password form and Change password, and every e2e
request comes from 127.0.0.1 to one shared server. One full run counted 94 sign-ins and 2
reset requests before the limiter refused a fresh account's first sign-in (a per-username
refusal is impossible there), with Change password presses making up the rest; the refused
sign-in shows the ordinary "We could not sign you in", so it read as a flaky test in whichever
spec happened to be last. `NORTHTOWN_SIGNIN_MAX_PER_HOUR`, resolved by
`contact::resolve_sign_in_max_per_hour` under the contact cap's rule (1 to 10000, a warning
and the default otherwise, an override logged as test-only), is set to 2000 in
`playwright.config.ts`. It must not be set in production. The per-username cap (10) has no
override; a spec that signs one account in more than ten times an hour still has to save its
session instead.

---

## Content owed by the team

**35 `NEEDS-INPUT` markers in `content/`.** Each records something the live site does not
publish, rather than something invented to fill the gap. Mostly robot specifications and
awards; `/robbie-14` sits behind a member login so its description could not be read; seven
pages have no meta description. `grep -rn NEEDS-INPUT content/` lists them.

**One marker records a bug on the existing site, not a gap in this one.** The sponsors page
links "Harrah's Charitable Fund Foundation" to a US Navy recruiting URL. It was neither
propagated nor silently corrected — the team should supply the right URL.

**`content/events.json` is empty**, because the live site had no future events to transcribe.
Both `/upcoming-events` and `/schedule` render their empty states until events are added.

---

## Deferred technical debt

Work that has to be done at some point. An entry leaves this list when it is paid; a deliberate rule
or an accepted limit goes under "By design" instead, and agreed new work in `docs/future-work.md`.

Nothing is on this list now (2026-12-09).

---

## Outbound email (sub-project 5, Part A)

**Mail is optional, and unconfigured is a supported state.** No SMTP host
means no thread, one informational line at startup, and `enqueue()` as a
logged no-op. Every screen behaves as it did before Part A existed.

**A queued message is deleted the moment it is sent.** It can carry a live
account-takeover link once Part C lands, so it exists in the database only as
long as delivery takes. A permanently failed message keeps its recipient,
subject and error, and **loses its body** — enough to show that mail is
broken, without retaining what it would have carried.

**Every SMTP failure is treated as temporary.** Wt's client does not surface
the server's status code, so the transport cannot tell a full mailbox from a
rejected address. Treating an unknown failure as permanent loses mail;
treating it as temporary costs only the attempt cap (5). A genuinely dead
address therefore takes five ticks to give up on rather than one.

**The inbox stores every contact message whether or not mail is configured.** The contact digest
tells the team address that messages arrived; it is not how they are delivered. `/admin/inbox` is
the record, so a digest that failed, or a site run without `NORTHTOWN_SMTP_HOST`, loses nothing.

**The contact digest advances its watermark even when nothing was composed.**
Otherwise a quiet week leaves the recipient permanently due and every tick
rebuilds an empty digest.

**An unrecognised `NORTHTOWN_SMTP_ENCRYPTION` value falls back to the secure
default (`starttls`), not to `none`.** The three other config strings this
module reads (`contact_digest_at`, `digest_default_at`, `digest_timezone`)
all fall back to a sensible default on a typo, and none of those typos costs
anything but a slightly wrong schedule. Encryption is different: falling
back to `none` on a typo would silently send credentials and message bodies
in the clear, which is strictly worse than refusing to start — and worse in
a way an operator watching for a startup failure would never see. Falling
back to `starttls` instead means the worst a typo costs is a connection
that fails loudly (against a server that genuinely does not support
STARTTLS) rather than one that "succeeds" insecurely.

**`local_now()` falls back to UTC on an unknown timezone** rather than
throwing, because throwing would take the sending loop down over a
configuration typo. A digest arriving some hours off is visible and
complainable; a sending thread that died silently is not.

**Nothing in `ctest` or Playwright starts an SMTP server.**
`scripts/verify-deployment.sh` covers real delivery against a throwaway
mailpit container, and it is a gate you run rather than one that runs itself.

### Optional account email (Part B)

**Unverified is treated exactly as absent, everywhere.** `verified_email()` is
the only function a sender may ask, and it answers nothing until the address
has been proved. A claim link is a complete account takeover, so mailing one
to an address nobody proved they hold would hand the account over — this is a
security boundary, not politeness.

**A verification token stores the address it was minted for.** Changing the
address deletes outstanding tokens, and redemption checks the address again
for the case where two links raced. Without that, a link requested for one
address could verify a different one.

**Two accounts may hold the same address, deliberately.** Password reset looks
up by username, so uniqueness buys nothing — and enforcing it would disclose
that some other account already uses that address.

**The address check is only `@`-shaped, plus what an address may not carry.**
Anything cleverer refuses real addresses; the actual proof that an address works
is that its owner opened the link sent to it. But `auth::looks_like_an_address`
refuses any control character, whitespace, `<` or `>`, because `Wt::Mail` writes
the address into the SMTP `RCPT TO` command and the To header without escaping
either: a line break in a hand-made post (a browser strips them from an
`<input>`; a crafted request does not) injected commands — extra recipients, or
whole messages — through the team's mail account. `smtp_transport::send` also
refuses, permanently and before connecting, any message whose recipient or
subject holds a CR or LF, which covers an address saved before the check and any
future caller that forgets it. An address already stored with one of the newly
refused characters stays stored until its owner changes it; mail to it is
abandoned rather than sent.

**Adding an address is rate-limited on both limiters**, because the Save button
sends mail to an address somebody typed — without a limit it is a way to make
the site mail-bomb an arbitrary person.

**`/verify/` was the eleventh reserved prefix when it landed** (`/theme/`, from the dark
theme, has since made twelve). `seed_loader.cpp` refuses a page slug of `verify` at seed time.

### Self-service password reset (Part C)

**The form answers with one sentence whatever happens** — unknown username, no address on
file, an unconfirmed address, a spent rate limit, or a link genuinely sent. Any difference
would make it an oracle for which usernames exist and which members can receive mail. That
means a member who mistypes their username sees the same reassuring sentence as one who did
not, and will wait for mail that never arrives; the explanatory text above the field says so
in advance, which is the only mitigation that does not reopen the oracle.

**`begin_password_reset` takes a username and no actor.** It mints as `auth::actor::system()`,
which is exempt from every permission check in `user_db` — it is `--create-admin`'s — so a
reset function that accepted an id and an actor would be one careless refactor away from letting
a visitor mint a takeover link for any account they can name. The function chooses the account
itself, from a username, and refuses unless that account has already proved the address the link
will go to.

**A member with no confirmed address still needs a coach to reset, on purpose.** Without one, a
member's way back in is a coach pressing **New claim link**. That is not a gap to close later:
most members of this team are minors, an address is optional and never prompted for, and the coach
path is the floor the whole design rests on. A fresh claim link is a complete takeover of the
account it names, so `mint_claim_token` enforces the same actor check as `create_user`,
`change_role` and `remove_user` for that caller, and records a `claim_reissued` event either way.

**Asking twice replaces the first link rather than adding a second.** Somebody who asks again
because the first mail was slow must not end up with two live takeover links for their account.

**The link is destroyed before the mail is enqueued, not after.** `begin_password_reset`
commits its own transaction — and `mint_claim_token` inside it has already deleted every
earlier claim token for that account, a coach-minted provisioning link included — and only
then does `members_section.cpp` call `send_now` to enqueue the message. If that enqueue throws
(a locked outbox; it is caught and logged, because the response must not change shape), the
member ends up with no link at all and their coach's link is already gone. Recoverable — a
coach presses **New claim link** again — and the failure is on stderr rather than silent, but
the ordering is real and the window is not zero. Reversing it would mean enqueuing a token
before it exists, so this is the cheaper of the two orderings, not an oversight.

**Revoking sessions on redeem is a database change, so a tab that is already open keeps
working.** `redeem_claim` deletes the account's `auth_session_token` rows, which is what evicts
an attacker holding a stolen cookie: their next request fails verification and
`northtown_app.cpp` removes the cookie. But a `WApplication` that is *already running* filled
its in-memory session once, at construction, and keeps that authority until the page is
reloaded or Wt's own session times out. So a reset evicts the attacker's cookie immediately and
their live tab only eventually. Closing that properly means reaching into other live sessions,
which Wt can do (`WServer::post`) and which nothing in this codebase does yet.

**A reset writes a `reset_requested` row, and nothing anywhere displays it.** The row is
recorded, but no screen shows it: `auth::user_db::events_for`'s one screen caller, the Manage
popup in `/admin/accounts` (`account_manage.cpp`), reads only `created` and `claim_reissued`
rows, to say when an account's latest claim link was made (a reset's link included), and
`/admin/history` is the content revision log, not the account audit trail. So the only way to
see that somebody asked for a reset — including when it was not the account holder — is to
open `northtown.db` with a SQLite client. Nobody is notified and no admin is shown anything.
The row is there for the day a screen is built for it, not for anyone reading today.

**The standing accessibility gate never rendered this form — CLOSED.** For the whole of Parts
A–D `e2e/specs/a11y.spec.ts` ran axe-core with zero exclusions against every route in
`publishedRoutes`, `/members` included, and never once saw this form:
`members_section::build_reset_form` returns immediately when `m_mail.configured()` is false, and
`e2e/playwright.config.ts`'s `webServer` set no `NORTHTOWN_SMTP_*` variable. The markup was
checked by hand once, and by hand is not a gate.

Two changes closed it. `webServer` now carries an `env` block setting
`NORTHTOWN_SMTP_HOST=smtp.example.invalid`, so **the whole suite runs mail-configured** —
`mail::config::configured()` only requires `smtp_host` to be non-empty, nothing connects to it,
and `.invalid` is RFC 6761's reserved TLD, so it can never accidentally resolve. And the route
sweep now **asserts the form is on the page before it scans**: `a11y.spec.ts`'s
`requiredControls` names `.reset-form`, `#reset-username`, `label[for="reset-username"]` and
`#reset-request`, so a run with the env key removed fails loudly rather than reporting a green
scan of markup that is not there. The state sweep (`e2e/specs/a11y-states.spec.ts`) scans it
again as a named state.

Verified by mutation rather than assumed: changing this form's `<h2>` to an `<h4>` made both the
route scan of `/members` and the state sweep's signed-out entry fail on axe's `heading-order`.

**The response floor and Wt's thread pool.** Every non-rate-limited request is held back to a
250ms floor (`reset_response_floor` in `members_section.cpp`) before answering, deliberately:
identical response *text* is not enough on its own, because a hit runs a write transaction
(replace the prior token, insert the new one, insert an audit row, commit — an fsync) plus a
mail-queue insert, while a miss costs a single `SELECT` or, for a blank field or a rate-limited
address, no database work at all. That difference is small but it sits in the *mean*, which
averaging recovers however small it is. The floor closes it from the other end: every path
that has looked at an account answers at the same instant instead of after the same amount of
work.

That floor has a real cost, and it is worth stating in numbers rather than leaving it implicit.
Wt's thread pool here is its default of **10** — `wt_config.template.xml` sets no
`<num-threads>`, and neither the Dockerfile `CMD` nor the README's run instructions pass
`--threads` — and it is one `WIOService` serving the whole site's accepts, static files and
every page, not a pool belonging to this form. 10 threads ÷ 250ms is 40 floored requests a
second, enough to starve the entire site, not just this screen. It stays bounded only because
the per-IP rate-limit refusal is the one exit that does **not** pay the floor: it returns
immediately, so one address can cost at most its 100-per-hour budget × 250ms = 25 seconds of
thread time an hour, not 250ms × however many requests it can fire. **Anyone who raises the
floor, or who makes the per-IP refusal pay it too, reopens the thread-starvation risk this
paragraph describes** — the arithmetic above is the reason that refusal is the one place in
this form that intentionally answers without waiting.

**The sign-in form has the same exposure, and it predates this branch.** `pay_authentication_cost`
— the function the rate-limited branch of `build_signin_form`'s `attempt_signin` calls instead
of `authenticate()`, to keep the timing profile identical — runs a real bcrypt verify (`~300ms`
at cost factor 12) *after* `m_login_ip_limiter`/`m_login_username_limiter` have already refused
the attempt. So a rate-limited sign-in still pays roughly 300ms of CPU, per attempt, with no
cap of its own beyond the sign-in limiters' own budgets. This is not new: it exists on `main`
before this branch, exists after it, and this branch does not touch it. It is recorded here
because it is the same shape of exposure as the reset form's floor, sitting right next to code
this branch did change, and the next person reading `members_section.cpp` should not conclude
it was fixed here — it was deliberately left alone, to keep this branch's diff to what Part C
actually asked for.

**The per-IP limiter is shared with sign-in, on purpose.** `m_login_ip_limiter` — wired once
in `northtown_app.cpp` as `shared_login_ip_limiter()`, a single static `contact::rate_limiter`
with a 100/hour cap — is the *same object* `build_signin_form` and `build_reset_form` both
consult; it is not a separate reset-only budget. A visitor who exhausts it with repeated reset
requests has also exhausted it for sign-in attempts from that address, and a NAT'd school
sharing one IP could lock the whole building out of *signing in* through nothing more than
mis-clicking "Email me a link." This was not missed, it was chosen: the previous entry's
arithmetic — the per-IP refusal being the one path that skips the floor — is what keeps the
thread pool safe, and that refusal has to run before anything database-shaped for that to
work. Splitting the reset form onto its own limiter would remove the sign-in/reset coupling but
would also mean the reset form's per-IP check no longer bounds *its own* thread-pool exposure
the same way, since that budget would then need re-deriving independently. Recorded as a
trade, not a bug: the cost is a shared-IP lockout risk that is already true of sign-in itself
(see "Sign-in rate limiting is per-process and in-memory," above), the benefit is one limiter
whose arithmetic is checked once rather than two whose interaction has to be checked together.

### The task digest (Part D)

**The chosen time is the earliest a digest can arrive, not the expected one.** Two deliberate
decisions compose here, and neither is visible from the other's file. `mail::is_due`
(`src/mail/scheduler.cpp`) returns true for *every* tick once today's chosen instant has passed
and the stored watermark predates it — it is a "has their time come today" test, not a
"has this tick landed on their time" one. And the task half of `tick_now` deliberately does
*not* stamp the watermark when there was nothing to compose (see "The watermark is not advanced
when there was nothing to send", below). So a member who is caught up at 07:00 is not mailed at
07:00: nothing is composed, nothing is stamped, and they stay due for the rest of the day. Their
digest goes out on the first tick after something on a task they watch changes, which can be
23:50. This is left as it is rather than "fixed" by stamping on an empty pass — that would treat
the day's first activity as covered by a mail that never went out and hold it over to tomorrow.
It is still at most one message a day, and nothing waits a full day to be reported.

**The fifteen minutes is the other half of the imprecision.** The sending loop wakes every
`mail::tick_minutes` (15), so even a member with something already unread at 07:00 is mailed on
the first tick at or after it — up to 07:14. The quarter-hour choices the `/members` control
offers exist because of that number and nothing else: offering 07:03 would promise a punctuality
this design cannot honour. The in-app notification badge is the real-time channel — the digest
never was one, and making it one would mean a mail per event.

**A digest that was composed is not a digest that arrived.** The tick *enqueues* it and then
drains the outbox in the same pass — the task half deliberately runs before
`sender::drain_once()` so nothing waits fifteen minutes for the next tick — but enqueued is
still not sent. A failing delivery is retried on later ticks up to the sender's attempt cap
(5), and a message that exhausts it keeps its recipient, subject and error while **losing its
body** (see Part A above). Nothing tells the member their summary was dropped, and nothing on
`/members` reports whether the last one went out — the only trace is the redacted outbox row
and a line in the log.

**A digest and its watermark are one write.** Both digests — the contact digest and each
member's task digest — queue through `queue::enqueue_digest`, which adds the outbox row and
moves the watermark in one `db::read_then_write`, so a throw leaves neither. They used to be
`enqueue` then `set_digest_watermark`, two transactions: a crash or a lock wait past the 5 s
`busy_timeout` between them left the digest queued with the watermark unmoved, and the next tick
queued the same digest again. A second trap sat under the first, and it is not the digest's
alone: when a write on a long-lived `Wt::Dbo::Session` throws and the caller catches it, the
rollback leaves every modified or removed, already-persisted row on that session's to-flush list
still holding the refused change (`MetaDbo::doTransactionDone`), and the session's next
transaction writes it unasked. In the mail service's `queue` that would have moved a watermark for
a digest that was never queued (dropping it silently), counted a failed attempt twice, or
deleted or redacted an outbox row during some later, unrelated write. Every `queue` write that
reads first — `enqueue_digest`, `set_digest_watermark`, `mark_sent`, `mark_attempt_failed`,
`mark_permanently_failed` — rereads the session before rethrowing
(`forget_rolled_back_writes`). `test_mail_queue.cpp` and `test_mail_service.cpp` inject the
failures with triggers that abort the write. Any other domain object that keeps one session
across a caught write failure has the same trap. What remains is the outbox's own at-least-once:
a `mark_sent` that fails (or a crash) after the SMTP send leaves the row pending, and the message
is sent twice.

**The watermark bounds how often a digest goes out, not what is in one.** This is the entry most
worth reading before changing anything here, because the plan that produced Part D described it
as two filters — "unread *and* not already emailed" — and the code has only one. `unread_for`
returns every notification row *currently* unread for the member; `email_digest_watermark` is
read by `is_due` alone, to stop a fifteen-minute tick sending four digests in an hour. It filters
no items. So an entry that was in yesterday's digest and still has not been read in the app is in
today's as well, and will be in tomorrow's, until the member opens the task. The mail's own first
line says what it actually is — "Activity on tasks you watch that you have not read yet" — and
that is accurate; it is the shorthand "what is new since the last digest" that is not. Making the
watermark an item filter is the obvious-looking change and would be wrong: what was emailed and
what was read are different facts, and dropping an item because it was once emailed silently
loses it for a member who never opened the mail.

**A member who keeps up with the notification badge receives no mail at all**, however busy the
board is: nothing unread means `compose_task_digest` returns `nullopt` and nothing is enqueued.
That is the intended behaviour, and it will read as a bug to anyone working from the spec's
"watchers receive one daily message" alone.

**The subject counts everything; the body lists ten.** `compose_task_digest` caps the listing at
`digest_entry_cap` (10) and adds "and N more", but the count in the subject line is the true
number of unread things, not the number that fit — `tasks::digest_recipients` deliberately calls
`unread_for(user, 0)`, uncapped, so the cap is the mail's formatting decision rather than a
truncated query.

**The watermark is not advanced when there was nothing to send** — the exact opposite of the
contact digest's rule at the top of this section, which advances unconditionally. Advancing here would mean
activity arriving later the same day was treated as covered by a digest that never went out.
The contact digest can afford the other rule because its content is "every submission since the
watermark", so a stalled watermark eventually costs one enormous mail; a task digest's content
is bounded by what the member has left unread instead, so a permanently-due-and-empty recipient
costs nothing but a composed-and-discarded empty digest per tick.

**Every recipient gets its own `try` — in both files — and so does building the list.** One bad
address or one corrupt row must not stop everybody after it in the list from being mailed. That
takes two `try`s, not one, and the second was missing until it was noticed that the first could
not deliver the promise on its own: `mail_service.cpp` wraps its guard's watermark read, the
compose and the enqueue, all of which work on an ALREADY-BUILT list, while every fallible
*per-member* call (`find_user_by_id`, `verified_email`, the due-predicate, `unread_for`, each
resolving through `resultValue()`) sits inside `tasks::digest_recipients`. The isolation was
built in one file and the fallible work then moved to another when the adapter left `main.cpp`.
Both loops now carry one. Note that the *first* watermark read is now one of the per-member calls
— the due-predicate reads it, and the predicate is called from inside the source's per-candidate
`try` — so a duplicate `email_digest_watermark` row costs one member their digest rather than
aborting the list before it is built. Either way the
failure goes to `std::cerr` and nowhere else — nothing surfaces it in the UI, and nobody is told they were
skipped. Building the recipient list has a second, separate `try` *outside* the loop and outside
`tick_now`'s own outer catch, because it opens a `task_db` and a `user_db` of its own (running
the migrator each time): left to the outer catch, one transient SQLite lock there would skip
`sender::drain_once()` entirely and a password-reset link somebody is waiting on would sit in the
outbox another fifteen minutes for a reason that has nothing to do with it.

**Only a member who is actually due has their board scanned.** This was the other way round
until the Part D cleanups: `tasks::digest_recipients` filled `items` for every candidate and
`mail::is_due` was consulted afterwards, in `mail_service.cpp`, against a list already built in
full — so the opted-in half of the board was re-scanned 96 times a day and 95 of those scans
discarded, plus one more each time `send_now()` woke the loop for somebody's password-reset link.

What that scan cost, and why it was worth skipping: `unread_for(user, 0)` is deliberately
uncapped (the subject line must count the true total), and when this was written it was a query
for the watch list plus four per watched task (the task row, the read mark, every event, every
comment), plus one mention lookup for each comment that survived the actor and read-mark filters.
For the opted-in half of a fifty-person board that was most of the board, every fifteen minutes.
It is now one query over the member's `task_notification` rows, on the
`(user_id, read_at)` index, joined to the task for its title: cheaper than the figures below,
which were measured against the old scan and have not been taken again.

The fix was a layering change, and the shape of it is the thing to understand before touching
either file. Skipping the scan needs `is_due`, which needs the clock, the member's chosen minute
*and* their stored watermark — and the watermark lives in `mail::queue`, which `tasks/` does not
and must not know about. So the *question* travels in rather than the *answer* travelling out:
`mail::digest_due_predicate` (`src/mail/task_digest.hpp`) is a `bool(address, digest_at_minutes)`
that `mail::service::tick_now` builds over this tick's `now_local` and its own watermark rows, and
`digest_recipients` takes it as a parameter. The source asks it once it has a real *verified*
address to key on — after the capability gate, after `verified_email`, and before it touches the
board — and `continue`s on false. The clock and the watermark stay in `mail/`, the board queries
stay in `tasks/`, and both egress gates are still testable in
`tests/test_task_digest_source.cpp` with no mail service in sight.

What one tick still costs: a `task_db` and a `user_db` opened from scratch (each constructor runs
`db::migrator::run`, and `user_db`'s also issues its `CREATE UNIQUE INDEX IF NOT EXISTS`), then
per opted-in member a `find_user_by_id`, a `verified_email` and one indexed watermark row read.
The expensive part is skipped on every tick before a member's chosen time, and on every tick after
a digest has actually gone out to them.

**A caught-up member is rescanned on every tick for the rest of their day — measured, and left
as it is.** The watermark stamp is what makes `is_due` false afterwards, and it is written only
when a digest was actually enqueued: a member who is due but has *nothing unread* deliberately
keeps their old watermark (see the empty-digest rule above). So `is_due` stays true for them, the
predicate keeps saying yes, and their whole watch list is scanned again every fifteen minutes from
their chosen time until midnight, each time producing nothing. On a quiet board that is not an
edge case, it is the steady state: the members most likely to be rescanned all day are exactly the
ones with nothing to report. Half the win — the Part D fix moved the scan off the ticks before a
member's time and off the ticks after their digest, and left it on the ticks in between.

**What the rescan actually costs, measured rather than assumed.** A throwaway target over
`tasks::digest_recipients` on a file-backed database, every member opted in, verified and fully
caught up (the exact steady state above), timed against the same call with a predicate that says
no — which is what the scan would cost if it were skipped:

| board | caught-up scan | predicate says no | difference |
| --- | --- | --- | --- |
| 25 members × 10 watched tasks × 4 comments | 10.9 ms | 0.8 ms | ~10 ms |
| 50 members × 25 watched tasks × 4 comments | 51.1 ms | 1.7 ms | ~49 ms |

The first row is roughly this team. **Ten milliseconds every fifteen minutes is about a second of
CPU a day**, on the sending thread, not on any request path — and the second row says a board
five times the size of this one still costs under five seconds a day. Ninety-six is a **floor**,
not a constant: `service::loop` runs a full `tick_now()` on every `send_now()` wake, so each
password-reset or verification mail buys one more caught-up scan (`mail_service.cpp` says as much
where it builds the predicate). It moves the arithmetic by a handful of ticks a day on this site,
not by an order of magnitude, and the conclusion is unchanged. That is the number the
earlier version of this entry was missing when it called the saving "real but not yet measured".

**The decision: the behaviour stands.** Not a residual and not a deferral — a saving of about a
second of CPU a day does not buy any of the three available fixes:

- *Stamp the watermark on an empty digest.* Breaks "empty at the due time, then busy later",
  pinned by *a recipient who is empty at their time and busy later the same day is still mailed,
  once* in `tests/test_mail_service.cpp`. It is the change that looks smallest and is the only one
  that loses mail.
- *A "last scanned" column.* Needs a `tasks` schema change (a migration once the site is live) in
  exchange for that second.
- *A process-local memo plus a board-activity watermark.* The one that would work without either
  cost, if it were ever worth it: remember per address the instant of the last scan that came back
  empty, ask `task_db` once per tick for the newest `task_event.occurred_at` / `task_comment
  .created_at` on the whole board, and skip a member whose memo is newer. It is sound because
  a notification row is written only with the activity it describes, so beginning to watch an
  old task cannot retroactively create unread items; and a
  member with no memo — new, newly verified, newly re-roled, or a process that just restarted — is
  scanned as today. It is not implemented because it adds a query, a parameter and a piece of
  cross-tick state to buy back one second of CPU a day.

**What would reopen it**, concretely: watch lists in the hundreds of tasks per member rather than
the tens, or a tick that starts holding a SQLite read transaction long enough to be visible to a
writer. The third option above is the one to reach for, and the first is the one to refuse.

**`mail_service` still applies `is_due` itself, and that is deliberate rather than leftover.**
Having handed the predicate to the source, the per-recipient loop calls the *same* closure again
before composing. It is not redundant work of the expensive kind — one indexed row read for a
member already known to be owed a digest, against the whole watch-list scan the predicate saves
for everyone who is not — and it is the only thing standing between an injected source that
ignores the predicate and four digests an hour. Every fake source in
`tests/test_mail_service.cpp` is exactly such a source, which is why several cases there still
pin the once-a-day rule. The two checks cannot disagree: they are the same closure over the same
`now_local` and the same `queue`.

**The task digest's watermark row is keyed `"task:" + address`, never the bare address.**
`email_digest_watermark` is keyed on `recipient`, and Part A's contact digest already stores a
row under `NORTHTOWN_CONTACT_NOTIFY_TO`. That is a team address a coach plausibly also holds as
their personal member address — and the coach is the single most likely person on this site to
turn a task digest on. Sharing one row would make each digest advance the other's watermark, so
each would silently suppress the other roughly every other day: the contact digest goes out,
stamps the row, and the task digest reads it as "already sent today". The prefix is a change of
key only and needed no `email` migration; see `task_watermark_key` in `src/mail/mail_service.cpp`.
A consequence worth knowing: **a member who changes their address starts from a fresh watermark**
and receives one catch-up digest of everything still unread, because the new key has no row and
a missing watermark means "owed their next digest".

**The digest is gated on `use_task_board`, and it is the one egress path where that gate matters
after the fact.** `tasks::digest_recipients` (`src/tasks/digest_source.cpp`) checks
`capabilities_for(member->user_role)` before it resolves an address, exactly as the `/tasks`
route, the notification badge, the `/members` preferences panel and
`attachment_resource::authorized` all do. It has to, and the reason is specific rather than
defensive symmetry: `role::parent` holds no capabilities at all, and `change_role` purges
neither the member's digest preference nor their watch rows. Without the check, a student moved
to parent would keep receiving a daily mail of task titles, actor names and event kinds — for a
board that now returns the site's ordinary 404 to them. Every other way off this board is a
request somebody makes; this is the one that keeps sending after they have stopped visiting.

**The digest control answers "mail is off site-wide" and "your address is unconfirmed"
differently, on purpose.** `build_task_preferences` used to gate on `use_task_board` and nothing
else, so a deployment with no `NORTHTOWN_SMTP_HOST` offered the control while the email panel
right below it rendered nothing, and a member with an unverified address could pick 07:00 and
receive nothing forever. It now splits the two:

- **Mail unconfigured site-wide** — no digest control at all, matching `build_email_panel`. No
  heading change, no note, nothing. There is nothing the member can do about a missing SMTP host,
  and an explanation would only puzzle somebody who was never offered the feature.
- **Mail configured, this member's address unconfirmed** — the control *is* rendered, with a note
  ("Daily summaries need a confirmed email address. You can add one below.") tied to the select by
  `aria-describedby="task-pref-digest-note"`. That is actionable, and the panel that acts on it is
  the next one on the same page.

The watch checkboxes and the section's `<h2>` are unchanged in both cases: they drive the in-app
notification list and the badge, which need no mail at all. The note is real markup associated
with the control rather than a floating sentence beside it, and no new heading level is
introduced — but see the next entry for what does *not* check that.

**The standing accessibility gate never rendered the digest control either — CLOSED.** This was
the second control with the reset form's blind spot, and it arrived the moment the control was
gated on `m_mail.configured()`: `e2e/playwright.config.ts`'s `webServer` set no `NORTHTOWN_SMTP_*`
variable, so `build_task_preferences` rendered no select and no note on the standing run. Before
the Part D cleanups the select rendered regardless and axe did scan it; it then stopped.

Closed the same way the reset form was, plus one thing more. The suite now runs mail-configured
(`webServer.env`), and — because this control is **signed in**, which no route sweep reaches —
`e2e/specs/a11y-states.spec.ts` registers "/members signed in, with the digest select and the
email panel rendered" as a named state. That entry asserts `#task-pref-digest-at`,
`label[for="task-pref-digest-at"]`, `#task-pref-digest-note` and the
`aria-describedby="task-pref-digest-note"` association are all really on screen before scanning.
The account email panel rides along in the same state; it shared this gate and had never been
scanned either.

Verified by mutation: deleting `digest_label->setBuddy(digest_select)` failed that state on its
`label[for=…]` presence assertion, and failed the sibling claim-link/QR state — same page, no
such assertion — on axe's `select-name` (critical) and `label-title-only`. `tests/test_members_section.cpp`
still carries the widget-level evidence; it is no longer the only evidence.

The consequence to know: with the control not rendered, the Save handler carries the stored
`digest_at_minutes` through unchanged instead of reading an index that does not exist. `set_prefs`
writes the whole row, so without that a member on a mail-less site who ticked a watch checkbox
would have silently cleared a digest time set while mail was working — and it would have surfaced
as "off" the day an operator configured SMTP. An unconfirmed member may still *choose* a time and
it is stored faithfully: the note explains, it does not disable, and
`tasks::digest_recipients` resolves through `verified_email()` so nothing goes to an unproved
address in the meantime.

**Nothing in `ctest` or Playwright sends a task digest through a real SMTP server.** The unit
suite does send one — `tests/test_mail_service.cpp` drives a whole digest through an injected
transport, and `test_task_digest.cpp` and `test_task_digest_source.cpp` cover composition and
recipient selection — but an injected transport proves nothing about a server on the other end.
Same as Part A's entry for the contact digest: `scripts/verify-deployment.sh` is the only thing that puts one through a real
SMTP server, seeding a watched task, a comment from somebody else, a verified address, a role
holding `use_task_board` and a `digest_at_minutes` of 0 straight into the container's SQLite,
then asserting on the **recipient address**, not on a message count — a count would have passed
on the contact digest's message and never noticed the feature had not run.

---

## The claim-link QR code (sub-project 6)

**No QR in email, deliberately.** Part C's self-service reset mails a link to the member's own
verified address, and that member is already holding the device the link opens on — the gap a QR
closes (coach's laptop, student's phone, two different devices in one room) does not exist there.
A scannable takeover token sitting in an inbox is strictly worse than a link: it survives
screenshotting and forwarding in a form people scan without reading, and a scanned code shows
nobody the host it is about to open. Nothing in `src/qr/` is reachable from `mail::`, and the
absence is the enforcement — there is no call to remove, so a future "just attach the QR to the
reset mail" lands here first.

**No image route, and no file, deliberately.** An `/admin/claim-qr/<token>` endpoint is the
obvious implementation and it was rejected: it puts a complete account-takeover token into a URL,
and URLs are exactly what reverse proxies write down — the Caddy layer in front of this site logs
every request path. The same reasoning rules out a `data:` URI (which the browser may cache) and
any download affordance. The module grid is built server-side and emitted as inline `<svg>` in the
page body, so the token stays in the one place it already was: the response for the screen that
was already showing it in plain text.

**The QR is black on white regardless of theme, and must stay that way.** `svg.cpp` paints a
literal `#fff` background rect and literal `#000` modules, and `_members.scss` deliberately sets
no colour on `.claim-qr svg`. A scanner needs dark-on-light in that polarity; a dark-mode palette
inherited onto this element inverts the code and many readers reject an inverted symbol. This
looks like an oversight in a themed codebase and is not one — the comment in `svg.cpp` says so at
the point somebody would "fix" it.

### The encoder's ceiling, and the six bytes of headroom

`src/qr/` does byte mode, error-correction level M, versions 1 through 10. Nothing else: not the
other three EC levels, not versions 11–40. The live claim URL is **100 bytes** —
`https://northtownrobotics.com` (29) + `/claim/` (7) + a 64-character hex token — which selects
**version 6, 41×41 modules**. Version 6 at EC-M holds **106 bytes**.

**That is six bytes of headroom, and it is the number a future host-name change will collide
with.** Six more characters — a 106-byte URL — is the last length that still fits; the
**seventh** pushes the symbol to version 7 (122 bytes), which works — version-information
blocks are implemented and tested, and a v7 symbol was decoded by an outside decoder during
development. Growth is not the
failure mode. The failure mode is the ceiling: version 10 at EC-M holds **213 bytes**, and
`qr::encode` returns `encode_error::too_long` past that rather than truncating (a truncated URL
still scans, into a broken link, and the person holding the phone cannot tell) or quietly growing
into versions no test in this project covers.

**What "refuses" actually looks like on screen is nothing at all, and that is the part to know.**
`account_manage.cpp`'s `add_claim_link` (in `user_admin_widget` before the layout overhaul)
renders the QR only when `qr::svg_for` succeeded, and there is no `else`: on a
refusal the coach sees the claim link exactly as before, with no QR beside it and no message
saying why. That is deliberate — an error about an image they may never have noticed is noise on
the one screen where they most need to read carefully, and the link still works — but it means the
ceiling is loud in the return type and silent in the UI. Nothing logs it either. If
`NORTHTOWN_SITE_URL` is ever set to something enormous, the symptom is a QR that stopped
appearing, with nothing anywhere naming the cause.

**A follow-up worth doing, and cheap: warn once at startup.** Leaving the *UI* silent is the right
call — the link still works, and an error about an image the coach may never have wanted is noise
on the screen where they most need to read carefully — but nobody ever learning *why* the QR
disappeared is a separate problem, and fixing it needs no UI at all. **The condition is fully
determined at startup, not per request**: every claim URL this site can produce is
`NORTHTOWN_SITE_URL` plus `/claim/` plus a 64-character token, a fixed 71 bytes, so the test is

    strlen(NORTHTOWN_SITE_URL) + 71 > 213

— 213 being version 10's byte-mode capacity at EC-M, so equivalently a site URL longer than 142
bytes. One line to stderr beside `main.cpp:461`, where the site URL is read once for the whole
process, turns "it silently stopped working" into a message an operator meets the first time they
start the server on the new host, before any coach mints anything. Not done here because this task
changed no code.

**Shape is checked now; it warns, and the site still starts.** Blankness was closed first —
`NORTHTOWN_SITE_URL` set but empty used to pass the `nullptr` check, leaving both the link text and
the QR carrying a bare `/claim/<token>` that scans to nothing. The **shape** went unchecked for
longer, with an identical failure mode: a typo'd scheme, a missing host, or a trailing slash
yields a QR that encodes cleanly, scans perfectly, and opens nothing, and the student reads that
as "the QR is broken" rather than "the server is misconfigured".

Both rules now live in **`site_url::resolve` (`src/site_url.hpp`)**, and the *location* is the
first of the four decisions rather than an implementation detail. There is no test seam in
`main.cpp` — **no test target compiles or links it** — so a rule decided beside the `std::getenv`
is unobservable without standing up a server, which is precisely how this value's shape stayed
unchecked while its blankness and its QR-capacity length were both reasoned about in this file.
`resolve` is a pure function of the raw environment string (`nullptr` included), and
`tests/test_site_url.cpp` pins every rule below.

What counts as valid, and the reasoning for each:

- **`http://` or `https://`, compared case-insensitively.** Schemes are case-insensitive per
  RFC 3986 and browsers follow them, so `HTTPS://` is odd rather than broken and must not be
  reported.
- **A real host, not merely a non-empty authority.** `https://` and `http:///claim` name nothing
  to connect to — and neither do `https://:8443` (a port with nothing in front of it) or
  `https://north town.org` (a wrapped or mangled config line). The first version of this check
  asked only whether the authority was empty, and those last two resolved with **nothing to say at
  all**: the feature shipping silent on exactly the failure it exists to report. What must be
  non-empty is the part *before* the `:`, and a host never contains a space.
- **No trailing slash.** The likeliest typo of the lot, and it genuinely breaks: every link the
  site builds is this value plus an *absolute* path, so one trailing slash gives
  `https://x.org//claim/<token>`, whose first path segment is empty — `paths::take_segment`
  never yields `claim`, the dispatch never matches, and the visitor gets the site's ordinary 404.
- **No query string or fragment.** An absolute path appended after either is not merely wrong but
  unrecognisable.
- **No surrounding whitespace.** `NORTHTOWN_SITE_URL = https://x.org` in a `.env` file, or an
  invisible trailing space.
- **A path prefix is accepted.** `https://example.org/robotics` is a reverse proxy stripping a
  mount point, which is a real deployment and must not be refused.

Every problem with one value is reported at once, in a single line to stderr, so an operator fixes
the whole thing on one restart instead of meeting the next typo on the next.

**The shape checks read a trimmed copy; the value and the warning use the raw string.** That is
what makes "every problem at once" true rather than aspirational, and both directions of getting
it wrong were real. Checking the raw string made `" https://x.org"` also report *does not begin
with http:// or https://* — false, and it sends the operator after the wrong mistake; and it made
`"https://x.org/ "` report only the whitespace and **hide** the trailing slash, which is precisely
the fix-one-thing-restart-meet-the-next outcome the joined warning exists to prevent. Trimming for
the *diagnosis* is not repair: the value the site uses, and the value quoted back in the warning,
are still exactly what was configured.

**It warns and continues; it does not refuse to start.** A malformed origin breaks the site's
absolute links and *nothing else* — browsing, sign-in, the board and every in-app link are
path-relative and unaffected — and the warning arrives at the moment it is cheapest to act on: an
operator's terminal, on the deploy that introduced it. Refusing to start would turn a
mostly-working site into a total outage on a volunteer-run deployment that may be restarting
unattended, and it would make this heuristic authoritative when it is only a heuristic: the path
prefix above is accepted precisely because we cannot know the proxy, so a false positive must
never be able to take the site down. The counter-argument is real and worth stating — a warning
nobody reads is no better than no warning — but the alternative trades a silent wrong link for a
silent dead site, and the dead site takes the public pages with it.

**It continues with the CONFIGURED value, never the default.** A staging host whose origin is a
typo would otherwise start minting links into *production*: links that resolve, pointing at the
wrong site, which is far harder to notice than links that plainly fail.

**It repairs nothing, not even the trailing slash.** Trimming one would fix the commonest typo,
and it was the closest call here. Against it: the site's links would no longer equal
`NORTHTOWN_SITE_URL`, which is the assumption `main.cpp`'s read-once comment and the QR capacity
arithmetic above (`strlen + 71` against version 10's 213 bytes) both rest on; and a deployment
that silently works is a deployment whose configuration never gets fixed. One rule — the value you
set is the value used — is checkable by reading, where "sometimes silently rewritten" is not.

The **length** check from the entry above is still not done, but it now has somewhere to go:
`site_url::resolve` is the one place that already looks at this value and can already say
something about it.

### The standing accessibility gate had never seen this widget, and the spec said it had

**This is the third control with the same blind spot**, and it is worth naming the shape rather
than only the instance: a control that renders on a route the sweep *does* visit, in a state the
sweep never puts the page into. The first two are the reset form and the task digest's time select
— see "The standing accessibility gate never rendered this form" in the Part C section and "The
standing accessibility gate never rendered the digest control either" in Part D. Those two are
hidden by configuration (`m_mail.configured()` is false in the standing run). This one was hidden
by *state*: the claim link and the QR beside it exist only after somebody presses **New claim
link**, and every axe scan of the accounts panel ran on the panel as loaded, with
`m_last_claim_path` empty. A scan of the state where the elements do not exist says nothing
whatever about them.

It was compounded by a documentation error. `docs/superpowers/specs/2026-08-25-claim-link-qr-design.md`
asserted that "`/admin` is in the e2e suite's axe sweep with zero exclusions, so this is gated".
Two things were wrong with that at once: the panel does not render under `/admin` at all — it is
appended to the signed-in account panel on **`/members`**, from `members_section.cpp`, and
`admin.spec.ts`'s ten route scans cannot reach it — and even the `/members` scans that could
see it were scanning the empty state. (Since the layout overhaul the panel is under `/admin` after
all: the claim link and QR are in `/admin/accounts`' Manage popup and page, and `/members` has no
account list. The lesson is unchanged: a route scan sees only the state the route opens in.) The spec has been corrected in place rather than left to
mislead the next reader; believing the panel lives under `/admin` is precisely what let the gap go
unnoticed while the feature was designed.

**Closed, and closed differently from the other two.** `e2e/specs/members.spec.ts`'s signed-in axe
test (`e2e/specs/accounts.spec.ts`'s, and the state registry's minted-link entry on
`/admin/accounts`, since the layout overhaul) now mints a link on the admin's own row and scans again with the link and the QR on screen,
and it asserts `#claim-qr svg`'s `role` and `aria-label` directly — because axe reports no
violations for an element that is not on the page, so a passing scan alone would be just as happy
over a QR that failed to render. Unlike the reset form and the digest control, this one needs no
environment variable: the state is reachable by pressing a button, so the gate reaches it for
real.

**The fourth instance was designed out — and the branch that designed it out shipped a fifth one
anyway, in the same screen.** `/admin/media/tasks` renders one paragraph and nothing else when no
file has been attached to any task — no `<img>`, no figure, no caption, no Remove button — which
is precisely the state in which axe has nothing to report. So `e2e/specs/admin.spec.ts`'s
accessibility group uploads a real file through the real control in its own `beforeAll` and scans
the screen with rows on it, and the scan asserts the thumbnail's `alt` attribute directly beside
running axe, for the reason the QR test gives.

That closed the *list* state and left the *confirm* state open. Pressing Remove builds a whole
block the list does not contain — a `.delete-warning` box, a `<strong>` inside its paragraph, a
`WLineEdit` carrying the reason with its own `<label for>`, and two more buttons — and nothing
clicked Remove, so none of it was ever scanned. It fell exactly between two tasks: one built that
state, the next scanned the other one. **Being aware of this blind spot is demonstrably not
sufficient to avoid it**; the entry above was already written when the gap was introduced. The
review closed it: the same test now derives the row's attachment id from its `attachment-row-<id>`,
`clickSettled`s `#attachment-remove-<id>`, asserts the confirm box, both buttons and the reason
label are really on screen, runs a **second** `AxeBuilder` scan with them there, and clicks Cancel
to leave the row as it found it. The scan helper takes a state name so a failure says which of the
two produced it.

That the fixture is the deliverable and the scan is the cheap part is now the third time this
project has learned it (the tier-2 renderers, the QR, this); a new axe route that cannot say what
put content on the screen should be treated as unscanned — and so should any route whose screen
has a control that builds new markup when pressed.

### The state registry — what it closes, and what it does not

All five instances above were caught by a human reviewer and none of them by the gate, so the
shape got a gate of its own: **`e2e/specs/a11y-states.spec.ts`, a registry of named page
*states*.** Each entry declares which session it needs, a `reach()` that puts the page into the
state, and a `present[]` list of selectors that must exist before the scan is allowed to mean
anything. Adding a state is adding one entry to one array — which is the whole design goal, because
the alternative that failed five times was "remember to think about it".

It registered six states at first (it holds well over a hundred now, and the account states
moved to `/admin/accounts` with the layout overhaul): `/members` signed out with the reset form;
`/members` signed in with the digest select and email panel; `/members` as a coach with a claim
link minted and its QR on screen; a task editor open on a populated task; a comment thread with its edit form open; and the
notification badge's dropdown, open and populated. The last of those was **a sixth instance of the
same shape, found while building the registry** — the panel is built hidden in
`notification_badge`'s constructor and shown by a click, so every axe scan in this suite had run
against a `display:none` subtree, and it renders a `<ul>` of rows with an anchor and a detail line
each that a closed panel does not contain at all. It appears in the header of every page for every
signed-in member with `use_task_board`.

Two things are worth stating precisely about what this does NOT close.

**It closes the states somebody remembered to add, not the shape.** The next control that renders
only in an unregistered state is exactly as invisible to the gate as the reset form was for four
sub-projects. What has changed is the cost: closing it is one array entry with a `reach()` and a
`present[]`, in a file whose header says so, rather than a new spec file and a new fixture chain.
Cheap and obvious is the entire claim being made here — not complete.

**Two of the six presence lists are the only reason their scans mean anything.** `present[]` is not
decoration and not redundant with the scan. Axe reports nothing whatever about an element that is
absent, so a `reach()` that silently failed and a `reach()` that worked produce the identical green.
The registry was verified by mutation rather than by reasoning, three times: an `<h4>` in place of
the reset form's `<h2>` failed the signed-out state on `heading-order`; emptying the notification
row's anchor text failed the panel state on `link-name` (**and left all 24 route scans green** —
the registry catching what the route sweep structurally cannot); and deleting the digest select's
`setBuddy` failed one state on its `label[for=…]` presence assertion and a second on axe's
`select-name`.

**What is still only covered inline.** The `/admin/media/tasks` list and Remove-confirm states
(instances 4 and 5) are still scanned inside `admin.spec.ts`'s own accessibility group rather than
from the registry, because that group already owns the upload fixture they need. They are covered;
they are just not covered *here*. Moving them would make the registry the single index of every
state-gated scan, and is worth doing the next time that group is touched.

### Two forms, one HTML form: the no-JS lockout on a mail-configured `/members`

**Fixed for the mouse, still open for the keyboard.** Found by turning mail on for the e2e suite;
verified independently against the raw progressive-bootstrap HTML, which for a signed-out,
mail-configured `/members` is one `<form method='post' id='Wt-form'>` wrapping the body with
**three** `required` inputs and **two** submit buttons in it. Mail-unconfigured there are only the
two sign-in fields, which is why this was latent until now rather than a live defect.

Wt's progressive-bootstrap fallback wraps the entire page body in that single form, so every
control belongs to one HTML form however many logical forms are rendered, and `add_form_field()`
puts a real `required` attribute on each required control. With scripting on that costs nothing:
Wt intercepts the click and never performs a native submit, so constraint validation never runs.
With scripting **off** the click *is* a native submit — and the browser refuses it while any
required control anywhere in the form is empty, including one belonging to a different logical
form. So a no-JS visitor could submit **neither** form: "Sign in" blocked by the empty reset
field, "Email me a link" blocked by the empty sign-in fields, with Chrome silently focusing the
offending control and nothing reaching the server. That defeats the stated reason the no-JS path
exists at all — README's "a school-managed browser with scripting restricted".

**The fix: `formnovalidate` on both submit buttons** (`members_section.cpp`, `build_signin_form`
and `build_reset_form`). It disables constraint validation for that submission only. Nothing is
load-bearing: with scripting on no native submit happens, so the attribute is never consulted;
with scripting off the sign-in handler already fails fast on an empty username or password
*before* consulting either limiter, and the reset handler answers a blank username with the same
sentence it gives every other outcome. `required` stays in the markup, so the assistive-technology
semantics are untouched — this attribute lives on the button, not the field.

Both directions are pinned in `e2e/specs/members.spec.ts`, and neither test covers the other's
button: "sign-in works with JavaScript disabled" deliberately leaves `#reset-username` empty, and
"requesting a password reset works with JavaScript disabled" deliberately leaves both sign-in
fields empty. Verified by mutation, separately: deleting either `formnovalidate` turns exactly its
own test red and leaves the other green.

**What `formnovalidate` does NOT close: the reset form is mouse-reachable but not
keyboard-reachable without scripting.** With scripting off, pressing Enter inside
`#reset-username` triggers the browser's *implicit submission*, which fires the form's **default
button** — the first submit in tree order, which is "Sign in". So a no-JS visitor who types a
username and presses Enter gets a failed sign-in with empty credentials, not a reset request. The
button *works*; only Enter goes to the wrong place.

Left alone deliberately. The available fixes all cost something worse: reordering the buttons so
"Email me a link" comes first would make it the default for the whole page and demote sign-in,
which is the primary action; a hidden leading submit is a control screen-reader users can reach
and cannot use. This is one page, one key, one degraded mode, against a change that would affect
every no-JS visitor's main path. Recorded so the next reader does not assume `formnovalidate`
closed the whole thing — it closed the lockout, not the keyboard route.

**This is a property of the fallback form, not of `/members`.** Any page that grows a second
required group inherits it. The check when adding one: does this page now have two required
groups in one HTML form, and does each submit carry `formnovalidate`?

### A minted claim link — and now its QR — stays on screen until somebody navigates away

The design table says "shown once, gone on the next `build()`", and that is not what the code
does. (Written of `user_admin_widget`. Since the layout overhaul the link is in
`account_manage`, which behaves the same way within one Manage body: its own rebuild keeps
`m_last_claim_path`. Closing the Manage popup takes it off the screen, but not out of the page:
`accounts_view` clears the popup's body only on a delete, a vanished account, or the next Manage
or Create, so the token stays in the closed `<dialog>`'s markup, readable in the browser's
developer tools, until one of those or a navigation. The page form, `/admin/accounts/<id>`, keeps
it on screen until navigation, as below.)
`user_admin_widget::build()` clears `m_body` and rebuilds it, but it does **not** clear
`m_last_claim_path`; the link block is inside `if(!m_last_claim_path.empty())`, so every rebuild
of the panel re-renders the link and the QR. What actually ends the display is leaving the page —
`northtown_app.cpp:188` clears the content on internal navigation — or a re-mint that fails, which
clears the path. Closing the tab works too. Nothing else does.

The consequence, stated plainly: a coach who mints a link and walks away leaves a live
account-takeover token rendered on an unattended laptop, for as long as the tab stays open.

**This was ruled acceptable for now, and the honest reason is that the attacker it protects
against already has more than the token.** Anybody standing at that unlocked laptop holds a
signed-in session with `manage_users`; they can press **New claim link** on any row and mint a
fresh link for any account, including one that is not on screen. The rendered token grants nothing
that walking up to the machine did not already grant.

**What the QR genuinely changes is legibility at distance, and that part is not covered by the
argument above.** Sixty-four hex characters are hard to lift from a doorway, from across a
classroom, or from a photograph taken in passing — the failure mode is a mis-transcribed character
and a link that does not work. A QR code is designed to survive exactly those conditions: a phone
camera reads it from several feet away, off a photo, at an angle, with a good part of the data
area damaged (see the measured margin below). It converts a shoulder-surfing attempt that would
almost certainly fail into one that almost certainly succeeds, and it does so for somebody who
never touches the keyboard and therefore never needs the session at all.

**This is a follow-up worth doing, not a closed question.** The fix is small — clear
`m_last_claim_path` after rendering it once, or put a "hide" control beside the code — and it has
one real design question behind it (a coach who mints a link and then scrolls the panel must not
lose the link they have not handed over yet, which is why "clear on the next `build()`" is not
simply correct). It is recorded here rather than done in the rendering task because changing when
the link disappears is a change to the mint flow, with its own tests, not a detail of drawing a
square.

### Penalty rules 3 and 4 are ambiguous in the standard, and we picked one reading

ISO/IEC 18004's mask-penalty rules are not fully determined by the text, and two of the four have
readings that real, widely used encoders disagree about. Both are documented at length in
`matrix.cpp` at the functions that implement them.

- **Rule 3** scores the 1:1:3:1:1 finder-like pattern "preceded or followed by light area 4
  modules wide". The standard does not say whether the quiet zone counts as that light area. This
  encoder requires all eleven modules to be inside the symbol; Nayuki's qrcodegen treats every row
  and column as bordered by an infinite light margin, and zxing's checker likewise wants the
  pattern in-symbol. On a pattern that begins at column 0 the two readings score 40 and 80.
- **Rule 4** scores the dark/light imbalance. This encoder uses `k = floor(|dark% - 50| / 5)`;
  qrcodegen computes the smallest `k` satisfying its interval condition, saturating at 9. The two
  agree everywhere except exactly on the boundaries — when the dark proportion lands on a multiple
  of five points.

**The consequence is bounded, and it is bounded because this is *scoring*.** These two rules only
rank the eight mask candidates against each other. Every candidate is a valid symbol with correct
data, correct error correction and correct format information; picking a different winner changes
how robust the code is to bad lighting and odd angles, never what it decodes to. Measured, on four
inputs: our mask choice is byte-for-byte identical to qrcodegen at version 1 and version 7, and
differs at version 2 and version 6 — and every one of the four decoded back to its exact input
through an outside decoder. Version 6 is the one this feature actually ships.

**None of that reassurance reaches the mask *formulas*, and the difference is the whole point.**
`mask_applies`, in the same file, is the other half of masking, and it is not ambiguous at all:
ISO/IEC 18004 fixes all eight expressions exactly, and the finished symbol's format bits *tell the
decoder which one was used*. Get a formula wrong and the decoder faithfully un-applies a different
pattern from the one that was applied, flipping every module the two disagree on. That is data
corruption — garbled output, or a Reed-Solomon failure — and it is a correctness bug, not a
robustness one. The scoring picks a winner; the formulas decide whether the winner means anything.

So the rule for a future editor is in two halves that point opposite ways:

- **The scoring** (`penalty_finderlike`, `penalty_balance`): do not "fix" either rule to match
  another library on the strength of a diff alone. Changing them re-rolls the mask for the live
  claim URL, which is a scan-robustness change that no test in this project can currently detect,
  in exchange for agreement with one implementation over another.
- **The formulas** (`mask_applies`): do not touch them without a reference in hand. "Simplifying"
  `((row * col) % 2 + (row * col) % 3) % 2` into something algebraically tidier is precisely how
  the corruption gets in, and it will look like a cleanup in review. Two tests stand in the way —
  `each mask formula matches the standard` transcribes all eight by hand, and `a finalized symbol
  matches an independent reference encoder` pins all 441 modules of a version-1 symbol against
  qrcodegen — and both must be seen to fail against the changed code before the change is believed.

### What the tests cover, and the one that is not us marking our own work

The unit suite — `tests/test_qr_galois.cpp`, `test_qr_encoder.cpp`, `test_qr_matrix.cpp`,
`test_qr_svg.cpp` — checks this encoder stage by stage against known-answer vectors, and each
penalty rule is mutation-tested individually, rule 3 in both of its orientations (see "Penalty
rule 3's column scan is tested now" below). Every one of those tests was written from
the same reading of the specification that the encoder was written from. **If that reading is wrong, all of
them pass anyway.** This project has shipped tests that passed against broken code before, and
that is the failure mode they would reproduce.

The one check that does not share the premise is in `e2e/specs/accounts.spec.ts` (in
`members.spec.ts` until the layout overhaul moved the account list): a coach mints a
link, Chrome rasterises the inline `<svg>` (a Playwright element screenshot), and **jsQR** — a
third-party pure-JS decoder, an `e2e/` devDependency that never ships to the site — reads the
pixels back and is asserted to return the exact URL the link text on screen shows. Nothing in that
chain has read `src/qr/`. Building the pixel grid ourselves from the `<rect>` elements would have
been less code and would have proved much less, because it would re-use our own idea of what the
SVG means.

**The round-trip has teeth, and the margin is wildly asymmetric.** Measured by corrupting
`svg.cpp` and re-running the suite:

- Dropping **one** dark module — the first in raster order, which is the top-left corner of the
  finder pattern — breaks it completely. jsQR returns *no code found*, not a wrong string. Finder
  and format modules have no error-correction margin at all; they are what locates the symbol
  before Reed-Solomon ever runs.
- Blanking every dark module in a 15×15 block of the **data** region (rows and columns 10–24 of a
  41×41 symbol) — **110 dark modules** — still decodes to the exact URL. Widening that block to
  16×16 (122 dark modules) is where it finally fails.

**Read that second number as an area, not as a module count.** Reed-Solomon bounds the number of
**codewords** it can repair, and a codeword counts as wrong if *any* of its eight modules is: 110
modules scattered one per codeword would destroy 110 codewords, while the same 110 packed eight
to a codeword would destroy 14. What the measurement varied was the size of a contiguous blot,
which is why the boundary sits where it does. Version 6 at EC-M is 4 blocks of 16 EC codewords —
**8 repairable errors per block, 32 of the symbol's 172 codewords in total** — and the interleaver
spreads a contiguous blot evenly across all four blocks, so the whole budget is available to it. A
15×15 blot covers 225 module positions and touches roughly 28 codewords, and survives; 16×16
covers 256 and touches about 32, which is where the budget runs out. The module counts are the
evidence; **32 codewords is the limit**, and the way to stay under it is to keep damage small in
*area*.

The practical reading: a printed or photographed code tolerates a surprisingly large smudge — but
a scattering of small specks across the whole symbol is far more dangerous than one blot of the
same total area, and almost no damage at all is tolerated near the three corner squares.

### Penalty rule 3's column scan is tested now

**Closed.** `penalty_finderlike` searches the 1:1:3:1:1 sequence in both orientations — every row
and every column — and for a long time only the row half was covered: deleting the column
contribution from the score in `src/qr/matrix.cpp` left **all 22 test cases in
`tests/test_qr_matrix.cpp` passing**, measured rather than assumed. The rule 3 test laid its
eleven modules along a single row, and nothing else in the suite happened to build a column that
tripped the rule.

*penalty rule 3 scores the finder-like pattern down a column too* is the transposed variant that
closes it: the same eleven modules written down column 10 instead of across row 10, asserting the
same 40. Both halves are now pinned individually, and each mutation was run:

- column half deleted — the new case reports `0 == 40`, the row case still passes;
- row half deleted — the row case reports `0 == 40`, the new case still passes.

That is the property worth having, and it is stronger than "one more test": whichever half goes
missing, exactly one of the two cases reads zero, so neither can be deleted under cover of the
other. Kept written down rather than removed with the gap, because this was the precise shape of
hole the project's "tests that passed against broken code" discipline exists to record — a test
that looks like it covers a function and covers one orientation of it.

The cost, while it stood, was bounded exactly the way the rest of rule 3 is: half a score picks a
different mask, never an invalid symbol.

### `ctest -R qr` matches nothing

There are four QR test binaries — `test_qr_galois`, `test_qr_encoder`, `test_qr_matrix`,
`test_qr_svg` — and no way to select them with `-R`. `catch_discover_tests` registers every test
under its Catch2 **test-case name**, never under its target, and those names are English sentences
("the real claim URL picks version 6", "penalty rule 3 scores the finder-like pattern") with no
shared substring. So `ctest -R qr` answers `No tests were found!!!`, which reads like a broken
build rather than a filter that missed. `-R QR` is worse than useless: it matched six tests, and
five of them were `test_user_admin_widget`'s checks on the admin panel (`test_account_manage`'s
since the layout overhaul) — the sixth is one galois known-answer vector out of the module's 44
cases.

The ways that actually work are the binaries directly:

    ./build/tests/test_qr_galois
    ./build/tests/test_qr_encoder
    ./build/tests/test_qr_matrix
    ./build/tests/test_qr_svg

or the whole suite, `ctest --test-dir build`, which is what the gate runs regardless. Nothing here
is specific to QR — every module in this project is unselectable the same way, for the same
reason. QR is only where somebody went looking.

---

## Blocking (sub-project 8)

**A timeline row cannot link to the blocker it names.** The `blocker_added` / `blocker_removed`
/ `blocked` / `unblocked` field change carries a title snapshot in `task_field_change`, not the
blocker's id, because every other field change in this schema is a text snapshot — inventing a
second convention for one field would be worse than the cost. The cost: a renamed blocker reads
under its old name in a dependent task's history, forever. Same trade every other field change
on this board already makes; recorded here only because blocking is the first field where "which
task" would have been a genuinely useful link to have.

**There is no reverse view.** Nothing on the site shows what a task blocks, only what blocks it.
The data supports it — `dependents_of_locked` already walks `task_blocker` the other direction,
internally, to find who to notify — but no screen exposes it. This is deliberate scope, not an
oversight: the design spec calls it out as easy to add later off the same table, and nothing in
the original requirement (notify the watcher when the last blocker clears) needed it.

**The cycle walk is unbounded.** Adding a blocker link does a depth-first walk of the *entire*
`task_blocker` graph, every time, to refuse a link that would close a loop. No depth cap, no
memoisation. Fine at this board's size (a club's worth of tasks); a depth cap would start
refusing legitimate long dependency chains, and a memoised walk would be code with cache
invalidation to get right and no test pressure forcing it to be gotten right — worse than the
plain walk it would replace.

**Archiving or moving a task can now notify people about tasks the actor never opened.** The
transition helper walks the moved or archived task's dependents and writes a `blocked` or
`unblocked` event on each one that flips, which reaches every watcher of every one of those
tasks through the ordinary notification path. Archiving a task that blocks twenty others writes
twenty events and notifies each one's watchers — correct, and at this board's size not a volume
problem, but it is the first write on this board whose notification fan-out is bounded only by
the link graph rather than by anything the actor can see on the screen they are acting from.

**A single Add or Remove writes two events, not one.** `add_blocker` writes `blocker_added` on
the blocked task and then, when the link also flips it from unblocked to blocked,
`record_blocking_transitions_locked` writes `blocked` right behind it — same task, same actor,
same second. `remove_blocker` is the same pair in reverse. Every watcher's feed and every daily
digest therefore carries two rows for one click on the picker, not one. Accepted rather than
folded into a single event: the two rows answer two different questions — which link changed,
and whether the task's blocked state changed as a result — and every other write on this board
already gives a field change and a status change their own rows rather than inventing a compound
one. The same-second ordering is safe: each event's notification rows are written in order, and
`unread_for` orders by the notification's id, not the timestamp — the same guarantee the rest of
the feed already leans on.

---

## Icons, tooltips and the member area (the member-UX branch)

**Tooltip containment near a screen edge is per context, not a property of the tooltip.**
`.icon-tooltip`'s `max-width` bounds its *size* at 320px, never its *position*: a tooltip
centred on a control near the edge still leaves the viewport. Two contexts each carry their
own rule — `.notification-badge` makes the member area the containing block (`_tasks.scss`), and
`.password-toggle-slot` right-aligns the eye's tooltip to the control (`_forms.scss`) — and each has its own 320px
bounding-box test in `members.spec.ts`. (A third, `.staff-card`'s, went with the coach card's
envelope tooltip in the layout overhaul; its 320px test in `a11y-states.spec.ts` now measures an
external link's tooltip on `/resources`, which has no containment rule of its own and passes on
`tooltip.js`'s viewport clamp and its geometry.) A new icon control that can sit at a screen edge
needs a rule of its own and a test of its own; the existing ones say nothing about it, and neither
does axe, which does not measure position.

**A coach's address is never shown as text, to anyone.** A coach card's email is a visible
"Email <name>" link with the envelope beside it (the layout overhaul's coach cards); the address
is only the `mailto:` target, so a visitor with no mail program set up has to long-press or
right-click the link ("Copy email address") to get it. It was the envelope's tooltip before, and
a wrapped visible address before that, which ran past a card on a narrow screen.

**The tooltip is not hoverable, against WCAG 1.4.13's "hoverable" clause.** `.icon-tooltip` has
`pointer-events: none`, so moving the pointer from the control onto its tooltip hides the
tooltip. Deliberate: the tooltip sits below its control, often over the next control or the open
notifications panel, and a hoverable one would swallow the click meant for whatever is beneath
it. Every tooltip here repeats the control's accessible name, so nothing is *only* readable in the tooltip; the 1.4.13
"dismissible" and "persistent" clauses do hold (Escape, via `tooltip.js`, tested in
`a11y-states.spec.ts`). Not done: a hover-bridge delay, which is the usual way to make a
tooltip hoverable without making it a click trap.

**Inside a popup, Escape closes the popup rather than only hiding a tooltip.** `dialog.js`
takes Escape in the capture phase on the `<dialog>`, before `tooltip.js` sees it, so a focused
icon control's tooltip inside a popup cannot be hidden while focus stays on it: the popup closes
and focus returns to its opener (the tooltip goes with the popup). Letting the tooltip take that
Escape first was tried (review finding #31) and withdrawn: a popup focuses its Close button when
it opens, so that button's tooltip is showing at once, and every popup then needed two Escapes to
close. Every tooltip repeats its control's accessible name, so nothing is lost by the close.

**A touch scroll that starts outside the open notifications panel closes it.** The
outside-click listener (`notification_badge.cpp`) listens for `pointerdown`, not `click`, so it
fires at the start of a gesture before the browser knows whether it is a tap or a scroll. On a
phone, scrolling the page with the panel open closes the panel. Not changed here: a `click`
listener would not fire for a scroll, but it is a behaviour change to the panel with its own
tests to rework (`tasks.spec.ts`'s outside-click test), and reopening is one tap.

**Signed in, `/members` scrolls horizontally at 320px. FIXED.** Three things overflowed, not
only `#task-pref-digest-at` (the task digest's time `<select>`, about 367px on its own): the
three task-preference labels, which Wt renders with an inline `white-space:nowrap`
(`setWordWrap(true)` in `members_section.cpp` removes it), and the email panel's "Save and send a
confirmation link" button (`.button` now has `max-width:100%; white-space:normal`). The select
also gets `max-width:100%`. `members.spec.ts` now measures `scrollWidth` and the select's box on
signed-in `/members` itself.

**Signed in, the header wraps to a second row at 1280px.** The public menu has eleven links,
and the member area after it (Tasks, Admin, the bell) no longer fits beside them on one row.
Nothing overflows and nothing is hidden — the header simply grows a second row — but it is a
layout question for the partner (fewer top-level links, a shorter label, or a narrower member
area), not something this branch decided.

**At 48rem and below, with the menu open, the member area is drawn above the menu it follows in
Tab order.** `.site-nav`'s `order: 1` (`_layout.scss`, whose comment has the reasoning) keeps the
member area beside the Menu toggle; the DOM, and so Tab order, still runs toggle, menu links,
member area. Moving the member area earlier in the DOM was set aside because it would also put
it ahead of the public menu on wide screens.


**At 48rem and below, the external-link tooltip is centred on the link's parent block, not on
the link, and that relies on CSS `:has()`.** Above 48rem it is centred on the link itself, like
every icon control's, and `resources/js/tooltip.js` nudges a shown tooltip back inside the
viewport when its link sits near an edge (a short sponsor name at 769px, where the gutter is
32px); without JavaScript that nudge is missing and such a tooltip can clip. Centred on the
parent at desktop widths, the "Learn More" tooltip on `/`
landed about 260px from its link, the width of half a paragraph. Below the breakpoint the parent
anchor stays, because a tooltip centred on an inline link that wrapped to a line start ran off a
320px screen. `_icons.scss` makes `:is(p, li, td, ...):has(> .external-link)` the positioned
ancestor there. The rule is scoped to block containers: an inline parent (Markdown
`**[x](https://x.org)**` makes `<strong>` the direct parent) would otherwise become the
containing block and bring the overflow back, and an unscoped rule could override a parent that
is deliberately absolute, fixed or sticky. `:has()` is in every current browser (since 2023);
without it the narrow tooltip falls back to the nearest positioned ancestor and can overflow.
`e2e/specs/links.spec.ts` measures it at 320px on `/resources`, `/sponsors` and two robot pages,
and with the link wrapped in `<strong>`; and at 769, 1024 and 1280px on those plus `/`, that each
tooltip sits just under and overlapping its own link; and that a sponsor link is no wider than
its name (it is a block, and filled its card until `.sponsor-name` got `width: fit-content`).

**WFileUpload's hidden upload iframe is taken out of flow on `/admin/media`.** Under Ajax, Wt
renders the control as `<form><span><iframe></span><input></form>`, and the iframe's inline
`<span>` opened a blank line between "Image file" and its box (33px, against 4px for every other
field). `_forms.scss` makes that span `position: absolute` (again via `:has()`); the iframe still
exists and still receives the upload. If a Wt upgrade changes that markup, `admin.spec.ts`'s
label-gap test, which compares the gap with the "Key" field's, is what notices.

**The quick-fixes no-JavaScript `/admin/media` state is checked for visibility only, not
axe-scanned.** The design asked for `a11y-states.spec.ts` entries for both states. The scripted
state is covered by the axe scan of `/admin/media` in `admin.spec.ts`; the no-JavaScript state
is asserted visible (`#upload-nojs`) in `admin.spec.ts`'s no-JavaScript test and has no axe
sweep of its own.

## The dark theme (project B)

Design: `docs/superpowers/specs/2026-11-24-dark-theme-design.md`. Colours are roles
(`v.role(...)`, `resources/scss/_variables.scss`), with a light and a dark palette held to the
same contrast gate and the same two axe sweeps; the footer's Dark · Auto · Light switch picks
one per browser.

**The `northtown_theme` cookie is not `HttpOnly`, on purpose.** With JavaScript, the switch
never touches the server: `resources/js/theme.js` sets `data-theme` on `<html>` and writes the
cookie itself, so the next full page load (which the server renders with the attribute already
in place, no flash) agrees with what the visitor just chose. A script can only write a cookie
that is not `HttpOnly`. The cookie holds one of two words (`dark` or `light`; Auto deletes it),
is no secret, authorises nothing, and an unknown value is read as Auto, so a script that could
tamper with it could already repaint the page directly. `SameSite=Lax`, `Path=/`, a year.

**The no-JavaScript round trip depends on `reload-is-new-session`.** `/theme/<choice>` is a
stateless resource that sets the cookie and answers `303` back to the page. The app reads the
cookie only in its constructor, so the page the visitor lands on shows the new theme only
because `wt_config.template.xml` sets `reload-is-new-session` to `true` and that full-page
request therefore builds a new application. If that setting is ever turned off, Wt would reuse
the old session, keep the old `data-theme`, and the no-JavaScript switch would appear to do
nothing until the session expired. `theme.spec.ts`'s round-trip test is what notices; the fix
would be to re-read the cookie on every internal-path change.

**The theme is per browser, not per account.** It lives in a cookie, so it does not follow a
member to another device, and two people sharing a browser share it. Signing in or out does not
change it. An account-level preference was out of scope.

**Wt's own built-in stylesheet is not themed.** `/wt-resources/themes/default/wt.css` still
carries its fixed light colours (calendars, date pickers, dialog covers, badges). This
site uses none of those widgets, so nothing on screen shows them today; a future screen that
does will get light Wt chrome on a dark page and needs its own overrides. Native controls — the
file picker's "Choose File", `<select>`, checkboxes — are drawn by the browser, which follows
the page's `color-scheme` (set with each palette), so they go dark with the page but look like
the browser's controls rather than ours, in both themes.

**Sponsor logos sit on a fixed plaque, and the sponsors page is now a grid.** `.sponsor-logo-plaque`
(`_sections.scss`) is role `plaque`, white in both palettes (a Sass `@error` if
the two ever differ), with a soft hairline-and-halo edge (`plaque-edge`, `plaque-glow`) rather
than a hard box. Every plaque is 9rem tall and the logo is contained in it, so sponsors are now
laid out as a grid of equal cards in light too — before, each logo rendered at its own natural
size, one under another, with no layout at all. Cards are at least 18rem wide (three to a row
at desktop widths) because a sponsor name that wraps leaves its link — a block sized to fit its
name — wider than its last line, which `links.spec.ts`'s sponsor-link test refuses; every
current name fits on one line at 1280px, and a much longer one added later would trip that
test. `e2e/specs/sponsors.spec.ts` checks the plaque
computes the same fill in light, Auto-dark and forced dark, and that its edge is soft. Real
logos have never been through this: the e2e fixtures are 1×1 pixels, and the polish pass used
synthetic ones (dark and coloured wordmarks on transparency, and one opaque white JPEG-style
box). A very tall, narrow logo will look small in a 9rem plaque. Only the sponsors section uses
the class; any later screen that shows a logo should reuse it. The QR code deliberately does
not: it stays its own black-on-white square.

**Every button carries a kind; a bare `.button` has no colours.** Before the theme work, a
`.button` without a variant took the browser's button colours, which under a dark `color-scheme`
are a flat #6b6b6b slab unlike anything else here; the theme work gave it a `surface` fill of its
own. The button system (spec `2026-11-29-button-system-design.md`) retired that: `.button` is now
only the shape every kind shares, and every button is built through `ui::add_button` with a kind
(`primary`, `secondary` or `destructive`), so the plain look is gone and the former plain buttons
are `secondary`. A `.button` with no kind would get the browser's colours again, which is why
`button_system` fails the build on a class name written outside `button.cpp`. The
`ui-border-surface` pair stays: a field's or a primary button's edge on the `surface` fill still
needs it.

**In dark, the header is a deep purple and the footer has a fill and a rule of its own.** The
header used to stay the brand purple (#957acc) in dark, a bright band over a near-black page,
and the footer (#231e30) was 1.11:1 from the page, so the page had no visible end; the partner
asked for both to change. Dark's header is now #3b2d63 (1.49:1 from the page) with a 4px
brand-purple rule along its bottom, and light text that is also the ring of the controls on it
(`header-bg`, `header-text`, `header-edge`; pairs `header`, `focus-header`, `ui-header-edge`).
Dark's footer is #312b40 (1.33:1 from the page) with a 2px brand-purple rule along its top, 3.83:1
against the footer's fill (`site-footer-bg`, `footer-edge`; pairs `site-footer`,
`focus-site-footer`, `ui-footer-edge`). Both rules are inset box-shadows and in light are the
fill's own colour, so light is unchanged to the pixel. The footer has a role of its own rather
than moving `footer-bg`, which tooltips, chips and badges also paint with and which keeps its
dark value. The two "edge" pairs measure different things in the two palettes on purpose: in
light the edge *is* the fill, so what must show is the fill against the page; in dark it is a
rule drawn on the fill. `e2e/specs/theme-auto.spec.ts` measures the painted step and the rules at
1280 and 390. The member area keeps its own band (#2e2742) inside the dark header, 1.17:1 from
it, set apart by its 2px border as before.

**Disabled fields look like enabled ones, in both themes.** A frozen (archived) task's editor
disables its fields, and only the browser's own disabled styling (on the `<select>`) marks it;
the text inputs look editable. The notice at the top of that editor says the task is read-only,
which is the signal, so this was left; it is not dark-specific.

**Form labels wrap now.** `add_form_field` turns on word wrap for its `WLabel`, which Wt
otherwise renders `white-space: nowrap`. The attachment review's long removal-reason label ran
about 400px out of its warning box at 1280px, in both themes.

**`link-surface` passes contrast at exactly 4.5:1, with no margin** (4.500005:1): the binary search
that derives it converges on the threshold by design. Any change to the surface or the link colour
must re-derive it, and the contrast gate is what notices. The gate also asserts that both sRGB
luminance breakpoints (`0.04045`) select the same branch for every 8-bit value.

## Media worklists (project C)

Design: `docs/superpowers/specs/2026-11-24-media-worklists-design.md`.

### `media/pending/`, and the five-step upload

**`media/img/` is served straight from disk, so a file there is public whether or not anything
names it.** Before this project an upload wrote its file to `img/` first and the manifest entry
second, so for a moment — and permanently, if the save was refused — a file sat in `img/` with
no entry. Uploads now wait in **`media/pending/`**, a third directory beside `media/img/` and
`media/tasks/`, outside git, created on first upload rather than provisioned. Nothing serves it:
`media_resource`'s boundary is `<media>/img`, and Caddy serves only `/asset/img/*`. The order
(`accept_upload`, then `media::finish_pending_upload` in `src/media/media_store.cpp`):

1. The stripped file is written to `pending/<file>.uploading` and renamed over `pending/<file>`.
   Never written in place: step 3 may publish by hard link, so an unfinished upload's
   `pending/<file>` and `img/<file>` can be one inode, and writing through it would put a
   re-upload's bytes (or half of them) on the public file before their entry exists.
2. The entry is saved naming `pending/<file>`. `validate_manifest` accepts a `pending/` path as
   well as an `img/` one, and the file exists, so this is a valid manifest. The image is listed
   but not reachable: a page using it renders `/asset/pending/...`, which 404s, so it shows its
   alt text for a moment.
3. The file is hard-linked (or, where the filesystem refuses links, copied) to a temporary name
   in `pending/` and renamed over `img/<file>`, so `img/` never holds a half-written image.
4. The entry is saved again naming `img/<file>`.
5. The `pending/` copy is removed.

A failure at step 1 or 2 removes the pending file (unless a concurrent same-key upload's entry
now names it). **Every state between the steps passes `validate_manifest`**, because the file
each entry names always exists — and that is the constraint, not a nicety: one manifest error
disables reconciliation for every category, takedowns included.

**An entry naming `pending/` is an unfinished upload.** Steps 3 to 5 are re-run, each skipped if
already done, by `media::finish_pending_uploads` at startup (after the startup scan; the log
says `media: N unfinished upload(s) found at startup, M finished`, counts only) and by the
single-key `finish_pending_upload` at the end of every upload. A step-3 failure is therefore not
a refusal: `accept_upload` says the image is listed but not yet on the site. Its messages never
name a key or a filename, because either can name a person.

**Known windows.** Between steps 3 and 4 the `img/` copy is reachable while its entry still
names `pending/` — acceptable, because the image is listed and meant to be published. That copy
is the entry's: `media::find_unlisted_files` and `media::entry_naming` count `img/<file>` as named
by an entry naming `pending/<file>`, so it is never listed as unlisted or offered for Delete. A crash
between steps 4 and 5 leaves a `pending/` file nothing names; it is a leftover, not an
unfinished upload, and nothing removes it automatically. An upload holds the manifest's writes
from before it stages its file to the end, so two at the same moment, under the same key or two
keys that slugify alike, run one after the other: the second replaces the first (`/admin/media`,
same key) or is refused as a collision, and never swaps its bytes into the other's staged file.

**A re-upload under a different filename deletes the old file.** A same-key re-upload of a
different type (a JPEG, then a PNG: `img/<slug>.jpg`, then `img/<slug>.png`), or of an image
adopted under its original name (`img/IMG_0412.jpg`), lands at a new name. Once the new entry is
finished — never before — `accept_upload` deletes the old file, by delete's rule: kept if any
entry still names it. If finishing fails the old file stays, unlisted and public, and the
dashboard lists it; if the delete fails the upload says so.

**The picker's Add tab never replaces.** `/admin/media`'s own upload replaces an image whose key
is already listed (a re-upload). The picker's Add tab, in the four editors and on the dashboard's
missing rows, refuses such a key instead (`admin::existing_key::refuse`): "That key is already an
image — choose it on the Choose tab, or use a different key." Typing another robot's or sponsor's
key there would otherwise overwrite that image everywhere it appears.

### Deleting an image-list entry deletes its file

`/admin/media`'s Delete (`admin::delete_asset_and_file`) writes the manifest first and deletes
the file second, so a failed file delete leaves a file nothing names rather than an entry naming
nothing. A file another remaining entry still names is kept, and the confirmation says which
happened. "Names" is `media::path_named_by_other_entry`, which compares the way
`media::entry_naming` does — by spelling, as an unfinished upload's published copy, and as the
canonical file — so an entry naming a symlink to the file keeps it: deleting it would leave that
entry naming nothing, a manifest error that disables every takedown. Deleting an entry that is
still an unfinished upload also removes its `img/` copy, if step 3 had already run and no other
entry names it. The file path is checked by `media::store_file` before anything is removed: only a
plain `img/...` or `pending/...` path with no `.` or `..` segment, so a hand-edited manifest
cannot aim a delete at `manifest.json` or the database. That rule is
`media::is_store_relative_path` (`manifest_document.hpp`), and `validate_manifest` applies the
same function, so `img/../manifest.json` and `pending/../manifest.json` are manifest errors rather
than paths that happen to resolve.

### The dashboard's review popups

The dashboard's unlisted and unused rows each have a **Review** button that opens one shared
native `<dialog>` (`ui::modal_dialog`, `resources/js/dialog.js`; the popups themselves are
`src/admin/media_review.cpp`). An unlisted file can be **deleted** or **added to the image list**;
an unused image can be **removed** (entry and file, as `/admin/media`'s Delete). Each asks for
confirmation inside the popup, and each re-reads the manifest when it is confirmed
(`admin::delete_unlisted_file`, `adopt_unlisted_file`, `remove_unused_image` in
`media_editor.hpp`), so a row someone else resolved meanwhile is refused with a sentence saying
so, and leaves the list when the popup closes. What these do **not** do:

- **None of them is in the admin history.** A key, alt text or filename can name a person, which is
  tier 2 and must not reach `northtown.db`. The popup's and the dashboard's status regions say
  what happened, and the manifest backups are the record of an adoption or a removal. A deleted
  unlisted file has **no** record at all, and no undo: it was in no backup to begin with.
- **Adopting rewrites the file in place**, stripped of its camera details (and an SVG cleaned,
  with its notes in the announcement), by writing
  `pending/<name>.adopting` and renaming it over the file. A crash between the two leaves that
  temporary in `pending/`, where it is listed as an unlisted file and can be deleted from the same
  popup. A `pending/` file finishes into `img/` under its own name, and is refused if that name is
  already taken in `img/`, listed or not.
- **An upload is refused when its filename is taken by a file no entry names.** A new key whose
  filename (`media::filename_for`) is already an unlisted `img/<file>` or a stray `pending/<file>`
  says so ("…is already in the image directory, and no image uses it. Review it under
  Unlisted first…") and writes nothing. Before this, the upload's publish step renamed over the
  unlisted file, which no manifest backup holds, so it was gone with no undo. A re-upload of a key
  still replaces the file its own entry names, and a file another key's entry names is still the
  "already used by" refusal.
- **An adopted file keeps its filename, and its extension decides how the public site serves it.**
  `media_resource::mime_for` and Caddy's file server both choose the `Content-Type` from the
  extension; only `/unlisted/` sniffs the bytes (`media::sniff`). So an SVG placed by hand as
  `logo.png`, or a raster named `photo.svg`, previews correctly in the review popup and the
  picker, adopts without complaint, and then **breaks on the public site**: the SVG is sent as
  `image/png`, the raster as `image/svg+xml`, and `nosniff` stops the browser correcting either.
  A raster under the *wrong raster* extension (a JPEG named `.png`, a WebP named `.jpg`) is fine,
  because browsers decode `<img>` rasters by content. An upload is not affected: it is named by
  `media::filename_for` from what `sniff` found. **The proper fix, not yet done:** refuse an
  adoption whose extension disagrees with `sniff` between SVG and raster, with a sentence saying
  to rename the file on the server (or delete it and upload it instead).
- **Containment is `media::resolve_within`** (`resolve_within.hpp`), the rule `/unlisted/`,
  `media_resource` and `attachment_resource` use too: a symlink in `img/` leading anywhere outside
  `img/` is refused, and a delete removes the link itself, never what it points at.
- **Upload and adoption temporaries** (`pending/*.uploading`, `pending/*.publishing`,
  `pending/*.adopting`) can only be deleted, never adopted — an adopted `.adopting` file would
  publish as `img/<file>.adopting`. One may belong to an upload or adoption in progress at that
  very moment; deleting it makes that one fail with "Could not write the image file" (or "Could not
  rewrite the file without its metadata"), which is the honest outcome.
- **"Can only be deleted" means the file is there and breaks the upload rules.** A file that is
  already gone, or listed, when its popup opens gets a popup saying so with no actions, and its row
  leaves the list when the popup closes. One the screen cannot act on at all (a link leading
  outside `img/`, or an image list that will not parse) also opens with no actions, and its row
  stays.
- **Without JavaScript** each Review button is a sentence naming the file or key and saying what
  to do on the server or on `/admin/media` instead.
- **One row at a time: there is no bulk delete.** A directory of fifty stray files is fifty
  reviews. Deliberate — each delete is permanent and each file might be a photograph of a student,
  so each one is looked at — but slow for a large clean-up, which is still a job for the server.
- **No undo, for any of them.** A removed image is in the manifest backups (its entry, not its
  file); a deleted unlisted file is gone.
- **A file already in `img/` is public until it is deleted.** The worklist makes such a file
  visible; it does not make it private. `media_resource` serves anything under `img/` without
  consulting the manifest, so a file that was in `img/` before this project shipped (or was put
  there by hand since) has been reachable by anyone who knows or guesses its address all along,
  and stays so until someone presses Delete. Staging uploads in `pending/` stops new ones; it
  does nothing for what is already there.

### Using an existing image for a missing key

A missing row's **Add image** opens the picker on its Add tab with the key filled in, and its
**Choose** tab re-points every reference to the missing key at an existing image
(`admin::repoint_references`, `src/admin/media_repoint.cpp`). Using a tile shows a summary in the
same popup — how many places, and which — before anything changes; **Use <key> for all of these**
then changes them, and the dashboard says what changed, what was skipped and what was not
editable. The row leaves the list only when nothing still refers to the key.

- **Per reference, not all-or-nothing.** There is no version column on content, so each
  reference is re-read when confirmed and changed only if it **still** names the missing key
  (inside one `content_db::transaction_scope`, so a write committed by another connection between
  the read and the write fails rather than being overwritten). One that someone changed meanwhile
  is skipped and listed as skipped. A page section whose type changed meanwhile to one whose key is
  not an image (a `gallery`, where the field holds an album name) is skipped too, even if the text
  still matches. A page, robot or sponsor reference that began using the key **after** the
  summary was drawn is not touched — it is not one of "these" — and keeps the row in the list.
  **Alumni are the exception:** every alumni entry naming the key when Confirm is pressed is
  changed, including one that began using it after the summary (see below). A database failure
  part way through stops there and says so; what had already changed stays changed and is
  listed. A failure to record the history entry for a change that was already committed says that
  the change was made and its history entry may be missing; a failure before anything changed says
  nothing was changed.
- **Recorded as a hand edit would be.** A page (one revision per page, however many of its
  sections changed), robot or sponsor gets one revision, with the summary its editor writes for
  the same change — "Changed section content", "Changed hero image", "Changed logo" — and the
  snapshot from before, so a revert on `/admin/history` puts the old key back, one entity at a
  time. There is no single undo for the whole re-point.
- **Alumni photos** are one `manifest_writer` save, with no revision (tier 2 has none; the
  backups are the record). An alumni reference carries no id, so every alumni entry still naming
  the missing key is changed, matched to the summary's lines by count.
- **Album photos are not re-pointed.** The summary counts them and says they are changed in the
  album's editor (the page or robot showing the album: remove the photo, add another, publish);
  until they are, the key stays missing and its row stays.
- **Uploading from the Add tab is not reviewed**: it adds an image under the key typed and
  changes no content, so there is nothing to confirm.

### Adding a photo to an album from the page editor

A gallery section's album, and a robot's, is edited inside the person's working copy
(`admin::album_draft_editor`): its photos as the copy (else the draft) has them, each change marked
"Added, not on the site yet" or "Removed, still on the site", **Add image to this album** (the picker,
the tray included, ending on the photo's words in this album) and each photo's **Remove from this
album**. Every add and remove is a store of the working copy, what is typed going with it, and asks no
Submit questions; Submit for review hands it to the draft, and only Publish changes the album on the
site.

- **An abandoned flow after an upload or adopt leaves an unused listed image.** A coach's upload or
  adopt in the picker lists the image as soon as it succeeds, before the step that adds it to the
  album. Closing the popup there leaves that image listed and used by nothing; the dashboard's Unused
  list shows it, and removes it. (A drafter's upload goes to the photo tray instead.)
- **Only for sections stored as galleries.** The album controls follow the section's stored type, so a
  section switched to gallery in the type dropdown gets them once the change is stored and the form
  rebuilt.

## Admin polish

### A dirty form inside a popup has no history or page-leave guard

`form_dirty.js` gives a form inside a `<dialog>` its Save label and disabled state but no history guard,
no `beforeunload` and no question on a link. The popup's own "Discard what you've entered?" is the only
question, so a reload with a popup half-filled in loses it without asking.

### A switch under forced colors is the browser's own checkbox

Under `forced-colors: active` (Windows high contrast) `_switch.scss` drops the track and knob and the
control draws as the system checkbox, a filled box with a check when on and an empty box when off, in the
system colors; checked in Chromium with `forcedColors: 'active'`, light and dark, and the state stays
readable. The switch's own look is not seen there, and a Firefox or WebKit forced-colors pass is not made.

### "Reply by email" can make a long address

`contact::reply_mailto` percent-encodes the subject and the quoted message, cut at 1,500 code points
with "> […]". A message in a non-ASCII script encodes to three or more bytes a character, so the link
can still run to several thousand characters, which some mail apps refuse to open. The reply then
starts empty or not at all; the message itself is on screen to copy from.

### On People, one row's Save drops the other rows' typing

`/admin/media/people` rebuilds the whole screen after any row's save (the
report-rebuild shape every admin editor uses), so typing in another row that was not saved is lost,
and with it that row's dirty mark and the leave-page guard: nothing asks before it goes, and the
other row's Save is disabled again. This is older behaviour; the guard makes it more surprising,
because until the save the screen did promise to ask. Save each row before starting the next.

## Person photos (sub-project 12)

Design: `docs/superpowers/specs/2026-11-25-person-photos-design.md`.

**A takedown now takes the person's photo by default.** Since the 2026-12-11 photo questions
(spec `2026-12-11-help-photo-questions-section-accordion-design.md` §2) the form holds no photo
box: Delete's question ("Delete <name>?") holds **Also delete their photo** (`person-delete-photo`),
ticked, when on a fresh read the person's photo is listed and nothing else uses it — exactly one
image reference, the person's own. A person whose photo something else also names shows "Their
photo is also used elsewhere, so it will be kept." on their form, and the question offers no box.
Delete with the box ticked re-checks on a fresh load, removes
the person and the photo's entry in **one** manifest save, then deletes the file, then purges the
backups, and says "Removed <name> and their photo." Untick it and the photo stays, on the
dashboard's Unused list. The check is best-effort, as `remove_unused_image`'s is: page sections,
robots and sponsors live in `content_db`, and no lock spans it and the manifest.

**What an incomplete photo takedown looks like.** The person is always gone once the save
succeeds; it is the photo that can be left behind, and the screen says so in the error summary,
never the live region:

- the file could not be deleted: "Removed <name>, but their photo's file could not be deleted. It
  is listed on the dashboard under image files not in the image list; delete it there to finish
  the takedown." The backups are still purged; the file is public until it is deleted;
- another image-list entry names the same file under another key: the file is kept, and the
  sentence names that key and says to delete or replace it on `/admin/media`;
- a use appeared between building the screen and pressing Delete, or the person's photo was
  changed in another tab: the person goes, the photo stays, and the confirmation says which.

**A photo change keeps the backups until the next takedown purge.** A Save that changes or clears
the photo asks first, "Save <name>'s changes?", when the saved photo is listed and nothing else uses
it (**Also delete their previous photo**, `person-save-photo-previous`, ticked, its key named in the
explanation) or when a photo uploaded into the field through its picker since the person was
opened was replaced again before saving and is listed and unused (`person-save-photo-replaced`, one
box for all of them, ticked; `admin::choices_for_save`, `src/admin/photo_choices.hpp`; the picker's
`picker_options::on_uploaded` says which keys were uploads). **Only uploads are offered**: a library
photo picked and replaced, or a key typed, is never offered, because a ticked default would delete
an image that existed before the edit; it is left to the Unused list. A Save that puts the saved key
back has no previous photo but still offers the uploads replaced on the way. One kept because a
draft has since placed it is named with the draft. Cancel saves nothing and keeps the typing.
Without JavaScript there is no picker, so only the previous photo is asked about, in place on the
person's page. The
new key and the old entries' removal go in one save, then the old files are deleted, with the same
re-check and the same "Saved, but …" reporting as a takedown. **There is no backup purge**: this
is an edit, so `media/backups/` keeps a copy of the manifest naming the old entry (alt text,
credit and path), as it keeps every edit's — the help text under the box says so. The file
itself is gone, so restoring that backup by hand gives a manifest that **fails validation**:
`validate_manifest` refuses an entry whose file is missing ("media: asset '<key>' file not found
on disk"), the same startup check that drops a malformed place. Remove that entry, or put its file
back, before restoring such a backup. A Save whose answer deletes a photo re-reads the actor first
(`content_delete_refusal`), refusing with "Nothing was saved: …" for a demoted session.

### Without JavaScript, Wt's own checkbox could not be unticked — FIXED

Found by the final review of this sub-project, and true of **every** checkbox in the tree, not
only the two photo boxes. A plain HTML form post leaves an unticked checkbox out entirely, and
`WAbstractToggleButton::setFormData` (Wt 4.15, `WAbstractToggleButton.C`) changes state only when
a value was posted. So a box the server built ticked stayed ticked whatever a no-JS visitor did:
unticking "Also delete their photo" or "Also delete their previous photo if you change it" still
deleted the photo, unticking a page's Published still saved it published, and the same held for
the task board's settings toggles, the task editor's assignees and `/members`' notification
preferences. With JavaScript on, Wt posts every box's value explicitly ("0" or "1"), so the
scripted path was never affected, which is why every scripted test passed.

**The fix is `ui::form_checkbox`** (`src/widgets/form_checkbox.hpp`), now the only checkbox
constructed in `src/`. With Ajax off and nothing posted for the box, it hands Wt's own
`setFormData` the "0" a scripted browser would have sent, so Wt's read-only and
changed-on-the-server guards still apply; otherwise it defers unchanged. That is sound because
Wt's plain mode wraps the whole page in one `form#Wt-form` and every submit button posts all of
it, so "absent" can only mean "unticked". **Never construct a bare `Wt::WCheckBox`.**

What it does *not* cover, checked against Wt's source rather than assumed:

- **A plain-mode GET that names a signal** (`?wtd=…&signal=…`, which Wt renders only for an
  anchor with a click handler and no href, `DomElement.C`) runs `propagateFormValues` with no form
  data, so it would untick every box on the screen. No screen builds such an anchor today: every
  `WAnchor` in `src/` has a real link, and a real link's GET carries no `signal` parameter, so
  `WebSession::notifySignal` returns before propagating anything. Unticking is also the safe
  direction for every box there is: keep the photo; leave a page or a task setting off; leave a
  member unassigned or unsubscribed. Each is visible on the re-rendered screen and none deletes
  anything, and none takes effect until a submit button posts the whole form again anyway.
- **A disabled box** (the task editor's assignee rows for a member who can no longer be offered)
  is skipped by `propagateFormValues` before `setFormData` is reached, exactly as before.
- **`cache-form-data`** is off (Wt's default; `wt_config.template.xml` does not set it). With it
  on, Wt would answer an absent value from its cache instead of posting nothing, and this would
  never see an empty post.

Tests: `tests/test_form_checkbox.cpp` calls the override directly in a non-Ajax
`WTestEnvironment` (and shows the bare `WCheckBox` still ignoring the un-tick);
`test_people_editor` checks both photo boxes are `form_checkbox`; and `admin.spec.ts` unticks each
photo box with JavaScript off and on, and a page's Published with it off, each on rows of its own
(`global-setup.ts`'s `STAFF_KEEPS_PHOTO_*` and `ALUMNUS_KEEPS_PHOTO_*`).

## Attendance (sub-project 13)

### The door terminal's endpoint and the terminals screen

The endpoint is `POST /attendance/terminal`; `docs/attendance-terminal-protocol.md` is its contract
with the terminal's builders. What it deliberately does, and does not do:

- **A resend is matched on its UUID alone, across every terminal** (the unique indexes are on the id
  alone, never per terminal). An entry sent under one key and resent under
  a rotated key is a `duplicate`, and a refused one gets its stored refusal back. A correction's
  id is `correction-<row id>`, which is not a UUID: the endpoint refuses any non-UUID id as
  `malformed`, and `record` / `add_entry` refuse one too, so a terminal can never "resend" a
  correction.
- **The 256 KB body limit is checked after Wt has buffered the request.** Wt reads a body up to
  `max-request-size` (50 MB in `wt_config.template.xml`, raised for image uploads) before
  `handleRequest` runs, and only then does the endpoint refuse anything past 256 KB with a `400`.
  In production the `Caddyfile` caps the body at the reverse proxy
  (`request_body @attendance_terminal { max_size 256KB }`), so an oversized request never reaches
  Wt; a deployment without Caddy in front buffers it first. `scripts/verify-deployment.sh` checks
  that a keyless POST reaches the app and gets its `401`; it does not exercise the 413.
- **Entries queued under a revoked key cannot be delivered.** A revoked key is not restorable, and
  a newly registered terminal refuses everything typed before its own registration as
  `before_terminal_registered`. They are listed on the terminals screen for a coach to re-enter
  by hand (corrections, Task 5). The protocol document says to revoke a working terminal only once
  its queue is empty.
- **A correction does not restart the double-press window.** The 60 seconds are measured from the
  student's last terminal press that counted (`counting()` in `src/attendance/visits.cpp`):
  corrections never set that mark, and nor does a dropped press. So a press within 60 s of the last
  counting terminal press is dropped as `duplicate` even when a coach has added an entry in
  between. A terminal press at 15:00:00, a coach's correction at 15:00:30, and a press at 15:00:50
  give one counted terminal press, not two. In practice the window is a minute and a coach's
  correction is for a day already over, so this needs a coach correcting a student who is still at
  the door.
- **A refusal is final.** A resend of a refused entry's id gets the stored refusal back and is not
  re-evaluated, so an `in_future` entry stays refused after its time has come. The terminal drops
  refused entries anyway; this only matters for a hand-crafted resend.
- **A malformed entry with no readable id is stored again on every resend**: there is nothing to
  tell two of them apart by. Only a broken terminal sends one.
- **`arrived` / `left` is the derivation at that moment.** A later entry for the same day (a queue
  drained out of order, a correction) can change how the day pairs up; the reply is for the
  terminal's log, and the record screens re-derive every time.
- **Nothing is pruned.** Revoked terminals stay listed (their entries and refusals name them), and
  `attendance_refused` grows without limit; the screen shows the newest 100 and says how many
  there are.
- **The endpoint opens its own `attendance_db` per request**, which runs the migrator's version
  check and the `CREATE UNIQUE INDEX IF NOT EXISTS` statements each time. That is a handful of
  cheap statements at a terminal's rate of about one request a minute; it would want a cached
  store at a much higher rate.
- **A non-POST and a missing or garbled `Authorization` header are answered before any store is
  opened** (`attendance::refuse_before_store`): junk from the internet costs no session and no
  migrator run. A key-shaped header still opens one per request to look the key up.
- **`handleRequest` itself is not unit-tested.** `Wt::Http::Request` cannot be constructed outside
  Wt, so the tests drive `attendance::answer_terminal` and `refuse_before_store`, which is everything but copying the method,
  the `Authorization` header and up to 256 KB of body in and the reply out. The e2e spec
  (`attendance-terminal.spec.ts`) covers that copying against the real server.
- **`/attendance/terminals` draws inside the admin frame with Overview marked current**, the way
  `/admin/media/tasks` marks Media: it is reached from a link on the Overview, shown to admins
  only, and the frame has no tab for it because coaches, who see every tab, may not open it.
- **The e2e suite now sets `NORTHTOWN_TIMEZONE=America/Chicago`** for its server. Without it the
  endpoint answers `503` to everything. The `503` itself is pinned by the unit tests only.

### The coach table, Team by day, the record and corrections

- **The coach table is `/attendance/`, with its slash; a bare `/attendance` never reaches the
  application.** Wt's httpd routes by path segment, and the terminal resource mounted at
  `/attendance/terminal` gives `attendance` a node of its own in that tree, with no entry point on
  it. The application's entry point (on `/`) is found from a node only for a path that continues
  past it, so `/attendance/` and every deeper path reach the app and the bare form gets Wt's stock
  `404 Not Found` page (not the site's). The same is already true of `/attachment`, `/asset`,
  `/theme` and `/unlisted`, which have no screen of their own. Every link the site draws
  (`attendance::table_root`, `table_path`) carries the slash, and the `Caddyfile` answers the bare
  form with `redir /attendance /attendance/ 308`; a deployment without Caddy in front shows the
  stock 404 to anyone who types it. `e2e/specs/attendance.spec.ts` pins the 404.
- **The range and the sort are path segments, not query parameters**
  (`/attendance/range/<from>/<to>/sort/<column>`, `src/attendance/attendance_routes.hpp`). Wt keeps
  one session across internal-path changes, and a later request's query string is not visible to
  it, so a query-string design would have worked only on the first load. Segments are internal
  paths: plain links, which work with JavaScript off. A range that is not two real dates in order,
  or is longer than four years (`attendance::max_range_days`, 1,461 days counting both ends: four
  whole school years), shows the season and a sentence saying so, and the range form refuses it. The
  cap exists because every day of a range is a calendar square or a chart bar: before it, any
  student could build millions of widgets in one request from their own record's address. Four
  school years is a whole high-school career; a coach wanting more looks at it four years at a time.
- **A correction is refused twice over, and the second refusal is the one that matters.** The
  record's handlers re-read the actor (`admin::refresh_actor`) and refuse without the grant, which
  is what gives the person a sentence and signs out a removed account; `attendance_db`'s
  `add_correction` / `void_entry` then ask the injected editor lookup (`user_db::is_attendance_editor`,
  a fresh read) inside the write's immediate transaction, which is what holds against a request
  built by hand (Review Focus 4). The tests pin both: the view's on a removed account, the store's
  on a coach with no grant and on one whose grant went after the check.
- **Add an entry takes a date and a time in the team's zone.** A time the clocks skipped is refused
  with a sentence; one they passed twice takes the earlier instant. Each day's form refuses a date
  changed to another day ("outside the day"); "Add an entry on another day" is the form for a day
  not listed, such as a student who never signed in at all. A time that has not happened yet is
  refused. `/admin/accounts`' Manage (on `/members` before the layout overhaul) links each student
  to their record, because the coach table lists only people with entries in the range.
- **Team by day averages over the days the team met.** A weekday nobody came on says "No days"
  rather than averaging to nothing, and a day whose entries were all set aside is not a day met.
- **Nothing caches.** Each screen derives every day it shows from the raw entries on each render
  (spec: "must not cache across requests until profiling says it should"). The coach table for a
  season is one query and one derivation per person-day.
- **The bell's Attendance notice is this season's only.** A student's bell asks
  `attendance_db::unseen_forgotten_days` on every page, so it reads one student's entries from 1
  August to today and their seen marks, and nothing older: on 1 August a forgotten sign-out on 31
  July stops being a notice, unopened and uncorrected. It is still on the record, under last
  season's range, and still in the coach table's unknown days.
- **"Viewing the day" is the record drawing it.** The notice links to the student's own record
  (`/attendance/student/<id>#day-YYYY-MM-DD`, not `/attendance/me`, whose redirect would drop the
  anchor), and the record marks seen every forgotten sign-out it draws for its owner. So opening the
  record from the member links clears every notice for a day in the range shown, whichever notice
  was pressed; a range that leaves a day out leaves that day's notice. A coach viewing a record
  marks nothing.
- **The notice's link is a plain URL, so pressing it reloads the page.** A Wt internal path
  carries no fragment, and the anchor is the point. The reload is a new Wt session restored from
  the site's sign-in cookie, like the theme switch's links; it works the same with JavaScript off.
- **A coach's correction clears the notice by changing what is derived, not by writing a seen
  mark.** If a later correction re-opens the day (the departure set aside), the notice comes back,
  unless the student had already seen it.

### Dates, times, the graphs and the correction popup (the display follow-up)

- **The formatter covers attendance only.** Tasks, the admin screens, the mail digests (a digest is
  rendered with no session, so it has no member's choice to read) and the public schedule keep their
  own date formats, so a member who picks "24-hour" and "Day first" gets them on attendance and
  the old formats everywhere else. Converting them is a separate branch, and
  `src/display/date_format.hpp` is what they will use. Month and weekday names stay English.
- **The date-order table is ours, and partial.** `display::date_order_for` lists the regions this
  team's spec named; any other language tag reads day first, which is wrong for a browser whose
  date picker shows something else. "Match my browser" is therefore as good as that table, and the
  member's own choice on `/members` is the way out. A header that is absent is month first.
- **The calendar's squares and the chart's bars are below WCAG 2.5.8's 24 px target size**
  (squares are 15 px on an 18 px pitch, bars as narrow as 6 px), as the approved mockups drew
  them. axe's `target-size` rule is off by default, so the scans do not flag them. Every day is
  also a row in the collapsed table below, which is the way in for anyone who cannot hit one.
- **`resources/js/calendar.js` serves both graphs.** It catches a plain click on a calendar square
  or a chart bar, opens the `<details>`, and scrolls to and focuses the day, with no page load and
  no change of address; a modified click, or no JavaScript, follows the `/days#day-...` link. So a
  reload after a click shows the list closed. A change to one graph's markup can break the other.
- **Without JavaScript, Add is two steps**: the preview of what the day becomes, then Confirm,
  which saves only what was previewed (and previews again if the time or reason changed). The
  popup's preview updates as the time changes, so its Add is one step.
- **Without JavaScript the whole day page is the correction screen**, with every entry's Set aside
  form open at once, because a toggle there would be a page load per row.
- **How to run `test_correct_day` under AddressSanitizer.** A use-after-free in the day page's save
  (it rebuilt the list that owned its own callback) passed the ordinary build and was found only
  this way; `ctest` does not run it:

      cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer" \
        -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address"
      cmake --build build-asan -j8 --target test_correct_day
      ASAN_OPTIONS=detect_leaks=0 build-asan/tests/test_correct_day

  Any handler that rebuilds the widget that owns it has this shape: do the rebuild as the last act
  (`correct_day::finish` copies what it needs onto the stack first).
- **A `<dialog>`, `<details>`, `<summary>` or `<del>` cannot be created in an Ajax update** (Wt 4.15
  emits `createElement('')` and the browser drops the rest of that update). `e2e/specs/attendance.spec.ts`
  reaches the record by an Ajax internal-path change and saves three times with no reload, and fails
  on a `pageerror`; that is what would catch a regression.

### Account hooks (`purge_user`, `on_role_change`)

- **`run_hooks`' rescue flush can poison the session if the flush itself throws.** When a removal or
  role-change hook throws, `user_db`'s `run_hooks` (`src/auth/user_db.cpp`) flushes what the hook
  left queued, so a new object it `add()`ed lands inside the transaction that is about to roll back
  and is pruned with it. That flush is best-effort and its own exception is swallowed so the hook's
  is the one reported; but a flush that throws partway can leave objects in the session's dirty set
  that the rollback does not reach, and the next query's autoflush on that session writes them.
  The attendance hooks avoid this by writing **raw SQL on the session they are given** and never
  `add()`ing a mapped object. **A future hook author should do the same**, or flush their own rows
  before doing anything that can throw, so the rescue flush has nothing to do.

### Attendance schedules and lettering

- **Credit is read per view, never stored.** The schedules list and a schedule's page read each
  assigned student's entries once per schedule (`entries_for`) and work out every meeting's credit
  from them, as the record works out visits. That is fine at dozens of students and about a hundred
  meetings a schedule; it is the first thing to measure if either page grows slow.
- **A forgotten sign-out counts 0 until a coach corrects it**, by design: the time after an
  arrival with no departure is never guessed at, so the meeting shows "Needs a sign-out" and its
  card row offers **Correct…**. A student who forgets often reads lower than they are until then.
- **Meeting times are wall times in the team's zone**, so a meeting across a daylight-saving change
  is its real length (an hour shorter or longer), and a student there throughout still has 100%. A
  single meeting inside the spring-forward gap is refused; a pattern skips such dates, counts
  them apart from the dates it skips for overlapping, and says so in its own sentence at Next and
  after Add ("its start time does not exist that day (the clocks go forward)").
- **No time zone, no schedules.** With `NORTHTOWN_TIMEZONE` unset the schedules screens and the
  record's cards show the same notice as every attendance screen, never figures in UTC, so a card
  never disagrees with the record it sits on (confirmed with the coaches, 2026-12-18).
- **The schedules screens do not update in place on a tick.** They are redrawn by a press or a
  navigation, so two coaches editing one schedule see each other's changes only then; every press
  re-reads the schedule under the write lock first (a meeting or student removed since is refused,
  and a pattern's count is planned again).
- **A fold's state lasts only for the page view.** At risk and each month on a schedule's Dates tab
  are drawn open or closed by their rule (At risk open when someone is Close; the current month,
  and the next when the coming week reaches it), and a fold the person opens or closes stays so
  through the presses that redraw the tab, until they navigate away. It is never stored: a reload or
  a new visit draws each by its rule again, so a coach who closed At risk finds it open next time
  while someone is still Close.
- **Met can be reached before a schedule ends.** Met means the student's credit has already reached
  the threshold of the whole schedule, the meetings still to come included, so missing every one
  of those cannot undo it (adding meetings to the schedule can); a student can read Met with weeks of meetings to go. Not met appears only once
  every meeting has ended. Neither says whether the student lettered: the site never does.
- **The chart's hidden labels need a screen-reader check before release** (NVDA and VoiceOver):
  the bars, the threshold and the running line are drawn on the server with each bar's words
  visually hidden (an ended meeting's ending ", running N%", the line's value after it), and only
  DOM order and axe are checked by the suite.

## The layout overhaul

Spec `docs/superpowers/specs/2026-11-27-layout-overhaul-design.md`. What it changed is in
`CLAUDE.md`; these are the behaviours to know.

- **Every `manage_users` holder now sees who may correct attendance.** The Accounts table's
  Attendance column reads "Can correct" or "View only" for each coach and admin, to anyone who can
  open `/admin/accounts`, coaches included. Before, the grant's state was shown beside its control,
  and only an admin saw either. The spec asks for the column, and the grant itself is unchanged:
  only an admin by role can give or remove it, in Manage. It is a small widening of who knows the
  grant state, not of who holds it.
- **An absolutely positioned `.visually-hidden` span inside a scrolling box with no positioned
  ancestor widens the whole document.** `.visually-hidden` is `position: absolute`. Its containing
  block is the nearest positioned ancestor; when that lies outside the `overflow-x: auto` box, the
  span is not clipped by the box at all and is laid out where it would sit in the box's unscrolled
  content, so a span near the end of a long row (the Inbox tab's " unhandled") extends the
  document's own scroll width. At 390px `/admin` scrolled sideways to 729px for that reason, while
  the tab bar itself scrolled correctly; `contain: inline-size` on the bar did not help. **The fix
  is `position: relative` on the scrolling box** (`.admin-nav ul`, and every `.scroll-region`:
  `ui::add_scroll_region` / `add_scrolling_table` give it), which makes it the containing block.
  The calendar's and the chart's boxes cannot be positioned (their tooltips are placed against a
  frame outside them), so the hidden names inside are pinned to that frame's corner instead
  (`_attendance_graphs.scss`); neither overflowed in the sweep's data, where every linked day sits
  near the start of the box, but a visit in July would have. The 390px checks measure
  `document.documentElement.scrollWidth`, never only the box, because the box looked fine.
- **Every signed-in screen fits 390 and 1280 px across, and is swept for it.**
  `e2e/specs/no-sideways-scroll.spec.ts` visits every signed-in route the suite knows (its own
  admin, a student with door entries, a terminal and a dated task, the timeline at thirty days
  too) and fails on a page whose document scrolls sideways, naming the elements and text runs that
  reach past the edge, and on any box that does scroll sideways without being a named, focusable
  region (the admin tabs, links in a `nav`, are exempt). Wide tables (the admin listing tables,
  the timeline, the terminals' two, the coach table, the corrections log, History, the inbox)
  scroll in a region named by their caption rather than reflowing: each has four or more columns
  and none fits 326px of content width at any padding. A focusable region is a tab stop at 1280px
  too, where it does not scroll; that is the price of reaching it from the keyboard without
  JavaScript, and Accounts already paid it. Two things reflowed instead: the dashboard worklist's
  Review button (its slot could shrink under the button) and the terminals screen's opening
  paragraph (the endpoint's address may now break anywhere). Routes the sweep does not know are
  not checked: a new signed-in route goes in its list.
- **A search holding `?`, `#` or `\` keeps its whole self in the address, through two fixes.**
  Wt's history push (Wt.js `navigate` → `gentleURIEncode`) encodes only `%`, `+`, space and `&`
  of an internal path, and the progressive bootstrap's upgrade pushes the page's internal path
  about 30 ms after every load: a chip followed to `/admin/accounts/role/student/find/O%3FBrien`
  had its address rewritten to `…/find/O?Brien` at once, so a reload or a copied link searched for
  "O". `resources/js/history_path.js` (required first, with the page) wraps `history.pushState`
  and re-encodes each segment of a pushed path that holds `?`, `#` or `\`; every other push is
  untouched. And `bookmarkUrl` encodes `?` but leaves `#`, so the chips' hrefs ended at a `#` and
  the search box dropped `#` altogether: `ui::bookmark_url` (`page_link.hpp`, under
  `ui::page_link`) encodes it, and the search keeps it. A chip carrying one of the three is still
  a page load rather than an in-place update (`ui::is_in_session_path` refuses them), so the page
  goes to the top for it; `accounts.spec.ts` applies each of `? # % / \`, a space and non-ASCII by
  a chip and by Enter, then reloads and opens a copied address. The wrapper depends on Wt passing
  the raw path as the history state's `state` and on `gentleURIEncode`'s exact output; a Wt
  upgrade that changes either leaves the push as Wt made it (the bug back), not a broken page.
- **Class names are global, and two screens once shared `account-actions`.** My account's row of
  buttons (`_members.scss`, `display: flex`) and the Accounts table's Manage cell had the same
  class, so the cell became a flex box instead of a table cell and ended a few px (at 390, 57 px)
  above its row, its bottom rule visibly short. The cell is `account-manage-cell` now;
  `accounts.spec.ts` checks every cell of a row ends with the row at 390 and 1280. A rule written
  for one screen under an unqualified class reaches every element that happens to share it.
- **My account's navigation label depends on the members page's slug.**
  `northtown_app::populate_member_area` relabels the main navigation's link whose slug is
  `paths::members_path` without its slash ("members") to "My account" while someone is signed in.
  The page is a CMS page, and its slug can be edited on `/admin/pages`. Rename it and the link
  keeps its admin-edited label signed in as well as out, with no error, and `/members` (which
  bookmarks, the claim page's "Go to the Members page" link and the task digest's "Change when
  this arrives" line name) is the ordinary 404. Do not rename the members page; if it must move,
  change `paths::members_path` with it.

### The task quick look

Spec `docs/superpowers/specs/2026-11-28-task-quick-look-design.md`.

- **Unsaved work is dirtied by the browser and cleaned by the server, and the two do not see the
  same thing.** `dialog.js` marks the popup dirty on typing in a text control or a change in a
  select or file input inside its body, with no idea whether the value differs from the saved one;
  the server (`task_editor::settled()`, then `has_unsaved_work()`, which compares each field and
  `comment_thread::has_draft()`) calls `mark_clean()` only after a write. So a field typed and then
  typed back to its saved value still asks "Discard what you've entered?" at close, and stops
  asking only at the next write (a save, a status change, a comment). Asking once too often was
  chosen over the reverse, a silent discard.
- **A choice made with buttons dirties the popup from the server.** The assignee picker's Add and
  Remove are buttons, which fire no `input` or `change`, so the quick look and the New task popup
  closed on Escape without asking and the assignee change was lost silently. `assignee_picker`
  now calls `ntrDialog.dirtyFrom(<its search field's id>)` on every Add and Remove, which marks the
  innermost open `<dialog>` around it dirty (nothing on the task page, where there is none).
  Removing someone and adding them back still asks, by the rule above. A future control that
  changes a popup's work only through buttons needs the same call.
- **The one exception is a round trip wide.** Typing in the comment box after pressing an unrelated
  write (Save, a status change) but before its response arrives is cleaned with it: the server
  judged "nothing typed is left" before that typing reached it, so Escape then closes without
  asking and the text is lost. It is inherent to the browser dirtying and the server cleaning.
- **Nested dialogs rely on `closest('dialog')`.** The quick look's archive confirmation is a
  popup inside a popup, and `dialog.js` decides whose an event is by the innermost `<dialog>` that
  contains its target (`mine()`). A control outside any dialog's markup, or a third nesting level
  with a different structure, is not covered by the tests (only one level is).
- **Popups in WebKit and Firefox: checked by hand before a release, not in `npm test`.** Escape with
  focus on the page (`task-quick-look.spec.ts`: the close question, a dirty inner popup's question,
  the inner popup) and Revert changes… putting focus back where a keystroke typed at once still
  counts (the quick look's "a keystroke at once…" and `tasks.spec.ts`'s) pass in WebKit 26.5 and
  Firefox 153 as in Chromium, with no change to `dialog.js` or `field_value.js` (checked
  2026-12-04). The opt-in projects `webkit-dialogs` and `firefox-dialogs`
  (`playwright.config.ts`, under `NORTHTOWN_E2E_ENGINES=webkit` or `=firefox`) run them with their
  specs' fixtures, about a minute and a half each; they share those specs' single-use bootstrap
  admins, so the variable makes the config define only that engine's project, never `main`,
  `serial-after-all`, `webkit-iphone` or the other engine, and any other value is an error at config
  load (`--list` on either must show exactly 7 tests, 2 fixtures, 3 body-Escape and 2
  Revert-then-type; check with `NORTHTOWN_E2E_ENGINES=webkit npx playwright test --list`):
  `for e in webkit firefox; do NORTHTOWN_E2E_ENGINES=$e npx playwright test || break; done`.
  Putting them in the default run would need a bootstrap admin and coach per engine in both specs,
  as `webkit-iphone` has for board drag. WebKit needs `webkitEnv` too (Board drag and drop, below).
  One WebKit difference in the helpers, and only there: Playwright's `fill` does not scroll its
  field into view in WebKit (in Chromium it seems to, inferred from the Chromium suite passing
  before the scroll was added, not measured), so a picker field below the fold stayed out of sight
  and `assignee_picker.js` hid its matches, as it does for any field out of view. `addAssignee`
  scrolls the field into view before `fill` for that reason. **A person does not seem to hit
  this**: checked 2026-12-05 in Playwright's WebKit 26.5 (not iOS Safari with an on-screen
  keyboard) with real key presses. Focused by Tab, the field came into view on the task page at
  1280×800, 1280×420 and 390×844, and in the New task popup at 1280×420, where it started out of
  view. Typing into a focused field that had been scrolled away brought it back, on the task page
  at 1280×420, 390×844 and 390×500 and in the popup at 1280×420 and 390×500. The matches showed
  every time. (A click brought it into view too, but Playwright's click scrolls first, so that
  proves nothing.) So the picker needs no scroll of its own on input.
- **A focus target created in the same update.** Wt writes a widget's script with the widget's own
  update and not in tree order, so the dialog's "focus the card" could run before the redrawn card
  existed (focus ended on `<body>`). `focusById` retries once on a `setTimeout(0)`; a target that
  appears later than that is not found.
- **The quick look makes no history entry, on purpose.** Back leaves the board rather than closing
  the popup, and a reload shows the board without it. The partner decided the address stays on the
  board like every other popup on the site, with the popup's "Open full page" link as the way to
  share a task. The same holds for a quick look's own links: they open in a new tab
  (attachment downloads excepted, which download without navigating), never in place.

## The timeline

Spec `docs/superpowers/specs/2026-11-29-timeline-design.md`.

- **A type's outline is unmeasured.** A bar is a tint of the type's color outlined in it, and an
  admin types that color freely, so the outline against the surface cannot be held to a contrast
  pair at build time (`is_valid_type_color` only guards the syntax). It is the same accepted limit
  as the board card's type border. Nothing is written on the bar for that reason: the type is the
  section's heading text, and the bar's dates are in visually hidden words.
- **The explicit roles are why the narrow layout keeps table semantics.** Below 48rem the rows are
  restyled to grids, which changes `display` and, in some browsers, drops the implicit table roles.
  Every element carries its role by hand (`timeline_view.cpp`); a new element in the table needs its
  role too. It is one real `<table>` rather than a second phone list on purpose.
- **`/tasks/timeline/person/<id>` is the 404 for any id that does not hold `use_task_board`** (never
  existed, removed, a parent), not an empty timeline, so the path cannot be walked through ids to read
  names the select withholds. `/person/<own id>` is not redirected to `/mine`.

## Changing a password, and signing out elsewhere

Spec `docs/superpowers/specs/2026-11-28-change-password-design.md`.

- **"Everywhere else" is per browser, through the browser id cookie** (the design's addendum, "one
  sign-in per browser"). Every form sign-in on `/members` mints a new `session_token_record`, and the
  session cookie holds only the newest, so after a claim or a reset (which sends every open tab to
  `/members`) a browser whose tabs each signed in again holds one row per tab. Each row carries
  `browser_id`, the browser's own random id (`auth_session_token.browser_id`): an HttpOnly, SameSite=Lax, 400-day cookie, `__Host-northtown_browser` over HTTPS (Secure, path
  `/`, no Domain, so neither a plain-HTTP response nor a sibling subdomain can plant one) and
  `northtown_browser` over plain HTTP, set in the first response of any Wt session whose request
  carries none or a malformed one, signed in or not (`auth::browser_id_for`). **The cookie is
  authoritative**: a Wt session's id is the one its initial request carried, or the one it minted,
  and a restored token never replaces it with its row's. A password change keeps this tab's row and
  every row of the account with this session's id, so the other tabs stay signed in and a reload of
  any of them (the cookie naming whichever tab signed in last) stays signed in. A second browser on
  the same laptop, or a private window, has another id and is always signed out by a change. Nothing
  lists sessions or devices.
- **The browser id signs nobody in, but a copy of it lets a sign-in survive a password change.** A
  change keeps every row carrying the changing browser's id. Someone who copied that id (DevTools on
  a shared lab machine shows HttpOnly cookies, and it lives 400 days) and who has the account's
  password can sign in with a cookie carrying it, and that sign-in survives a password change made
  from this browser, until this browser's next Sign out, which ends every row of the id and mints a
  new one (`northtown_app::forget_session`). A stolen session token alone does not carry the id: a
  restore keeps the restoring browser's own. **A reset, or a new claim link, ends every sign-in of
  the account whatever its id, and is the remedy for a suspected compromise**; a password change is
  not.
- **Sessions with an id the browser no longer holds are not grouped.** A row with an empty id
  matches nothing (an empty id never matches another): a change keeps it only if it is this tab's,
  and a Sign out ends it only if it is this tab's. Each Wt session reads the cookie once, from its initial request, and keeps that
  id for its whole life. So tabs opened in the same moment by a browser that had no id yet (a
  restored window, say) each mint their own, the browser keeps whichever cookie came last, and those
  sessions go on recording their own ids on every sign-in; only a new Wt session (a page load) reads
  the kept one. The same holds after a Sign out: it mints a new id in the tab that signed out, while
  this browser's other open tabs still hold the old one, so a sign-in made in one of them before its
  next page load is recorded under the old id and is not grouped with the browser's later ones.
  Documented, not fixed.
- **This browser's session cookie survives a change.** Rotating it would sign out this browser's
  sibling tabs, which hold the old raw token and cannot read a new HttpOnly cookie. So someone
  holding a copy of this browser's session cookie is indistinguishable from a sibling tab and
  survives a change. They do not survive a claim or a reset, which end every sign-in.
- **An idle tab learns at its next tick, or its next click.** There is no server push, but every
  signed-in tab with scripts ticks while it is visible (every 5 seconds on the task board and the
  account list, every minute elsewhere: "Dynamic updates" below), and a tick re-checks the sign-in as a
  press does. So a visible tab signed out elsewhere moves to `/members` with the notice within a minute
  (5 seconds on those two screens) without anyone touching it; a hidden tab, or one without scripts,
  keeps showing its page until a press (a navigation, a task save, an admin save, opening the bell,
  Sign out) re-checks. After signing in again it returns to the page it was on, but only for the same
  account. Presses that merely reveal what the page already holds are not re-checked.
- **A stale tab never removes the cookie.** A tab whose token was deleted does not clear the
  cookie, because a newer sign-in in the same browser may have replaced it. That includes its Sign
  out: the button re-checks first, and a sign-in already ended takes `end_sign_in`'s path (cookie
  kept, the notice shown) rather than the ordinary Sign out.
- **Signing out in one tab signs out this browser, whatever account its tabs hold.** Sign out
  (`user_db::end_browser_sign_in`) deletes this tab's row and every row carrying this browser's id,
  of any account, removes the session cookie and sets a new browser id, so every other tab of the
  browser finds out at its next press (before, it kept working until its own session ended).
  Another browser's sign-ins, as the same member or not, are untouched. Only the explicit Sign out does this (the members area's
  button, and a claim link redeemed in a tab signed in as someone else), and only for a session
  that is signed in; a tab whose account was deleted, and a stale tab, delete only their own row and
  keep the id (`northtown_app::forget_session`'s `ending`).
- **Nothing after a "signed out" re-check may touch the app or another widget.** The sign-out is
  not deferred: Wt renders inside `WApplication::notify`, so `northtown_app::end_sign_in` navigates
  at once (`navigate_now`: `setInternalPath(path, false)` and emitting the change, so a no-JS post
  gets a 302). The screen that called it is *retired* (moved to `m_retired`, cleared at the start
  of the next event by the `notify` override), not destroyed, and the member area is retired the
  same way. A handler that re-checks (`admin::refresh_actor`, `ui::actor_check`) must return at
  once on "signed out": writes to its own widgets are absorbed because the screen still exists, but
  `setTitle`, an app-level `doJavaScript`, `ui::focus_in_place` or `setInternalPath` after it would
  still reach the response.
- **Error states of the no-JS change page are not axe-scanned.** Every no-JavaScript page after
  the first carries Wt's `<meta http-equiv="refresh" content="200">`, which axe flags as critical
  and which can reload a page that holds typed text. This predates the work and affects every
  no-JS page; the popup and the page's first render are scanned in both palettes.
- **`attendance::try_attendance_path`'s redirect leaves a no-JS address bar on the old path.** It
  is the flaw `navigate_now` fixes for sign-out (the response is the new page under the old URL);
  the attendance redirect has not been moved to it.
- **The notice mail carries no link, on purpose** (an anti-phishing rule: a "password changed"
  mail must not offer a sign-in link). It names "Forgot your password?" on the team website's
  sign-in page. With `NORTHTOWN_TIMEZONE` unset it gives the time in UTC.

**`has_usable_credential()` is the single "can this person sign in?" question.** It once had no
callers: `authenticate()`,
`pay_authentication_cost()` and `entry_from_id_locked()` each tested `password_hash.empty()`
directly, so a second sign-in method would have needed four edits, not one, and the admin
list's "claim link not yet used" marker would have shown a Google-only account (say) as
unclaimed. All three now route through `has_usable_credential_locked()`. `pay_authentication_cost`
had to be routed too, not merely `authenticate`: it exists to cost what `authenticate` costs,
so leaving it asking the question with a free field test while `authenticate` asked it with a
lookup would have reopened the timing gap it was written to close. The only remaining direct
uses of `password_hash` in `user_db.cpp` are the two writes (`create_user`, `redeem_claim`),
the value handed to bcrypt's `verify()`, and the one term inside
`has_usable_credential_locked()` itself — which is the term a second method extends.

**Who acts in `user_db` is an `auth::actor`, never a bare id.** `actor::system()` (only
`--create-admin` and the self-service reset) passes every authority check; `actor::user(id)` is
checked against that account's row at call time, and an id that is not positive is refused like a
stranger. It replaced `long long actor_id`, where 0 meant the system: a signed-out session's
`user_id` is also 0, so a handler that forgot to check the sign-in would have acted with full
authority. Stored `auth_event` rows still record 0 for the system.

### Re-issuing a claim link

Spec `docs/superpowers/specs/2026-11-28-claim-link-confirm-design.md`.

- **Nobody mints a claim link for their own account.** Manage offers none on the viewer's own row
  ("To change your own password, use My account."), and `user_db::mint_claim_token` refuses it with
  `admin_error::self_claim`, so a forged post cannot either. Actor `0`, the self-service reset, is
  exempt: it mints for the very account that asked. The consequence is that **a coach or admin who
  suspects their own account is compromised cannot end every sign-in alone**, because a password
  change keeps this browser's id (above): they use "Forgot your password?" if their address is
  verified, or ask another coach or admin for a claim link.
- **An account already set up asks first** (`has_usable_credential`): "New claim link…" swaps the
  Manage popup's body for a confirmation naming the account and what the link can do, or is the
  page `/admin/accounts/<id>/claim-link` without JavaScript (the page link is used in page mode with
  JavaScript too, as Delete's is). "Make a new link" is secondary, not destructive: nothing is
  deleted, and the account's password keeps working until the link is redeemed. An account not yet
  set up mints at its button's press. Its confirmation page (a stale address, or one typed) shows
  Manage's sections instead and mints nothing, because opening that page is a page load: a reload or
  a restored tab that minted would replace the link just handed out. The check runs again at every
  press, so a Manage left open on a new account while its holder claims it asks before the next
  link rather than minting it (`mint_link` goes through `show_claim_confirm`). The other direction
  is not asked twice: an account confirmed for and then found unclaimed at "Make a new link" just
  mints, an ordinary re-issue replacing the link the first one made.

## Notifications, one at a time

Spec `docs/superpowers/specs/2026-11-29-notifications-design.md`. It replaced the per-task read
watermark; the three notes it closed are under [Notifications](#notifications) above.

- **A notification is a stored row, one per recipient** (`task_notification`): who it is for, the
  task, who did it, what kind, the `task_event` or `task_comment` it came from, when, and when it
  was read (unset while unread). The rows are written inside the transaction of the activity they
  describe, to the task's watchers as they stand then (minus the actor), plus anyone assigned or
  removed by that save, who get `assigned` / `unassigned` instead of `edited` whether or not they
  watch. Each is read or unread on its own: a row's "Mark read" / "Mark unread" changes only it,
  "Mark all as read" every unread one, and viewing the task (its page, the board's quick look, the
  page without JavaScript) reads every row of the viewer's on it, a row marked unread by hand
  included. The bell, its preview, the list and the digest are all built from the one `where`
  clause in `task_db_collab.cpp`.
- **Read rows are kept forever.** There is no pruning, retention job or per-person cap, by the
  design's non-goals; "Show read notifications" (per member, off by default) shows them, fifty to a
  page, then "Show older notifications" (appended in place, or `/notifications/before/<id>`
  without JavaScript). The table grows by one row per watcher per event. Account deletion removes
  the departed member's own rows, with their watches and board preferences (so no later event
  writes a row for them); the rows they caused stay, naming "a removed member".
- **Unwatching stops new rows and leaves the delivered ones** (the partner's decision): what was
  already delivered still needs dealing with.
- **A GET of a task page marks the viewer's rows read.** So does a quick look. A link-preview or
  prefetch fetch of a task URL made under the member's session (a chat client unfurling a pasted
  link in their browser, a prefetching extension) would read that task's rows without the member
  having seen it.
## Note for the `altinf` project

`altinf/wt_config.template.xml` contains:

```xml
<trusted-proxy-networks>172.16.0.0/12</trusted-proxy-networks>
```

**That element does not exist in Wt 4.13.1, and still does not in 4.15.0.** Verified against the vendored source of both:
`Configuration.C` looks for `<trusted-proxy-config>` containing a `<trusted-proxies>` list of
`<proxy>` entries, and silently ignores unrecognised siblings — no warning, no log line.

The consequence is that `isTrustedProxy()` is always false, so
`WebRequest::clientAddress()` never consults `X-Forwarded-For` and returns the TCP peer for
every request. Behind a reverse proxy that is the proxy's own address, for everyone.

This project inherited the line by copying it, and it mattered here because the contact form's
per-IP rate limiter saw one address for the entire internet. Whatever altinf uses client
addresses for is presumably affected the same way. The corrected form is in this repo's
`wt_config.template.xml`, and it is worth confirming it takes effect: with a deliberately
invalid `<proxy>` value Wt now refuses to start, which the old element never did.

**This now matters beyond client-IP rate limiting, too.** Sub-project 2's session cookie sets
`Secure` from `WEnvironment::urlScheme() == "https"` (`northtown_app.cpp`), which depends on
this same `<trusted-proxy-config>` recognising the proxy — deliberately a parameter rather than
a hardcoded `true`, unlike altinf. If this config ever regresses to the broken
`<trusted-proxy-networks>` form again, `urlScheme()` silently returns `http` behind an
HTTPS-terminating proxy and the session cookie loses `Secure` on every sign-in — no warning, no
failed request, just a weaker cookie. The same "refuses to start on a bad `<proxy>` value" check
above is what would catch it.

---

## The live region and the error summary used to speak at once — FIXED

`add_live_region` (`src/widgets/form_field.cpp`) never hides its element: it is a
permanently-visible `.form-success` with `role="status"`. Twelve screens carried
byte-identical `report()` and `announce()` methods over their own `m_summary`/`m_live` pair,
and `announce()` hid the summary on all twelve — but only ONE of them,
`admin/attachment_review.cpp`, cleared the live region in `report()`. Its comment explains
exactly why, and the other eleven did not do it.

So on eleven screens, any `announce()` followed by a `report()` left both on screen. It was
reproducible on `/admin/media`: upload an image (announces "Uploaded the image for …"), then
fail any save. The pair reads as though the action both worked and did not.

Nothing caught it. The unit suite exercised each message in isolation and the axe sweeps
found no violation, because two visible messages is not an accessibility failure — it is a
truthfulness failure. Closed by `src/widgets/status_region.hpp`, which owns both elements and
makes the two mutually exclusive, so a screen cannot hold the pair without the rule. The
regression test is "a failure clears the confirmation from the press before it" in
`tests/test_media_editor.cpp`, verified by mutation: removing the clearing line fails it.

**What this says about the class of bug.** The defect was not in the eleven copies; it was in
there being twelve copies of a two-line method. The correct twelfth existed for months, with
a comment explaining the rule, and none of the other eleven learned from it. That is the
argument for the shared headers CLAUDE.md now lists: a rule with several implementations is a
rule that is already drifting, whether or not anyone has noticed yet.

---

## The tasks settings change log had no `<caption>` — FIXED

`admin::add_table` has always required a caption, and its comment says why: a table without
one is announced only as "table with five columns". `tasks/settings_view.cpp` could not reach
that helper — it was in the `admin` namespace — so it built its change-log table by hand, and
shipped without a caption.

The axe sweeps did not catch this, and would not: a missing `<caption>` is a WCAG technique
failure rather than a violation any default axe rule reports. What caught it was moving the
helper out of `admin` into `src/widgets/ui_text.hpp` and finding the one table that had not
been going through it.

**The helper takes the caption as a required parameter**, which is what makes building one of
these tables without answering the question impossible rather than merely discouraged.

---

## A sort on `/attendance/` jumped to the top when the page was reached by a link — FIXED

Reached by the member area's Attendance link (or any link at the top of the page), a sort header
press moved the page to the top and back. The sort rebuilds the header, removing the focused
anchor; **Wt.js then focuses the last element in its own focus history still on the page**
(`focusFallbackElement`, on a timeout), which was the link pressed to get there, and the
server's `setFocus` on the new header only arrived after that and scrolled back. A page reached
by a load has nothing else in that history, and a tab round trip put the tab (beside the table)
there, which is why both hid it. `ui::focus_in_place` (`src/widgets/focus.hpp`) focuses the
rebuilt control inside the update itself, so the removed one is no longer Wt's last focus when
its observer looks. **Refocus a rebuilt control through it, never `setFocus`.**

Tests that measure a jump read the position on `scroll` events alone missed this: a jump put back
within a frame fires one. `e2e/scroll-watch.ts` also samples after every `focus()` call and every
frame, and a document load reads as `Infinity`.

---

## A Strip gallery's first frame

With scripts, a Strip gallery is drawn centred from its first frame (the server's `data-strip` on its track,
keyed under `html[data-scripted]`), so `gallery_strip.js`'s first run moves nothing. Two cases still move once
the script has measured: a Strip whose photos all fit (it starts centred, then goes plain when the script sets
`data-fits`), and an Automatic gallery that is a strip at this width (more than 6 photos wide, more than 3 on a
phone), which the server cannot know, so it is centred only once the script runs. A strip's ends are its first
and last photo's snap positions, never the scroll's end alone, because Chromium leaves the track's end padding
out of the scrollable area and other engines may not.

## The album editor and the media library

Spec `2026-12-11-media-library-album-editor-design.md`. A gallery is edited where it is shown (the
page editor's gallery section, a robot's gallery), and `/admin/media` is a library that edits files,
not words.

- **A real phone's long press on an album photo is a hand check before release**, as the task
  board's is (Board drag and drop, below): `album-drag.spec.ts` runs in Chromium and, as
  `webkit-iphone`, in WebKit with the same synthesised `finger`, which reaches `drag_gesture.js`'s
  touch logic (shared with the people cards and the page sections) but not iOS's own gestures. On a real iPhone and an Android phone: a 450 ms hold on a
  tile lifts it with no text selection or callout, the orange bar shows where it lands, a quick
  swipe still scrolls the page, and a tap still opens the photo's popup.
- **An urgent fix to an album photo's words waits for Publish.** The old `/admin/media` rows wrote a
  photo's caption, alt text and order to the live site at once; now they are draft edits like every
  other, so alt text that names a student is taken down by changing it in the album editor and
  publishing the page (or robot), which publishes the rest of that draft too. Deleting the image from
  the library is the immediate takedown, and takes every album entry with it.
- **A page and a robot naming the same album are separate drafts.** Each holds the album's whole
  intended state and the live album it began from (`admin::album_state`'s `base`); Publish merges
  (`merge_album_state`): a photo deleted meanwhile is left out, one added elsewhere since is appended,
  and one removed elsewhere stays removed unless this draft changed its caption or words. The second
  publish therefore keeps the first's additions, but its order wins for the photos both hold.
- **An old-form draft is converted at every read until it is stored again.** A draft or working copy
  saved before this change holds a list of album changes (a JSON array); it is read by applying those
  changes to the live album as it is at that read, its `album:<name>` placements folded in, so what it
  shows follows the live album until the next store writes the whole state (`{"albums": …}`). Nothing
  migrates it in place. `admin.spec.ts`'s "a draft in the old form" plants one and publishes it.
- **An album nobody shows has no editor.** Its photos are in the library ("Album <name> (not on any
  page)"), and deleting one there removes its entry, but its words cannot be changed until a gallery
  section shows the album.
- **The library's "date added" is the image file's modification time** under `media/img/`: no manifest
  field records it. A Replace file, or a restore that copies files back without their times, moves
  an image to the top of "Newest first".

## Board drag and drop

**No test runs iOS, so a real phone's long press is checked by hand before release.**
`board-drag.spec.ts` runs twice. In Chromium (`main`) it emulates touch through DevTools
`Input.dispatchTouchEvent`, which goes through the browser's own gesture handling and so exercises
`board_drag.js`'s non-passive `touchmove`. In WebKit, Safari's engine (the `webkit-iphone`
project, this spec only), there is no such protocol, Playwright's touchscreen only taps and WebKit
refuses `new Touch(...)`, so the spec's `finger` builds the touch events in the page: that checks
the script's touch logic and WebKit's CSS, pointer events and layout, but not native scrolling or
iOS's gesture recognisers, and the quick-swipe test is skipped there. Two WebKit-only details: a
snap-packaged VS Code's terminal sets `GIO_MODULE_DIR` and other GTK paths that make WebKit's
network process load the snap's `libpthread` and fail every page load ("WebKit encountered an
internal error"), so the project launches WebKit without them (`webkitEnv` in
`playwright.config.ts`); and WebKit reports the request Wt still has in flight at a navigation as a
page error ("XMLHttpRequest cannot load … due to access control checks"), which the spec's
page-error test ignores on WebKit. The project needs `npx playwright install webkit` and its system
libraries (`sudo npx playwright install-deps webkit`). On a real iPhone (Safari) and an Android phone
(Chrome), before each release: a 450 ms hold on a card lifts it with no text selection and no
callout (`-webkit-touch-callout`), the page does not scroll while it is held, the drop bar's
entries and "Drop here to cancel" work, a quick swipe still scrolls, and a title tap still opens the
quick look.

- **A drop-target column keeps its surface fill.** The design mockup tinted it pale; that could not
  hold 3:1 against the outline, so the column keeps its fill and gets a dashed link-surface outline
  and a "Drop in <label>" zone drawn in CSS.
- **A touch drag ends on `touchcancel` and ignores `pointercancel`** (the browser sends
  `pointercancel` when it takes a touch for scrolling, which would end a lifted card), a deliberate
  deviation from the spec's list of ending events.
- **A pen drags a card only when it hovers first.** `touch-action` covers pens as well as fingers
  and is settled before the press, so a pen press on a card started a pan and cancelled the drag.
  While a pen hovers, `board_drag.js` marks `html.board-pen-near` and the cards take
  `touch-action: none`; any other pointer takes the mark away. A pen that reports no hover (some
  do not) still pans, and is a hand check before release like the phone's long press. Playwright
  cannot drive a real pen; `board-drag.spec.ts` checks the mark and the CSS with a synthetic event.
- **Moving a card no longer bumps the versions of the other tasks in its destination column.**
  `task_db::renumber_column_locked` used to write each through `modify()`, so anyone with one of
  them open had their next save, archive or move refused as "someone else changed it" because
  a teammate dropped an unrelated card in. Only the moved task's version advances now.
- **Without JavaScript or without `move_cards` there is no drag.** Without JavaScript the script
  never runs (a coach's board still carries `data-drag="on"`, which nothing reads); without
  `move_cards` the board root carries `data-drag="off"`. Either way the move menu (or the "Move…"
  link) and the Status select are the whole interaction.
- **A hold let go where it lifted is put down, never dropped.** On a phone the drop bar appears
  under a finger held low on the screen; nothing counts as a target until the pointer has moved
  more than 8 px (`TOUCH_SLOP`) from where the card lifted, so releasing without moving cancels.
- **Every drop, moved or refused, ends with `ui::focus_in_place`** (the card's "⋯", or the New task
  button / live region when the card is gone or hidden). A refusal's rebuild removes the title the
  press focused, and the script's blur does not stop Wt.js's focus fallback (Wt.js keeps its last
  focus across a blur), which would otherwise focus a tab or chip at the top and jump the page.
- **A new lift stops the last drop's outcome watch and removes its strip**, and the strip is
  `pointer-events: none`: a strip drawn over a later lift's bar turned that bar's drops into
  cancels.

## Drafts and the photo tray (sub-project 14 Part A)

The spec is `docs/superpowers/specs/2026-12-01-content-drafts-design.md`; CLAUDE.md has the shape.
What follows is what the gates do not show.

### The history guard handles one step back

`resources/js/form_dirty.js` pushes a copy of the editor's history entry while the form is dirty,
so the first Back lands on the page's own entry, which Wt cannot tell from staying put, and asks
"Discard what you've entered?" before anything moves. It is built for exactly that press. Since the
working copy (spec `2026-12-08-working-copy-design.md`) the four drafted editors have no guard entry:
their typing is stored as it goes, and Back sends anything waiting and asks nothing. The guard is the
other editors' (the task page, People, Media rows, Board settings, My account and the rest), and
`tasks.spec.ts` drives its Back question on the task page.

- **Forward, or a jump of several entries** (the Back button's long-press menu), is answered as one
  Back. Declined, the guard is pushed again on top of whichever entry the browser moved to, so the
  address bar can name that entry while the editor is still on screen; accepted, the script goes
  one entry back from there rather than to the entry chosen. Nothing typed is lost without the
  question being asked; the address and the destination can be off by the jump.
- **The question is the site's popup, not the browser's** (`#leave-dialog`, built by `site_shell`),
  so unlike `window.confirm` it does not stop the browser while it is open. A second Back pressed
  while it is showing moves the history again and is not answered (the popup still asks about the
  first); Keep editing then pushes the guard on the entry the browser is now at, with the same
  address-bar mismatch as a jump. A Back pressed while it asks about a **link** is not answered
  either (the question stays the link's), but its guard is pushed again at once, so after Keep
  editing the next Back still asks. Its close event is dispatched some time after the close and can
  arrive after the next question has opened, so `form_dirty.js` reads a close that finds the popup
  open as an earlier one's.
- **The guard stays after a save.** Typing pushes it, and saving cleans the form without taking
  it out of the history, so the next Back after a save (or after typing and then undoing it) lands on
  the page's own entry and seems to do nothing: the person presses Back twice.
- A tab press inside the admin (`ui::in_session`) and every other same-tab link ask through the
  capture-phase click listener, which holds the click and, on Discard, clicks the link again and lets
  that click through; closing the tab, typing an address or a plain form post get the
  browser's own "Leave page?" prompt (`beforeunload`), whose wording we cannot set.

### Publishing is not one transaction

The image list is a file and content is in SQLite, so a publish is three steps (media, content,
albums) with an undo for the first, not one transaction. A failure inside a step is undone as the
spec says (tested in `test_draft_publish`); a crash of the process between steps is not. After the
media step, the draft's tray photos are already in the image list with no live content naming them
yet (Unused counts a key a draft uses as used, so they do not show there while the draft is kept),
and a Publish pressed again finds those keys listed and does not list them twice. After the
content step, the page is live and the draft still holds its album changes, which "Publish draft…"
applies. Each media step leaves a valid manifest, as every `media_store` write does. After a crash
mid-publish, look at the Photos tab and the Unlisted list for a photo left in both places.

**A content write that fails still leaves its History entry.** History is recorded before the
content is written, as a revert does, so that a publish History could not record never happens. If
the content write then fails, the entry stays: its snapshot is the live state, which is still the
live state, so reverting to it changes nothing. History can therefore show "Published …" for a
publish that the editor reported as failed.

### Confirmations without JavaScript are an inline box

The spec says Publish, Unpublish, Discard draft and Delete page "are pages" without JavaScript.
They are an inline box at the top of the form (`#editor-confirm`), as the Photos tab's and
`/admin/media/tasks`' confirmations are, so there are no `/admin/pages/<slug>/publish`,
`/unpublish` or `/delete` routes and nothing to add to `claimed_prefixes`. The box carries the same
content as the popup, the NEEDS-INPUT list and the new photos included.

### A tray SVG has no size

`photo_tray.width` and `height` are 0 × 0 for an SVG: the upload reads no pixel size from one, and a
publish lists it with that size. `make_asset_image` already treats 0 × 0 as "unknown" and sets no
`width` or `height`; anything else that reads the size must do the same, not draw an empty image.

### What a drafter's picker shows is narrower than the spec's

The spec says a drafter sees listed images that published content shows "plus the tray and images
other drafts place". **The last part is not built.** A listed image that only an unpublished draft
uses would, under that rule, show a coach's staff photo and its alt text to every drafter the moment
a coach placed it in a draft, which is the anti-goal the rule exists for. So `drafter_visible_keys`
is what published content shows plus the tray (tray placements included). The cost: a drafter
cannot reuse a listed image that only another unpublished draft uses until that draft is published.
A drafter's preview draws any other key as "An image a coach set here." with no picture and no alt
text (`withholding_images`), so a drafter does not see the whole page exactly as a visitor will
where a coach set a staff photo.

### Grants and links

The grants are given in `/admin/accounts`' Manage popup and to a student, mentor or parent (uploading) and only to a student or mentor (drafting: a parent's drafting grant is refused, and the auth domain's version 2 migration turned any parent's into upload-only);
a role change to coach or admin clears them (those roles hold everything already), and a stored grant
on any other role reads false. An uploader's `/admin` goes to `/admin/photos`, and My account's
"Site admin" link and the member area's "Admin" link are shown to anyone `/admin` opens for, so
neither leads a drafter or an uploader to a 404.

### The release gates for drafts

`e2e/specs/drafts-visitor.spec.ts` drafts a live page of its own (not FRC, which `page-drafts.spec.ts`
drafts in another worker: a page has one shared draft) and a page that is not on the site, and
checks a visitor sees none of it until a coach publishes, then all of it; and that a drafter gets the
ordinary 404 on every coach-only admin route and on `/unlisted/` outside the tray. **It cannot prove
the negative in general**: it checks the places the spec names (the page, its gallery, the nav,
`/unlisted/tray/` and the future `/asset/img/` address). A new public renderer that reads drafts
would pass it unless it also showed up there; the rule is in CLAUDE.md ("a renderer never reads
`media_db` directly", and public queries read only live tables). Each account in that spec signs
in once and the tests reuse its saved sign-in, because a username may sign in only ten times an hour
and a full run would otherwise hit it.

## Draft changes and review

- **A stored submission is a record, not a use of an image.** `keys_in_use` and `image_keys_of` read only
  drafts and working copies, so a key only a submission names can be deleted from Media or the tray, and
  its old changes view then shows that card without a picture. A takedown (`strip_key_from_drafts`) does
  strip the key from every submission's both sides, because a record may still name a student's photo.
  Deleting an item deletes its submissions; discarding a draft keeps them.
- **Every coach on the board watches every review task** and gets `review_submitted`. A test that expects a
  coach's or admin's bell to be empty must tolerate "Review: " notifications, as `tasks.spec.ts`'s
  `expectNoUnreadButReviews` does, because another spec may submit at any moment.
- **Album card ids are an unsalted hash of the photo's key and which occurrence of it** (`album_photo_id`).
  A drafter who guesses an exact key can confirm it from the ids; the keys themselves are never sent for a
  key they may not see.
- **A quoted "@" in a review comment mentions nobody**: the quote gets a U+2060 word joiner after the "@", so
  copying the text back looks the same but names no one.
- **After posting a comment from the comment page without JavaScript, the address change is not verified**
  by a test; the post itself is.
- **A publish racing a Send back or Submit archives the review as "Draft discarded"**: after writing the
  task, `close_if_draft_gone` cannot tell a publish from a discard once the draft is gone.
- **An old comment's "See this change" link for a page uses the page's slug at the time it was written.** After
  the slug changes, the submission's view still opens at the old address: a slug no page has now is looked up
  among the page submissions of that number, by the slug each was submitted under or compared with
  (`page_by_former_slug`). If another page has taken the old slug since, the address is that page's, and the
  link shows its submission of that number, or the 404.
- **The changes view works out which unchanged sections to fold itself**, apart from `compare`'s result; the
  two agree on the cases tested, and a change to one should check the other.
- **After the auth v2 migration a parent's working copies are orphaned.** The migration takes drafting from
  every parent (recording `content_drafter_revoked`, and `photo_uploader_granted` where uploading was not
  held, by the system) and touches no draft or copy, so a copy a parent held stays: private, and no longer
  openable by them, since the editors are a drafter's. It is still a use of its images, so the Photos tab
  and the image list refuse to delete those photos ("Someone's unsaved changes use it…"). Nothing lets a
  coach see or discard another person's copy: it goes only when the item is deleted (every copy of it),
  when the parent's account is deleted, or, for one photo, by a person-photo takedown, which strips that
  key from every copy. A draft a parent submitted is not sent back to them (Send back… is not offered,
  and a forged press says "The person who submitted this draft can no longer draft."); a coach publishes
  or discards it.

## Drafts for robots, sponsors and events (sub-project 14 Part B)

The spec is `docs/superpowers/specs/2026-12-02-content-drafts-part-b-design.md` over the Part A design;
CLAUDE.md has the shape. What a coach or a drafter will meet that the gates do not show:

- **A new robot, sponsor or event has no draft until its first Submit for review.** "New robot" makes a
  Not-on-site row (the list's "On the site" column says "Not on site"), and a draft of an empty item would add nothing,
  so until someone submits it is not in "Drafts waiting for review". Drafters may create them too; a
  drafter's "Untitled robot" that nobody ever saves is a Not-on-site row only a coach can delete, and
  a create records nothing in History.
- **Without JavaScript, "New robot" (sponsor, event) and Delete leave the address unchanged.** The
  editor, or after a delete the list, is drawn in the post's own answer, so the address bar still
  names the form the post came from. With JavaScript the address follows.
- **A sponsor's website is accepted unchanged from live even when it is not a URL.** A seeded
  `NEEDS-INPUT` website would otherwise block every other edit to that sponsor; the public page drops a
  NEEDS-INPUT url anyway. The cost: a bad live website stays until someone types a real one, which is
  then checked.
- **A preview shows more than the item.** A sponsor's preview is the whole sponsors section (every
  tier) and an event's the whole schedule, with the draft drawn in place, for context. A preview keeps
  the "Our robots" link to a Not-on-site robot (a visitor's page drops that line).
- **A robot's gallery follows its slug.** The draft's album changes name the draft's slug; a publish
  that changes the slug moves the live album first (`move_robot_album`) and then applies the changes.
  If the move fails, the content is live, the message says so, and the album changes are applied under
  the new slug, so the old album's photos need moving by hand on `/admin/media`.
- **A publish writes its places' words after the content, in one image-list save.** A new section's
  place is keyed by the id the content write gave it, so the words cannot go first. If that save fails,
  the content and its History entry stay, the places it would have described are drawn as nothing,
  and the draft is rewritten to hold its placements (named by the live ids) and any album changes,
  so Publish again writes them; the message says so (`places_failed`).
- **A drafter is not asked to describe an image they may not see.** A section or item keeping an image
  a coach put there, outside `drafter_visible_keys`, is not asked for a description at Submit (its
  fields are not shown to the drafter); Publish asks whoever publishes, and refuses until it is
  described.
- **Unpublish… submits the working copy first**, as Publish… does, for a page, robot, sponsor or
  event alike: the Unpublish raises the item's revision, which would leave the copy stale. A copy
  Submit would refuse (an empty name, a slug in use, an image key a drafter may not use) stops the
  Unpublish with "Nothing was unpublished: …", so a coach taking something down in a hurry with a
  half-typed form fixes or clears the field, or discards their changes, first. An album add or remove
  is a store like any other and is not refused for the rest of the typing.
- **A Not-on-site robot, sponsor or event is not on its public page even for an administrator.** A
  page not on the site still renders for an administrator at its own address; a robot's
  `/robots/<slug>` is the ordinary 404 for everyone, and a sponsor or event is simply absent from its
  section. The preview is `/admin/<robots|sponsors|events>/<id>/preview`, which says above it whether
  what it shows is on the site.
- **A robot's slug change drops its "Our robots" line until the link is changed.** A link list's line
  naming `/robots/<old slug>` names no robot once the slug changes, so a visitor's page leaves it out;
  the Publish confirmation lists the live pages that link the old address. Only a site-relative link
  (`/robots/…`, the form the list is written in) is checked: an absolute link to this site's own host
  (`https://northtownrobotics.com/robots/…`) is neither filtered for a Not-on-site robot nor listed.
- **A Publish is not one transaction**, exactly as for a page ("Publishing is not one transaction"
  above): the media step, History, content, the album move and the album step, with the media step
  undone on a failure before content.

## Previewing your changes

- **A working copy pins its tray photos until its owner ends it.** A working copy is private to its
  owner, so a photo it uses cannot be deleted from the Photos tab or the image list, and the refusal says
  only "Someone's unsaved changes use it; it can be removed once they save or discard them." (the Photos
  tab card: "Used in someone's unsaved changes to the robot Tim"). A coach cannot see or clear a
  student's copy; it ends when its owner submits, publishes or discards it, types it back to what is
  saved, or when the item or the account is deleted. A person-photo takedown is the exception: it strips
  the key from every copy. A key its owner may not see is kept in the copy but never counted as a use.
  Because the editors store as the person types, a copy exists as soon as something is changed, not
  only after a Preview: a student who opens an editor, picks a tray photo and walks away holds it.
- **The bar's Preview does not open in a new tab.** It stores the copy and navigates this tab to
  `/preview`, which shows this person's own working copy (else the draft, else the item as it stands);
  "Back to the editor" returns. The submitted draft has its own address, `/preview/draft` (the drafts
  list's Preview and the editor's banner), the 404 while there is no draft. A `/preview` link sent to
  someone else shows them their own view, never the sender's typing.
- **A key only someone's copy names is not on the Missing worklist.** Only the copy's owner can change
  it, and nobody else may see the copy, so a coach is not shown it; the owner's own preview draws
  nothing for it, and Submit for review refuses it for a drafter.
- **Copies left behind by a delete that failed part-way can pin a tray photo.** Deleting an item
  discards every copy of it after the item's row is gone; if that discard fails (logged as
  "draft_db: discarding a deleted item's unsaved copies failed"), the orphan copies name an item that no
  longer exists, nobody's editor can reach them, and a tray photo they place stays "in use" until
  someone deletes the rows by hand (`delete from unsaved_copy where entity_kind = ? and entity_id = ?`).
  An account deletion's purge does not leave orphans: it runs inside the removal's own transaction, so
  the account and its copies go together or not at all.
- **A page renamed to another slug in another tab** makes Preview from the stale tab land on the
  ordinary 404, because the path uses the slug the editor loaded.
- **A stale copy must be discarded before it can be submitted.** Each item has one revision, raised by
  every draft save or discard, publish, unpublish, History revert and re-point; a copy records the one it
  started from, and once the item has moved on Submit and Publish refuse it ("This <kind> changed since
  you started editing. Discard your changes to start again from the current version."). The copy is kept,
  so its owner can copy anything out first, but nothing merges it: they discard it and retype over what
  is saved now. A re-point's or publish's raise runs after its write commits, so if that raise fails
  (logged) a copy begun before it is not seen as stale until the item's next raise.
- **An event's Submit, Publish and Preview are refused while a picker does not read.** A copy holds the
  event as an entry, which cannot hold a mistyped date or time (a browser with no picker sends what was
  typed), so the copy keeps the field's text beside the entry (`draft_payload::raw_fields`) and puts it
  back on reopening, and each of those presses names the field. A field whose box is unticked is
  ignored, and is not checked.
- **Two tabs on one editor: the second to store stops.** A copy carries a version, and a tab whose
  store finds a newer one than it loaded stops storing and says "You're editing this in another tab or
  window. Reload this page to continue here." Its typing since its last store is on its own screen
  only, to be copied by hand; reloading shows the other tab's copy.
- **A failed store keeps the typing on the page only.** The bar says "Your last changes couldn't be
  saved. They're still on this page; we'll try again.", the next change or Try again stores again, and a
  link, a reload or closing the tab asks first ("Your last changes aren't saved yet. Leave anyway?" in
  `#leave-dialog` for a link; the browser's own question otherwise). Back sends what is waiting and does
  not ask, so a Back while the database refuses loses the last typing.
- **An event's optional parts hide through CSS `:has()`.** In a browser without `:has()` (before Firefox
  121) the boxes still clear their fields with JavaScript, but every field stays shown, as without
  JavaScript; an unticked box's field is ignored either way.
- **The no-JavaScript confirmation of Discard my changes is not axe-scanned**: the editor's in-page
  question (`#editor-confirm #discard-mine-confirm`) appears only after a press, and every no-JavaScript
  page after the first carries Wt's `<meta http-equiv="refresh" content="200">`, which axe flags as
  critical (the same reason the change-password page's no-JS error states are not scanned, above). Its
  markup is the frame's `#editor-confirm`, the same as every drafted editor's no-JS confirmation;
  `robot-drafts.spec.ts` presses it.
- **Without JavaScript nothing is stored as it is typed.** Every press in the form (Submit, Preview,
  Publish, Add section, an album change, Discard) stores the form first; typing left by following a link
  is lost, as it always was without scripts.

## Confirmations as popups

The spec is `docs/superpowers/specs/2026-12-03-confirmation-popups-design.md`; CLAUDE.md has the shape
(`ui::confirm_popup`, the nested close question, the value baseline, `#leave-dialog`). What follows is
what the gates do not show.

### Most in-place questions without JavaScript are not axe-scanned

Every confirmation has an in-place form for a browser without scripts (`ui::add_inline_confirmation`).
Three are scanned: People's in-row Delete, Media's image Delete… and the inbox's Delete permanently each
have an `a11y-states` entry reached with `javaScriptEnabled: false` and marked `posted: true`. They
appear only after a plain form post, and every no-JavaScript response after the first carries Wt's
`<meta http-equiv="refresh" content="200">` keep-alive, which axe flags as critical (the same reason as
the change-password states and the drafted editors' no-JS Discard my changes, above): for a `posted` state, and only for it, the
scan's script-free snapshot leaves out that one tag, exactly as Wt writes it (the scan fails if it is
not there), so the questions are scanned and the keep-alive stays a known issue rather than a passing
scan. The rest (the Photos tab, a comment's Delete, the attachments page's
Remove, My account's Remove my email, Terminals' Revoke) have no entry: their markup is the same
`add_inline_confirmation` with the same ids, which the three scanned and the popup states cover, and
each is pressed by a unit test and, for most, a `javaScriptEnabled: false` e2e test. (An album
photo's Remove asked in place, on its photo page, has its own `posted` state.) The pages of their own (`/admin/accounts/<id>/claim-link`,
`/delete`) are reached by a load, not a post, and are scanned.

### A change undone is no change, with two exceptions

- **A picked image stays a change when its key is typed back**: the picker's completion
  (`add_choose_image_button`'s `on_picked`) calls `mark_changed`, so Save stays enabled and leaving asks
  until a save or a discard. A mark, not the field's value, because a button activated with no touch
  the script sees (an assistive technology's bare click on an already focused button) gives the field
  no baseline, and a pick judged by value alone would then be clean and silently lost. It errs toward
  asking.
- **A field edited before any touch** (a browser's autofill) has no baseline and counts as changed until
  the next clean.

A key typed into an image key field (People's photo key, a page section's image key,
`placed_image_field`) is judged by its value like any other: its `changed()` calls `ui::recheck_dirty`,
not `mark_changed`, so a key typed, left and typed back is clean.

The value rule is one module, `resources/js/field_value.js`, for popups and editors alike, so a box
ticked in a popup is work there as it is in an editor's form (no popup draws a checkbox with JavaScript
today; `tasks.spec.ts` adds one to New task to prove it). **A focus the browser moves while `dialog.js`
opens or closes a popup is not a touch** (`ntrFieldValue.quietly`): closing a question puts focus back
on its opener at once, in the middle of the server's response, and after the task editor's Revert
that focus landed on Revert changes… before the put-back values did, so the typed values became the
baselines. A server-named focus (`return_focus_to`, `setFocus`) still is a touch; it is applied after
the response's values, by the `close` event or at the end of the update. The popup used to forget its
baselines a second time in a `setTimeout(0)` instead, which swallowed a key typed inside that tick.

### The leave popup

- **Discard on a link that Wt redrew while the question was open loads its address**: there is no click
  left to let through, so `location.assign(href)` follows it as a page load. A Wt internal-path link that
  would have moved the session in place starts a fresh page there instead; nothing typed is kept either
  way, which is what Discard asked for.
- The Back cases (a second Back while it is open, a Back during a link question) are under "The
  history guard handles one step back", above.

### The attachments page's quick look

It is the board's quick look (`where = "board"`), so a task archived since the page was drawn is
announced as "… is no longer on the board." on `/admin/media/tasks` too. An archived or removed task's
name is a plain page link there, not a quick look.

### Testing traps

- **A closed `confirm_popup` still has its (empty) `h2` in the page**: the `<dialog>` is never rebuilt,
  so its heading is in the markup while closed. Every close (the action, the safe button, Escape, Close,
  an outside click or a server `close()`) empties it and takes the question's content out
  (`retire_fill`), so no deleted name stays behind; a unit test that counts a screen's `<h2>`s still
  sees the empty one, and should scope the count outside the popup. Every `modal_dialog`'s nested close
  question adds an `h2` the same way.
- **`<dialog> .button-destructive` also finds the close question's Discard**, which is destructive.
  Select an action by its id.

## Display names and the task grant (group 4)

### Two names can still look alike

The name rules (`src/auth/display_name_rules.hpp`) tidy whitespace, fold ASCII case into the key, and
refuse `@`, control characters and every character their own table (`draws_nothing` in
`display_name_rules.cpp`) lists as drawing nothing: the invisible format characters (Cf) and the tag
characters, the variation selectors (an emoji's presentation selector included, so "Sam❤️" is refused while
"Sam❤" is not), the combining grapheme joiner, the Mongolian free variation selectors, the Khmer inherent
vowels, the Hangul fillers and the blank Braille pattern. So two names cannot differ only by one of those,
and no name is made of them alone. The table is ours and checked against Unicode by hand, not generated
from its database: a character that draws nothing and is missing from it, or one a future Unicode version
adds, would still pass, and how a character draws is finally up to the reader's font. They do not
normalize Unicode composition (NFC) and
know nothing of lookalike letters: a composed and a decomposed "Zoë", a Latin "a" and a Cyrillic "а",
or an "É" and an "é" (only ASCII letters are folded) are different keys. There is no ICU in this tree;
the spec accepts the gap. A Cf character outside the table (one that draws something, such as an
Arabic number sign) is allowed.

### A self-chosen name can take a superstring of someone's mentions

Mentions match the longest roster name at each `@` (`tasks/mentions.hpp`, rule 1), and names are now
chosen by their holders. So a member may name themselves "Sam's" and take ordinary prose such as "@Sam's
idea" from Sam, who would otherwise have been mentioned by "@Sam" followed by "'s". Accepted rather than
defended against: the comment's "Mentioned: …" line shows the author who was reached, so a wrong mention
is visible where it was written, and a coach can rename the account (Manage's Change…), which the Name
history then records.

### `--create-admin` uses the username as the display name

`--create-admin <username>` names the account after its username, through the same rules, so a
username longer than 40 characters, or one equal (case aside) to another account's display name, is
refused with the rule's sentence and no account is made. Choose another username.

### Without JavaScript, a rename in Manage leaves the address on `/name`

`/admin/accounts/<id>/name` saves in place and then shows Manage's sections, saying "Changed the display
name for '…' to …", but the address stays `/admin/accounts/<id>/name` (a redirect would lose the
sentence). A reload there shows the form again, holding the stored name; nothing is saved until Save is
pressed. With JavaScript the address follows to `/admin/accounts/<id>`.

### A history row made by the system says "by the site"

A name change recorded with the system as actor (actor id 0) reads "…, by the site, …" in Name history.
Nothing in the site renames anyone as the system today; the words exist so such a row never reads as a
removed member.

### A member who loses board access keeps the screen they had until they leave it

A member made a parent (or any role without `use_task_board`) in another tab keeps a live sign-in, so the
board, timeline or task page already on screen stays drawn, cards and comments included, until the next
navigation, which is the ordinary 404. Its writes are refused at the press: the board's create, move and
archive, the task page's saves, Status, blockers and archive (each re-derives `permissions_for`, whose
`view_board` is `use_task_board`), and the comment thread's post, edit, delete and attachment
(`comment_thread::may_use_board`, "You no longer have access to the task board, so …"). The one press
not refused is Watch, which writes only the account's own watch row. A holder of the task grant
whose grant alone is removed is refused at "+ New task" or "+ Add" and the board is redrawn without them.

## The Markdown toolbar and the per-field preview (group 5)

### Undo is the browser's, and only Chromium's is tested

A toolbar press puts its text in through `document.execCommand('insertText')`, which joins the browser's
own undo history, so Ctrl+Z takes it back; that is checked in Chromium only (`task-quick-look.spec.ts`,
`robot-drafts.spec.ts`, `page-drafts.spec.ts`). Firefox supports the command in a `<textarea>` since 89
and WebKit has long done so, but neither is driven by the suite: check one press and its undo by hand
before a release that touches `md_editor.js`. Where the command is missing or changes nothing,
`md_editor.js` falls back to `setRangeText` and an `input` event: the form still sees the change, but that
press cannot be undone with Ctrl+Z.

### Ctrl+K, Ctrl+B and Ctrl+I are taken only in the field

The shortcuts are the field's alone: with the focus anywhere else (the toolbar included) the browser keeps
its own (Ctrl+K is its search box in Firefox and Chrome). With the focus in a Markdown field it never
reaches the browser.

### The preview is a round trip

Preview asks the server for its rendering, so a slow connection shows the panel empty (the last rendering
hidden, `data-md-loading`) until the answer arrives; between a page's first, plain-HTML response and the
Ajax upgrade the tab shows the panel with nothing in it. Without JavaScript the Preview button posts the
whole page form, which, like every other no-JavaScript press, keeps what is typed in every field.

### The link popup checks the address for the person, not for the site

"Enter a web address (https://…), an email (mailto:…) or a page on this site (/…)." is a help, not a
guard: anyone can type `[x](javascript:…)` straight into the field. The guard is the renderer
(`content::markdown_to_html` without `CMARK_OPT_UNSAFE`, then Wt's XHTML filter), which drops such a link
on the public page and in the preview alike (`test_md_editor.cpp`, `test_markdown.cpp`).

## @mention suggestions (group 5)

### The comment box is not announced as a combobox

The suggestions follow the combobox pattern as far as a `<textarea>` may: `aria-autocomplete="list"`, and
`aria-controls` and `aria-activedescendant` naming the open list and its active option. It has no
`role="combobox"` and no `aria-expanded`: a `<textarea>` may carry no role (ARIA in HTML; axe's
`aria-allowed-role`), and `aria-expanded` is not allowed on a textbox (`aria-allowed-attr`), and the axe
gate runs every rule. A screen reader therefore hears the field as an ordinary multi-line text field;
what tells it the list opened is the polite `#mention-status` ("3 names to mention. Up and down to
choose, Enter to insert.") and the active option read through `aria-activedescendant`. Check with a real
screen reader before a release that touches `mention_suggest.js`, and the insertion's undo and the
list's place in WebKit and Firefox, which the suite does not drive. The count is set 150 ms after the list
changes, into a region put in place empty when the field took the focus, because a live region that
arrives holding its text is often not read; whether a given reader speaks the first count is still a hand
check.

### The list is a page-load roster

`data-mention-roster` is the board as it stood when the field was drawn. Someone given the board, or
renamed, since then is not listed (or listed under the old name) until the thread is drawn again; typing
their current name in full still mentions them, because `parse_mentions` reads the roster at the post.
Someone who lost the board since is still listed, and choosing them mentions nobody: the comment's
"Mentioned:" line is the tell, as it always was.

### A query is one word

The query is the word the `@` starts (to the next whitespace, less punctuation at its end), so typing "@Alex
S" closes the list: a space ends the word. Choose from the list for "@Alex", or run the words together
("@alexs" matches "Alex Smith" with its spaces taken out), or type a later word ("@Smi" finds "Alex Smith").

### What a choice replaces, and what it keeps

A choice replaces the `@` and the longest text after it that matches the start of the chosen name, or the
query when it found the name by a later word, and never more, so nothing typed is lost. The cost is a
leftover when the text is a different, longer word: "@Alex Smithers" chosen as "Alex Smith" becomes "@Alex
Smith Smithers" (the longer word kept whole rather than cut to "ers"). Ctrl+Z takes a choice back in one
step.

### Placed at the caret by a measured copy

The list's place under the `@` comes from a hidden copy of the field's text laid out with the field's
font and padding (`caretPoint`). A field whose font differs from what `getComputedStyle` reports, or
text wrapped differently by the copy, puts the list a little off; it never leaves the field's box
vertically and never the window sideways.


## Alt text per use: deletes and stale places

- **A delete removes its places after the content, never with it.** A page, robot or sponsor delete
  commits the content first, then removes the places in one image-list save (`admin::remove_places`).
  When that save cannot run (the image list unreadable, or holding an error elsewhere such as a listed
  file removed by hand), the content stays deleted, the editor says "Its image descriptions could not be
  removed from the image list, but nothing shows them now." instead of going back to the list, the place
  keys are logged, and the place stays in `media/manifest.json`. That is harmless to the site: a place's
  words draw only for the image they were written for, and section ids are never reused. A History
  restore of a deleted robot or sponsor does reuse its id: the delete normally removed its place, but when
  that removal failed, the restored item gets its own old words back, for the same image only. The stale
  entry is left until someone removes it by hand or deletes its image (deleting an image removes every
  place written for it, `admin::detach_asset`); nothing lists it.
- **A page's History revert moves words only when the match is certain.** The revert gives every section
  a new id. A restored image section takes the words of the removed place written for its image when
  exactly one removed place and exactly one restored section have that image; two sections showing the
  same image are ambiguous and both are left undescribed, as is a section whose snapshot names a
  different image. The success message counts the images left needing a description. If the image-list
  save fails, no words move, the old places stay (stale, drawing nothing) and the message says so.
- **A History restore otherwise brings back content, not words.** A restored robot hero or sponsor logo
  draws only with words its place still holds for that image; a restored section with no certain match
  is undescribed, drawn as nothing and listed on Missing descriptions until a coach describes it.
- **A neutral tray key avoids every key the image list or live content names**, not only the listed
  ones (`admin::tray_taken_keys`): a stale place, or an album, coach or alumnus entry whose image was
  removed, would otherwise give its words or its use to the next photo given that key the same day, and
  a live section, robot or sponsor still naming a deleted `photo.*` image would show that next photo once
  it was published. Keys a draft or a working copy uses are avoided as well.

## Signing in with Google

Spec `docs/superpowers/specs/2026-12-08-google-sign-in-design.md`.

### A Google-only member gains a password only through a coach

My account offers no "Set a password" (Google is never a proof, so nothing an unattended browser holds
could prove it), and **"Forgot your password?" never adds one**: a reset only replaces a password that
already exists (the partner's decision, 2026-12-08, on the final review's I1). `begin_password_reset`
answers an account with no password as it answers every other refusal (nothing minted, nothing mailed,
the same page and timing), and a reset link on an account with no password, one minted before the
password was removed included, is no link: the claim page says at once that it is no longer valid
(`claim_token_user` answers nothing for it), redeeming it is refused as `invalid_token`, and it is left
unspent. For the same reason the notice mail after Remove password does not suggest "Forgot your
password?": it says "your account now signs in only with Google, and a coach can send you a new link to
set up a password" (`mail::compose_sign_in_changed` takes the change made).

The reason: My account changes the email address with no proof (it predates Google sign-in). A
passer-by at a student's signed-in lab computer could set the address to their own, confirm it from
their phone, and use "Forgot your password?" to add a lasting password beside the student's Google
link; the student would see only one sign-out and "Password: set".

So a Google-only member's one way to a password is a coach's claim link from `/admin/accounts`' Manage,
and My account says so: "To add a password, ask a coach for a new link. Setting up with a password there
replaces Google sign-in; you can link Google again afterwards in My account." A claim resets the ways in
to the one chosen (a coach's remedy for a lost or compromised account), so setting up with a password
removes the Google link (recorded as `google_unlinked`), and setting up with Google removes any
password (`password_removed`); either removal mails its notice to a verified address. The member then
links Google again from My account, proved by the new password. The same is the remedy when they lose
the Google account (a student leaves the school, the school deletes it, the school's admin stops
trusting the app) or Google is turned off here.

### Google turned off with Google-only accounts

Google is off when `wt_config.xml` leaves out any of the three `google-oauth2-*` settings, names the
site's root as the redirect endpoint, lets `log-config` log `Auth.OidcService` or `Http.Client`'s debug,
or `NORTHTOWN_E2E_GOOGLE_BASE` names another machine; each says why on stderr. Nothing is deleted: a
stored link still counts as a way in (so the account is still "set up", and Remove password would pass
the never-none rule; it is kept only because "Remove" (named "Remove password") is not offered while Google is off, and
Continue asks the offer again), and turning Google back on restores every link as it was. Meanwhile:

- **A Google-only account has no visible way in.** The startup prints one line with how many there are
  (`auth::google_off_warning`, from `user_db::google_only_count`), never who: "Google sign-in is off, and
  N accounts sign in only with Google…". Nothing else announces it.
- **Manage says "Google (off)"** in its "Signs in with" row (`admin::signs_in_with_text`): "Google
  (off)" for a Google-only account, "Password, Google (off)" for one with both.
- **My account** shows "Google (off): Linked to <address>" with no Link, Unlink or Remove; "Remove
  password…" is never offered while Google is off, because the way left could not be used.
- **No Google control renders anywhere** (`/members`, the claim page, My account), and
  `/oauth2callback` and everything under it are the ordinary 404, because nothing is mounted there
  (`paths::claimed_prefixes` still reserves the slug).

The remedy for each such account is turning Google back on or a coach's claim link (a password reset
never adds a password, above). The count is read once, at startup; an account that becomes
Google-only later is not counted until the next start.

### The fake Google, and `NORTHTOWN_E2E_GOOGLE_BASE`

Google cannot be reached from the suite. `e2e/fake-google.ts` is a fake (port 9123) that the
Playwright `webServer` starts beside the app, and `NORTHTOWN_E2E_GOOGLE_BASE` points `GoogleService`'s
three endpoints at it. The variable is **test-only and must never be set in production**: the server
says on stderr whenever it is set, and refuses it (Google stays off) unless it is an `http://` or `https://`
address on `localhost` or `127.0.0.1` (any port). The fake answers `/authorize` at once with a code (no sign-in page), and `/token`
with an **unsigned** ID token (`alg: none`) that Wt accepts, because Wt checks no ID token's signature
(see the Wt list below). Each browser context is its own Google account
(`useGoogleIdentity`, a cookie on the fake's origin), so parallel workers never share one. What the
suite therefore cannot see, and a person checks by hand before a release that changes the flow: Google's
real consent screen, the OAuth consent screen being published, Google Workspace for Education's block on
under-18 users until the school's admin marks the app trusted (README), and Google's own error pages.

### The press, the registry and the finish step lean on Wt internals

The flow (a press sets a nonce cookie and registers itself in `auth::google_returns`; Google's answer
only hands the sign-in to the registry; `/oauth2callback/finish?press=<handle>` alone mints the session
cookie, for the browser holding the nonce) works around and relies on five things Wt 4.15 does, none
of them API promises. **On any Wt upgrade, re-check each**, then run `test_google_flow`, `test_google_sign_in`,
`google-sign-in.spec.ts` (it covers both modes, a cancel, two tabs and the line-break handle) and
`scripts/verify-deployment.sh`:

1. **Wt's own redirect resource is moved aside and undeployed.** `service_type` overrides
   `redirectEndpointPath()` so Wt deploys its resource at `/oauth2callback/wt`, and `from_config` removes
   that entry point again at once (`WServer::removeEntryPoint`), because it forwards any state and code
   with no nonce check; a request there falls through to `google_callback_resource` as extra path, which
   answers 404 (`google_callback_not_found`). Wt cannot be stopped from deploying it: every authorize
   address it builds calls `configureRedirectEndpoint()`, which deploys once and remembers that it did.
   `google_callback_resource` answers `/oauth2callback` and forwards a `code` as Wt's did (`decodeState`,
   then a 302 with `state` and `code`), **but only for a request carrying the nonce cookie of the press
   its state names** (below). Check that `configureRedirectEndpoint()` is still public, still mounts at
   that path and still deploys only once, that `removeEntryPoint` still takes a resource's path, that a
   request beneath a resource's path still reaches it with `pathInfo()`, and that `decodeState` still
   reads what `encodeState` wrote. `google-sign-in.spec.ts`'s "/oauth2callback/wt … 404" test and
   `verify-deployment.sh` notice a regression.
2. **The state is captured while the process is built.** `service_type::encodeState` (virtual) copies
   the state URL through a thread-local set around `google.start()`, relying on `OAuthProcess`'s
   constructor calling it on the same thread (`OAuthService.C:228` in 4.15). If Wt builds the state
   later or elsewhere, a cancel stops finding its press (the cancel and two-tab e2e tests fail).
3. **Without JavaScript, the answer runs inside Wt's redirect endpoint**, whose first `authenticated()`
   slot (`handleAuthComplete`, connected in the constructor, `OAuthService.C:246`) has already written
   the refresh page with the old session id, because `ResponseContinuation::haveMoreData` runs
   synchronously. That is why a Google answer never calls `changeSessionId()`, sets a cookie or signs
   in: the finish resource does, in a response of its own. A Wt that defers that refresh would not make
   signing in on the answer safe: the session that pressed is reached through its `?wtd=` address, which
   any browser holding it joins (below), so the nonce must be checked by a request that comes from the
   pressing browser itself, at the callback and at the finish step.
4. **Wt logs Google's answer.** `Auth.OidcService` logs the userinfo (email and all) at info, and
   `Http.Client` logs the token response at debug; `auth::google_logging_is_quiet` asks `logging()` for
   both and keeps Google off otherwise. A new logger name in Wt, or a custom log sink
   (`WServer::setCustomLogger`, not checked), would put a Google address in the log.

5. **Wt does not verify the ID token.** `OidcProcess::getIdentity` (`Auth/OidcService.C`) takes
   `id_token` from the token endpoint's JSON and `parseIdToken` base64-decodes its middle part, checking
   no signature, `alg`, `iss`, `aud`, `exp` or `nonce`. Trust therefore rests on the server-to-server TLS
   call to Google's token endpoint (which `Http::Client` verifies against the CA store when Wt is built
   with SSL), authenticated with the client secret, so a code exchanged with our secret yields a token
   for our client only (OIDC Core §3.1.3.7 allows TLS validation in place of the signature for a token
   from the token endpoint). Production therefore needs **Wt built with SSL and a CA bundle in the
   runtime image** (`ca-certificates`); without either, Google fails closed. `verify-deployment.sh`
   checks both (the image's `libwt` links `libssl`; `/etc/ssl/certs/ca-certificates.crt` is there). No
   code here may ever accept an ID token from anywhere but the token endpoint's response. A Wt that starts
   verifying signatures would refuse the fake's `alg: none` tokens: the e2e suite then fails at every
   Google sign-in, and the fake must sign its tokens.

Also Wt's, and relied on: neither `Wt::Http::Cookie` nor Wt's reply refuses a CR or LF in a header, so
every cookie the resources write by hand goes through `set_cookie_header`, which refuses anything
outside RFC 6265, and the press handle is checked as exactly 16 lowercase hex characters
(`is_press_handle`) before anything uses it.

Not Google's, but to re-check on the same Wt upgrade: **a `WLabel` is drawn with an inline
`white-space: nowrap`** unless `setWordWrap(true)` is called on it. `admin::add_decorative_box`
(`placed_image_field.cpp`) calls it on its "Decorative only" label, which otherwise runs past a phone's
width beside its box, as `add_form_field` and the labels in `members_section.cpp`,
`notifications_view.cpp` and `confirm_popup.cpp` do. A Wt that stops inlining it makes the calls
harmless; one that inlines it some other way (another property, or on the `<input>`) brings the overflow
back, and `admin.spec.ts`'s "checkboxes beside their labels" and `no-sideways-scroll.spec.ts` are what
notice.

### A Google answer is bound to the browser that pressed

The state Google hands back decodes to the pressing session's own process address, with its `?wtd=`
session id, and with `<tracking>Auto</tracking>` and `reload-is-new-session` Wt lets **any** browser
holding that address join the session, cookie or not. The state is in the authorize address, which the
presser can copy. Before the final review's C1 fix, `/oauth2callback` forwarded every code, so an
attacker could press, send a victim the Google address, and have the victim's code exchanged in the
attacker's session: a sign-in finished as the victim, the victim's Google linked to the attacker's
account, or a claim set up with the victim's Google.

`google_callback_answer` now forwards a code only when the request carries the nonce cookie of the live
press its state names (`google_returns::holds`, which spends nothing), as the error branch already did;
anyone else is sent to `/members`, the code dropped and no press touched. The nonce is `SameSite=Lax`,
so it comes back with Google's top-level redirect. What this rests on: Google sends a code only to the
registered redirect URI (`/oauth2callback`), and the token exchange names that URI, so a code cannot be
delivered to the session's process address by any other route; `/oauth2callback/wt` answers 404 (item 1
above). The session-wide `?wtd=` joining itself is not changed here (`Combined` tracking would be a
site-wide decision). `google-sign-in.spec.ts` drives it with two browsers, for sign-in, Link and a
claim, with and without JavaScript.

### A press abandoned at Google

A press left with Back from Google keeps its `northtown_google_<handle>` cookie until its Max-Age, ten
minutes (`google_returns::lifetime`, Wt's `oauth2-redirect-timeout`, after which the press could not
finish anyway); each new press adds one of its own, named after its handle, so two tabs pressing at once
do not clear each other's. A cancel clears its own, and the finish step clears its own.

### A refused Google sign-in keeps the tab's return page — FIXED 2026-12-09

The tab's return page (where a same-account sign-in goes back to after a sign-in ended) is read when
Google's answer arrives, in the pressing session, and the finish step lands in a new Wt session. The
press now hands that page, and whose it is (`auth::tab_return`), to the registry with the waiting sign-in;
when the finish refuses (the account changed since, a busy lock), its one-shot notice
(`google_returns::tell` / `told`, server-side, never an address or a cookie value) carries it to the new
session, which lands on `/members` as before, says why, and keeps the page: the next sign-in as the same
account goes back there. The page is checked again with `paths::is_return_path` where it is restored, and
`auth::landing_for` is the one landing rule. A finish refused for a missing nonce takes nothing from the
registry, so there is no page to carry (that browser was not the one that pressed).

### Link and a claim's Google are bound to the browser that loaded the page — FIXED 2026-12-09

**The attack** (login CSRF): an attacker opens their own Link page (or a claim page they hold) without
JavaScript, and serves a form that posts the press into their own `?wtd=` session (Wt admits it when the
IP address and User-Agent match: a school's NAT). The victim's browser submits it, receives the press's
nonce, goes to Google, chooses their account, and comes back holding the nonce, so the old checks passed
and the victim's Google was linked to the attacker's account (or set up an account the attacker can
claim). Not a takeover, but it hands the attacker a Google sign-in that is the victim's.

**Why not at the press.** The fix the debt entry proposed, comparing "the request's own session cookie"
with the proof's sign-in, cannot be written in an event handler: Wt 4.15's `WEnvironment` holds the
cookies of the session's **first** request (`WEnvironment::init`), and the current request
(`WebSession::Handler::request()`) is internal, its header not installed. And the press's response goes
to the forging browser, so nothing set there helps either.

**What is done instead: the callback.** A Link press and a claim's Google press are bound to the browser
id of the session that pressed (`session_data::browser_id`, the browser id cookie every session reads or
mints at its start; for Link, the browser the proof's sign-in was made in): `google_returns::begin`
records it, and `google_callback_answer` carries a code, or a cancel, on only for a browser presenting
that id (`google_returns::holds_from`, which checks the nonce, then the browser, under one lock). That is the request from the browser that will actually
deliver Google's answer, and a plain resource reads its real cookies. The browser id cookie is
`SameSite=Lax`, so it comes back with Google's top-level redirect, where the `Strict` session cookie does
not. Any other browser (another id, or none) is sent to `/members`, told "This page was opened in another
browser, so nothing was changed. Open it again here to continue.", its nonce cleared and the press
forgotten, so nothing ever reaches the pressing session. `google-sign-in.spec.ts` forges both posts from
a second browser.

**Limits.** Sign in with Google is not bound: a forged sign-in press signs the victim in to their own
account, which harms nothing, and binding it would refuse a tab whose browser id changed. A bound press
is refused, wrongly, when the browser's id changed after the page's session started (a Sign out in
another tab of the same browser mints a new one, as can two sessions started at once in a browser
with no id yet, such as a claim link opened in two tabs, where the last cookie set wins); for Link that tab's sign-in has ended anyway, and for a
claim page the sentence says to open it again, which works. The forged press still runs in the
attacker's session up to the redirect to Google (the attacker's own proof is checked and spent); only
Google's answer is refused.

**The notice after a cross-site redirect chain.** A browser sent to `/members` at the end of a chain
another site started (Google's redirect, then the callback's) is answered with the same-site reload
first (the `Strict` session cookie, "A link from another site" above); that session no longer reads the
one-shot Google notice, which the session the reload opens reads instead.

### The finish step's second look

`/finish` signs in with the answer's Google account again and refuses when the account recorded an
event that ends or narrows a sign-in (`role_changed`, `password_changed`, `password_removed`,
`google_unlinked`, `google_linked`, `claimed`, `claim_reissued`, `deleted`) after the answer's
baseline. The baseline is the newest `auth_event` id of any account, read **before** the answer's own
sign-in (`auth::google_candidate_for`), and the re-check and the token it mints are one immediate
transaction (`user_db::in_one_write`), so no change can fall between them. Inside that transaction
`sign_in_google` cannot store a changed Google address (its own write would nest); the answer's sign-in
already stored it, so nothing is lost. A write that cannot get the lock (`SQLITE_BUSY` after the busy
timeout) mints nothing and lands on `/members` saying the sign-in failed; the press is spent, so the
person presses again. A grant revoked meanwhile (`*_revoked`, `task_grant_removed`) is
not on the list and need not be: the minted sign-in's capabilities are read fresh.

## The startup fill-in of sizes and smaller copies can be slow on a first start

`media::fill_in_image_sizes` reads every listed image that lacks a size and makes every missing
800 px copy, **while holding the media write lock** (`hold_writes`), so the CMS cannot save an image
list until it finishes. The first start after the smaller copies shipped (and any start where images
lack sizes or copies, such as a library restored from a backup) decodes each such image once; on a
large library that can take minutes. It is one-time per image: later starts find the size and the copy
and do nothing. A file named like a copy (`x.800.jpg`) that another entry lists is never treated as
`x`'s copy, and is never written over or deleted by `x`'s upload or delete.

## Dynamic updates

Every signed-in tab with scripts asks its own Wt session, now and then, whether anything it shows has changed
(spec `2026-12-15-dynamic-updates-design.md`): `resources/js/live_updates.js` calls the app's `liveTick`
`JSignal` every 5 seconds on the task board (its filters included), a task page (`/tasks/<id>` and its "Comment on
this change" path) and the account list, and every minute on every other signed-in page, only while the tab is
visible. These are the behaviours that follow from that.

- **A visible tab keeps its Wt session alive.** Each tick is an event, so Wt's session timeout is never reached
  while a tab is visible: an abandoned tab left showing keeps its session (and a tick a minute) until it is
  closed or hidden. **The sign-in still expires**: the token's lifetime is absolute (14 days,
  `auth::session_lifetime_days`), and the tick that finds it ended (or ended elsewhere) retires the tab to
  `/members` as a press would. A hidden tab sends nothing, so Wt ends its session as before.
- **"Pending" is a count over `XMLHttpRequest.prototype.send`.** A tick is skipped while any request of the
  tab's own is open, so it never queues behind a slow press; Wt keeps its event queue private, so
  `live_updates.js` wraps `send` and counts each request from its send to its `loadend`. Any open XHR pauses the
  ticks, Wt's server-push long poll included (held open while an upload reports progress). **On a Wt upgrade,
  re-check** that Wt still sends its events over `XMLHttpRequest` (not `fetch`) and that `wt_config` still has
  no WebSockets: either change makes "pending" read 0, and a tick could then wait behind a press (still
  correct, since Wt runs one event at a time, but no longer skipped). Like `history_path.js`'s `pushState`
  wrapper, nothing fails loudly when it stops matching.
- **The board's and the accounts' revisions are in memory, one per process** (`tasks::board_revision_now`,
  `auth::accounts_revision_now`), raised after the commit of every write the board or the account list shows.
  A write to `northtown.db` from outside the running server (by hand, a script, an e2e fixture writing the
  database) moves neither, so an open board or account list does not show it until the next in-process write
  of that kind or a page load. The site runs as one process; a second process writing the same database would
  need a stored counter. An e2e test that changes a card or an account for another browser to see does it
  through the app.
- **A tick that navigates on a route that redirects pushes a history entry.** When a tick finds that the
  viewer's access to the current page changed (a coach demoted while on `/admin/accounts`, which is then the
  ordinary 404), it draws the page again as a navigation to the same path. On a path that answers by
  redirecting (`/admin` for an uploader, `/attendance/me`) that goes through `setInternalPath(…, true)`, which
  adds a history entry, as a click on that route would.
- **The bell's rows wait for a navigation when only their words changed.** The bell redraws when its
  counters move (the unread count, the newest notification, the attendance notices, the highlighted
  documents); a task renamed, or an actor renamed, under an unread row changes none of them, so the row keeps
  the old words until the next navigation or the bell's next open after another change. An open panel is
  never redrawn by a tick: its numeral and name are, and the rows are redrawn at its next open.
- **What an open board does not redraw.** A member's display name changed elsewhere does raise the board's
  revision (their initials on cards), but the type filter's select is drawn at the page's load: a type created,
  renamed or deleted elsewhere is there at the next navigation (the cards' chips update at once). Board
  settings' toggles (who may move cards) are in neither the revision nor the route's verdict: the "⋯" and the
  drag stay as drawn until a press re-derives the permissions and refuses.
- **What each tick reads.** An unchanged tick is small, but it is not free. Every tick re-checks the sign-in
  (the token's row) and, for a page with the bell: one aggregate over the viewer's unread notifications
  (`task_db::unread_summary`), the attendance notices (a student's attendance read), and the documents with
  their highlight roles and the viewer's last visit (every document row, read once per event for the bell and
  the Documents link); for an `administer_site` holder also `contact::contact_in_use` and one aggregate over
  their new messages. The board and the account list compare an in-memory counter and read nothing more until
  it moves. On the board and the account list that is every 5 seconds per visible tab; a documents counter
  would be the next step if the documents read ever shows.
- **A tick in flight when a drag begins.** The script sends no tick while `html.*-drag-active` is set, and on the
  board `board_drag.js` lifts no card while a tick's answer is still to come (`window.ntrLive.inFlight()`): a
  mouse or pen lift waits for the next move after the answer, a touch hold is tried again every 50 ms. The other
  drags (`drag_gesture.js`'s lists) do not wait, but one: a checklist's items are redrawn by the task page's
  tick, so the `checklist` kind's `ready()` waits on `ntrLive.inFlight()` too. Any other list a tick comes to
  redraw must wait the same way. The quick look has no checklist drag at all (no grip inside a `<dialog>`).
- **A task page's checklists, each tick.** The task page ticks every 5 seconds for its checklists alone
  (`checklist_panel::live_update`, through `task_editor`, the page's live screen; the quick look's through
  `quick_look::live_check`): every tick reads the task row and all its checklists and items (one
  `checklists_for`), and, while the panel is editable, re-checks the sign-in and reads the board settings
  (`edit_details`). No revision counter guards it, unlike the board's. Nothing else on the task page updates:
  a title, description or comment written elsewhere waits for a reload (the quick look's note says so).
  **What a tick never redraws**: the add field of a checklist, a row in edit mode (even when its item was edited
  or deleted since: its Save is refused then and the words kept) and an open rename keep
  their widgets and typing; a checklist whose "⋯" menu is open or whose Uncheck all / Delete question is open
  waits until the first tick after it closes (the question's Delete is still checked against what it named);
  a checklist deleted elsewhere while its block holds typing stays drawn until a press of its own finds it
  gone. A tick done elsewhere is set in place (box, "by" words, count). Archived since, or `edit_details` lost
  (a Board settings toggle), the panel is drawn read-only and its typing goes, as a press would find it; the
  reverse (unarchived, or the toggle turned back) waits for a reload. A panel with no checklist that the viewer
  may not add to is drawn on the page's load but hidden, so a tick shows it once a checklist is added elsewhere
  (and hides it again when none is left); a review task never shows checklists.
- **A tick acts on what it finds, without a press.** A tick that finds the sign-in ended (the token expired, a
  password changed or a claim redeemed elsewhere, the account deleted) retires the tab to `/members`, and one
  that finds the route's access changed (a grant removed, a role changed) draws the page again as a navigation:
  either way **the page's unsaved typing is dropped at once**, as the next press would have found it, but with no
  press. A drafted editor's working copy loses at most what was typed since its last store (about 2 seconds
  after typing stops); any other form (the task page, a popup, Manage) loses whatever it held unsaved.
- **Testing on the shared e2e server.** The board, a task page and the account list tick every 5 seconds there as in
  production, and every other signed-in page every minute: `NORTHTOWN_E2E_LIVE_PERIOD_MS` (README) is not set
  for the suite, so no spec's page ticks sooner than it would in production. A test that needs a page stale
  against another browser's write stops that page's ticks (`holdLiveTicks`, `e2e/wt-helpers.ts`) or makes the
  write while the page holds a drag; `e2e/specs/live-updates.spec.ts` shortens one page's own period instead
  (`hurryLiveTicks`) for the bell and the Documents link. Headless Chromium reports every page visible, a page
  behind another included, so the hidden-tab test sets `document.visibilityState` and its event in the page.
