#!/bin/sh
# Drops root, then seeds the approot's content/ directory on first boot.
#
# Why the privilege drop exists: the app writes northtown.db, the media
# manifest and its backups, uploaded images and task attachments straight onto
# bind mounts. Running as root means every one of those lands on the host
# owned by uid 0 — and media/ is a directory a coach provisions and edits BY
# HAND (scripts/provision-media.sh, manifest.json), so root-owned files there
# mean needing sudo to touch their own photograph store.
#
# The uid is taken FROM the data mount rather than baked into the image. A
# fixed uid would work only if the operator remembered to chown both
# directories to it first, and would still leave the photo store owned by a
# uid that is nobody's login. Taking it from the mount makes the README's
# plain `docker run` correct with no setup at all.
#
# Why this file also seeds content: the app reads its tier-1 content fixtures
# from <approot>/content (main.cpp: `content_dir = app_root / "content"` —
# there is no --content-dir flag), and the approot is a VOLUME. Content baked
# straight into /app/data at image build time is therefore invisible the
# moment an operator bind-mounts a real directory over it, which is the normal
# production choice — the site then boots with no fixtures and serves its 404
# page for every URL, including "/". That is exactly what the first working
# build of this image did.
set -eu

# Must stay in step with the --approot and --media-dir values in the
# Dockerfile's CMD.
APPROOT="${NORTHTOWN_APPROOT:-/app/data}"
MEDIA="${NORTHTOWN_MEDIA_DIR:-/app/media}"

# Never overwrites an existing copy. Tier-1 content seeds into the database
# exactly once (CLAUDE.md), after which the operator's own edits live in
# northtown.db and are exported back with --export-content; replacing
# content/ on every boot would quietly hand them a stale set of files and
# make that export lie.
seed_content() {
	if [ ! -f "$APPROOT/content/pages.json" ]; then
		echo "entrypoint: no content in $APPROOT — seeding from the image's pristine copy"
		mkdir -p "$APPROOT/content"
		cp -a /app/content-seed/. "$APPROOT/content/"
	fi
}

# Same rule as content, for the same reason: seeded once, never overwritten.
# A config file that the image rewrote on every boot would silently discard
# the operator's settings, which is worse than not having one — the whole
# point of moving it out of the image is that an edit survives a restart.
#
# Mode 600: this file may carry the SMTP password (see
# mail::prefer_environment), and it sits in a bind-mounted directory whose
# other contents are deliberately readable.
seed_config() {
	if [ ! -f "$APPROOT/wt_config.xml" ]; then
		echo "entrypoint: no wt_config.xml in $APPROOT — seeding from the image's pristine copy"
		cp -a /app/wt_config-seed.xml "$APPROOT/wt_config.xml"
	fi
	chmod 600 "$APPROOT/wt_config.xml"
}

# The operator's own --user wins, and none of the uid logic below runs: they
# have already made the choice this script exists to make for them, and we are
# not root any more anyway, so chown and gosu would both fail. Content still
# needs seeding — if their uid cannot write the mount, that fails here, loudly,
# which is the right place for it to fail.
if [ "$(id -u)" -ne 0 ]; then
	seed_content
	seed_config
	exec "$@"
fi

# stat, not a baked-in constant: a bind mount reports the host directory's
# owner, which is the uid whose files these are going to be.
target_uid=$(stat -c %u "$APPROOT")
target_gid=$(stat -c %g "$APPROOT")

if [ "$target_uid" = 0 ]; then
	# Either a docker-managed volume docker just created, or a bind mount the
	# operator made with sudo. stat cannot tell those apart, so say which one
	# this is being treated as rather than deciding it silently.
	target_uid=10001
	target_gid=10001
	echo "entrypoint: $APPROOT is owned by root — treating it as a fresh docker volume and"
	echo "entrypoint: running as ${target_uid}:${target_gid}. If it is a bind mount you created"
	echo "entrypoint: with sudo, chown it to the account that should own the site's data."
fi

# Chown ONLY an empty directory. An empty one is a volume docker just created,
# where the ownership is ours to set and costs nothing. A directory with
# anything in it is the operator's own tree — rewriting the ownership of a
# coach's photograph store is not this script's business, and doing it
# recursively over a large media directory would be slow as well as rude.
claim_if_empty() {
	[ -d "$1" ] || return 0
	if [ -z "$(ls -A "$1" 2>/dev/null)" ]; then
		chown "${target_uid}:${target_gid}" "$1"
	fi
}
claim_if_empty "$APPROOT"
claim_if_empty "$MEDIA"

# A non-empty directory we did not claim has to be writable by the uid we are
# about to become, or the failure surfaces much later and much worse: the site
# boots, serves every page correctly, and then a manifest save or an
# attachment upload fails with nothing on screen explaining why.
#
# gosu runs the test AS the target uid, which is the only way to ask the
# question that matters — root's own access says nothing about theirs.
require_writable() {
	[ -d "$1" ] || return 0
	if ! gosu "${target_uid}:${target_gid}" test -w "$1"; then
		echo "entrypoint: ${target_uid}:${target_gid} cannot write $1, and it is not empty," >&2
		echo "entrypoint: so this will not take ownership of it. On the host, run:" >&2
		echo "entrypoint:   chown -R ${target_uid}:${target_gid} <the directory mounted at $1>" >&2
		exit 1
	fi
}
require_writable "$APPROOT"
require_writable "$MEDIA"

# Seeded as the target uid, not as root: files copied in here are read and
# rewritten by the app for the life of the deployment.
seed_content
seed_config
chown -R "${target_uid}:${target_gid}" "$APPROOT/content"
chown "${target_uid}:${target_gid}" "$APPROOT/wt_config.xml"

exec gosu "${target_uid}:${target_gid}" "$@"
