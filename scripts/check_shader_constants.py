#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""Every constant the shaders share with their reference must have the same value.

Frame generation: src/fg/FgReference.h and src/shaders/fg_common.hlsli. AI picture enhancement:
src/enhance/EnhanceRules.h and src/shaders/enh_*.hlsl(i), its colour matrices included. Fails when a name both
declare has different values, or when a shader constant is missing from the reference."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
pat = re.compile(r"\b(?:inline\s+)?(?:static\s+)?(?:constexpr|const)\s+(?:float|int|uint)\s+(k[A-Z]\w*)\s*=\s*([-0-9.eE]+)f?\s*;")
bad = 0


def scalars(reference, shaders, skip=()):
    global bad
    a = {m.group(1): float(m.group(2)) for m in pat.finditer(reference)}
    b = {m.group(1): float(m.group(2)) for m in pat.finditer(shaders)}
    for name, value in b.items():
        if name.startswith(skip):
            continue
        if name not in a:
            print(f"FAIL {name} is in the shaders but not in the reference")
            bad += 1
        elif abs(a[name] - value) > 1e-9:
            print(f"FAIL {name}: reference {a[name]}, shaders {value}")
            bad += 1
        else:
            print(f"ok   {name} = {value:g}")
    return len(b)


scalars((ROOT / "src/fg/FgReference.h").read_text(), (ROOT / "src/shaders/fg_common.hlsli").read_text(), skip=("kStat",))

rules = (ROOT / "src/enhance/EnhanceRules.h").read_text()
enh = "\n".join(p.read_text() for p in sorted((ROOT / "src/shaders").glob("enh_*.hlsl*")))
if scalars(rules, enh) < 12:
    print("FAIL the enhancement's shaders name fewer constants than expected")
    bad += 1
# The 3x3 colour matrices, number for number.
numbers = lambda text: [float(x.rstrip("f")) for x in re.findall(r"-?[0-9]+\.[0-9]+f?", text)]
ref_m = {m.group(1): numbers(m.group(2)) for m in re.finditer(r"inline constexpr M3 (k\w+)\{\{([^}]*)\}\};", rules)}
hlsl_m = {m.group(1): numbers(m.group(2)) for m in re.finditer(r"static const float3x3 (k\w+) = \{([^}]*)\};", enh)}
for name, values in hlsl_m.items():
    if name not in ref_m:
        print(f"FAIL matrix {name} is in the shaders but not in the reference")
        bad += 1
    elif len(values) != 9 or len(ref_m[name]) != 9 or any(abs(x - y) > 1e-9 for x, y in zip(values, ref_m[name])):
        print(f"FAIL matrix {name} differs")
        bad += 1
    else:
        print(f"ok   matrix {name}")
if len(hlsl_m) != 6 or len(ref_m) != 6:
    print(f"FAIL six colour matrices were expected ({len(ref_m)} in the reference, {len(hlsl_m)} in the shaders)")
    bad += 1
sys.exit(1 if bad else 0)
