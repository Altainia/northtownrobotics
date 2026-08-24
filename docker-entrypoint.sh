#!/bin/sh
# Seeds the approot's content/ directory on first boot, then hands off.
#
# Why this exists: the app reads its tier-1 content fixtures from
# <approot>/content (main.cpp: `content_dir = app_root / "content"` — there is
# no --content-dir flag), and the approot is a VOLUME. Content baked straight
# into /app/data at image build time is therefore invisible the moment an
# operator bind-mounts a real directory over it, which is the normal
# production choice — the site then boots with no fixtures and serves its 404
# page for every URL, including "/". That is exactly what the first working
# build of this image did.
#
# So the image keeps a pristine copy outside the volume and this copies it in
# when, and only when, the volume has no content of its own.
set -eu

# Must stay in step with the --approot value in the Dockerfile's CMD.
APPROOT="${NORTHTOWN_APPROOT:-/app/data}"

if [ ! -f "$APPROOT/content/pages.json" ]; then
	echo "entrypoint: no content in $APPROOT — seeding from the image's pristine copy"
	mkdir -p "$APPROOT/content"
	cp -a /app/content-seed/. "$APPROOT/content/"
fi

# Never overwrites an existing copy. Tier-1 content seeds into the database
# exactly once (CLAUDE.md), after which the operator's own edits live in
# northtown.db and are exported back with --export-content; replacing
# content/ on every boot would quietly hand them a stale set of files and
# make that export lie.

exec "$@"
