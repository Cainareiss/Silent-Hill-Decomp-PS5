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
    config = prefix / "include/SDL2/SDL_config.h"
    if not config.is_file() or "#define SDL_AUDIO_DRIVER_PS5 1" not in config.read_text():
        raise SystemExit("SDL2 lacks native PS5 audio; apply SDL2-native-audio.patch and rebuild SDL2")
    print(f"verified SDL2 display profile {expected['width']}x{expected['height']}@{expected['fps']}")


if __name__ == "__main__":
    main()
