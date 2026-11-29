#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/.." && pwd)
psycross=$repo/pc_port/PsyCross
patch=$repo/PsyCross-ps5-port.patch

if [[ ! -f $psycross/CMakeLists.txt ]]; then
    echo "PsyCross submodule is missing; run: git submodule update --init --recursive" >&2
    exit 2
fi

if git -C "$psycross" apply --reverse --check "$patch" >/dev/null 2>&1; then
    echo "PsyCross PS5 patch already applied"
elif git -C "$psycross" apply --check "$patch"; then
    git -C "$psycross" apply "$patch"
    echo "Applied PsyCross PS5 patch"
else
    echo "PsyCross is neither pristine nor compatible with the pinned PS5 patch" >&2
    exit 2
fi
