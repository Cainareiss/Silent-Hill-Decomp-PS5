#!/usr/bin/env python3
import argparse
import json
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description="Write a verified PS5 SDL display-profile receipt")
    parser.add_argument("prefix", type=Path)
    parser.add_argument("width", type=int)
    parser.add_argument("height", type=int)
    parser.add_argument("fps", type=int)
    parser.add_argument("--sdl-commit", default="unknown")
    args = parser.parse_args()

    if (args.width, args.height) not in ((1920, 1080), (2560, 1440), (3840, 2160)):
        parser.error("unsupported PS5 output resolution")
    if args.fps not in (60, 120):
        parser.error("PS5 output refresh must be 60 or 120")
    if not (args.prefix / "lib/libSDL2.a").is_file():
        parser.error(f"SDL static library is missing under {args.prefix}")

    destination = args.prefix / "share/SDL2/receipt.json"
    destination.parent.mkdir(parents=True, exist_ok=True)
    receipt = {
        "schema_version": 1,
        "mode": "native",
        "hardware_run": False,
        "display_profile": {
            "width": args.width,
            "height": args.height,
            "fps": args.fps,
        },
        "sdl_commit": args.sdl_commit,
        "adapter": "PS5 OpenGL 1.0.2 runtime display modes",
    }
    destination.write_text(json.dumps(receipt, indent=2) + "\n")
    print(destination)


if __name__ == "__main__":
    main()
