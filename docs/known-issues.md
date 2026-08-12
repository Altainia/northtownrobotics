# Known Issues and Limitations

Started at the end of sub-project 1 (the public site recreation) and carried forward through
sub-project 2 (accounts and roles) and sub-project 3 Part A (the tier-1 admin CMS), each of
which added its own entries rather than starting a second file. Everything here is
deliberate, deferred, or unverified — nothing listed is a surprise, and nothing here blocked
a merge. The point is that the next person, including future-you, should not have to
rediscover any of it.

Entries are retired when the thing is actually fixed, not when it is planned to be. Three
retired in sub-project 3 Part A: the hand-maintained reserved-slug list, the non-reentrant
`BEGIN IMMEDIATE` guard, and "delete `northtown.db` to re-seed". The tier-2 axe hole below
stays open, because it is Part B and it is not closed yet.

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

**Gate 3 — axe-core across every route in the e2e suite.** This is what closes the raw-hex
gap and the wrong-text-size gap, because it inspects rendered, computed colour.

### The hole in gate 3, and it is the significant one

**Tier-2 rendering paths have never been through axe.** Tier-2 data — alumni, staff, media
items — cannot exist in CI, because keeping it out of version control is the entire point of
the tier split. So `e2e/global-setup.ts` provisions placeholder assets but no people and no
events, and every tier-2 renderer therefore renders its *empty state* during the suite:

- the staff cards on `/frc` (`<h3>`, role, `mailto:` link) — never scanned
- the alumni cards — never scanned
- the event list, its `<time datetime>`, and the h3/h4 season nesting — never scanned
- gallery `<figure>` / `<figcaption>` — never scanned

`/schedule` and `/alumni` ship `published: false`, so they are excluded from the published
route sweep entirely and have **zero** axe coverage — and they are built almost entirely from
the renderers above.

The privacy guarantee and the accessibility guarantee are in genuine tension here. Both are
correct decisions; the cost is this gap.

**This does not extend to the auth UI added in sub-project 2.** The account panel, the
per-row role picker, and the claim page all render real, populated markup under axe — not an
empty state — because the accounts that drive them (a claimed member, a coach) are test
fixtures created for the suite, not real people, so nothing about them is tier-2 data.
`e2e/specs/members.spec.ts` signs in and scans those signed-in states directly. That closes
the gap for auth, specifically; it does nothing for the tier-2 renderers above, which are
still, and will remain, scanned only in their empty state until the fix below happens.

**Nor does it extend to the admin CMS added in sub-project 3 Part A.** All seven admin
routes are scanned populated, by `e2e/specs/admin.spec.ts`, for the same reason: the pages,
robots, sponsors and events an admin screen lists are tier-1 editorial content, which exists
in CI by design. The one admin screen that *would* render tier-2 data is `/admin/media`, and
it is not built — so the gap below is exactly as wide as it was, and Part B will widen the
part of it that matters when it builds that screen.

**Partial mitigation that already exists:** `tests/test_staff_section.cpp`,
`test_alumni_section.cpp`, `test_sponsors_section.cpp` and `test_schedule_section.cpp` pin
heading levels, ordering and link rendering at the C++ level, using
`Wt::Test::WTestEnvironment`. That covers the most likely structural regression. It cannot see
contrast, computed colour, or ARIA validity.

**Two of the fixes gate 3 itself found are pinned only by gate 3.** The `members_gate`
heading-order fix (its section heading promoted from h3 to h2) and the per-row `aria-label` on
the admin role `<select>` are real regressions axe caught during review — but neither has a
C++-level test that would fail if it regressed again, even though both are markup-shape and
attribute-presence facts a `Wt::Test::WTestEnvironment` test could check directly. Today the
only thing standing between a revert and a shipped regression is a full Playwright run.

**Fix, when you want it:** have `global-setup.ts` provision two fixture alumni, two staff and
two events, and add `/schedule` and `/alumni` to the axe sweep via a published test-content
copy — exactly the pattern already used for `/contact`, and justified there in a comment that
applies verbatim. Do this before publishing `/alumni`.

---

## Operational behaviour worth knowing before you need it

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
content into an existing row and never removes one, and the entry below on un-deleting
explains why removing-and-recreating cannot work while `add_page` issues a new id. So a
creation revision would either need a Revert button that deletes (a destructive action behind
a control whose whole promise is that it undoes destruction), or a permanently greyed-out row,
which is a history entry that exists only to say it cannot be used. Both are worse than the
gap until someone decides which. Deferred through Task 10 → Task 13 in sub-project 3 Part A
and never landed; this note exists because it was deferred three times without being written
down anywhere.

**Only pages have a draft state.** A page can be `published: false` and is then visible at
its normal URL to administrators only. Robots, sponsors and events have no such column:
saving one publishes it immediately. Sponsors come closest — `tier_is_renderable` means a
sponsor in a non-renderable tier does not appear — but that is a tier decision, not a draft
toggle, and it is not what an editor reaching for "save this without showing it yet" will
expect. There is no way to stage a robot, sponsor or event.

**Any manifest error blocks all tier-2 reconciliation.** Removing someone from
`media/manifest.json` removes them from the site — that is how a takedown is honoured. But
pruning is deliberately all-or-nothing: a single error anywhere (one asset whose file is
missing, say) disables reconciliation for every category, so a malformed manifest can never be
mistaken for "everything was removed". The server prints an explicit
`reconciliation SKIPPED …` line when this happens. **If you are processing a takedown request
and see that line, the takedown did not apply.** Fix the error and restart.

**CUTOVER BLOCKER: the media CSP/nosniff headers are set in two places and must stay in
step.** The media store accepts uploaded SVG and keeps serving it — sanitising untrusted SVG
XML against a script vector is the well-known way to be almost right, so it is made inert
instead: `Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; sandbox`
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
in 4.13.1 exposes `addHeader()` but no reader, and its constructor is private and friended
only to `Wt::WResource` and `Wt::WebSession` — not to subclasses — so test code cannot even
construct one to inspect. `Wt::Test::WTestEnvironment` only fakes *incoming* request state
for widget tests, not outgoing resource headers. The application-side header is therefore
pinned only at the end-to-end layer; confirm both copies by hand after touching either file.

**The Dockerfile is unverified.** It was written and reviewed but never successfully built —
the image compiles Wt 4.13.1 from source and exceeded the time available. Treat it as a
starting point, not a working artifact. In particular, confirm it populates
`/app/resources/wt-resources` correctly; without that every page 404s Wt's transitions
stylesheet.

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

## Testing traps

`CLAUDE.md` makes break-the-code verification a project rule: when adding a test, delete the
code it covers and confirm the test fails before trusting it. This section is the traps that
rule walks into.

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

Small, none urgent, roughly in order of how likely they are to matter.

- **A deleted page, robot, sponsor or event cannot be un-deleted, and content history cannot
  do it for you.** Every editor records a snapshot before it deletes — `page_editor.cpp` calls
  that "the last chance to record what the page was" — but `admin::revert_to` refuses any
  revision whose entity no longer exists, so those particular snapshots are the one kind that
  can never be restored. The refusal is correct rather than lazy: `content_db::add_page`
  issues a NEW id, so restoring under one would orphan every revision keyed on the old id and
  silently fork the history the screen exists to keep honest. Undoing it properly needs an
  insert-with-a-given-id on `content_db`, which is a change to that class's surface and not
  something to smuggle into a revert. Until then: `/admin/history` renders such rows with
  `#<id> (deleted)` and NO Revert button, and says so in its intro. **Deleting content is
  permanent. Everything else is recoverable.**
- **`upsert_media_item` keys on `asset_key` alone**, so one photo can belong to only one
  album, and reusing an asset key silently overwrites the earlier row. Teams do reuse a good
  photo across two years.
- **The two sRGB luminance breakpoints disagree** — `0.03928` in the JS gate, `0.04045` in
  `_contrast.scss`. Currently inert: all eight pairs compute identically under both. Worth
  unifying eventually. Note that `link-surface` sits at 4.500005:1, which is the binary search
  converging on the threshold by design — but it means that pair has no margin at all.
- **`BUILD_VERSION` is computed at CMake configure time, not build time.** It is the
  cache-busting query on `northtown.css` and `nav.js`, so a plain `cmake --build` after a CSS
  edit reuses the old value and returning visitors may get stale CSS. Reconfigure after
  changing styles, or move it to build time.
- **Contact submissions have no admin view.** They are stored and readable only via the
  database until sub-project 3. No outbound email either — deliberately, because a form that
  silently fails to deliver is worse than one that visibly stores.
- **Robot slugs were cleaned** (`tim-v2-2019`, not `tim-v2-19-1`). All 11 retired URLs return
  a real 301 with a `Location` header, verified at the HTTP layer. If you add a robot, add its
  entry to `content/robots.json` and to `e2e/routes.ts`; if you ever retire a URL, add it to
  `robots::legacy_redirects()`, which is the single table `main()` mounts redirects from.
- **`user_db::can_remove_credential()` always returns false.** With a password as the only
  credential type, removing it would always leave the account unreachable, so the account
  panel never renders a "Remove password" control. It is a real, tested function rather than a
  disabled branch in the widget precisely so the second sign-in method is additive: change that
  one body to "more than one credential is present", implement `unset_password` behind it, and
  the button appears without `members_section` changing. The SCSS is not ready for that day
  either — `.remove-credential` carries no colour-modifier class (dead code today), so it will
  render unfilled, inconsistent with every other button, until that gets a class too.
- **`has_usable_credential()` is now the single "can this person sign in?" question, as the
  design spec claims.** It had no callers at all for most of this branch: `authenticate()`,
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
- **Sign-in rate limiting is per-process and in-memory**, like the contact form's. Sufficient
  for this single-process deployment; a shared store becomes necessary only if the site is ever
  run multi-process.
- **There is no password reset without a coach.** A locked-out member needs someone with
  `manage_users` to press **New claim link** on their row on the Members page, then hand the
  link over out-of-band. Workable at fifty people, and the clearest argument for prioritising
  outbound email as the next piece of work. Note what that control is: a fresh claim link is a
  complete takeover of the account it names, so `mint_claim_token` enforces the same actor check
  as `create_user`, `change_role` and `remove_user`, and records a `claim_reissued` audit event.
- **`--create-admin` has to run on the host**, so rolling accounts out depends on a deployment
  that does not exist yet. The Dockerfile is still unverified.
- **Enter does not submit the sign-in form.** `build_signin_form()` connects the submit button's
  `clicked()` signal but never calls `enterPressed()` or `setDefault()` on either field, so
  pressing Enter after typing a password does nothing — the member has to click "Sign in"
  explicitly. Consistent with `contact_form_section.cpp`'s house pattern (neither form submits
  on Enter), but sign-in is the most-used interaction on this site behind that pattern, and it's
  the one place a visitor expects Enter to work from habit. Worth a manual check with real
  keyboard users before treating this as settled rather than merely consistent.
- **`actor_id == 0` is overloaded inside `user_db`** — it means both "the system" (bypasses the
  actor-authority check on `change_role`/`remove_user`) and "exclude nothing" in the manager
  count. Harmless unless a row is ever hand-inserted with id `0`; do not do that.
- **`change_role` has no write-side validation of the new role, and a malformed stored role can
  wedge every demotion.** An out-of-range value would store `role_name=""` — unreachable from
  the shipped combo-box UI, which guards `currentIndex() < 0`, but reachable by hand-editing the
  database (see the auth-database note above). If zero rows parse as a managing role,
  `change_role` refuses *every* demotion with `last_manager`. That fails closed correctly, but
  the message gives no hint that the real cause is a corrupted role column rather than an
  actual last-manager situation.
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
- **`WText::setText()` before `setTextFormat(Plain)` shipped four times in this branch before
  being swept.** It matters because `WText` defaults to XHTML format, so calling `setText()`
  before `setTextFormat(Plain)` parses the string and runs it through Wt's XSS filter while
  still in XHTML mode — for a display name that contains something the filter treats as a
  script vector, the flagged content is silently dropped from the *stored* text, not merely
  from the render; `members_section.cpp`'s account-identity display name is real, person-typed
  data, so this was a live defect, not a latent one. All instances found by grepping every
  `setText`/`setTextFormat` pair in `src/` (`members_section.cpp`, `claim_page.cpp`,
  `user_admin_widget.cpp` ×3) are now in the correct order, and
  `tests/test_members_section.cpp` pins it with a display name containing an actual
  `<script>` tag, verified to fail if the ordering regresses. If this shows up a fifth time,
  that grep is the fastest way to find every instance at once rather than fixing one at a
  time.

---

## Note for the `altinf` project

`altinf/wt_config.template.xml` contains:

```xml
<trusted-proxy-networks>172.16.0.0/12</trusted-proxy-networks>
```

**That element does not exist in Wt 4.13.1.** Verified against the vendored source:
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
