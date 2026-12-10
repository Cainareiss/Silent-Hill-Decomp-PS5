#!/usr/bin/env python3
"""Exercise the PS5 movie entry with synthetic STR sectors and mocked devices."""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def video_sector(width, height, index):
    raw = bytearray(2352)
    raw[18] = 0x48
    # Six zero-DC/EOB blocks per macroblock produce uniform gray video.
    bits = ("000000000010" * 6) * (width // 16) * (height // 16)
    bits += "0" * (-len(bits) % 16)
    data = struct.pack("<HHHH", 0, 0x3800, 1, 2)
    data += b"".join(struct.pack("<H", int(bits[n:n+16], 2)) for n in range(0, len(bits), 16))
    assert len(data) <= 2016
    struct.pack_into("<HHHHIIHH", raw, 24, 0x160, 0x8001, 0, 1, index,
                     len(data) // 2, width, height)
    raw[56:56+len(data)] = data
    return raw


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdl-include", type=Path, required=True,
                        help="Directory containing SDL.h from SDL2")
    args = parser.parse_args()
    if not (args.sdl_include / "SDL.h").is_file():
        parser.error("--sdl-include must contain SDL.h")
    with tempfile.TemporaryDirectory(prefix="ps5-fmv-check-") as work:
        work = Path(work)
        source = (ROOT / "pc_port/src/fmv/fmv_player.cpp").read_text()
        functions = sorted(set(re.findall(r"\b(gl[A-Z]\w+)\(", source)))
        (work / "gl-mocks.inc").write_text(
            "static void assign_gl_mocks(){\n" +
            "".join(f"glad_{name}=mock(glad_{name});\n" for name in functions) + "}\n")
        audio = bytearray(2352)
        audio[18], audio[19] = 4, 1
        (work / "fixture.bin").write_bytes(
            audio + b"".join(video_sector(32 if n % 2 else 16, 16, n+1) for n in range(5)))
        (work / "invalid.bin").write_bytes(video_sector(31, 16, 1))
        flags = ["-g", "-O1", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                 "-ffunction-sections", "-fdata-sections", "-DSH_PS5"]
        flags += [f"-I{p}" for p in (ROOT / "pc_port/include",
                  ROOT / "pc_port/PsyCross/include", ROOT / "ps5_port/shim",
                  args.sdl_include.resolve(), work)]
        objects = []
        for name in ("pc_port/src/fmv/mdec.c", "pc_port/src/fmv/str_demux.c",
                     "pc_port/PsyCross/src/render/glad.c"):
            obj = work / (Path(name).stem + ".o")
            subprocess.run(["gcc", *flags, "-c", ROOT / name, "-o", obj], check=True)
            objects.append(obj)
        subprocess.run(["g++", "-std=c++17", *flags, Path(__file__).with_name("fmv_smoke.cpp"),
                        *objects, "-Wl,--gc-sections", "-ldl", "-o", work / "check"], check=True)
        env = dict(os.environ)
        # LeakSanitizer requires ptrace, which is unavailable in some build hosts.
        # Address and undefined-behavior checks remain active.
        env.setdefault("ASAN_OPTIONS", "detect_leaks=0:halt_on_error=1")
        env.setdefault("UBSAN_OPTIONS", "halt_on_error=1")
        subprocess.run([work / "check"], cwd=work, env=env, check=True)


if __name__ == "__main__":
    main()
