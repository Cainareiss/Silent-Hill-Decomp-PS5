#!/usr/bin/env bash
# Uploads the selected profile's runtime assets (built from pc_port/assets, which the PC build copies next to the
# executable) into the title folder on the console, where the game finds them at
# /app0/assets when nothing overrides them under /data/SilentHill. Only files that are
# missing are sent.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PS5_HOST="${PS5_HOST:-192.168.1.85}"
FTP_PORT="${FTP_PORT:-2121}"
PS5_PROFILE="${PS5_PROFILE:-2160p60}"
TITLE_ID="${TITLE_ID:-$(python3 "$HERE/profile-info.py" "$PS5_PROFILE" title_id)}"
ROOT="/data/homebrew/$TITLE_ID/assets"
ASSETS="$HERE/../dist/$PS5_PROFILE/$TITLE_ID/assets"

sent=0
failed=0
while IFS= read -r f; do
    rel="${f#"$ASSETS"/}"
    dir="$(dirname "$rel")"
    url_dir="ftp://$PS5_HOST:$FTP_PORT$ROOT/"
    [ "$dir" != "." ] && url_dir="$url_dir$dir/"
    if curl -s --max-time 10 "$url_dir" | awk '{print $NF}' | grep -qxF "$(basename "$rel")"; then
        continue
    fi
    if curl -s --ftp-create-dirs -T "$f" "ftp://$PS5_HOST:$FTP_PORT$ROOT/$rel"; then
        sent=$((sent + 1))
    else
        failed=$((failed + 1))
        echo "asset upload failed: $rel" >&2
    fi
done < <(find "$ASSETS" -type f | sort)
echo "assets: $sent uploaded, $failed failed"
