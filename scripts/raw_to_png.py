#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""Turns the raw screens PushFPS Native's test mode writes (screen_<n>_<w>x<h>_fmt<format>.raw)
into PNG files. Usage: raw_to_png.py <folder> <output folder> [name prefix]"""
import re
import struct
import sys
from pathlib import Path

from PIL import Image

src, dst = Path(sys.argv[1]), Path(sys.argv[2])
prefix = sys.argv[3] if len(sys.argv) > 3 else "menu"
dst.mkdir(parents=True, exist_ok=True)
for f in sorted(src.glob("screen_*.raw")):
    m = re.match(r"screen_(\d+)_(\d+)x(\d+)_fmt(\d+)\.raw", f.name)
    if not m:
        continue
    n, w, h, fmt = map(int, m.groups())
    data = f.read_bytes()
    if fmt == 28:          # R8G8B8A8_UNORM
        img = Image.frombytes("RGBA", (w, h), data)
    elif fmt == 87:        # B8G8R8A8_UNORM
        img = Image.frombytes("RGBA", (w, h), data, "raw", "BGRA")
    else:
        print(f"skipped {f.name}: format {fmt}")
        continue
    img.convert("RGB").save(dst / f"{prefix}-{n}.png")
    print(f"wrote {prefix}-{n}.png")
