# Known Issues and Limitations

Written at the end of sub-project 1 (the public site recreation). Everything here is
deliberate, deferred, or unverified — nothing listed is a surprise, and nothing here blocked
the merge. The point is that the next person, including future-you, should not have to
rediscover any of it.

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

**Partial mitigation that already exists:** `tests/test_staff_section.cpp`,
`test_alumni_section.cpp`, `test_sponsors_section.cpp` and `test_schedule_section.cpp` pin
heading levels, ordering and link rendering at the C++ level, using
`Wt::Test::WTestEnvironment`. That covers the most likely structural regression. It cannot see
contrast, computed colour, or ARIA validity.

**Fix, when you want it:** have `global-setup.ts` provision two fixture alumni, two staff and
two events, and add `/schedule` and `/alumni` to the axe sweep via a published test-content
copy — exactly the pattern already used for `/contact`, and justified there in a comment that
applies verbatim. Do this before publishing `/alumni`.

---

## Operational behaviour worth knowing before you need it

**Tier-1 content seeds only once.** `content/*.json` is read only when the database has no
pages. Editing a fixture and restarting does nothing on an existing database. The server now
says so at startup (`content: database already seeded; fixtures not re-read`), and the README
documents it — but the only way to re-seed is deleting `northtown.db`, **which also deletes
every contact submission**. Those are the only irreplaceable data on the site. Back them up
first. A proper fix is content editing in sub-project 3.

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

**`/members` is a published placeholder.** It renders explanatory text, not a login. Real
accounts are sub-project 2. Note that GoDaddy currently owns `/m/account` and
`/m/create-account`, and **existing member accounts there will not migrate** — sub-project 2
starts accounts from scratch. Confirm that before cancelling any GoDaddy service.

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

- **The reserved-slug list is hand-maintained and has already drifted once.**
  `seed_loader.cpp` reserves `{media_prefix, robots, css, js, fonts, wt-resources}` to stop a
  page slug colliding with a path Wt's httpd claims. The media entry is derived from
  `paths::media_prefix`, but the rest are literals duplicating the `--docroot` allow-list,
  which itself appears in four places. `wt-resources` was missing until the final review
  caught it. Adding a new static prefix means remembering this list.
- **`upsert_media_item` keys on `asset_key` alone**, so one photo can belong to only one
  album, and reusing an asset key silently overwrites the earlier row. Teams do reuse a good
  photo across two years.
- **`rate_limiter` never evicts empty deques** — one `unordered_map` entry per distinct IP,
  forever. Slow growth, but this process is meant to run for months.
- **The two sRGB luminance breakpoints disagree** — `0.03928` in the JS gate, `0.04045` in
  `_contrast.scss`. Currently inert: all eight pairs compute identically under both. Worth
  unifying eventually. Note that `link-surface` sits at 4.500005:1, which is the binary search
  converging on the threshold by design — but it means that pair has no margin at all.
- **`BUILD_VERSION` is computed at CMake configure time, not build time.** It is the
  cache-busting query on `northtown.css` and `nav.js`, so a plain `cmake --build` after a CSS
  edit reuses the old value and returning visitors may get stale CSS. Reconfigure after
  changing styles, or move it to build time.
- **Contact submissions have no admin view.** They are stored and readable only via the
  database until sub-project 2. No outbound email either — deliberately, because a form that
  silently fails to deliver is worse than one that visibly stores.
- **Robot slugs were cleaned** (`tim-v2-2019`, not `tim-v2-19-1`). All 11 retired URLs return
  a real 301 with a `Location` header, verified at the HTTP layer. If you add a robot, add its
  entry to `content/robots.json` and to `e2e/routes.ts`; if you ever retire a URL, add it to
  `robots::legacy_redirects()`, which is the single table `main()` mounts redirects from.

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
