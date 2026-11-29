#!/usr/bin/env python3
import json
import sys
from pathlib import Path


def main():
    if len(sys.argv) != 5:
        raise SystemExit("usage: verify-sdk-profile.py SDL_PREFIX WIDTH HEIGHT FPS")
    prefix = Path(sys.argv[1])
    expected = {
        "width": int(sys.argv[2]),
        "height": int(sys.argv[3]),
        "fps": int(sys.argv[4]),
    }
    receipt = prefix / "share/SDL2/receipt.json"
    if not receipt.is_file():
        raise SystemExit(f"SDL2 profile receipt is missing: {receipt}")
    data = json.loads(receipt.read_text())
    actual = data.get("display_profile")
    if actual != expected:
        raise SystemExit(
            f"SDL2 profile mismatch: expected {expected}, receipt contains {actual}"
        )
    print(f"verified SDL2 display profile {expected['width']}x{expected['height']}@{expected['fps']}")


if __name__ == "__main__":
    main()
