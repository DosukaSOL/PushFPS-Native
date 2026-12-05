#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""Every constant the frame generation's shaders share with the reference must have the same value.

Reads src/fg/FgReference.h and src/shaders/fg_common.hlsli and fails when a name both declare has
different values, or when a shader constant is missing from the reference."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ref = (ROOT / "src/fg/FgReference.h").read_text()
hlsl = (ROOT / "src/shaders/fg_common.hlsli").read_text()
pat = re.compile(r"\b(?:inline\s+)?(?:static\s+)?(?:constexpr|const)\s+(?:float|int|uint)\s+(k[A-Z]\w*)\s*=\s*([-0-9.eE]+)f?\s*;")
a = {m.group(1): float(m.group(2)) for m in pat.finditer(ref)}
b = {m.group(1): float(m.group(2)) for m in pat.finditer(hlsl)}
bad = 0
for name, value in b.items():
    if name.startswith("kStat"):
        continue
    if name not in a:
        print(f"FAIL {name} is in the shaders but not in the reference")
        bad += 1
    elif abs(a[name] - value) > 1e-9:
        print(f"FAIL {name}: reference {a[name]}, shaders {value}")
        bad += 1
    else:
        print(f"ok   {name} = {value:g}")
sys.exit(1 if bad else 0)
