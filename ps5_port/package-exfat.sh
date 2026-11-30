#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/.." && pwd)
export PS5_PROFILE=${1:-${PS5_PROFILE:-2160p60}}

title_id=$(python3 "$here/profile-info.py" "$PS5_PROFILE" title_id)
source=${PS5_TITLE_FOLDER:-$repo/dist/$PS5_PROFILE/$title_id}
output=${PS5_EXFAT_OUTPUT:-$repo/dist/$PS5_PROFILE/$title_id.exfat}
mkpfs_python=${MKPFS_PYTHON:-python3}

if [[ ! -d $source ]]; then
    echo "title folder not found: $source" >&2
    echo "Build it first with: ./ps5_port/package.sh $PS5_PROFILE" >&2
    exit 2
fi
if [[ ! -f $source/eboot.bin || ! -f $source/sce_sys/param.json || ! -f $source/sce_module/libc.prx ]]; then
    echo "title folder is incomplete: expected eboot.bin, sce_sys/param.json and sce_module/libc.prx" >&2
    exit 2
fi

mkdir -p "$(dirname -- "$output")"
"$mkpfs_python" -m mkpfs pack exfat "$source" "$output" \
    --cluster-size 65536 --overwrite
"$mkpfs_python" -m mkpfs verify "$output" --source-dir "$source" \
    --format exfat --require-game-files
sha256sum "$output"
echo "exFAT image: $output"
