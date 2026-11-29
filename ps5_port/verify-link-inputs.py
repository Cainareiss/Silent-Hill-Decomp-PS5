#!/usr/bin/env python3
import shlex
import subprocess
import sys
from pathlib import Path


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: verify-link-inputs.py BUILD_DIR")
    build = Path(sys.argv[1]).resolve()
    result = subprocess.run(
        ["ninja", "-C", str(build), "-t", "commands", "SilentHillPC"],
        check=True,
        capture_output=True,
        text=True,
    )
    lines = [line for line in result.stdout.splitlines() if line.strip()]
    if not lines:
        raise SystemExit("ninja produced no SilentHillPC commands")

    inputs = []
    for token in shlex.split(lines[-1]):
        if token.endswith((".o", ".obj", ".a")) and not token.startswith("-"):
            path = Path(token)
            inputs.append(path if path.is_absolute() else build / path)
    missing = sorted({str(path) for path in inputs if not path.is_file()})
    if missing:
        print("missing compiled link inputs:", file=sys.stderr)
        for path in missing[:50]:
            print(f"  {path}", file=sys.stderr)
        raise SystemExit(1)
    if not inputs:
        raise SystemExit("no object/archive inputs found in the generated link command")
    print(f"verified {len(inputs)} compiled object/archive inputs")


if __name__ == "__main__":
    main()
