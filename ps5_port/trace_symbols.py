"""Create a compact, build-matched function index from the unstripped target PIE."""
import struct
import subprocess
import zlib


def write_symbols(pie, destination, build_id):
    # Use real function lengths. Never map a padding gap to the closest function.
    listing = subprocess.check_output(
        ["llvm-nm", "--defined-only", "--numeric-sort", "--print-size", "--demangle", str(pie)],
        text=True, errors="replace")
    anchor = None
    spans = {}
    for line in listing.splitlines():
        fields = line.split(None, 3)
        if len(fields) != 4 or fields[2] not in ("t", "T", "W", "w"):
            continue
        addr, size = (int(x, 16) for x in fields[:2])
        if not size:
            continue
        name = fields[3]
        if name == "ps5_trace_start":
            anchor = addr
        if addr not in spans or size > spans[addr][0]:
            spans[addr] = (size, name)
    if anchor is None or not spans or len(spans) > 200000:
        raise ValueError("missing PS5 crash symbol anchor or invalid symbol count")
    rows, strings = bytearray(), bytearray()
    for addr, (size, name) in sorted(spans.items()):
        rows.extend(struct.pack("<III", addr, addr + size, len(strings)))
        strings.extend(name.encode("ascii", "replace")[:150] + b"\0")
    data = rows + strings
    if len(data) > 16 * 1024 * 1024:
        raise ValueError("PS5 symbol index exceeds runtime limit")
    destination.write_bytes(struct.pack("<32sIIII", build_id.encode("ascii"), anchor,
                                         len(spans), len(data), zlib.crc32(data)) + data)
    print(f"PS5 diagnostics: {len(spans)} functions, build {build_id}")
