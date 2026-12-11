#!/usr/bin/env python3
"""Host checks of PS5 texture transfers and native asset staging, ASan/UBSan."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
flags = ["-g", "-O1", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
         "-ffunction-sections", "-fdata-sections"]
flags += [f"-I{root / path}" for path in ("pc_port/PsyCross/include", "pc_port/include", "ps5_port/shim")]
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1")
with tempfile.TemporaryDirectory(prefix="sh-menu-check-") as work:
    work = Path(work)
    glad = work / "glad.o"
    subprocess.run(["gcc", *flags, "-c", root / "pc_port/PsyCross/src/render/glad.c", "-o", glad], check=True)
    for name, compiler, extra in (("texture_transfer.cpp", "g++", [str(glad), "-ldl"]),
                                  ("asset_copy.c", "gcc", ["-pthread"])):
        exe = work / Path(name).stem
        subprocess.run([compiler, *flags, root / "ps5_port/tests" / name,
                        *extra, "-Wl,--gc-sections", "-o", exe], check=True)
        subprocess.run([exe], env=env, check=True)
