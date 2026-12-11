#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/.." && pwd)
psycross=$repo/pc_port/PsyCross
base=$repo/PsyCross-ps5-port.patch
startup=$repo/PsyCross-ps5-startup.patch
trace=$here/psycross-trace.patch
r22=$here/psycross-r22.patch
r23=$here/psycross-r23.patch

if [[ ! -f $psycross/CMakeLists.txt ]]; then
    echo "PsyCross submodule is missing; run: git submodule update --init --recursive" >&2
    exit 2
fi

# Compose both revisions against the pinned commit in an isolated index. Git
# can then check and apply the complete change to a pristine tree atomically,
# even when both patches edit the same hunk. Leave the developer's index alone.
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
pinned=$(git -C "$repo" rev-parse HEAD:pc_port/PsyCross)
(
    export GIT_INDEX_FILE="$tmp/index"
    git -C "$psycross" read-tree "$pinned"
    git -C "$psycross" apply --cached "$base"
    git -C "$psycross" apply --cached "$startup"
    git -C "$psycross" diff --no-ext-diff --binary --cached "$pinned" > "$tmp/startup.patch"
    git -C "$psycross" apply --cached "$trace"
    git -C "$psycross" diff --no-ext-diff --binary --cached "$pinned" > "$tmp/trace.patch"
    git -C "$psycross" apply --cached "$r22"
    git -C "$psycross" diff --no-ext-diff --binary --cached "$pinned" > "$tmp/r22.patch"
    git -C "$psycross" apply --cached "$r23"
    git -C "$psycross" diff --no-ext-diff --binary --cached "$pinned" > "$tmp/complete.patch"
)

if git -C "$psycross" apply --reverse --check "$tmp/complete.patch" >/dev/null 2>&1; then
    echo "PsyCross PS5 patches already applied"
elif git -C "$psycross" apply --reverse --check "$tmp/r22.patch" >/dev/null 2>&1; then
    git -C "$psycross" apply "$r23"
    echo "Added r23 texture isolation and presentation recorder"
elif git -C "$psycross" apply --reverse --check "$tmp/trace.patch" >/dev/null 2>&1; then
    git -C "$psycross" apply "$r22"
    git -C "$psycross" apply "$r23"
    echo "Added vertex-buffer ownership fix and GPU diagnostics"
elif git -C "$psycross" apply --reverse --check "$tmp/startup.patch" >/dev/null 2>&1; then
    git -C "$psycross" apply "$trace"
    git -C "$psycross" apply "$r22"
    git -C "$psycross" apply "$r23"
    echo "Added continuous PsyCross diagnostics"
elif git -C "$psycross" apply --reverse --check "$base" >/dev/null 2>&1; then
    git -C "$psycross" apply --check "$startup"
    git -C "$psycross" apply "$startup"
    git -C "$psycross" apply "$trace"
    git -C "$psycross" apply "$r22"
    git -C "$psycross" apply "$r23"
    echo "Upgraded PsyCross PS5 startup"
elif git -C "$psycross" apply --check "$tmp/complete.patch"; then
    git -C "$psycross" apply "$tmp/complete.patch"
    echo "Applied PsyCross PS5 patches"
else
    echo "PsyCross source conflicts with the pinned PS5 patches" >&2
    exit 2
fi
