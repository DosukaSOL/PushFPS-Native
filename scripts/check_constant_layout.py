#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""Every block of constants the C++ hands a shader must lie in memory as the shader's cbuffer reads it.

A field the C++ puts at another place than the shader reads it, or a block longer than the buffer it is
copied into, compiles everywhere and gives a wrong picture or nothing at all. PushFPS 4.8 found such a fault
(four constants moved past the end of what was handed over by padding put before them) only by reading the
offsets: this script reads them for every pass here.

The shader side: each cbuffer laid out by HLSL's packing rules for constant buffers (a vector never crosses
a 16-byte boundary). The C++ side: the block that is handed over for that shader (a struct, an anonymous
struct at the call, or an array), laid out as the compiler does for 4-byte fields. Compared scalar by
scalar: the same offset, a float where the shader has a float and a whole number where it has one (int and
uint are taken as one: both are 32-bit whole numbers). Fields the C++ leaves out at the end must be the
shader's padding (named pad*); they are zero (the upload clears the buffer first). Fails for any difference,
for a C++ block longer than the shader's cbuffer, and for one longer than the 64 bytes the frame generation
and enhancement passes copy."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
bad = 0

SIZES = {"float": ("f", 1), "int": ("i", 1), "uint": ("i", 1), "bool": ("i", 1)}


def hlsl_type(t):
    m = re.fullmatch(r"(float|int|uint|bool)([1-4])?", t)
    if not m:
        raise SystemExit(f"check_constant_layout: a type this script does not lay out: {t}")
    return SIZES[m.group(1)][0], int(m.group(2) or 1)


def shader_layout(path):
    """[(offset, kind, name)] for every scalar of the file's one cbuffer, and its size in bytes."""
    text = path.read_text()
    m = re.search(r"cbuffer\s+\w+\s*:\s*register\(b0\)\s*\{(.*?)\};", text, re.S)
    if not m:
        raise SystemExit(f"check_constant_layout: no cbuffer in {path.name}")
    body = re.sub(r"//[^\n]*", "", m.group(1))
    out, offset = [], 0
    for decl in body.split(";"):
        decl = decl.strip()
        if not decl:
            continue
        parts = decl.split(None, 1)
        kind, count = hlsl_type(parts[0])
        for name in (n.strip() for n in parts[1].split(",")):
            size = 4 * count
            if offset // 16 != (offset + size - 1) // 16:          # a vector does not cross a 16-byte register
                offset = (offset + 15) // 16 * 16
            for c in range(count):
                out.append((offset + 4 * c, kind, name))
            offset += size
    return out, (offset + 15) // 16 * 16


CPP_KINDS = {"INT": "i", "int": "i", "int32_t": "i", "UINT": "i", "uint32_t": "i", "unsigned": "i", "float": "f"}


def cpp_fields(body):
    """[(offset, kind, name)] for a C++ field list of 4-byte scalars and arrays of them."""
    body = re.sub(r"//[^\n]*", "", body)
    out, offset = [], 0
    for decl in body.split(";"):
        decl = decl.strip()
        if not decl:
            continue
        parts = decl.split(None, 1)
        if parts[0] not in CPP_KINDS:
            raise SystemExit(f"check_constant_layout: a C++ type this script does not lay out: {parts[0]}")
        kind = CPP_KINDS[parts[0]]
        for name in (n.strip() for n in parts[1].split(",")):
            a = re.fullmatch(r"(\w+)\s*\[(\d+)\]", name)
            n, count = (a.group(1), int(a.group(2))) if a else (name, 1)
            for c in range(count):
                out.append((offset, kind, n if count == 1 else f"{n}[{c}]"))
                offset += 4
    return out


def compare(where, shader, fields, limit=None):
    global bad
    layout, size = shader_layout(ROOT / "src/shaders" / shader)
    at = {o: (k, n) for o, k, n in layout}
    problems = []
    cpp_size = 4 * len(fields)
    if limit is not None and cpp_size > limit:
        problems.append(f"{cpp_size} bytes, more than the {limit} the upload copies")
    if cpp_size > size:
        problems.append(f"{cpp_size} bytes, more than the shader's cbuffer ({size})")
    for o, k, n in fields:
        if o not in at:
            problems.append(f"{n} at byte {o}: the shader reads nothing there")
        elif at[o][0] != k:
            problems.append(f"{n} at byte {o} is {'a float' if k == 'f' else 'a whole number'}, the shader's {at[o][1]} is not")
    given = {o for o, _, _ in fields}
    for o, k, n in layout:
        if o not in given and not n.startswith("pad"):
            problems.append(f"the shader's {n} at byte {o} is not given (it reads 0)")
    if problems:
        bad += 1
        for p in problems:
            print(f"FAIL {where} -> {shader}: {p}")
    else:
        print(f"ok   {where} -> {shader}: {len(fields)} values, {cpp_size} of {size} bytes")


def calls(path, run_pattern, shaders, limit):
    """Every block handed to constants() in `path`, matched to the shader of the run() after it."""
    text = path.read_text()
    found = 0
    for m in re.finditer(r"constants\((?:ctx,\s*)?&?(\w+),\s*sizeof\s*\(?\w+\)?\);", text):
        name = m.group(1)
        before = text[: m.start()]
        decl = list(re.finditer(r"struct\s*\{([^{}]*)\}\s*" + re.escape(name) + r"\s*\{", before))
        arr = list(re.finditer(r"const\s+(UINT|INT|float)\s+" + re.escape(name) + r"\s*\[(\d+)\]\s*=", before))
        # The nearest declaration of that name before the call.
        cands = [(d.end(), "struct", d) for d in decl[-1:]] + [(a.end(), "array", a) for a in arr[-1:]]
        if not cands:
            raise SystemExit(f"check_constant_layout: no declaration of {name} before its constants() call in {path.name}")
        _, how, d = max(cands, key=lambda c: c[0])
        fields = cpp_fields(d.group(1)) if how == "struct" else cpp_fields(f"{d.group(1)} {name}[{d.group(2)}]")
        r = re.compile(run_pattern).search(text, m.end())
        if not r or r.group(1) not in shaders:
            raise SystemExit(f"check_constant_layout: the pass after constants({name}) in {path.name} is not in the table")
        line = text.count("\n", 0, m.start()) + 1
        compare(f"{path.name}:{line} {name}", shaders[r.group(1)], fields, limit)
        found += 1
    return found


def named(path, struct, shader):
    text = path.read_text()
    m = re.search(r"struct\s+" + struct + r"\s*\{(.*?)\};", text, re.S)
    if not m:
        raise SystemExit(f"check_constant_layout: no struct {struct} in {path.name}")
    compare(f"{path.name} {struct}", shader, cpp_fields(m.group(1)))


n = calls(ROOT / "src/engine/FgPipeline.cpp", r"run\(ctx,\s*(\w+)\.Get\(\)",
          {"luma_": "fg_luma.hlsl", "down_": "fg_down.hlsl", "stats_cs_": "fg_stats.hlsl", "motion_": "fg_motion.hlsl",
           "cut_": "fg_cut.hlsl", "median_cs_": "fg_median.hlsl", "still_": "fg_still.hlsl", "interp_": "fg_interp.hlsl"}, 64)
n += calls(ROOT / "src/enhance/Enhancer.cpp", r"run\((\w+)\.Get\(\)",
           {"encode_": "enh_encode.hlsl", "motionCs_": "enh_motion.hlsl", "decode_": "enh_decode.hlsl", "compose_": "enh_compose.hlsl"}, 64)
named(ROOT / "src/engine/PresentPass.h", "PresentConstants", "present.hlsl")
named(ROOT / "src/record/Recorder.cpp", "ComposeConstants", "rec_compose.hlsl")
# Every shader with a cbuffer is checked: a new pass needs a line here.
with_cbuffer = {p.name for p in (ROOT / "src/shaders").glob("*.hlsl") if "cbuffer" in p.read_text()}
checked = {"fg_luma.hlsl", "fg_down.hlsl", "fg_stats.hlsl", "fg_motion.hlsl", "fg_cut.hlsl", "fg_median.hlsl", "fg_still.hlsl",
           "fg_interp.hlsl", "enh_encode.hlsl", "enh_motion.hlsl", "enh_decode.hlsl", "enh_compose.hlsl", "present.hlsl", "rec_compose.hlsl"}
for s in sorted(with_cbuffer - checked):
    print(f"FAIL {s} has a cbuffer this script does not check: add its pass")
    bad += 1
if n < 12:
    print(f"FAIL only {n} constants() calls found where 12 were: the script no longer reads the passes")
    bad += 1
print(f"constant layouts: {bad} problem(s)")
sys.exit(1 if bad else 0)
