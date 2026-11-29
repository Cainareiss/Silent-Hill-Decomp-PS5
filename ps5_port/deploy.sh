#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PS5_HOST="${PS5_HOST:-192.168.1.85}"
FTP_PORT="${FTP_PORT:-2121}"
PS5_PROFILE="${PS5_PROFILE:-2160p60}"
export PS5_PROFILE
TITLE_ID=$(python3 "$HERE/profile-info.py" "$PS5_PROFILE" title_id)

LOG="$(mktemp)"
trap 'rm -f "$LOG"' EXIT
if ! "$HERE/build.sh" > "$LOG" 2>&1; then
    cat "$LOG" >&2
    echo "build failed: nothing uploaded" >&2
    exit 1
fi
python3 "$HERE/make_folder.py" | tail -1
TITLE_ID="$TITLE_ID" "$HERE/upload_assets.sh" || true

for attempt in 1 2 3 4 5 6; do
    if curl -s -T "$HERE/../dist/$PS5_PROFILE/$TITLE_ID/eboot.bin" "ftp://$PS5_HOST:$FTP_PORT/data/homebrew/$TITLE_ID/eboot.bin"; then
        echo "uploaded eboot.bin"
        exit 0
    fi
    echo "upload failed (attempt $attempt): the app is probably open; retrying in 5 s"
    sleep 5
done
echo "upload failed: close the app on the console and run this again" >&2
exit 1
