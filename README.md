# Northtown Robotics

A C++/Wt recreation of [northtownrobotics.com](https://northtownrobotics.com), the public
website of FIRST Team 5098 STING-R (North Kansas City High School), replacing the team's
current GoDaddy Website Builder site.

The site is server-rendered with progressive bootstrap: every route returns real markup on
the first request (crawlable, works with JS disabled), then Wt upgrades the page to its
widget tree in the browser.

## Status

Deployed by publishing a GitHub release: see [Deploying](#deploying). The cutover from GoDaddy
is the first release on a server the domain points at.

## Deploying

The site runs on a server of its own: `docker-compose.yml` is Caddy (ports 80 and 443, its own
certificate) in front of the image `ghcr.io/altainia/northtownrobotics`. **Publishing a release
deploys** (`.github/workflows/deploy.yml`): it builds and pushes the image (tagged `latest`, the
release's tag and the commit), copies `docker-compose.yml` and the `Caddyfile` to the server, then
pulls, restarts and reloads Caddy over SSH. A push to `main` or a pull request only builds the image
(`build.yml`), so a merge never goes live by itself. To release:

    gh release create v1.0.0 --generate-notes

**The server, once.** Docker with the compose plugin; DNS for the domain pointing at it; ports 80
and 443 open. Then, as the account that should own the site's files:

    mkdir -p ~/northtown/data ~/northtown/media/img ~/northtown/caddy
    cd ~/northtown && cp <repo>/.env.example .env   # and edit it

`data/` and `media/` must exist before the first start, owned by that account: the container runs
as their owner, and Docker would otherwise create them as root. The image is public, so the server
needs no `docker login`. The repository's Actions secrets: `SSH_HOST`, `SSH_USER`, `SSH_KEY` (a
private key whose public half is in that account's `authorized_keys`) and `DEPLOY_PATH`
(`/home/<user>/northtown`). The first release starts everything; then create the first account:

    docker compose run --rm northtown /app/northtown --approot /app/data --media-dir /app/media \
      --create-admin <username> --config /app/data/wt_config.xml

It prints a claim link to open on the site. Then copy the photos into `media/` (or upload them
through `/admin/media`), and do the HTTPS check below. **Back up `data/` and `media/`**: nothing in
git can rebuild either (see "Tier-1 content seeds only once" in `CLAUDE.md`).

**The release with people as cards changes the database for the first time.** Its first start
adds an `ordinal` column to the media domain's `alumni` table (the alumni's hand-arranged order
within a year) and stamps the `media` schema at version 2; every other domain stays at its
baseline. The change only adds a column, but **an older image refuses a database stamped above what
it knows** ("from an older development build and must be recreated"), so rolling this release back
means restoring the backup, not only the previous image. **From this release on, that backup is
taken automatically** (below): its first start copies `data/northtown.db` before adding the column.
Check that the site starts (the startup scan fills the new column).

**An upgrade backs the database up itself.** At startup, before the first migration that would
change an existing database, the server copies it with SQLite's `VACUUM INTO` (a consistent
snapshot) to `data/backups/northtown-<YYYY-MM-DD-HHMMSS>-before-<domain>-v<from>-to-v<to>.db`,
mode 0600 (it holds every account and every team record), and prints one line on stderr naming the
file (`docker compose logs northtown`). One copy per start, however many domains migrate; none for a
brand-new database or one already up to date, which is every ordinary start. **If the copy cannot be
made** (disk full, `data/backups/` not writable), nothing is migrated and the server stops with
`fatal: …` naming the path and the cause. **To roll back a release that migrated**: stop the site,
put the backup that release's upgrade wrote back as `data/northtown.db`, and deploy the previous
release. Anything written after the upgrade is lost with it. The copy is of the database alone;
`media/` is backed up as before. **The backups accumulate and are never pruned**: each is a full
copy of the database, so delete old ones by hand once a release has proved itself.

Google sign-in and mail stay off until configured: mail through `.env`, Google in
`data/wt_config.xml` (see their sections below). After changing `.env`, run `docker compose up -d`;
after changing `wt_config.xml`, `docker compose restart northtown`.

**Check at cutover: the app must see HTTPS behind Caddy.** The e2e suite runs over plain HTTP,
so nothing in this repository has exercised it. Behind the TLS-terminating `Caddyfile`, Wt
reports `urlScheme() == "https"` only when `wt_config.template.xml`'s `<trusted-proxy-config>`
recognises Caddy as a trusted proxy and honours `X-Forwarded-Proto`. Two things depend on it,
and both fail silently: the sign-in cookie is set as plain `northtown_session` instead of
`__Host-northtown_session`, without `Secure`, and the browser id cookie as plain
`northtown_browser` instead of `__Host-northtown_browser` (the change-password work's per-browser
id). On the deployed site, sign in over `https://` and check the response's `Set-Cookie` headers
(browser devtools, or `curl -sI`): both cookies must carry `Secure`, and both names must start
with `__Host-`, which is what stops a plain-HTTP response or a sibling subdomain planting a
sign-in. If either does not, fix the
proxy config before going live — see "Note for the `altinf` project" in
`docs/known-issues.md` for the element Wt silently ignores.

**The `Dockerfile` builds and runs.** `docker build -t northtown .`, then:

    docker run -d -p 8080:8080 \
      -v /srv/northtown/data:/app/data \
      -v /srv/northtown/media:/app/media \
      northtown

The container does not run as root. It takes the uid and gid from whoever owns the directory
mounted at `/app/data` and drops to them before the app starts, so `northtown.db`, the media
manifest, uploaded images and task attachments all come back on the host owned by that account
rather than by root — which matters because `media/` is a directory you also provision and edit
by hand. Nothing needs setting up for this: the command above is already correct. Pass
`--user` yourself if you want a specific uid and the container will step aside.

Two consequences worth knowing. A directory that already has content in it is never chowned —
if the uid cannot write it, the container refuses to start and prints the `chown` to run,
rather than booting and failing later on a save that does not save. And a **pre-existing
deployment whose files are already root-owned** needs a one-time `chown -R` to the account that
should own them; the container will tell you if you forget.

The container seeds `<data>/content` from the image on first boot and never touches it again,
so the operator's own edits (made through `/admin`, exported with `--export-content`) are
safe across restarts. Create the first account against the same volumes:

    docker run --rm -v /srv/northtown/data:/app/data -v /srv/northtown/media:/app/media \
      northtown /app/northtown --approot /app/data --media-dir /app/media \
      --create-admin <username> --config /app/wt_config.xml

One thing to know before relying on it: **nothing in the test suites builds or starts the
image**, so it is verified by hand and not by a gate. `docs/known-issues.md` covers that, and
the four defects the first real build turned up. (The container used to run as root, making
everything it wrote into a bind mount root-owned on the host; it now drops to the uid that owns
the data mount.)

**The `Caddyfile` runs too**, and `scripts/verify-deployment.sh` is what checks both artifacts:
it builds the image, stands it up behind a real Caddy using the real `Caddyfile`, and asserts
forty things — the site serves, the container is not running as root, `wt_config.xml` is
the operator's file rather than the image's, the media and attachment blocks carry their
hardened headers, member-gated routes 404 for an anonymous visitor, and a real sign-in
round-trips in a browser.
Run it after touching either deployment file. It is not wired into `ctest` or Playwright, so it
is a gate you run, not one that runs itself.

That last check is the important one: the `Caddyfile`'s CSP was missing `'unsafe-eval'`, which
Wt needs because it evaluates server-sent JavaScript for every UI update — and with it missing,
every page rendered and returned 200 while the entire site was dead to the touch. Every other
check passed in that state — it was the only one that noticed. See `docs/known-issues.md` for what that costs and why it is
unavoidable with Wt.

### Outbound email

Optional. With no `NORTHTOWN_SMTP_HOST` the site runs exactly as it does
without mail: nothing is sent, one line at startup says so, and no screen
changes. That is a supported way to run, not a degraded one.

    NORTHTOWN_SMTP_HOST         smtp.example.org
    NORTHTOWN_SMTP_PORT         587 (default)
    NORTHTOWN_SMTP_USER         (optional; enables PLAIN auth when set)
    NORTHTOWN_SMTP_PASSWORD
    NORTHTOWN_SMTP_FROM         the address mail comes from
    NORTHTOWN_SMTP_ENCRYPTION   starttls (default), tls, or none
    NORTHTOWN_CONTACT_NOTIFY_TO the team address contact digests go to
    NORTHTOWN_CONTACT_DIGEST_AT 07:30 (default), 24-hour local time
    NORTHTOWN_DIGEST_TZ         NORTHTOWN_TIMEZONE, else America/Chicago (default)
    NORTHTOWN_SITE_URL          the site's own https:// origin, no trailing slash

`NORTHTOWN_SITE_URL` is how the site names itself in anything that has to work away from
this browser tab: the links inside outbound mail, and — since sub-project 6 — the absolute
claim URL and its QR code in an account's Manage on `/admin/accounts`. It defaults to
`https://northtownrobotics.com`, so a deployment on any other host must set it or hand people
links to production. **It is the one name in this list that is read from the environment only**
(`std::getenv` in `main.cpp`, not the two-source lookup below); the `NORTHTOWN_SMTP_*`,
`NORTHTOWN_CONTACT_*` and `NORTHTOWN_DIGEST_TZ` settings are the ones with a file fallback.

`NORTHTOWN_CONTACT_MAX_PER_HOUR` is the exception to that pattern, and is not in the list above
on purpose: it exists **for the e2e suite only and must not be set in production**. It
overrides the contact form's per-IP hourly cap (default 5), which the suite needs because all
of its requests come from 127.0.0.1 to one shared server. It is read from the environment
only. A value that is not a whole number from 1 to 10000 warns and falls back to 5, never to
unlimited (or anything large enough to be unlimited in effect), and any override is logged at
startup as test-only.

`NORTHTOWN_SIGNIN_MAX_PER_HOUR` is the same kind of setting, by the same rule, and likewise **e2e
only, never production**: it overrides the sign-in per-address hourly cap (default 100), which the
sign-in form, the forgot-password form and Change password share. The suite signs in from
127.0.0.1 more than a hundred times within the hour. A value that is not a whole number from 1 to
10000 warns and falls back to 100, and any override is logged at startup as test-only. The
per-username cap (10 an hour), the one that stops password guessing, has no override.

Those may equally be set in `wt_config.xml`, as `<property name="NORTHTOWN_SMTP_HOST">`
and so on — the template ships them commented out. The container seeds that file into the data
volume rather than baking it into the image, so an edit survives a restart and needs no rebuild.

**The environment wins where both set the same value.** That keeps a deployment already passing
`-e` flags behaving exactly as it did, and lets the file be the durable store for anyone else.
A blank environment value counts as unset and falls through to the file, so
`-e NORTHTOWN_SMTP_HOST=` cannot silently disable mail while the file plainly configures it.
The seeded file is mode 600, because it may hold the SMTP password.

`NORTHTOWN_SMTP_ENCRYPTION` picks the transport encryption Wt's mail client
uses to talk to the server: `starttls` (the default, and what a real
provider on port 587 expects), `tls` for an implicit-TLS provider on port
465, or `none` for a plain local relay. An unrecognised value falls back to
`starttls` rather than downgrading to `none` — a typo in this setting must
never cost security, only convenience.

**Contact submissions are digested, not forwarded.** One message a day lists
how many arrived and who from, and links to `/admin/inbox`. It never carries
a submission's text or address: the inbox stays the single place those live.

**Task activity is digested too, per member**, at a quarter-hour time each member
picks for themselves — see [Accounts](#accounts). `NORTHTOWN_DIGEST_TZ` is the zone
both digests are scheduled and printed in; `NORTHTOWN_CONTACT_DIGEST_AT` governs
only the contact one.

### The team's time zone

    NORTHTOWN_TIMEZONE          an IANA name, e.g. America/Chicago (no default)

Attendance counts days in the team's own time zone, so a 7 p.m. departure lands on that
evening and not the next morning. It is **required for attendance and has no default**: unset,
or set to a name the zone database does not know, the site starts and serves everything else,
logs one line naming the setting, and every attendance screen and the door terminal's endpoint
refuse until it is fixed. They never fall back to UTC. It is read from the environment and then
`wt_config.xml`, like the mail settings. The task and contact digests use it too when
`NORTHTOWN_DIGEST_TZ` is unset, so a site that sets only this gets one zone everywhere. The
Docker image installs `tzdata` for it; a host build needs the zone database in
`/usr/share/zoneinfo` (Ubuntu's `tzdata` package).

### The door terminal

The attendance terminal (a Raspberry Pi with a numpad, a separate project) talks to
`POST /attendance/terminal` with a key an administrator registers on `/attendance/terminals`
(linked from the admin Overview, admins only). `docs/attendance-terminal-protocol.md` is the
whole contract, written for the terminal's builders. In production `/attendance/*` must reach
the app through Caddy's `reverse_proxy`, never a `file_server` block, or the key check never runs.

`scripts/pretend-kiosk.py` (Python 3, standard library only) is a stand-in terminal for trying the
site without the Pi: register a terminal, save its key to a file, then
`./scripts/pretend-kiosk.py --site http://localhost:9110 --key-file <file>` and type numbers.
It queues offline (`offline` / `online`), types entries in the past (`at "yesterday 18:05" 101`)
and keeps its list of numbers from each reply, as the protocol says the Pi must.

### Team documents' downloads

A team document downloads from `/document/<id>`, a mounted resource that checks, on every
request, that the visitor is signed in and holds `administer_site` or a role the document is
shared with, reading the document's row fresh each time; anyone else gets the site's ordinary
404. The files are in `media/documents/`, stored exactly as uploaded (an SVG is not cleaned), and
every one is sent as a download (`Content-Disposition: attachment`) under the media CSP. In
production **`/document/*` must reach the app through Caddy's `reverse_proxy`, never a
`file_server` block**, exactly as `/attachment/*`, or none of those checks runs; the `Caddyfile`
has its own block for it with the hardened headers forced by `header_down`.

### Signing in with Google

Members can sign in with a Google account linked to their account here; Google never creates an
account. It is **off until `wt_config.xml` names all three of these**, and off is a supported way
to run (no Google control renders and nothing answers but the 404):

    <property name="google-oauth2-client-id">….apps.googleusercontent.com</property>
    <property name="google-oauth2-client-secret">…</property>
    <property name="google-oauth2-redirect-endpoint">https://northtownrobotics.com/oauth2callback</property>

The redirect endpoint must have a path of its own, `/oauth2callback`; an empty path or `/` would put
Wt's callback over the site itself, so the server refuses it and runs with Google off. Startup says
on stderr when Google is off and why. In production **`/oauth2callback` must reach the app through
Caddy's `reverse_proxy`**, never a `file_server` block or a redirect of Caddy's own, or no Google
sign-in ever completes; the `Caddyfile` has its own block for it, forcing the answer uncacheable,
and `scripts/verify-deployment.sh` checks that the app answers it.

Google is also off unless `wt_config.xml`'s `<log-config>` leaves out Wt's `Auth.OidcService` and
keeps debug off for `Http.Client` (the template's `* -debug -*:Auth.OidcService`): those log Google's
answer, the member's Google account id and email with it, which never go in a log. Startup says so
when the rule is missing. The check reads Wt's own logger only: a custom log sink installed in its
place (`WServer::setCustomLogger`) is not checked and must drop those two categories itself.
Everything under `/oauth2callback/` is the site's: `/oauth2callback/finish` is where the browser
that pressed a Google button (and only it, by a short-lived cookie set at the press) is signed in.

Setting it up, once, in the [Google Cloud console](https://console.cloud.google.com/):

1. Create a project (or pick the team's), then open **Google Auth Platform**. Under **Branding**,
   give the app's name and the team's support address; under **Data Access**, the scopes `openid`,
   `email` and `profile` (nothing else is asked for).
2. Under **Audience**, user type External, then **Publish app** (publishing status "In
   production"). While it says "Testing", only the test users listed there can sign in.
3. Under **Clients**, **Create client**: application type Web application, with **Authorized
   redirect URIs** holding exactly the `google-oauth2-redirect-endpoint` above. Copy its client ID
   and secret into `wt_config.xml` (mode 600 already, because of the SMTP password) and restart.
4. **The school's Google Workspace**: Workspace for Education blocks users under 18 from outside
   apps until the school's administrator marks this app trusted (Admin console → Security → Access
   and data control → API controls → Manage third-party app access → configure the app by its client
   ID → Trusted). Until then a student's sign-in is refused by Google with "Access blocked", which
   nothing on this site can change.

Google is only a way in, never a proof: removing the password, and linking or unlinking Google,
each ask for the current password. A Google-only member gains a password only through a coach's
claim link: "Forgot your password?" replaces a password and never adds one (`docs/known-issues.md`, "A
Google-only member gains a password only through a coach", has why). Setting up with a password on that
link replaces Google sign-in; the member can link Google again afterwards in My account.

**Turning Google off later** (removing a setting) deletes no link: each still counts, and turning
Google back on restores it. Meanwhile a Google-only account has no way in; startup prints how many
there are, Manage in `/admin/accounts` shows "Google (off)", and the remedy is a claim link
(`docs/known-issues.md`, "Google turned off with Google-only accounts").

`NORTHTOWN_E2E_GOOGLE_BASE` is the e2e suite's, like `NORTHTOWN_SIGNIN_MAX_PER_HOUR`, and **never
set in production**: it points Google's authorization, token and userinfo endpoints at
`<base>/authorize`, `/token` and `/userinfo`, the suite's fake Google (`e2e/fake-google.ts`), and
the server says so on stderr ("Google endpoints overridden (test-only; must not be set in
production)"). Only an `http://` or `https://` address on `localhost` or `127.0.0.1` is honored;
any other turns Google off, with a line on stderr saying so.

`NORTHTOWN_E2E_LIVE_PERIOD_MS` is test-only too and **never set in production**. Every signed-in
tab with scripts ticks while it is visible, asking the server what changed: every 5 seconds on the
task board and the account list, and every minute elsewhere (`docs/known-issues.md`, "Dynamic
updates"). This variable is a whole number of milliseconds, from 500 to 600000, that caps both
periods, so a test need not wait a minute for the bell. It is honored only alongside
`NORTHTOWN_SIGNIN_MAX_PER_HOUR`, which production never sets; set alone, it is ignored with a
warning. When honored, the server says so on stderr ("… (test-only; must not be set in
production)"); any other value is refused with a warning and the ordinary periods stand. The e2e
suite does not set it: its specs shorten one page's period in the page instead.

## Prerequisites

- Wt 4.15.0 (WPasswordEdit::setTextVisible, the password show/hide toggle, is new in 4.15)
- CMake >= 3.16
- A C++23 compiler: GCC 14 or newer (`std::ranges::to`); the Dockerfile builds with `g++-14`
- [Dart Sass](https://sass-lang.com/dart-sass/) (`sass` on `PATH`)
- libcmark
- libvips 8.15 or newer (`libvips-dev`; uploaded photos are resized with it)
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
every place an image is shown: on each album item, staff and alumni entry (`"alt"`, `"credit"`,
`"decorative"`) and in the top-level `"places"` array for a page section's image, a robot's main
photo or a sponsor's logo (`{"place": "section:<id>", "image": "<key>", "alt": …}`). An image
entry itself carries no description.

**Nothing renders images until you do this.** A place with no words is **drawn as nothing** on
a public page, never bare. A **malformed place** (a `"places"` entry with blank alt text and
`"decorative": false`, or a place key that does not read) is **dropped at startup** —
`media::scan` logs an error line and the site still boots — and until the file is fixed by hand,
every save through `/admin/media` is refused.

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

**The site has never been deployed; a database from an older development build must be
recreated.**

## Accounts

There is no public registration. The first administrator is created from the
command line, and everyone else is created by a coach or admin on
`/admin/accounts` (**+ Create account**). Nobody's password ever passes through someone else's hands:
account creation mints a single-use claim link, and the member chooses their
own password when they open it.

```bash
./build/northtown --approot /tmp/ntr-dev --create-admin coach1
```

This prints a `/claim/<token>` path and exits. Open it on the running site to
choose a password, then sign in at `/members`. The link works **once** and
expires after 7 days; if it lapses, create a new one — an existing username is
refused, so re-run with a different name or press **New claim link (with QR
code)** in that account's **Manage** on `/admin/accounts`.

That button is also the password reset for a member with no confirmed
address, or when mail is unconfigured: a coach or admin hands them a fresh
link out-of-band. On an account that already has a password it reads **New
claim link…** and asks first, naming the account, because whoever holds the
link can set a new password and sign the owner out everywhere (a popup with
JavaScript, `/admin/accounts/<id>/claim-link` without). It is never offered on
your own account, and the server refuses one there: a signed-in coach or admin
changes their own password from **Change** (named "Change password") on My account. A member with a confirmed address can instead ask for a
link themselves — see below. Either way, a new link invalidates any earlier
one, and — like every claim link — it is displayed exactly once, because only
its hash is stored: mint it, hand it over, and if it is lost, mint another.

**A minted link comes with a QR code.** Pressing **New claim link (with QR code)**, confirming
**New claim link…** (or creating an account) shows the link and, beside it, a QR code encoding the
same URL — so a coach can turn the laptop around and the member can scan it
with the phone they will use the site on. It carries no second secret and
grants nothing the link does not; it is the same URL in a form a camera can
read. **The link text is still there and still first on the page** — anyone
using a screen reader, anyone whose camera is broken, and anyone sending the
link to a student who is not in the room reads it exactly as before. Both are
shown together, once.

**Display names.** Opening the claim link, a member also chooses the name the site shows them by:
the **Display name** field below the password holds the name the coach gave, and is kept if left
as it is. A name is at most 40 characters, holds no `@` and nothing invisible, and no two accounts
may share one (case aside); a refused name refuses the whole claim, and the same link works again.
Afterwards a member changes it from **Change** (named "Change display name") in My account's Signing in card (a popup, or
`/account/name` without JavaScript). A coach or admin can always change anyone's from **Change…**
in that account's **Manage**, and every change is listed there under **Name history**. Removing
"Changing their own name" in Manage leaves the name to a coach; the claim page then only says what
the name is, and My account says "Your name can be changed by a coach." A student or mentor may
also be given "Creating, assigning and archiving tasks" in Manage, which lets them create tasks,
assign anyone and archive, as a coach can, but not change the board's settings.

The link shown on that page is an **absolute URL** — `https://host/claim/…`,
not the bare `/claim/…` path it used to print, because a phone scanning a code
needs the host. The host comes from `NORTHTOWN_SITE_URL` (default
`https://northtownrobotics.com`), the same variable the mail layer uses for
its links, so set it if you run this anywhere else or the QR will point at
production. `--create-admin` still prints a bare path on the command line:
that link is being opened by whoever ran the command, on a host they already
know.

The QR is drawn by this project's own encoder (`src/qr/`) straight into the
page as inline SVG. There is no image URL and no file: a claim token is a
complete account takeover, and URLs are the thing reverse proxies log. It is
drawn black on white whatever theme the page is in, because a scanner needs
the contrast that way round.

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

**An email address is optional.** A member can add one on `/members` and
confirm it by following a link; until they do, nothing is sent to it. They can
remove it at any time. Nothing prompts for an address and nothing depends on
having one — password reset without an address is still a coach minting a
claim link, exactly as before (another coach or admin, for a coach's own account).

**A member with a confirmed address can reset their own password.** The
sign-in page offers "Forgot your password?"; the link that arrives sets a new
password through the same `/claim/<token>` page a coach-minted link uses, and
expires in 7 days. The form is shown whenever mail is configured, and it
cannot be otherwise: the visitor is signed out, so nothing knows whether the
username they are about to type has a confirmed address. Submitting a username
that has none looks exactly like submitting one that does — deliberately, or
the form would report which accounts exist — and no mail is sent. A member in
that position still asks a coach for a new claim link. With mail unconfigured,
the form is not shown at all.

**A member who watches tasks can ask for one daily summary by email**, and it is
**off until they turn it on**. The control is on `/members`, under **Task board
notifications**: "Email me a daily summary at", offering every quarter hour of the
day plus "Don't email me" — which is the first option, the stored default, and
where every account stays until its owner changes it. Nobody is opted in by having
confirmed an address: a member confirms one so they can reset their own password,
and turning that into daily mail they never asked for is not the site's decision to
make.

With mail unconfigured, the control is not shown at all — the same rule the email
panel and the forgot-password form follow, since no summary could ever be
delivered. With mail configured but the member's address unconfirmed, the control
*is* shown, with a note saying it needs a confirmed address; the address panel is
right below it. A time chosen in that state is stored and starts working the moment
the address is confirmed. The watch checkboxes above it are always shown: they
drive the in-app notification list and the badge, which need no mail.

The summary lists activity on tasks they watch that they have **not** already read
in the app — everything currently unread, not only what has happened since the last
one, so an entry they ignore is in tomorrow's summary too until they open the task.
A member who keeps up with the notification badge therefore gets no mail at all,
which is the intended outcome and not a fault. Each entry is a time, who acted,
what they did, and the task's title, followed by a link back to that task; **a
comment's text is never in the mail**, because the thread lives behind the members
gate and mail does not. At most ten entries are listed and the rest become "and N
more", though the count in the subject line is the true total. Quarter hours are
what is offered because the sending loop wakes every fifteen minutes, and a finer
setting would promise a punctuality it cannot keep.

The time a member picks is the **earliest** their digest can arrive, not the
expected one. The first tick at or after it sends only if something is unread
right then; a member who is caught up at 07:00 is not mailed at 07:00, and stays
due for the rest of the day, so their summary goes out on the first tick after
something new appears — which may be that evening. That is deliberate: it is
still at most one message a day, and the day's first activity is never held over
until tomorrow. The notification badge remains the real-time channel.

The Members admin list shows whether each account has **no email address**, an
address that is **not confirmed**, or a **confirmed** one — never the address
itself, which is the member's own tier-2 data.

## Administering the site

`/admin` is the tier-1 CMS: the editorial content in `content/*.json` — pages, sections,
robots, sponsors, events — edited on the running site instead of by re-seeding a database.
It is gated on the `administer_site` capability, which `coach` and `admin` hold and
`student`, `parent` and `mentor` do not. **Nobody else gets a sign-in prompt or a 403** —
they get the site's ordinary 404, the same answer the claim page gives an unknown token, so
the surface does not announce itself.

The tab bar is two rows, each one line that scrolls sideways on a phone in its own region: six
top tabs, Overview · Content · Accounts · Terminals · History · Inbox, and, inside any content
screen, the Content row, Pages · Robots · Sponsors · Events · Photos · Media · People · Documents. Content
leads to Pages (Photos for someone who may only upload photos). `admin::admin_screens` in
`src/admin/admin_routes.hpp` is the single table routing and navigation both read, each screen's
`group` naming its row:

| Tab | Path | What it does |
|---|---|---|
| Overview | `/admin` | "Needs attention" tiles, each a count linking to its own page (below), the last five changes, and, for the Admin role only, **Export the text** |
| Pages | `/admin/pages` | The pages in menu order: drag a row, or its Move up / Move down, to set the main navigation's order (a coach any page, a drafter only a page Not on site). Each page's metadata and sections, saved as a draft; Preview, Publish and Unpublish |
| Robots | `/admin/robots` | Robot entries and each robot's gallery, saved as a draft; Preview, Publish and Unpublish |
| Sponsors | `/admin/sponsors` | A table per tier, in the order the sponsors page shows them: drag a row, or its Move up / Move down, to set the order within its tier, live at once (a coach any sponsor, a drafter only one Not on site). Each sponsor's name, tier, website and logo, saved as a draft; Preview, Publish and Unpublish |
| Events | `/admin/events` | Event entries, saved as a draft; Preview, Publish and Unpublish |
| Photos | `/admin/photos` | The photo tray: photos uploaded without alt text, waiting for a draft to use them |
| Media | `/admin/media` | The image library: search, filters, sort, each image's popup with where it is used, **Replace file…** and **Delete…**, and image upload; links to `/admin/media/tasks` for every file attached to a task |
| People | `/admin/media/people` | Staff and alumni as cards, each opening a popup with that person's fields, photo, Position, Publish and Delete; drag a card to reorder |
| Documents | `/admin/documents` | Team documents under headings: add, edit, delete, and move a document with Move up / Move down or by dragging (across headings too); each heading folds by its bar and moves, documents and all, by Move up / Move down or by dragging its grip; who can open each is chosen with a switch per role, and **All** / **None** with JavaScript. Coaches and admins |
| Accounts | `/admin/accounts` | Every account: search, role filters, **+ Create account**, and **Manage** for the display name (**Change…**, never on your own) and its **Name history**, the role, attendance number, the attendance editing grant, the two drafting grants, "Changing their own name" and, for a student or mentor, "Creating, assigning and archiving tasks", a new claim link and its QR (asking first for an account already set up, never on your own), and deleting the account. `manage_users` only (coaches and admins) |
| Terminals | `/attendance/terminals` | The door terminals and their refused entries. Admins by role only |
| History | `/admin/history` | Every recorded change, with Revert — or Restore, if the content was deleted |
| Inbox | `/admin/inbox` | Contact form submissions: list, view, mark handled, delete. The tab shows a count badge of unhandled messages |

**The page editor** shows each section as a bar (its heading as typed, else its type and "no
heading", with "section 2 of 5" read aloud) that opens and closes on a press. Move a section with
the First, Move earlier, Move later and Last buttons inside it, or drag its bar (a mouse or pen after
a short movement, a long press on a phone; Escape cancels). A drag that finds the list changed since
it was shown is refused and put back. Every field has a circled **?** beside its label: press it, hover
it or focus it for what the field is for.

The overview's tiles appear only when there is something to do: unhandled messages, missing
images, unlisted files, unused images, NEEDS-INPUT markers, problems with the image list, and
refused terminal entries in the last 7 days. Each list is a page of its own,
`/admin/worklists/missing`, `unlisted`, `unused`, `needs-input` and `problems`, with its review
popups; "Needs input" lists each marker with a link to its editor. With none, the overview says
"Nothing needs attention right now." Without JavaScript, Accounts' popups are pages:
`/admin/accounts/new`, `/admin/accounts/<id>` and `/admin/accounts/<id>/delete`.
The overview also has **Drafts waiting for review** when any page, robot, sponsor or event has a saved
draft, listing each at `/admin/worklists/drafts` with a link to its editor.

### Staff and alumni

Saving a person whose photo changed asks first ("Save <name>'s changes?"), offering to delete the
previous photo, or photos replaced before saving, when nothing else on the site uses them; deleting a
person offers "Also delete their photo" the same way.

`/admin/media/people` shows each person as a card: their photo (or a placeholder) and their name,
"Not on site" when unpublished. **Staff** are one grid in their order on the site; **alumni** a grid
per graduation year, newest first, "No year" last. A card opens a popup holding that person alone:
their fields and photo with Save, **Publish** / **Unpublish**, **Delete…** (the takedown, asked
first), and a **Position** block ("Position 3 of 7 — after …, before …") with First, Move earlier,
Move later and Last, each saved at once without touching what is typed. Drag a card to move it
(a mouse or pen after a short movement, or a long press on a phone; Escape cancels): a coach
anywhere in Staff, an alumnus only within their year, since each year is its own grid. Changing an
alumnus's year moves them to the end of that year's group, and the public Alumni section follows
the same order. Without JavaScript each card is a link to the person's own page,
`/admin/media/people/staff/<n>` or `/admin/media/people/alumni/<n>` (n their place in the manifest),
with the same fields, the four moves as buttons and Delete asked in place; a page left open while
someone else changed the list refuses its post with "This list changed since the page was opened."

In the Media library, an image's **Used in** links open the editor at the place that uses it (a
page's section or gallery, a robot's photo or gallery, a sponsor's logo, a person's card), scrolled
there and briefly outlined; an album shown in several galleries has one link per gallery.

### Drafts, and letting students work on the site

Every change to a page, robot, sponsor or event is **saved as you go** into your own private copy:
the bar at the bottom of the editor says "Saving…" and then "All changes saved", leaving the editor asks
nothing, and reopening it shows your changes with "Your changes from <when> aren't submitted yet."
Nobody else sees them. **Submit for review** hands them to the item's shared **draft** without changing
the public page; **Preview** shows the page as it will look with your changes (the drafts list's Preview,
and the editor's banner, show the submitted draft); **Publish…** (coaches and admins only) asks once,
lists any `NEEDS-INPUT` text a visitor will not see, and puts your changes, or the submitted draft, live.
**Discard my changes…** throws your own changes away and **Discard draft…** the shared draft.
A new page, robot, sponsor or event starts **Not on site** (a new robot, sponsor or event has no draft
until its first Submit for review); **Unpublish…** takes a live one off the site and keeps it. A robot's
preview is its page, a sponsor's the whole sponsors section and an event's the whole schedule, each
with the changes drawn in place.

**Granting a student.** On `/admin/accounts`, open the student's **Manage** and use one of the two
grants (uploading is offered on student, mentor and parent accounts; drafting on student and mentor accounts only, so a parent may upload photos but never draft; a coach or admin already has both):

- **Allow uploading photos** — the Photos tab only: they can upload photos to the tray, see
  everyone's, and delete their own while no draft uses them. Nothing they upload is on the site.
- **Allow drafting site content** — includes uploading photos, and adds Pages, Robots, Sponsors and
  Events: they can edit any page, robot, sponsor or event and save a draft, start a new one, place tray
  photos (writing each photo's alt text where it
  is used), add photos to a gallery's album, and preview. They cannot publish, unpublish or delete,
  and see none of the inbox, People, Accounts, History or the media list.

The same row removes a grant. A coach publishes what a student drafted; a tray photo goes into the
image list, under a neutral key such as `photo.2026-12-01-3`, only when a draft using it is published.

**Reviewing a draft.** Each Submit for review is kept as a numbered submission. A coach or admin sees
what a draft changes at `/admin/<pages/<slug>|robots/<id>|sponsors/<id>|events/<id>>/changes` (the
editor's banner, the drafts list and the Publish question link to it): changed words marked inline, and a
card for each changed image or album photo. `/changes/draft` is the shared draft against the live site and
`/changes/submission/<n>` is one past submission. A student's or mentor's Submit for review also opens a
**Site review** task on the task board (named "Review: <item>"), and every coach on the board is watching
it and gets a "review submitted" notification. The task is locked to its draft ("This review moves with
its draft."): it moves through the board's columns by itself and cannot be edited or archived by hand.
On the review, **Comment on this change** (in a submission's changes view) starts a comment on the task that links
back to that change, and **Send back** asks the drafter for more work with a note. **Publish…** or
**Discard draft…** closes the review (archived as "Published" or "Draft discarded"). A coach's own
Submit for review makes no review task.

**Media and Inbox edit tier-2 data — real people's names, emails and photographs — so unlike
the tier-1 screens above, neither one gets a revision history.** There is nothing to revert to:
`media::scan` reconciles the whole store against `media/manifest.json` on every restart, and
that reconciliation, not `/admin/history`, is what makes an edit or a takedown durable.

### Uploading an image

`/admin/media` is a library of every image the site can show: thumbnails, newest first, with a
search (by key, file name, or the words of any place that uses the image), filters (In albums, On
pages, Robots & sponsors, Not used) and a sort. Each opens to its details, where it is used (each place
with its words and a link to its editor), **Replace file…** and **Delete…**. It edits files, not words:
an image has no words of its own, each place that shows it is described there, and an album photo's
caption, words and order are changed in the album editor of the page or robot that shows the album,
then published. **+ Add an image** opens the upload form:

- **The key** identifies the asset — the same key `content/*.json` or `media/manifest.json`
  references it by. Uploading against an existing key replaces that asset's file; the key is
  never taken from the uploaded filename.
- **No alt text is asked** at upload time: the page section, robot, sponsor, album entry or person
  that shows the image asks for its own words.
- **JPEG, PNG, WebP or SVG.** Type is checked by magic bytes, never by file extension or the
  browser's claimed content type — a `.png` that isn't actually a PNG is refused. An SVG (1 MB at
  most) is rebuilt by the site's own allow-list; `docs/known-issues.md` has why.
- **A photo straight off a camera is fine**: up to 40 MB is accepted, and anything over 2400 pixels
  on its long side is scaled down (turned upright from the camera's orientation and converted to
  sRGB) before it is stored, which must then be 8 MB or less.
- **Every camera detail is stripped** — GPS coordinates, timestamps, camera make/model/serial,
  all of it. `docs/known-issues.md` has the detail.
- **Uploading needs JavaScript.** It's the one admin flow that does, and the screen says so
  (`#upload-nojs`) with the manual alternative: drop the file in `media/img/` and add the
  matching line to `media/manifest.json` by hand — the site only re-reads the manifest when it
  restarts, or the next time something is saved through `/admin/media` or `/admin/media/people`,
  so a hand edit will not show up until one of those happens.

### `media/manifest.json` — the CMS and hand-editing coexist

Editing `media/manifest.json` by hand still works exactly as described
[above](#media-is-not-in-this-repository): a restart's scan reconciles the database against
whatever the file says, and so does the rescan every successful save from `/admin/media` or
`/admin/media/people` runs — a hand edit does not need a restart to take effect, only one of
those two triggers. The CMS does not disable hand-editing.

What the CMS adds is a guard, not a lock: every save from `/admin/media` or
`/admin/media/people` re-reads the manifest file first and compares it, whole-file, against
what the screen loaded. **If it changed underneath — a hand edit landed while the screen was
open, or another admin saved first — the CMS refuses the save and says so**, rather than
silently overwriting the hand edit or trying to merge it. Reload the screen and reapply your
change.

**What the CMS does not preserve is formatting.** Every save it makes re-emits the *whole*
manifest through its own pretty-printer, with its own key order. Whatever formatting a hand
edit used — comments are not valid JSON anyway, but reordered keys, different indentation,
whatever — is gone the next time anyone saves through the CMS, whether or not that save
touched the part you hand-edited.

### `media/backups/`

Every successful manifest write backs up the file it's about to replace to
`media/backups/manifest-<timestamp>.json` first. It's inside the gitignored `media/` store, on
the same side of the privacy boundary as the manifest itself — a backup is a full copy of every
staff contact and alumni entry. **Deleting a person from `/admin/media/people` purges the
entire `backups/` directory as part of the takedown**, not only backups that mention that
person: a takedown is meant to be complete, and a scrub that tried to be selective about which
backups to keep is one missed field away from an incomplete one with nothing to make the
failure visible. That means deleting one person also discards the rollback for any other
unrelated edit made recently. See `docs/known-issues.md` for the full tradeoff.

**Unpublished pages are previewable at their normal URL** by anyone holding
`administer_site` — `/schedule` and `/alumni` ship `published: false` and are visible to a
coach at exactly those paths, under a draft banner, while everyone else gets a 404. The
banner, not the HTTP status, is what marks the page as unpublished: the route is genuinely
valid for that viewer, so it returns 200.

**Every save records a snapshot** of the whole entity before the change, in the same JSON
shape the fixtures use, attributed to the actor by id only. That is what `/admin/history`
renders and what Revert restores.

**Deleting is undoable too.** A deleted page, robot, sponsor or event still has its history,
and those rows carry a **Restore** button that brings it back under the same id it had — a
page with its sections intact. The one thing that can stop a restore is its web address: if
other content took that address after the deletion, rename that content first. Read
[`docs/known-issues.md`](docs/known-issues.md) for what history still does *not* cover —
concurrent edits are last-write-wins.

### Reviewing and removing task attachments

`/admin/media/tasks` lists **every file attached to any task on the board**, newest first —
photographs, drawings and documents alike. Each row shows the image itself as a thumbnail (a
download link for anything that is not an image), its alt text in full, the filename, the size,
who uploaded it, when, and a link to the task it is attached to. It is reached from
`/admin/media`, not from the sub-nav: like `/admin/media/people` it has no screen row of its
own, and it edits tier-2 data — photographs of students, and the captions describing them — so
like that screen it has no revision history.

Four things are worth knowing before using it:

- **Who reaches it.** `/admin/media/tasks` is inside `/admin`, so it needs `administer_site`
  like every other admin screen, and everyone else gets the site's ordinary 404. The **Remove**
  button needs `manage_tasks` on top of that. Today `coach` and `admin` hold both and nobody
  else holds either; no board setting on `/tasks/settings` can grant a removal.
- **Archived tasks are included, and marked.** An archived task is read-only everywhere else on
  the site — nothing can be added to it or changed on it — but archived tasks are where the
  oldest photographs are, and a takedown request does not care that the work finished. This
  screen is the one place that exception is made, and it is made per removal rather than by
  unfreezing archived tasks generally. Rows on an archived task carry a plain "— Archived"
  marker in words, next to the task link.
- **Removal is permanent.** It deletes the database row *and* the file on disk, together. There
  is no unpublish and no soft delete — unlike a person on `/admin/media/people`, who can be
  unpublished instead of deleted, and unlike a deleted comment, whose row survives and keeps its
  place in the thread. Afterwards the task's own timeline is
  the only surviving record that the file ever existed: it gains an "Attachment removed" entry
  naming the filename, and the reason if one was given. So **Remove** only opens a confirm step;
  a second, separate press is what actually removes anything, and there is an optional
  free-text reason field on that step.
- **It is unpaged.** Every attachment on the board is on the one screen, exactly as
  `/admin/media` lists every asset. See [`docs/known-issues.md`](docs/known-issues.md) for the
  row count at which that stops being reasonable, and for what this screen deliberately does
  not do.

## Using the task board

`/tasks` is a kanban-style board for the team's own work — not editorial content, and not
part of the tier-1/tier-2 content model above. It is gated on the `use_task_board`
capability, which `student`, `mentor`, `coach` and `admin` all hold and `parent` does not.
**Nobody else gets a sign-in prompt or a 403** — same rule as `/admin`: an unprivileged or
signed-out visitor gets the site's ordinary 404, so the surface does not announce itself.

One shell (`tasks::tasks_shell`, `src/tasks/tasks_routes.hpp` is the single table routing and
the sub-nav both read). The sub-nav is Board · Timeline · Archive · Settings (Settings for
`manage_tasks` only):

| Screen | Path | What it does | Who reaches it |
|---|---|---|---|
| Board | `/tasks` | Four columns (To do, In progress, Review, Done); **+ New task** and each column's **+ Add**, in a popup (or `/tasks/new[/<status>]` without JavaScript); filters All / Mine / Unassigned and Type (`/tasks/mine`, `/tasks/unassigned`, `/tasks/type/<id>`, combined as `/tasks/mine/type/<id>`); click a card's title to open the task in a quick look over the board, or move a card with its **⋯** | Everyone with `use_task_board`; creating needs `manage_tasks` or the task grant (below) |
| Timeline | `/tasks/timeline` | Dated tasks as a Gantt-style table, one row per task | Everyone with `use_task_board` |
| Archive | `/tasks/archive` | The archived tasks, each linking to its own editor | Everyone with `use_task_board` |
| Task | `/tasks/<id>` | Title, description (Markdown, with a formatting toolbar and Write / Preview) and the Activity feed (comments, history and attachments in time order) beside a panel of Status, type, dates, assignees, blockers and watchers; one **Save changes** bar; **Archive this task…** in the **⋯** menu (or `/tasks/<id>/archive`) | Everyone with `use_task_board` |
| Settings | `/tasks/settings` | What members may do (five toggles), the largest task attachment (MB), task types (add, rename, recolor, delete — in a popup, or `/tasks/settings/types/new`, `/tasks/settings/types/<id>` and `/tasks/settings/types/<id>/delete` without JavaScript), and the settings change log | `manage_tasks` only — coaches and admins |

**Notifications are a page of their own, `/notifications`**, outside the task board's shell and
its sub-nav, open to the same people (`use_task_board`, the ordinary 404 for anyone else): your
notifications grouped by task, each with Mark read or Mark unread, Mark all as read, Show read
notifications, and Show older notifications (`/notifications/before/<id>` without JavaScript). The
bell's **View all notifications** leads there, and the bell holds the one unread count. The old
`/tasks/notifications` addresses redirect to the new ones.

**Archiving puts a task away and freezes it.** A coach, or a student or mentor holding the task
grant (below), archives from the task's own page (**Archive this task…** in its **⋯** menu), which removes it from the board and the timeline and lists
it on `/tasks/archive` — where every member can find it, because watching a card vanish with
nowhere to look is worse than the write being restricted. Archiving takes an optional reason,
posted as an ordinary comment by the archiver immediately before the task closes.

An archived task is **read-only**: its details, assignees, comments and attachments all stop
changing, for a coach as much as for a member. It still opens and still reads in full — the
conversation is usually the point of going back to one — but the only write left on the task
itself is Unarchive, on the same button, which puts it back. **The one exception is a takedown**:
an attachment on an archived task can still be removed, from `/admin/media/tasks` and only from
there. See [Reviewing and removing task
attachments](#reviewing-and-removing-task-attachments). Watching stays available, so you can ask to be told if
that happens. `docs/known-issues.md` covers what the freeze does not cover, and why.

**Settings is the one screen a member may not reach**, the same way most of `/admin` is
closed to everyone but a coach: the sub-nav simply omits the link for a member, and the route
itself refuses with the site's 404 if they open it directly, so a hidden link is never the
only thing standing between a member and the screen. Coaches govern member authority through
the five toggles on that screen — moving cards between columns, self-assigning to an
unassigned or already-assigned task, abandoning an assignment, and editing a task's own
details — each one independent, and none of them ever grants `manage_tasks` itself: creating
tasks, editing anyone's assignments, archiving, and managing task types stay coach-only no
matter how the toggles are set.

**The task grant.** A coach or admin may give one student or mentor "Creating, assigning and
archiving tasks" in that account's **Manage** on `/admin/accounts` (a team captain, say). Its holder
creates tasks (**+ New task**, **+ Add**), assigns and unassigns anyone, edits any task's details and
archives and unarchives, whatever the toggles say, but never reaches Settings or removes an
attachment. A role change to anything but student or mentor clears it, and a press made after the
grant went is refused and redraws the board without the create buttons.

**A contended move or save is refused, not merged.** Every task carries a version number, and
moving a card or saving the editor checks it before writing. If someone else changed the same
task first, the board or the editor says so and re-reads the current state rather than
silently overwriting it — see `docs/known-issues.md` for the detail on what that message says
in each case.

**A task can be marked as blocked by another task.** On `/tasks/<id>`, the side panel's "Blocked
by" lists every task blocking this one and its status (a finished one struck through); choose a
task from **Add a blocker** and press **Add blocker**, and **Remove** beside a listed blocker clears that link.
Both controls need `edit_details` on this task, and vanish entirely without it; if the task is
archived they stay visible but disabled, the same freeze that greys out the rest of the editor
(the assignee checkboxes included) rather than hiding it. **Blocking is advisory, not
enforcement**: a blocked
task can still be moved, edited, assigned and archived like any other — nothing on the board
refuses a move because a card is blocked. A blocked card shows an "N blockers" badge and a
warning-coloured border, and a card holding others up shows "Holding up N tasks"; **the badge clears on its own** once every blocker on it reaches Done or
is archived, with no action needed on the blocked task itself, and it reappears if a blocker is
reopened. Whoever is watching a task is told, through the ordinary notification path, both when
it becomes blocked and when it becomes unblocked.

**A card's title opens a quick look.** A plain click on it shows the task in a popup over the
board, the task page's own editor (the same fields, Activity and permissions) with an **Open full
page** link, so a move or a comment needs no trip away and back. Closing it asks before discarding
anything typed and not saved; saving, a status change or posting a comment settles it. Links inside
it open in a new tab, and it leaves no entry in the browser's history, so Back leaves the board. A
modified click, a new tab, a bookmark or a browser without scripts still goes to `/tasks/<id>`.

## Comments, watching, notifications and attachments

Opening a task (`/tasks/<id>`) shows its **Activity**: comments, the task's history in words,
and each attachment at its upload time, in one feed below the title and description, with the
comment box (and **Attach a file** inside it) at the end — the same widget renders all of it. Anyone with `use_task_board` can post a comment or
attach a file; editing or deleting a comment is restricted to its author or a coach the same way
the rest of the editor's permission toggles work.

**Watching decides who gets notified**, not who can see a task — everyone with `use_task_board`
can already open any task. A member watches a task when:

- they created it, or were assigned to it, and their own preference allows it (see below);
- they post a comment on it themselves;
- someone `@mentions` them in a comment on it, **even if they had explicitly stopped watching.**

That last point is deliberate: an explicit unwatch is sticky against ordinary
activity — it survives being auto-watched again by a later assignment — but a mention is a
direct address to that person specifically, and a mention that could not reach an unwatched
member would be a control that silently does nothing. Explicitly watching or unwatching is a
toggle at the top of the task's page ("Watch" / "Watching ✓"); the two auto-watch
triggers — task creation and being assigned — are each governed by their own toggle on the
member's own **Task board notifications** card on My account (`/members`), on by default for both
and independent of each other, so a member can be notified about tasks they create without
being notified about every one they're added to, or the reverse.

That same panel is where a member turns on the **daily email summary** of what they have not
read on the tasks they watch — off by default, at a quarter-hour time of their choosing, and
described under [Accounts](#accounts). It needs a confirmed address and configured mail; the
in-app badge needs neither and is the only channel that is real-time.

**Mentions use a person's display name, not their username** — type `@` followed by their name
as it appears on the board (`@Alice Nguyen`), not a handle. With JavaScript, typing `@` and the
start of any part of a name (or the name with its spaces left out: `@alexst` for Alex Steele) lists up
to eight matching board members under the cursor (Up and Down, then Enter or Tab, or a click; Escape
closes the list) in the comment box, a comment's edit and the archive reason; choosing one types `@Name`
for you. An `@` typed in front of a name already in the text lists that name, and choosing it leaves the
rest of the text as it was. The list only types: who is mentioned is still
worked out by the server when the comment is posted. This is deliberate, not a missing
feature: the roster that mentions are matched against already exposes id and display name only,
and building a `@username` affordance would mean handing every member on the task board the site's
complete login-name roster — the same account-privacy line sub-project 2 drew when it decided
usernames stay unlisted. Every posted comment renders a "Mentioned: …" line naming who it
reached, which is also the only feedback a mistyped name gets: a name that doesn't match any
current roster entry resolves to nobody, silently, with no error and no row written — the
absent line is the tell. `docs/known-issues.md` has more on both mentions and notifications,
including a real scale ceiling in how unread counts are computed and a couple of narrow windows
where a notification does not arrive even though the watch that should have produced it does
exist.

**Attaching a file needs JavaScript**, the same as `/admin/media`'s image upload, and for the
same reason — see [Uploading an image](#uploading-an-image) above. Attachments land in
`media/tasks/`, a second directory alongside `media/img/` and `media/manifest.json` — outside
git, like the rest of `media/`, and provisioned the same way: nothing creates it until the first
attachment is uploaded.

**What may be attached.** An image — JPEG, PNG, WebP or SVG, decided by its bytes, never its
name — is handled exactly as a site image upload is, by the same code: up to 40 MB received,
every camera detail stripped, a photo shrunk and stored at no more than 8 MB, and an SVG rebuilt
by the site's allow-list (what that removed is said on the new attachment's row, "Removed from the
SVG: …"). Any other file must be PDF, Word, Excel, PowerPoint, CSV, Text, STEP, STL or F3D, and is stored as it is, up to
**Largest task attachment (MB)** in Board settings' Attachments card (`/tasks/settings`, default
40). That setting runs from 1 to this server's ceiling, shown beside the field: `max-request-size`
in `wt_config.xml` (51200 KB, 50 MB, in `wt_config.template.xml`) less 2 MB for the request's other
parts, so 48 MB. A larger file is refused with "This file is larger than the board's limit of N MB."

**To raise the ceiling**, raise `<max-request-size>` (in KB) in the data volume's
`wt_config.xml` and restart: the site reads the running server's value, so Board settings then
offers the higher limit. The `Caddyfile` sets no body limit on the requests an upload is posted in (its only
`request_body` cap is the door terminal's), so nothing else needs changing there; a proxy in front
of Caddy with its own body limit (nginx's `client_max_body_size`, say) must be raised too, or it
refuses the upload before the site can say why.

Unlike an uploaded site image, **alt text on a task attachment is
optional**: a task attachment is a working file between teammates, not public-facing content,
so it does not go through the accessibility gate that refuses to start the server over an
empty-alt manifest asset. A member who can't see an attached photograph gets its filename,
uploader and upload date instead of its contents — real, and recorded in
`docs/known-issues.md` rather than fixed, deliberately not a precedent for loosening the media
manifest's own gate.

**Nothing on a task removes an attachment once it has uploaded** — there is no per-file Delete in
the thread, for the uploader or for anybody else. Removal happens on one screen only,
`/admin/media/tasks`, where a coach can find any file on the board and take it down; see
[Reviewing and removing task attachments](#reviewing-and-removing-task-attachments). That is
also the only place the archived-task freeze is lifted.

## Attendance

Students sign in and out at the door by typing their attendance number (their six-digit school ID) on the terminal (see
[The door terminal](#the-door-terminal)); the site records each entry against whoever held that
number at the time it was typed, and works out visits from the raw entries every time it shows
them. Nothing about a visit is stored, so a late entry or a correction simply changes the next
view. It needs `NORTHTOWN_TIMEZONE` (see [The team's time zone](#the-teams-time-zone)).

- **Numbers** are assigned in each student account's **Manage** on `/admin/accounts`, by a coach
  or admin holding the per-person **attendance editing** grant (an admin gives it, in the same
  Manage, to a coach or admin — admins do not hold it implicitly). The Accounts table shows each
  student's number, and for each coach and admin whether they "Can correct" or are "View only". The number is the student's school ID: exactly six digits, leading zeros kept; a number
  already taken is refused, naming who holds it. Only student accounts get one.
- **Coaches and admins** see the **Attendance** member link: a table of every student with
  entries in a date range (the current school year, 1 August to 31 July, by default) with total
  hours, days attended and days with unknown hours, sortable, each name linking to that
  student's record; and **Team by day**, how many came each day and the average by weekday.
- **A student** sees their own record from the same link, and nobody else's. Mentors and
  parents see none.
- **A day with an arrival and no departure by midnight is a forgotten sign-out**: it counts as a
  day attended, adds no hours ("unknown hours"), and is never guessed at. The student's bell
  then shows an **Attendance** notice, "You didn't sign out on Wednesday, November 25. Ask a coach
  to add your departure time.", linking to that day on their record; it goes once they view the
  day there, or once a coach's correction fixes it.
- **A student's record** leads with their totals and a calendar of the school year, one square
  per day shaded by hours, with the day-by-day text collapsed below it; **Team by day** leads with
  a bar chart the same way. Every date and time follows the member's **Dates and times** setting
  on My account (`/members`; 12- or 24-hour; month, day or year first, or matching the browser).
- **Corrections**, for a holder of the grant, are on each student's record: **Correct this day**
  opens a popup (a page of its own without JavaScript) to add a missing sign-in or sign-out, or set
  one aside with a reason, showing what the day becomes first; "Add a missing day" does the same
  for a day not listed. Nothing the terminal
  sent is ever edited or deleted, and every correction is in the record's log of who, when and
  why. Deleting an account deletes all of that person's attendance with it.

- **Schedules and lettering** (`/attendance/schedules`, the **Schedules** tab beside Team by day,
  for coaches and admins) set the meetings a student is measured against for their letter. A
  schedule has a name, a threshold (80% unless changed) and its meetings, added one at a time or by
  a pattern (weekdays, a time and a date range, counted before anything is added, skipping a date
  that would overlap a meeting already there); students are assigned with the date they are
  measured from. A student's credit for a meeting is the time their visits overlap it, so a late
  arrival or early departure counts for part of it, and a forgotten sign-out counts 0 until a coach
  corrects it. A schedule's page has two tabs. **Students** (the default) opens with **At risk**,
  a fold whose summary counts each standing present and which is drawn open only when someone is
  Close: every assigned student with what each has so far, the best they can still reach, what they
  need of the meetings left and their standing, then the students table and Assign. **Dates**
  (`/attendance/schedules/<id>/dates`) holds the meetings a month at a time, the current month (and
  the next, when the coming week reaches it) drawn open, with today's meeting marked "Today" or a
  "Today — no meeting" row in its place. The standings say only whether a student met the
  attendance requirement, never whether they lettered, since a letter weighs more than attendance:
  No meetings, Can't reach, Close, On track, **Met** (already banked enough, before the schedule
  ends too; a solid green pill) and, once it has ended, **Not met**. A coach sees each schedule's card, with a chart and the recent meetings (each with
  **Correct…**), on the student's record; the student finds the same figures, with no standing,
  only by opening **Lettering requirements** at the foot of their own record, closed on every visit.
  Nothing is mailed or put in the bell. **The release that adds schedules is the attendance
  domain's first migration**: its first start backs up `data/northtown.db` and stamps `attendance`
  at version 2, so rolling back means restoring that backup (see Deploying).

  **Extra credit** is time outside meetings that still counts: a coach adds a window (a day, a
  start and an end, on the same day) with **Add extra credit…** on a schedule's Dates tab
  (`/attendance/schedules/<id>/extra/new`, and `/extra/<eid>` to edit it, without JavaScript),
  where it is listed among the meetings tagged "Extra credit". Once a window has ended, each
  student measured from its day or earlier is credited the time their visits overlap it, less any
  time inside one of that day's meetings (a window wholly inside one is refused, and one a later
  meeting covers says "Inside a meeting: adds nothing"); time shared by two windows counts once. The
  credit is added to what a student has, never to the scheduled time, so it can lift a standing but
  never lowers one, and the card says "Includes … of extra credit." with each window's row. The
  release that adds it stamps `attendance` at version 3, with its own backup.

`docs/known-issues.md` (under Attendance) has the behaviours worth knowing in advance.

## Test

```bash
ctest --test-dir build --output-on-failure
cd e2e && npm ci && npx playwright install chromium webkit && npm test
```

WebKit runs only the board drag spec (the `webkit-iphone` project), as the nearest automatic
stand-in for an iPhone; on a fresh machine it also needs its system libraries
(`sudo npx playwright install-deps webkit`).

`ctest` runs every Catch2 suite — including account creation, claim-link
redemption, sign-in, and role changes (`tests/test_user_db.cpp` and friends) —
plus the CSS contrast gate (`tests/js/test_contrast.mjs`). The e2e suite
(`npm test`, Playwright) drives every route, checks the 11 legacy robot-URL
redirects, exercises the claim and sign-in flows and My account (`e2e/specs/members.spec.ts`)
and the account table and its Manage popup (`e2e/specs/accounts.spec.ts`), and runs axe-core
accessibility scans — with no rule-tag filter — across the whole site, signed-in states
included.

**How a run is ordered.** One server (port 9120) and one database serve every worker, eight of
them (`workers` in `playwright.config.ts`). Playwright runs the projects in three phases: `setup`
(the fixture groups tagged `@setup`, today the accessibility state sweep's and `admin.spec.ts`'s,
which provision accounts that other workers of the same file need at once), then `long` and
`main` (every spec, in parallel; `long` is the files named in `LONG_SPECS`, listed first so that
their queues are handed out first) beside `webkit-iphone` (listed before `main` for the same
reason), then `serial-after-all`, which waits for `long` and `main` (not for
`webkit-iphone`). A failed `setup` test skips
everything after it, so such a run fails in its first minute. A spec file's tests run one after
another in one worker unless the file says otherwise, so a long file is the run's floor: the state
sweep is split into lanes (`a11y-states.spec.ts`, `Lane`), and two parts of `admin.spec.ts`'s
editing cycle run apart from the rest of that file, each its own worker's queue. The server is not
what limits the run: with eight workers it averages about 6 to 16% of one core and the machine stays
over 90% idle, and a request takes as long with eight workers as with three.

**Running one file.** Name it and give no `--project`: `npx playwright test specs/members.spec.ts`
runs it in whichever project holds it. `--project=main` no longer finds the eight files in
`LONG_SPECS` (`a11y-states`, `admin`, `tasks`, `google-sign-in`, `no-sideways-scroll`,
`page-drafts`, `sign-out-elsewhere`, `accounts`), which are in `long`; a drag spec named without a
project also runs a second time in `webkit-iphone`. A dependency project always runs in full, whatever
file or `-g` was named, so any targeted run runs all of `setup` first (both fixtures, about a
minute). Only `a11y-states.spec.ts` and `admin.spec.ts` need it, for the accounts and saved
sessions their fixtures make; any other file in `specs/` can skip it with `--no-deps`:
`npx playwright test specs/members.spec.ts --no-deps`. A file in `serial-after-all/` cannot be run
on its own: naming it runs `setup`, `long` and `main` in full first (its empty-inbox and
empty-documents scans sign in through the state sweep fixture's saved sessions, and are meant to
run after everything else), and with `--no-deps` those two fail at once on the missing session
file. Run them with `npm test`.

`npm test` first type-checks every e2e file (`npm run typecheck`, `tsc --noEmit`) and stops in
seconds on a type error. Playwright itself strips the types without checking them, so a bare
`npx playwright test` skips that step.

**The suite's accounts.** A claim link works exactly once and spec files run in separate workers
against one shared server, so each spec file that needs an administrator bootstraps its own with
`--create-admin` in `playwright.config.ts`'s `webServer` command (`e2e-admin`, `e2e-cms-admin`,
`e2e-tasks-admin`, `e2e-a11y-admin`, `e2e-attendance-admin`, `e2e-attendance-views-admin`, and
`e2e-accounts-admin` for `accounts.spec.ts`, the only one that needs an admin by role for the
attendance grant; `glance-empty.spec.ts` starts a server of its own, with `e2e-glance-admin`).
The coaches, students and mentors the specs sign in as are created through
`/admin/accounts` by those admins, with the helpers in `e2e/accounts.ts` (create, find, open
Manage, delete — through the no-JavaScript pages, so there is no popup to wait for).
`tasks.spec.ts` also creates `e2e-task-mentioned`, never claimed, as the one person its mention
tests name, so no other test's bell counts those mentions.

## Formatting

The C++ under `src/` and `tests/` is formatted by clang-format **21** with the repository's
`.clang-format` (tabs, Allman braces, 115 columns):

```bash
scripts/format.sh            # format every C++ file in place
scripts/format.sh FILE...    # format only these
scripts/format.sh --check    # change nothing; list unformatted files and exit 1
```

`ctest` runs the check as `clang_format_check`, so unformatted code fails the same run as a failing
test. It is skipped, not failed, when `clang-format` is not installed or is another major version
(another major formats differently; `CLANG_FORMAT=clang-format-21` names a specific binary).
Turn on the pre-commit hook once per clone, which checks the staged copy of each staged C++ file:
run `git config core.hooksPath .githooks`.

The tree was reformatted in one commit, listed in `.git-blame-ignore-revs`; `git blame` skips it
with `git config blame.ignoreRevsFile .git-blame-ignore-revs` (GitHub reads the file by itself).
Format only the lines a change touches; a commit that reformats other code is a formatting commit of
its own.

## Accessibility is enforced, not reviewed

Three independent gates, each closing a gap the others can't see:

1. **`ensure-contrast()`** (`resources/scss/_contrast.scss`) — runs at SCSS compile time.
   Every color pair produced through `emit-contrast-pairs` is *derived* to meet its WCAG
   ratio before the CSS exists: the function measures the pair, and if it falls short it
   binary-searches the smallest lightness change that clears the threshold, preserving hue
   and saturation. **This gate corrects; it does not fail.** The only `@error` in
   `_contrast.scss` is for a size given in a unit other than `px`/`pt` — nothing is
   ratio-triggered, and `_adjust-lightness` returns the extreme (pure white or black) as a
   documented best-effort when even that cannot reach the ratio. So a palette edit that
   makes a pair unreachable still compiles, and a palette edit that merely makes one *fail*
   is silently repaired rather than reported. What this gate proves is that no pair routed
   through `emit-contrast-pairs` reaches the stylesheet below its ratio unless the ratio was
   physically unreachable. What it does **not** prove is that the palette you wrote is the
   palette you got. See [`docs/style-guide.md` §8](docs/style-guide.md).
2. **`tests/js/test_contrast.mjs`** — re-verifies the *compiled* CSS as a ctest step, so a
   pair that passed at compile time but got clobbered downstream still gets caught. This is
   the gate that actually fails a build over a ratio, and it checks the emitted values, so
   it also catches the unreachable-pair case gate 1 lets through.
3. **axe-core**, run in the e2e suite across every route *and* across a registry of named
   page **states** — catches everything the first two structurally cannot: a raw hex value
   written directly into a component rule, bypassing `emit-contrast-pairs` entirely, is
   invisible to gates 1 and 2 because neither ever sees that rule. Axe inspects rendered,
   computed color, so it closes that gap. The two sweeps are `e2e/specs/a11y.spec.ts`
   (routes) and `e2e/specs/a11y-states.spec.ts` (states: a form that renders only when mail
   is configured, a QR that exists only after a mint, an open editor, an open dropdown). The
   route sweep alone missed five controls in a row — each on a route it *did* visit, in a
   state it never produced — which is why the second sweep exists. Both assert something
   before the scan counts, in different amounts: every route checks its own `<h1>` is the one
   `e2e/routes.ts` declares, `/members` alone among the routes also checks the mail-gated
   controls, and every registered state checks its whole control list is *visible*. None of
   them check a page has content, so an unpopulated tier-2 renderer still passes the route
   sweep. **A new control that only appears in one state belongs in the state registry**;
   adding it is one entry in one array. See `docs/known-issues.md`.

Full detail, the palette, and the derived contrast-safe pairs: [`docs/style-guide.md`](docs/style-guide.md).

### Dark, Auto and Light

The footer's **Theme** switch offers Dark · Auto · Light; Auto, the default, follows the
device's `prefers-color-scheme`. Each choice is a real link to `/theme/<dark|auto|light>?return=<path>`,
so it works without JavaScript: that resource sets the `northtown_theme` cookie (a year,
`SameSite=Lax`, `Path=/`; Auto clears it) and answers `303` back to the same page, which the
server then renders with `data-theme` already on `<html>`, so there is no flash of the other
palette. With JavaScript, `resources/js/theme.js` switches in place and writes the same cookie.
The choice is per browser, not per account. Both palettes go through all three gates above —
every contrast pair is declared and measured twice, and both axe sweeps run once per scheme.
Sponsor logos sit on a fixed light plaque in both themes; the claim-link QR stays black on
white. See `docs/known-issues.md` ("The dark theme").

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
output and `git diff` shows only what actually changed. The `/admin` overview's **Export the
text** button (shown to the Admin role only; a coach does not see it) does the same thing, writing to
`<approot>/content`. Nothing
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

**A robot:** add a row to `content/robots.json` and an entry to `e2e/routes.ts`. A robot's URL
that is ever retired gets a line in `robots::legacy_redirects()`, the single table `main()` mounts
its 301 redirects from (and the e2e suite checks every one).

**Reserved slugs:** `asset`, `claim`, `verify`, `robots`, `admin`, `tasks`, `attachment`,
`theme`, `unlisted`, `attendance`, `account`, `notifications`, `documents`, `document`, `css`,
`js`, `fonts` and `wt-resources`. Each
is a path prefix that a mounted resource or static directory (claimed by Wt's httpd before a
request ever reaches the app) or the app's own routing (dispatched before page lookup)
answers first, so a page slugged e.g. `asset` would be permanently, silently unreachable
behind the media resource.

**`paths::claimed_prefixes` (`src/paths.hpp`) is the single source for that list.** The seed
loader derives its check from it via `paths::reserved_slugs()`, so mounting a resource or
adding a static prefix means adding one line there and nothing else. The list used to be
hand-written literals in `seed_loader.cpp` and drifted out of sync twice.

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

Seven sub-projects. 1 (the public site), 2 (accounts and roles), 3 (the admin CMS), 5
(outbound email), 6 (the claim-link QR code) and 7 (task attachment review and takedown) are
complete and merged; 4 (team ops) is complete on its task-tracking half.

**3, the admin CMS, is complete.** Part A — tier-1 editing for pages, sections, robots,
sponsors and events, the revision history and revert, and `--export-content` — merged first.
Part B adds the rest, and it is now merged too: the contact inbox, the tier-2 editors
(`/admin/media` and `/admin/media/people`) and `manifest_writer`, media upload with metadata
stripping, the takedown backup purge, the SVG CSP in `media_resource` and the `Caddyfile`, and
the tier-2 axe fixtures that closed the coverage hole `docs/known-issues.md` used to name.
[Administering the site](#administering-the-site) now describes both parts. What that spec
deliberately deferred — a consent affirmation on upload, thumbnails and re-encoding, revision
pruning — is recorded in `docs/known-issues.md`; the fourth item it deferred, outbound email,
became sub-project 5 and is now built.

**4, team ops, is two halves.** Task tracking is merged — Part A (the board, editor, timeline
and settings), Part B (comments, watching, notifications, mentions and attachments), and the
archiving UI both parts had left as data-layer-only. See [Using the task
board](#using-the-task-board) and [Comments, watching, notifications and
attachments](#comments-watching-notifications-and-attachments). Its other half, attendance,
became sub-project 13 and is complete: see [Attendance](#attendance).

**Changing your own password is complete** (`docs/superpowers/specs/2026-11-28-change-password-design.md`).
My account's "Signing in" card has "Change" (named "Change password") (a popup, or `/account/password` without
JavaScript): it asks for the current password and the new one twice, keeps this browser signed in
and ends every other sign-in, then queues a notice mail when the account has a verified address.
A tab signed out elsewhere finds out at its next press, lands on `/members` with a notice, and
returns to its page after signing in again. A claim or a reset now also signs out the tab that
redeems it.

**5, outbound email, is complete in four parts.** Part A is the sending layer, the outbox and
the contact digest; Part B optional verified account email; Part C self-service password reset;
Part D the per-member task digest. All of it degrades to the site's previous behaviour when no
SMTP host is configured — see [Outbound email](#outbound-email).

**6, the claim-link QR code, is complete.** A coach minting an account claim link gets a QR
beside it, so a student can scan it instead of copying a 100-character URL. The encoder is in
`src/qr/` — byte mode, error-correction level M, versions 1–10 — and the link text is now an
absolute URL rather than the bare path it used to show.

**7, task attachment review and takedown, is complete.** `/admin/media/tasks` lists every file
attached to the board, archived tasks included, so a coach can find and permanently remove one
when somebody asks. Until it existed there was no way to honour a takedown request through the
site at all. See [Administering the site](#administering-the-site).

**The layout overhaul is complete**: the board's New task popup and filters, the task page in two
columns with its Activity feed, board settings as cards, My account in place of the signed-in
`/members`, `/admin/accounts`, the admin overview's tiles and worklist pages, and the public pages'
centered column and even coach cards. See the spec below and `CLAUDE.md`.

Deployment and cutover happen when the team is ready to take the domain, not as a numbered
stage. **What stands between this and the live domain is content, not code** — see [Content owed
by the team](docs/known-issues.md#content-owed-by-the-team): 35 `NEEDS-INPUT` markers, seven
pages with no meta description, and an empty `content/events.json`.

- [`specs/2026-07-30-public-site-recreation-design.md`](docs/superpowers/specs/2026-07-30-public-site-recreation-design.md) — sub-project 1, and why this is four projects rather than one
- [`specs/2026-08-01-accounts-and-roles-design.md`](docs/superpowers/specs/2026-08-01-accounts-and-roles-design.md) — sub-project 2
- [`specs/2026-08-03-admin-cms-design.md`](docs/superpowers/specs/2026-08-03-admin-cms-design.md) — sub-project 3, and the Part A / Part B split
- [`specs/2026-08-17-team-ops-tasks-design.md`](docs/superpowers/specs/2026-08-17-team-ops-tasks-design.md) — sub-project 4's task-tracking half, and its own Part A / Part B split
- [`specs/2026-08-24-outbound-email-design.md`](docs/superpowers/specs/2026-08-24-outbound-email-design.md) — sub-project 5, and the Part A–D split
- [`specs/2026-08-25-claim-link-qr-design.md`](docs/superpowers/specs/2026-08-25-claim-link-qr-design.md) — sub-project 6, and why the encoder is ours
- [`specs/2026-08-26-task-attachment-review-design.md`](docs/superpowers/specs/2026-08-26-task-attachment-review-design.md) — sub-project 7, and why the uploader is not the subject
- [`specs/2026-11-25-attendance-design.md`](
  docs/superpowers/specs/2026-11-25-attendance-design.md) — sub-project 13, attendance
- [`specs/2026-11-27-layout-overhaul-design.md`](docs/superpowers/specs/2026-11-27-layout-overhaul-design.md) — the layout overhaul, one approved mockup per screen
- [`specs/2026-11-28-change-password-design.md`](docs/superpowers/specs/2026-11-28-change-password-design.md) — changing your own password, and ending every other sign-in
- [`specs/2026-12-17-attendance-lettering-design.md`](docs/superpowers/specs/2026-12-17-attendance-lettering-design.md) — attendance schedules and lettering, and why credit is overlap and a forgotten sign-out counts 0
