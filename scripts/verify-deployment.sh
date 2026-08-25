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
	docker rm -f "$APP" "$PROXY" ntr-verify-smtp >/dev/null 2>&1 || true
	docker network rm "$NET" >/dev/null 2>&1 || true
	# The container runs as root, so the volumes it wrote are root-owned and
	# this script cannot remove them directly — see docs/known-issues.md.
	docker run --rm -v "$WORK":/w --entrypoint sh "$IMAGE" -c 'rm -rf /w/*' >/dev/null 2>&1 || true
	rmdir "$WORK" >/dev/null 2>&1 || true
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

echo "==> the attachment block (CUTOVER BLOCKER gating)"
[ "$(hdr /attachment/1.png Content-Security-Policy)" = "$HARD" ] \
	&& pass "header_down beats the site-wide CSP" || fail "/attachment/* got the permissive site-wide CSP"
[ "$(code /attachment/1.png)" = 404 ] && pass "/attachment/* is gated for an anonymous visitor" || fail "/attachment/* is $(code /attachment/1.png) for an anonymous visitor"
[ "$(docker logs "$APP" 2>&1 | grep -c 'attachment/1.png')" != 0 ] \
	&& pass "/attachment/* reaches the app (the membership check runs)" || fail "/attachment/* was answered by Caddy — the membership check is unreachable"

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

echo "==> mail leaves the building"
# A throwaway SMTP sink. This is the one thing no unit test can cover: that a
# real server on the other end accepts what Wt::Mail::Client sends. The
# Dockerfile and the Caddyfile were each broken the first time they actually
# ran, and mail has more failure modes than either.
docker run -d --name ntr-verify-smtp --network "$NET" axllent/mailpit >/dev/null 2>&1 || true
sleep 3

# The one throwaway image in this script with a real sqlite3 CLI: the app
# image only links libsqlite3 (the app embeds Wt::Dbo), it does not carry the
# sqlite3 binary. --user root because the app writes northtown.db as root
# (the app container runs as root too — see cleanup() above), and this
# image's own default user can read that file but not write it.
SQLITE_IMAGE=keinos/sqlite3
sqlite_exec() {
	docker run --rm --user root -v "$WORK/data":/data --entrypoint sqlite3 "$SQLITE_IMAGE" /data/northtown.db "$1"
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

		delivered=$(docker exec ntr-verify-smtp sh -c 'wget -qO- http://localhost:8025/api/v1/messages 2>/dev/null' | grep -c '"To"' || true)
		if [ "${delivered:-0}" != "0" ]; then
			pass "a message reached a real SMTP server"
		else
			# The check the spec promised: a fresh contact submission was seeded
			# and the watermark backdated so this digest is genuinely due, so
			# zero delivered here means real delivery is broken, not that there
			# was nothing to send.
			fail "the seeded contact submission never reached the SMTP server"
		fi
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
