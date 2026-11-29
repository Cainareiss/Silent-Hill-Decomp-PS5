#!/usr/bin/env python3
import json
import sys
from pathlib import Path


def main():
    profiles = json.loads((Path(__file__).with_name("profiles.json")).read_text())
    if len(sys.argv) == 2 and sys.argv[1] == "--list":
        print(" ".join(profiles))
        return
    if len(sys.argv) != 3:
        raise SystemExit("usage: profile-info.py PROFILE FIELD | --list")
    profile, field = sys.argv[1:]
    if profile not in profiles:
        raise SystemExit(
            f"unknown profile '{profile}' (use {', '.join(profiles)})"
        )
    if field not in profiles[profile]:
        raise SystemExit(f"unknown profile field: {field}")
    print(profiles[profile][field])


if __name__ == "__main__":
    main()
