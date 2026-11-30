#!/usr/bin/env python3
"""Check the ELF load segment layout in a linked ELF or packaged PS5 executable."""

import argparse
import struct
from pathlib import Path


ELF_HEADER = struct.Struct("<16sHHIQQQIHHHHHH")
PROGRAM_HEADER = struct.Struct("<IIQQQQQQ")
SELF_MAGICS = (0xEEF51454, 0x1D3D154F)


def verify(path):
    data = path.read_bytes()
    base = 0
    end = len(data)
    if len(data) >= 32 and struct.unpack_from("<I", data)[0] in SELF_MAGICS:
        segment_count = struct.unpack_from("<H", data, 24)[0]
        base = 32 + 32 * segment_count
        end = struct.unpack_from("<H", data, 12)[0]
        if end > len(data):
            raise ValueError("truncated container header")
    if base + ELF_HEADER.size > end:
        raise ValueError("truncated ELF header")
    ident, _, _, _, _, phoff, _, _, ehsize, entsize, count, *_ = ELF_HEADER.unpack_from(data, base)
    if ident[:7] != b"\x7fELF\x02\x01\x01" or ehsize != ELF_HEADER.size:
        raise ValueError("expected a little-endian ELF64 header")
    if phoff < ehsize or entsize != PROGRAM_HEADER.size or base + phoff + entsize * count > end:
        raise ValueError("invalid ELF program header table")

    loads = 0
    for index in range(count):
        at = base + phoff + index * entsize
        kind, _, offset, vaddr, _, filesz, memsz, align = PROGRAM_HEADER.unpack_from(data, at)
        if kind != 1:  # PT_LOAD
            continue
        loads += 1
        if filesz > memsz:
            raise ValueError(f"PT_LOAD[{index}] has p_filesz larger than p_memsz")
        if align > 1 and (align & (align - 1) or (offset - vaddr) % align):
            raise ValueError(f"PT_LOAD[{index}] invalid alignment: p_offset={offset:#x}, "
                             f"p_vaddr={vaddr:#x}, p_align={align:#x}")
        if base == 0 and offset + filesz > end and filesz:
            raise ValueError(f"PT_LOAD[{index}] extends beyond ELF")
    if not loads:
        raise ValueError("ELF has no PT_LOAD segment")
    return loads


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    args = parser.parse_args()
    try:
        total = verify(args.binary)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{args.binary}: {exc}\n")
    print(f"{args.binary}: {total} ELF load segments passed layout checks")
