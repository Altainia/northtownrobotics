# Known Issues and Limitations

Started at the end of sub-project 1 (the public site recreation) and carried forward through
sub-project 2 (accounts and roles), which added its own entries rather than starting a second
file. Everything here is deliberate, deferred, or unverified — nothing listed is a surprise,
and nothing here blocked a merge. The point is that the next person, including future-you,
should not have to rediscover any of it.

Design rationale lives in commit messages and code comments rather than here; this file is
only the things that are *not* obvious from reading the code.

---

## What the accessibility gates do and do not cover

The README says accessibility is enforced by three gates. That is true, and the boundaries
are worth stating precisely, because a green suite is easy to over-read.

**Gate 1 — `ensure-contrast()` at SCSS compile time.** Proves every colour pair routed
through `emit-contrast-pairs` meets its WCAG 2.0 ratio; a failure breaks the build. It does
**not** prove the pair is applied to text of the size it was computed for.

**Gate 2 — `tests/js/test_contrast.mjs` over the compiled CSS.** Proves gate 1's output
survived compilation, and that the pair *set* has not silently shrunk. It cannot see any rule
that does not go through `emit-contrast-pairs`.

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

**Any manifest error blocks all tier-2 reconciliation.** Removing someone from
`media/manifest.json` removes them from the site — that is how a takedown is honoured. But
pruning is deliberately all-or-nothing: a single error anywhere (one asset whose file is
missing, say) disables reconciliation for every category, so a malformed manifest can never be
mistaken for "everything was removed". The server prints an explicit
`reconciliation SKIPPED …` line when this happens. **If you are processing a takedown request
and see that line, the takedown did not apply.** Fix the error and restart.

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
- **The reserved-slug list is hand-maintained and has already drifted once.**
  `seed_loader.cpp` reserves `{media_prefix, claim_prefix, robots, css, js, fonts,
  wt-resources}` to stop a page slug colliding with a path Wt's httpd claims. The media and
  claim entries are derived from `paths::media_prefix` and `paths::claim_prefix`, but the rest
  are literals duplicating the `--docroot` allow-list, which itself appears in four places.
  `wt-resources` was missing until the final review caught it. Adding a new static prefix means
  remembering this list.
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
- **`change_role`/`remove_user` refuse when called from inside another transaction.** They used
  to degrade silently: the `BEGIN IMMEDIATE` guard was a one-shot flag, so a caller already
  holding a `Wt::Dbo::Transaction` on the same session got a deferred transaction and the flag
  leaked into the next call. That now returns `admin_error::nested_transaction` instead — the
  write lock cannot be taken before the last-manager read from inside someone else's
  transaction, so the call does not act at all. Still call these at the top level; the refusal
  is a guard rail, not a supported mode. `user_db::transaction_scope` is the supported way to
  compose several `user_db` calls atomically, and it will make these two refuse.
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
