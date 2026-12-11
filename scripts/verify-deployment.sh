#!/usr/bin/env bash
# Stands the real deployment artifacts up and checks what they actually do.
#
# This exists because both artifacts were wrong in ways no amount of reading
# them could reveal. The Dockerfile had never been built once, and the first
# build found four defects — including a site that served its 404 page for
# every URL. The Caddyfile had never been started, and the first run found
# that its CSP silently broke every interaction on the site: pages rendered,
# the bootstrap completed, and then nothing worked.
#
# Neither ctest nor Playwright covers any of this — they test the app, not
# the deployment. Run this by hand after touching the Dockerfile, the
# Caddyfile, CMakeLists.txt's install/copy targets, or the base images.
#
# Usage: scripts/verify-deployment.sh [image-tag]
set -euo pipefail

IMAGE="${1:-northtown:verify}"
NET=ntr-verify-net
APP=ntr-verify-app
PROXY=ntr-verify-caddy
PORT=9210
BASE="http://localhost:${PORT}"
WORK="$(mktemp -d)"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

failures=0
pass() { printf '  ok    %s\n' "$1"; }
fail() { printf '  FAIL  %s\n' "$1"; failures=$((failures + 1)); }

cleanup() {
	docker rm -f "$APP" "$PROXY" ntr-verify-smtp ntr-verify-asuser ntr-verify-locked ntr-verify-cfg ntr-verify-filemail >/dev/null 2>&1 || true
	# The locked fixture is chmod 555 while its check runs; if the script dies
	# in that window, rm -rf below cannot descend into it.
	chmod 755 "$WORK/locked" 2>/dev/null || true
	docker network rm "$NET" >/dev/null 2>&1 || true
	# A plain rm, deliberately. This used to need a throwaway root container
	# because the app ran as root and everything it wrote was uid 0. Now that
	# it drops privilege, the scratch tree belongs to whoever ran this script
	# — and a failure here means something is writing as root again, which is
	# worth hearing about rather than papering over.
	# The --user 12345 fixture leaves files owned by 12345 on purpose, so it
	# gets swept by a privileged throwaway first. Without this, the plain rm
	# below fails on it and reports a root-writer that does not exist.
	[ -d "$WORK/asuser" ] && docker run --rm -v "$WORK/asuser":/w --entrypoint sh "$IMAGE" \
		-c 'rm -rf /w/*' >/dev/null 2>&1 || true
	if ! rm -rf "$WORK" 2>/dev/null; then
		echo "cleanup: could not remove $WORK — something in the stack wrote files as root" >&2
		docker run --rm -v "$WORK":/w --entrypoint sh "$IMAGE" -c 'rm -rf /w/*' >/dev/null 2>&1 || true
		rmdir "$WORK" >/dev/null 2>&1 || true
	fi
}
trap cleanup EXIT

echo "==> building $IMAGE"
docker build -t "$IMAGE" "$REPO" >/dev/null

mkdir -p "$WORK/data" "$WORK/media/img"
# A one-pixel PNG, so the file-served /asset/img/* block has something real.
python3 - "$WORK/media/img/probe.png" <<'PY'
import sys, zlib, struct
def chunk(t, d):
    b = t + d
    return struct.pack('>I', len(d)) + b + struct.pack('>I', zlib.crc32(b))
png = (b'\x89PNG\r\n\x1a\n'
       + chunk(b'IHDR', struct.pack('>IIBBBBB', 1, 1, 8, 2, 0, 0, 0))
       + chunk(b'IDAT', zlib.compress(b'\x00\xff\x00\x00'))
       + chunk(b'IEND', b''))
open(sys.argv[1], 'wb').write(png)
PY

docker network create "$NET" >/dev/null 2>&1 || true
docker run -d --name "$APP" --network "$NET" \
	-v "$WORK/data":/app/data -v "$WORK/media":/app/media "$IMAGE" >/dev/null
docker run -d --name "$PROXY" --network "$NET" -p "${PORT}:${PORT}" \
	-e NORTHTOWN_SITE_ADDRESS=":${PORT}" \
	-e NORTHTOWN_UPSTREAM="${APP}:8080" \
	-e NORTHTOWN_MEDIA_ROOT="/srv/media/img" \
	-v "$REPO/Caddyfile":/etc/caddy/Caddyfile:ro \
	-v "$WORK/media":/srv/media:ro caddy:2 >/dev/null

echo "==> waiting for the stack"
for _ in $(seq 1 30); do
	curl -sf -o /dev/null "$BASE/" && break
	sleep 1
done

hdr() { curl -s -D- -o /dev/null "$BASE$1" | tr -d '\r' | grep -i "^$2:" | cut -d' ' -f2- | tail -1; }
code() { curl -s -o /dev/null -w '%{http_code}' "$BASE$1"; }

HARD="default-src 'none'; style-src 'unsafe-inline'; sandbox"

echo "==> the site serves"
[ "$(code /)" = 200 ] && pass "/ is 200 (content seeded into the approot volume)" \
	|| fail "/ is $(code /) — content did not seed; see docker-entrypoint.sh"
[ "$(code /robots/tim-2016)" = 200 ] && pass "a robot page is 200" || fail "a robot page is $(code /robots/tim-2016)"
[ "$(code /css/northtown.css)" = 200 ] && pass "compiled CSS is 200" || fail "compiled CSS is $(code /css/northtown.css)"
# The failure the Dockerfile's own comment warns about.
[ "$(code /wt-resources/themes/default/wt.css)" = 200 ] \
	&& pass "Wt's own resources are 200" || fail "Wt's resources 404 — /app/resources/wt-resources is missing"

echo "==> the container does not run as root"
# The app writes northtown.db, the media manifest, uploaded images and task
# attachments straight onto bind mounts. Running as root means every one of
# those lands on the host owned by uid 0 — a coach who provisions media/ by
# hand then needs sudo to touch their own photograph store, and this script
# needed a throwaway root container just to delete its own scratch directory.
# The owner of /proc/1 is the uid of the container's main process; `docker
# exec` would report the image's default user instead, which is not the
# question.
app_uid() { docker exec "$APP" stat -c %u /proc/1 2>/dev/null; }
[ "$(app_uid)" != 0 ] && pass "the app process is not uid 0 (it is $(app_uid))" \
	|| fail "the app process is uid 0 — everything it writes lands on the host as root"
# The point of deriving the uid from the mount rather than baking one in: a
# file the app creates comes back owned by whoever owns the host directory.
db_owner=$(stat -c %u "$WORK/data/northtown.db" 2>/dev/null || echo missing)
[ "$db_owner" = "$(id -u)" ] && pass "northtown.db on the bind mount is owned by the invoking user" \
	|| fail "northtown.db is owned by uid $db_owner, not $(id -u) — the uid was not taken from the mount"

echo "==> an operator's own --user still wins"
docker rm -f ntr-verify-asuser >/dev/null 2>&1 || true
mkdir -p "$WORK/asuser"
# World-writable on purpose: an operator who passes --user 12345 would have
# made this directory writable by 12345. Without that the check tests the
# fixture's permissions, not the entrypoint's behaviour.
chmod 777 "$WORK/asuser"
# `id -u`, not `stat %u /proc/self`: the /proc entry for a short-lived process
# does not reliably report its uid, and asking through that proxy said 0 for a
# container that `id` showed was 12345. The pid-1 check above still uses stat,
# where it is the right tool — `docker exec` would report the image's default
# user rather than the uid the main process is actually running as.
asuser_out=$(timeout 60 docker run --rm --name ntr-verify-asuser --user 12345:12345 \
	-v "$WORK/asuser":/app/data --entrypoint /app/docker-entrypoint.sh "$IMAGE" \
	id -u 2>&1 | tail -1) || true
[ "$asuser_out" = 12345 ] && pass "--user is respected, not overridden" \
	|| fail "--user 12345 produced '$asuser_out' — the entrypoint overrode the operator's choice"

echo "==> an unwritable media mount fails loudly, not silently"
# A directory with content in it is the operator's own tree and must never be
# chowned. If the app cannot write it, that has to be a startup failure that
# names the path — not a site that boots and then cannot save a manifest.
mkdir -p "$WORK/locked/img"
touch "$WORK/locked/img/existing.png"
chmod 555 "$WORK/locked"
# timeout, and a bounded one: the whole point is that this container should
# REFUSE TO START. An image that starts anyway runs the web server in the
# foreground and never returns, so an unbounded run here hangs the script
# rather than failing the check — which is exactly what the first version of
# this check did, for fifty minutes.
docker rm -f ntr-verify-locked >/dev/null 2>&1 || true
locked_out=$(timeout 45 docker run --rm --name ntr-verify-locked \
	-v "$WORK/data2":/app/data -v "$WORK/locked":/app/media \
	"$IMAGE" 2>&1 </dev/null; echo "rc=$?")
docker rm -f ntr-verify-locked >/dev/null 2>&1 || true
chmod 755 "$WORK/locked"
case "$locked_out" in
	# 124 is timeout(1) killing a container that was still happily serving.
	*rc=124*) fail "an unwritable media mount started anyway — the failure would surface later, as a save that does not save" ;;
	*rc=0*)   fail "an unwritable media mount exited cleanly — it neither refused nor ran" ;;
	*chown*)  pass "an unwritable media mount refuses to start and names the fix" ;;
	*)        fail "an unwritable media mount failed without telling the operator to chown it: $locked_out" ;;
esac

echo "==> wt_config.xml is the operator's file, not the image's"
# It used to be baked into the image, which made having a config file
# pointless: changing a setting meant a rebuild. It is now seeded into the
# data volume the same way content/ is, so these three properties are what
# an operator can actually change.
[ -f "$WORK/data/wt_config.xml" ] && pass "wt_config.xml is seeded into the data volume" \
	|| fail "no wt_config.xml in the data volume — it is still baked into the image"
# It will hold an SMTP password, so it must not be world-readable.
cfg_mode=$(stat -c %a "$WORK/data/wt_config.xml" 2>/dev/null || echo missing)
[ "$cfg_mode" = 600 ] && pass "the seeded config is mode 600" \
	|| fail "the seeded config is mode $cfg_mode — it will hold an SMTP password"

# The point of the whole change: an edit survives and takes effect. Flip
# progressive-bootstrap off and watch the app report the new value back.
docker rm -f ntr-verify-cfg >/dev/null 2>&1 || true
chmod u+w "$WORK/data/wt_config.xml" 2>/dev/null || true
sed -i 's|<progressive-bootstrap>true</progressive-bootstrap>|<progressive-bootstrap>false</progressive-bootstrap>|' \
	"$WORK/data/wt_config.xml" 2>/dev/null || true
cfg_edit=$(timeout 60 docker run --rm --name ntr-verify-cfg \
	-v "$WORK/data":/app/data -v "$WORK/media":/app/media \
	--entrypoint sh "$IMAGE" -c 'grep -c "progressive-bootstrap>false" /app/data/wt_config.xml' 2>&1 | tail -1) || true
[ "$cfg_edit" = 1 ] && pass "an operator's edit survives into the container" \
	|| fail "the container did not see the edited config (got '$cfg_edit') — it is reading a baked copy"
# ...and re-seeding must not clobber it on the next boot.
# `|| true`, not `|| echo 0`: grep -c already PRINTS 0 when it matches
# nothing, and exits non-zero as well — appending an echo makes this "0\n0",
# which compares equal to neither 0 nor 1.
cfg_after=$(grep -c "progressive-bootstrap>false" "$WORK/data/wt_config.xml" 2>/dev/null || true)
[ "$cfg_after" = 1 ] && pass "re-seeding does not overwrite an existing config" \
	|| fail "the entrypoint overwrote the operator's edited config on restart"
sed -i 's|<progressive-bootstrap>false</progressive-bootstrap>|<progressive-bootstrap>true</progressive-bootstrap>|' \
	"$WORK/data/wt_config.xml" 2>/dev/null || true

echo "==> the media block (CUTOVER BLOCKER headers)"
[ "$(hdr /asset/img/probe.png Content-Security-Policy)" = "$HARD" ] \
	&& pass "/asset/img/* carries the hardened CSP" || fail "/asset/img/* CSP is not the hardened one"
[ "$(hdr /asset/img/probe.png X-Content-Type-Options)" = nosniff ] \
	&& pass "/asset/img/* carries nosniff" || fail "/asset/img/* is missing nosniff"
# Served by Caddy from disk, never by the app: no app log line for it.
[ "$(docker logs "$APP" 2>&1 | grep -c 'asset/img/probe.png')" = 0 ] \
	&& pass "/asset/img/* never reaches the app" || fail "/asset/img/* reached the app — the file_server block is not matching"
# ...but manifest.json must NOT match that block, and the app must refuse it.
[ "$(code /asset/manifest.json)" = 404 ] && pass "/asset/manifest.json is refused" || fail "/asset/manifest.json is $(code /asset/manifest.json) — tier-2 person data is reachable"
[ "$(docker logs "$APP" 2>&1 | grep -c 'asset/manifest.json')" != 0 ] \
	&& pass "/asset/manifest.json falls through to the app" || fail "/asset/manifest.json was answered by Caddy"

echo "==> /sw.js and /favicon.ico (answered by Caddy, so they start no session)"
[ "$(code /sw.js)" = 200 ] && pass "/sw.js answers 200" || fail "/sw.js is $(code /sw.js)"
case "$(hdr /sw.js Content-Type)" in
	text/javascript*) pass "/sw.js is served as JavaScript" ;;
	*) fail "/sw.js Content-Type is '$(hdr /sw.js Content-Type)'" ;;
esac
curl -s "$BASE/sw.js" | grep -q 'registration.unregister()' \
	&& pass "/sw.js unregisters itself" || fail "/sw.js does not unregister the old service worker"
[ "$(code /favicon.ico)" = 404 ] && pass "/favicon.ico is a 404" || fail "/favicon.ico is $(code /favicon.ico)"

echo "==> a first segment with a dot (answered by Caddy's @dotted, so it starts no session)"
for dotted in /wp-login.php /.env /favicon.ico; do
	[ "$(code "$dotted")" = 404 ] && pass "$dotted is a 404" || fail "$dotted is $(code "$dotted")"
	[ "$(curl -s "$BASE$dotted")" = "Not found." ] \
		&& pass "$dotted's 404 is Caddy's own" || fail "$dotted's 404 body is not Caddy's 'Not found.'"
done
[ "$(docker logs "$APP" 2>&1 | grep -c -e '/sw.js' -e '/favicon.ico' -e '/wp-login.php' -e '/.env')" = 0 ] \
	&& pass "/sw.js and dotted first segments never reach the app" \
	|| fail "/sw.js or a dotted first segment reached the app — each request starts a session"

echo "==> the attachment block (CUTOVER BLOCKER gating)"
[ "$(hdr /attachment/1.png Content-Security-Policy)" = "$HARD" ] \
	&& pass "header_down beats the site-wide CSP" || fail "/attachment/* got the permissive site-wide CSP"
[ "$(code /attachment/1.png)" = 404 ] && pass "/attachment/* is gated for an anonymous visitor" || fail "/attachment/* is $(code /attachment/1.png) for an anonymous visitor"
[ "$(docker logs "$APP" 2>&1 | grep -c 'attachment/1.png')" != 0 ] \
	&& pass "/attachment/* reaches the app (the membership check runs)" || fail "/attachment/* was answered by Caddy — the membership check is unreachable"

echo "==> the document block (CUTOVER BLOCKER gating)"
# /document/<id> is a team document's download, gated on the session and the
# document's roles in the app (src/documents/document_resource.cpp). An id no
# document has: the app answers its own 404, body "Not found", and logs the
# request; a file_server block would answer first with an empty 404 and no
# app log line, and the role check would never run.
DOC=/document/999999999
[ "$(hdr $DOC Content-Security-Policy)" = "$HARD" ] \
	&& pass "/document/* carries the hardened CSP" || fail "/document/* got the permissive site-wide CSP"
[ "$(hdr $DOC X-Content-Type-Options)" = nosniff ] \
	&& pass "/document/* carries nosniff" || fail "/document/* is missing nosniff"
[ "$(hdr $DOC Cache-Control)" = "no-store, private" ] \
	&& pass "/document/* is never cached" || fail "/document/* Cache-Control is '$(hdr $DOC Cache-Control)', not 'no-store, private'"
[ "$(code $DOC)" = 404 ] && pass "/document/* is gated for an anonymous visitor" || fail "/document/* is $(code $DOC) for an anonymous visitor"
[ "$(curl -s "$BASE$DOC")" = "Not found" ] \
	&& pass "/document/*'s 404 is the app's own" || fail "/document/*'s 404 is not the app's 'Not found' body"
[ "$(docker logs "$APP" 2>&1 | grep -c 'document/999999999')" != 0 ] \
	&& pass "/document/* reaches the app (the role check runs)" || fail "/document/* was answered by Caddy — the role check is unreachable"

echo "==> the attendance terminal endpoint (CUTOVER BLOCKER gating)"
# A keyless POST: the app answers 401 before opening any store. A 401 that
# Caddy invented, or a 404/405 from a file_server, would mean the key check
# never runs; the app's log line is what shows the request reached it.
term_code=$(curl -s -o /dev/null -w '%{http_code}' -X POST -H 'Content-Type: application/json' \
	--data '{"roster_after": 0, "entries": []}' "$BASE/attendance/terminal")
[ "$term_code" = 401 ] && pass "a keyless POST /attendance/terminal is 401" \
	|| fail "a keyless POST /attendance/terminal is $term_code, not 401"
[ "$(docker logs "$APP" 2>&1 | grep -c 'attendance/terminal')" != 0 ] \
	&& pass "/attendance/terminal reaches the app (the key check runs)" \
	|| fail "/attendance/terminal was answered by Caddy — the key check is unreachable"

echo "==> member-gated routes 404 for an anonymous visitor"
for p in /tasks /admin; do
	[ "$(code $p)" = 404 ] && pass "$p is 404" || fail "$p is $(code $p)"
done

echo "==> the site actually WORKS under the CSP"
if [ -d "$REPO/e2e/node_modules/playwright" ]; then
	node "$REPO/scripts/verify-deployment-interaction.mjs" "$BASE" && pass "a real Wt interaction round-trips under the CSP" \
		|| fail "the CSP breaks Wt interaction — check script-src 'unsafe-eval'"
else
	printf '  SKIP  interaction check (run: cd e2e && npm install)\n'
fi

echo "==> Google's redirect endpoint reaches the app"
# /oauth2callback is the site's own Google callback (paths::oauth_redirect_path,
# auth::google_callback_resource), mounted only while wt_config.xml names
# Google's three settings. The
# seeded config names none, so this restarts the app with dummy ones in its
# scratch config: nothing here talks to Google. With no state, Wt's own
# resource answers 400 "OAuth Authentication error"; Caddy answering
# instead (a file_server, a redirect) would mean no Google sign-in ever
# completes. The rest of this script runs with these settings in place.
chmod u+w "$WORK/data/wt_config.xml" 2>/dev/null || true
python3 - "$WORK/data/wt_config.xml" "$BASE" <<'PYGOOGLE' || true
import sys
p, base = sys.argv[1], sys.argv[2]
s = open(p).read()
props = (f'      <property name="google-oauth2-client-id">verify-client</property>\n'
         f'      <property name="google-oauth2-client-secret">verify-secret</property>\n'
         f'      <property name="google-oauth2-redirect-endpoint">{base}/oauth2callback</property>\n')
s = s.replace('      <property name="resourcesURL">wt-resources/</property>',
              '      <property name="resourcesURL">wt-resources/</property>\n' + props.rstrip('\n'), 1)
open(p, "w").write(s)
PYGOOGLE
docker rm -f "$APP" >/dev/null 2>&1
docker run -d --name "$APP" --network "$NET" \
	-v "$WORK/data":/app/data -v "$WORK/media":/app/media "$IMAGE" >/dev/null
for _ in $(seq 1 30); do
	curl -sf -o /dev/null "$BASE/" && break
	sleep 1
done
if docker logs "$APP" 2>&1 | grep -q "Google sign-in is off"; then
	fail "the app did not read the Google settings from wt_config.xml"
else
	pass "the app starts with Google configured"
fi
# Wt never checks the ID token's signature (OidcProcess::parseIdToken): the
# trust is the TLS connection to Google's token endpoint, so the image's Wt
# must be built with SSL and the runtime must hold a CA bundle, or every
# Google sign-in fails (docs/known-issues.md, "Signing in with Google").
docker exec "$APP" sh -c 'ldd /usr/local/lib/libwt.so* 2>/dev/null | grep -q libssl' \
	&& pass "the image's Wt is built with SSL (it can call Google's token endpoint)" \
	|| fail "the image's Wt does not link libssl: Google's token endpoint cannot be reached"
docker exec "$APP" sh -c 'test -s /etc/ssl/certs/ca-certificates.crt' \
	&& pass "the image holds the CA bundle Wt verifies Google's certificate against" \
	|| fail "the image has no /etc/ssl/certs/ca-certificates.crt: Google's certificate cannot be verified"
[ "$(code /oauth2callback)" = 400 ] && pass "/oauth2callback without a state is the callback's 400" \
	|| fail "/oauth2callback is $(code /oauth2callback), not 400"
curl -s "$BASE/oauth2callback" | grep -q "OAuth Authentication error" \
	&& pass "/oauth2callback reaches the app (the site's callback answers)" \
	|| fail "/oauth2callback was not answered by the app's callback"
[ "$(hdr /oauth2callback Cache-Control)" = "no-store, private" ] \
	&& pass "/oauth2callback is never cached" || fail "/oauth2callback Cache-Control is '$(hdr /oauth2callback Cache-Control)'"
# Wt's own redirect resource, which forwards a code with no nonce check, is
# undeployed at startup (auth::google_sign_in::from_config): beneath the
# callback's path is the callback's 404, never Wt's 400 or a forward.
for oauth_path in /oauth2callback/wt "/oauth2callback/wt?state=x&code=y"; do
	[ "$(code "$oauth_path")" = 404 ] && pass "$oauth_path is a 404 (Wt's forwarder undeployed)" 		|| fail "$oauth_path is $(code "$oauth_path"), not 404"
done
# One Referrer-Policy, no-referrer, on the endpoint and everything under it:
# the addresses hold Google's one-time code and the press's handle. Counted,
# not read with hdr (which keeps the last): a header_down of the block's own
# once arrived BESIDE the site-wide header rather than replacing it, so the
# Caddyfile leaves these paths out of the site-wide one.
for oauth_path in /oauth2callback /oauth2callback/finish /oauth2callback/wt; do
	oauth_referrer=$(curl -s -D- -o /dev/null "$BASE$oauth_path" | tr -d '\r' | grep -i '^Referrer-Policy:' | cut -d' ' -f2- | paste -sd'|')
	[ "$oauth_referrer" = "no-referrer" ] \
		&& pass "$oauth_path sends one Referrer-Policy, no-referrer" \
		|| fail "$oauth_path Referrer-Policy is '$oauth_referrer', not one 'no-referrer'"
done
# And the rest of the site keeps the site-wide one.
[ "$(curl -s -D- -o /dev/null "$BASE/" | tr -d '\r' | grep -i '^Referrer-Policy:' | cut -d' ' -f2- | paste -sd'|')" = "strict-origin-when-cross-origin" ] \
	&& pass "/ sends one Referrer-Policy, strict-origin-when-cross-origin" \
	|| fail "/ does not send exactly the site-wide Referrer-Policy"

echo "==> mail leaves the building"
# A throwaway SMTP sink. This is the one thing no unit test can cover: that a
# real server on the other end accepts what Wt::Mail::Client sends. The
# Dockerfile and the Caddyfile were each broken the first time they actually
# ran, and mail has more failure modes than either.
docker run -d --name ntr-verify-smtp --network "$NET" axllent/mailpit >/dev/null 2>&1 || true
sleep 3

# The one throwaway image in this script with a real sqlite3 CLI: the app
# image only links libsqlite3 (the app embeds Wt::Dbo), it does not carry the
# sqlite3 binary. --user root so this container can write northtown.db
# whatever uid owns it: the app now writes it as the bind mount's owner, and
# this image's own default user is neither that uid nor root.
SQLITE_IMAGE=keinos/sqlite3
sqlite_exec() {
	docker run --rm --user root -v "$WORK/data":/data --entrypoint sqlite3 "$SQLITE_IMAGE" /data/northtown.db "$1"
}

# Whether mailpit holds a message addressed to $1 whose subject contains $2.
# Prints "found", "missing", or "unreadable" — the last meaning the message
# list could not be parsed at all, which is a broken fixture and must skip
# rather than fail.
#
# Parsed, not grepped. Counting '"To"' occurrences the way this section used
# to says only that SOME message arrived: with two digests in flight — the
# team's contact digest and a member's task digest — each would pass on the
# other's message, and a feature that never sent anything would look fine.
mailpit_has() {
	docker exec ntr-verify-smtp sh -c 'wget -qO- http://localhost:8025/api/v1/messages 2>/dev/null' \
		>"$WORK/mailpit.json" 2>/dev/null || true
	python3 - "$WORK/mailpit.json" "$1" "$2" <<'PYMAIL'
import json, sys
try:
    data = json.load(open(sys.argv[1]))
except Exception:
    print("unreadable")
    raise SystemExit(0)
want, fragment = sys.argv[2], sys.argv[3]
for m in (data.get("messages") or []):
    tos = [t.get("Address", "") for t in (m.get("To") or [])]
    if want in tos and fragment in (m.get("Subject") or ""):
        print("found")
        raise SystemExit(0)
print("missing")
PYMAIL
}

# NORTHTOWN_SMTP_ENCRYPTION=none below is a deliberate LOCAL-ONLY choice, not
# a template for production: mailpit is a throwaway sink on this script's own
# private docker network with nothing to eavesdrop, and it does not advertise
# STARTTLS support — the app's default (starttls) would fail against it with
# "502 Unexpected response". A real deployment talks to a real provider and
# should leave NORTHTOWN_SMTP_ENCRYPTION unset (starttls) or set it to "tls"
# for an implicit-TLS provider on port 465; it should never be "none".
if docker ps --filter name=ntr-verify-smtp --format '{{.Names}}' | grep -q ntr-verify-smtp; then
	docker rm -f "$APP" >/dev/null 2>&1
	docker run -d --name "$APP" --network "$NET" \
		-e NORTHTOWN_SMTP_HOST=ntr-verify-smtp \
		-e NORTHTOWN_SMTP_PORT=1025 \
		-e NORTHTOWN_SMTP_FROM=site@example.org \
		-e NORTHTOWN_CONTACT_NOTIFY_TO=team@example.org \
		-e NORTHTOWN_CONTACT_DIGEST_AT=00:00 \
		-e NORTHTOWN_SMTP_ENCRYPTION=none \
		-v "$WORK/data":/app/data -v "$WORK/media":/app/media "$IMAGE" >/dev/null
	sleep 8

	if docker logs "$APP" 2>&1 | grep -q "outbound email is disabled"; then
		fail "mail stayed disabled despite an SMTP host being configured"
	else
		pass "the app starts with mail enabled"
	fi

	# The other half of making wt_config.xml the operator's file: settings can
	# live IN it, credentials included, with no environment at all. Same
	# properties, no -e flags. mail::prefer_environment is what reads them.
	docker rm -f ntr-verify-filemail >/dev/null 2>&1 || true
	chmod u+w "$WORK/data/wt_config.xml" 2>/dev/null || true
	python3 - "$WORK/data/wt_config.xml" <<'PYCFG' || true
import sys
p = sys.argv[1]
s = open(p).read()
props = """      <property name="NORTHTOWN_SMTP_HOST">ntr-verify-smtp</property>
      <property name="NORTHTOWN_SMTP_PORT">1025</property>
      <property name="NORTHTOWN_SMTP_FROM">site@example.org</property>
      <property name="NORTHTOWN_SMTP_ENCRYPTION">none</property>
"""
s = s.replace('      <property name="resourcesURL">wt-resources/</property>',
              '      <property name="resourcesURL">wt-resources/</property>\n' + props, 1)
open(p, "w").write(s)
PYCFG
	docker run -d --name ntr-verify-filemail --network "$NET" \
		-v "$WORK/data":/app/data -v "$WORK/media":/app/media "$IMAGE" >/dev/null
	sleep 8
	if docker logs ntr-verify-filemail 2>&1 | grep -q "outbound email is disabled"; then
		fail "SMTP settings in wt_config.xml were ignored — the file cannot carry them"
	else
		pass "SMTP settings work from wt_config.xml with no environment at all"
	fi
	docker rm -f ntr-verify-filemail >/dev/null 2>&1 || true

	# This fixture's database has no contact submissions and no prior mail
	# activity, so without help nothing would ever reach mailpit: a
	# recipient's first-ever tick only stamps its watermark and sends
	# nothing (a new recipient is owed their NEXT digest, not the site's
	# entire history — see mail_service.cpp's tick_now()), and that first
	# tick already ran, above, before mail had anything to report.
	#
	# So: insert a contact submission, and backdate the watermark that first
	# tick just stamped so the NEXT tick is actually due. Talk to the app's
	# own SQLite file directly, the way an operator restoring a backup would
	# — not through the contact form, which would need a browser session.
	#
	# Checked explicitly (Finding 4), rather than left to run unchecked: an
	# image pull problem or SQLITE_BUSY against the running app container is
	# a broken FIXTURE, not a broken product, and if it fails silently the
	# delivery check below would report "the seeded contact submission never
	# reached the SMTP server" — which names the wrong culprit. A test
	# harness that cannot set up its own fixture must say so distinctly and
	# skip the assertion that fixture was for, not fail it.
	seed_failed=0
	if ! sqlite_exec "
UPDATE email_digest_watermark SET sent_through = '2020-01-01T00:00:00.000' WHERE recipient = 'team@example.org';
INSERT INTO contact_submission (version, name, email, subject, body, received_at, source_ip, handled)
VALUES (0, 'Deployment Verification', 'verify@example.org', 'Deployment check',
        'Verifying that mail leaves the building.', '2026-01-01T00:00:00.000', '127.0.0.1', 0);
"; then
		seed_failed=1
		printf '  SKIP  seeding the contact submission (sqlite_exec failed — image pull problem or SQLITE_BUSY against the running app container, not a product defect)\n'
	fi

	if [ "$seed_failed" = 1 ]; then
		printf '  SKIP  SMTP delivery check (fixture seeding failed above, so there is nothing to have been delivered)\n'
	else
		docker rm -f "$APP" >/dev/null 2>&1
		docker run -d --name "$APP" --network "$NET" \
			-e NORTHTOWN_SMTP_HOST=ntr-verify-smtp \
			-e NORTHTOWN_SMTP_PORT=1025 \
			-e NORTHTOWN_SMTP_FROM=site@example.org \
			-e NORTHTOWN_CONTACT_NOTIFY_TO=team@example.org \
			-e NORTHTOWN_CONTACT_DIGEST_AT=00:00 \
			-e NORTHTOWN_SMTP_ENCRYPTION=none \
			-v "$WORK/data":/app/data -v "$WORK/media":/app/media "$IMAGE" >/dev/null
		sleep 8

		# The check the spec promised: a fresh contact submission was seeded
		# and the watermark backdated so this digest is genuinely due, so
		# nothing here means real delivery is broken, not that there was
		# nothing to send.
		#
		# Asserted on the RECIPIENT and the subject, not on a message count.
		# This used to count '"To"' occurrences, which was sound while the
		# contact digest was the only thing the site sent — the task digest
		# below now also lands in this same mailbox, and a count would let
		# either check pass on the other's message.
		case "$(mailpit_has team@example.org 'new contact submission')" in
			found)
				pass "the contact digest reached a real SMTP server, addressed to the team" ;;
			unreadable)
				printf '  SKIP  SMTP delivery check (mailpit'"'"'s message list could not be parsed — fixture, not product)\n' ;;
			*)
				fail "the seeded contact submission never reached the SMTP server" ;;
		esac
	fi

	# The per-member task digest (Part D). Its own block rather than an
	# extension of the contact fixture above, and its own seed flag: the two
	# must be able to fail independently, or a broken contact fixture would
	# take this check down with it and the failure would name the wrong
	# feature.
	#
	# Five things have to be true at once before one task digest is owed,
	# which is exactly why this is worth checking against a real stack rather
	# than only in unit tests:
	#   - the member's role still holds use_task_board ('student' does;
	#     'parent' holds no capabilities at all, and tasks::digest_recipients
	#     drops them for it),
	#   - their address is present AND verified — unverified is treated
	#     exactly as absent by every sender,
	#   - task_user_prefs.digest_at_minutes is not -1, the default, so nobody
	#     who has not asked is ever mailed,
	#   - they watch a task carrying something they have not read, by somebody
	#     other than themselves (their own actions never notify them): since
	#     notifications are stored one per recipient, that is an unread
	#     task_notification row, which a comment written by hand here does not
	#     make, so the row is written beside it,
	#   - and mail::is_due says their time has come round since the last one.
	# digest_at_minutes = 0 is midnight, so the last of those is true at
	# whatever hour this script happens to run.
	#
	# Same fixture discipline as the contact seeding above: an image pull
	# problem or SQLITE_BUSY against the running app container is a broken
	# FIXTURE, and reporting it as "the digest was never sent" would name the
	# wrong culprit.
	DIGEST_TO=digest@example.org
	task_seed_failed=0
	if ! sqlite_exec "
INSERT INTO auth_user (version, username, display_name, password_hash, role_name, created_at, email, email_verified_at,
                       attendance_editor, photo_uploader, content_drafter, clock_24h, date_order,
                       display_name_key, name_self_service, task_creator, google_email)
VALUES (0, 'digest-watcher', 'Digest Watcher', '', 'student', '2026-01-01T00:00:00.000',
        '${DIGEST_TO}', '2026-01-01T00:00:00.000', 0, 0, 0, 0, 'browser', 'digest watcher', 1, 0, '');
INSERT INTO auth_user (version, username, display_name, password_hash, role_name, created_at, email, email_verified_at,
                       attendance_editor, photo_uploader, content_drafter, clock_24h, date_order,
                       display_name_key, name_self_service, task_creator, google_email)
VALUES (0, 'digest-teammate', 'Digest Teammate', '', 'coach', '2026-01-01T00:00:00.000', '', NULL, 0, 0, 0, 0,
        'browser', 'digest teammate', 1, 0, '');
INSERT INTO task (version, status, title, description, type_id, start_date, end_date, sort_order, is_archived, created_at)
VALUES (0, 'todo', 'Deployment check: the daily digest', '', 0, NULL, NULL, 0, 0, '2026-01-01T00:00:00.000');
INSERT INTO task_watch (version, user_id, task_id, is_watching)
VALUES (0, (SELECT id FROM auth_user WHERE username = 'digest-watcher'),
           (SELECT id FROM task WHERE title = 'Deployment check: the daily digest'), 1);
INSERT INTO task_comment (version, task_id, author_id, body, is_deleted, created_at)
VALUES (0, (SELECT id FROM task WHERE title = 'Deployment check: the daily digest'),
           (SELECT id FROM auth_user WHERE username = 'digest-teammate'),
           'Something on this task worth being told about.', 0, '2026-01-01T00:00:00.000');
INSERT INTO task_notification (version, user_id, task_id, actor_id, kind, event_id, comment_id, created_at, read_at)
VALUES (0, (SELECT id FROM auth_user WHERE username = 'digest-watcher'),
           (SELECT id FROM task WHERE title = 'Deployment check: the daily digest'),
           (SELECT id FROM auth_user WHERE username = 'digest-teammate'), 'commented', 0,
           (SELECT id FROM task_comment WHERE body = 'Something on this task worth being told about.'),
           '2026-01-01T00:00:00.000', NULL);
INSERT INTO task_user_prefs (version, user_id, watch_on_assign, watch_on_create, digest_at_minutes, show_read_notifications)
VALUES (0, (SELECT id FROM auth_user WHERE username = 'digest-watcher'), 1, 1, 0, 0);
UPDATE email_digest_watermark SET sent_through = '2020-01-01T00:00:00.000'
 WHERE recipient = 'task:${DIGEST_TO}';
"; then
		task_seed_failed=1
		printf '  SKIP  seeding the task digest fixture (sqlite_exec failed — image pull problem or SQLITE_BUSY against the running app container, not a product defect)\n'
	fi

	# The UPDATE above normally matches nothing, and that is correct rather
	# than a mistake: this member has never been sent a digest, so no
	# watermark row exists, and mail::is_due treats a missing watermark as
	# "owed their next one" — due as soon as their time of day has passed.
	# It is here for a re-run against a data directory that already has a
	# row, and to say out loud that the task digest's watermark is keyed
	# 'task:' + address, never the bare address: the contact digest owns the
	# bare-address row, and sharing one would make each digest suppress the
	# other about every other day.

	if [ "$task_seed_failed" = 1 ]; then
		printf '  SKIP  task digest delivery check (fixture seeding failed above, so there is nothing to have been delivered)\n'
	else
		docker rm -f "$APP" >/dev/null 2>&1
		docker run -d --name "$APP" --network "$NET" \
			-e NORTHTOWN_SMTP_HOST=ntr-verify-smtp \
			-e NORTHTOWN_SMTP_PORT=1025 \
			-e NORTHTOWN_SMTP_FROM=site@example.org \
			-e NORTHTOWN_CONTACT_NOTIFY_TO=team@example.org \
			-e NORTHTOWN_CONTACT_DIGEST_AT=00:00 \
			-e NORTHTOWN_SMTP_ENCRYPTION=none \
			-v "$WORK/data":/app/data -v "$WORK/media":/app/media "$IMAGE" >/dev/null
		sleep 8

		# Addressed to the MEMBER, and carrying the task digest's own
		# subject. A count would pass on the contact digest's message alone
		# and never notice this feature had not run at all.
		case "$(mailpit_has "$DIGEST_TO" 'on tasks you watch')" in
			found)
				pass "a task digest reached the SMTP server, addressed to the member who asked for it" ;;
			unreadable)
				printf '  SKIP  task digest delivery check (mailpit'"'"'s message list could not be parsed — fixture, not product)\n' ;;
			*)
				fail "no task digest addressed to $DIGEST_TO ever reached the SMTP server" ;;
		esac
	fi
else
	printf '  SKIP  SMTP check (could not start a mailpit container)\n'
fi

echo
if [ "$failures" -eq 0 ]; then
	echo "all deployment checks passed"
else
	echo "$failures deployment check(s) FAILED"
	exit 1
fi
