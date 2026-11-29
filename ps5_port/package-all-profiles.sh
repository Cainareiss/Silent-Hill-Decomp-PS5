#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
profiles=("$@")
if (( ${#profiles[@]} == 0 )); then
    read -r -a profiles <<<"$(python3 "$here/profile-info.py" --list)"
fi

for profile in "${profiles[@]}"; do
    echo "==> Packaging Silent Hill PS5 $profile"
    "$here/package.sh" "$profile"
done
