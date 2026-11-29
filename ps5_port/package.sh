#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
export PS5_PROFILE=${1:-${PS5_PROFILE:-2160p60}}

"$here/build.sh"
python3 "$here/make_folder.py"
