#!/usr/bin/env bash
# Pull the current site's assets into the local media store.
#
# Development convenience, run once per checkout. Its output is NEVER
# committed: media/ holds student photographs and is gitignored.
#
# No words are written: an image has none of its own, and each place that shows
# it is described there. A place with no words draws nothing, and the admin's
# "Missing descriptions" worklist lists every one still to describe.
set -euo pipefail

MEDIA_DIR="${1:-media}"
SITE="https://northtownrobotics.com"

mkdir -p "$MEDIA_DIR/img"

echo "Discovering assets from $SITE ..."
PAGES=(/ /frc /ftc-1 /media /resources /sponsors /upcoming-events \
       /robbie-14 /guido-15 /tim-16 /dennis-copperbottom-17 /king-scott-18 \
       /tim-v2-19-1 /heckroot-copperbot-20 /ritter-critter-22 \
       /win-nguyen-23-1 /louis-the-xvi-v-24-1 /unnamed-robot-25-1)

URLS_FILE="$(mktemp)"
trap 'rm -f "$URLS_FILE"' EXIT

for page in "${PAGES[@]}"; do
  curl -sS -L --max-time 30 "$SITE$page" \
    | grep -oE '//img1\.wsimg\.com/isteam/[^"\\ ]+' \
    | sed 's|/:/.*||' \
    >> "$URLS_FILE" || true
done

sort -u "$URLS_FILE" -o "$URLS_FILE"

echo "Downloading $(wc -l < "$URLS_FILE") unique assets at full resolution ..."
: > "$MEDIA_DIR/manifest.partial.json"

while read -r url; do
  [ -z "$url" ] && continue
  filename="$(basename "${url%%\?*}")"
  # Percent-decode so the on-disk name is readable.
  filename="$(printf '%b' "${filename//%/\\x}")"
  target="$MEDIA_DIR/img/$filename"

  if curl -sS -L --max-time 60 "https:$url" -o "$target"; then
    printf '    {"key": "TODO.%s", "file": "img/%s"},\n' \
      "$(echo "$filename" | tr -cd '[:alnum:]' | cut -c1-20)" "$filename" \
      >> "$MEDIA_DIR/manifest.partial.json"
  else
    echo "  WARN: failed to download $url" >&2
  fi
done < "$URLS_FILE"

cat <<EOF

Downloaded into $MEDIA_DIR/img/.

Next steps, by hand:
  1. Open $MEDIA_DIR/manifest.partial.json and turn it into $MEDIA_DIR/manifest.json
     with the shape:
       {"assets": [...], "media_items": [], "alumni": [], "staff": [], "places": []}
  2. Replace every "TODO.*" key with a stable name: logo.site, logo.frc,
     logo.ftc, robot.<slug>.hero, sponsor.<name>, media.<year>.<n>
  3. Describe every place an image is shown: words go on each album item,
     staff and alumni entry ("alt", "credit", "decorative") and on each entry
     of the "places" array, never on the image. A "places" entry with blank
     alt text and "decorative": false, or a place key that does not read, is
     DROPPED at startup with an error line; a place with no words draws nothing.
  4. REVIEW EVERY PHOTOGRAPH. Images of students need consent before they go
     into the media store, even though it is not committed to git.
  5. Delete anything you are not going to use.

Inventory of what was pulled:
EOF
ls -la "$MEDIA_DIR/img/"
