#!/usr/bin/env python3
"""Build a sorted GHG/GSC manifest from QuickBMS -l listings."""
import pathlib
import sys

assets = set()
for arg in sys.argv[1:]:
    for line in pathlib.Path(arg).read_text(errors="ignore").splitlines():
        parts = line.split(None, 2)
        if len(parts) != 3:
            continue
        name = parts[2].strip()
        if name.upper().endswith((".GHG", ".GSC")):
            assets.add(name.replace("/", "\\"))
for name in sorted(assets, key=str.lower):
    print(name)
