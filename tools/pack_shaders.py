#!/usr/bin/env python3
"""Pack ShaderCache/*.bin into one file: pack_shaders.py <cache dir> <out file>. Format: PackRecord in src/shaders/cache_files.c."""
import pathlib
import struct
import sys


def fnv(data):
    h = 1469598103934665603
    for b in data:
        h = (h ^ b) * 1099511628211 & 0xFFFFFFFFFFFFFFFF
    return h


files = sorted(pathlib.Path(sys.argv[1]).glob("*.bin"))
if not files:
    sys.exit("no shaders found")
out = bytearray(b"SAGAPK01")
for f in files:
    data = f.read_bytes()
    if data[:8] != b"SAGASH02":
        sys.exit(f"{f}: not a cached shader (run git lfs pull?)")
    source, function, profile, flags, size = struct.unpack_from("<5I", data, 8)
    if len(data) != 36 + source + function + profile + size or not size:
        sys.exit(f"{f}: damaged")
    code = data[-size:]
    out += struct.pack("<QQII", int(f.stem, 16), fnv(code), source, size) + code
pathlib.Path(sys.argv[2]).write_bytes(out)
print(f"packed {len(files)} shaders, {len(out)} bytes")
