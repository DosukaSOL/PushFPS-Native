#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""PushFPS Native's dxgi.dll must export everything Windows' own dxgi.dll exports, or a game that
imports a missing one would not start. Compares `dumpbin /exports` of both."""
import re
import subprocess
import sys


def exports(path):
    out = subprocess.run(["dumpbin", "/exports", path], capture_output=True, text=True, check=True).stdout
    names = set()
    started = False
    for line in out.splitlines():
        if re.match(r"\s+ordinal\s+hint\s+RVA\s+name", line):
            started = True
            continue
        if started:
            m = re.match(r"\s+\d+\s+[0-9A-Fa-f]+\s+(?:[0-9A-Fa-f]{8}\s+)?(\w+)", line)
            if m:
                names.add(m.group(1))
            elif line.strip().startswith("Summary"):
                break
    return names


ours = exports(sys.argv[1])
system = exports(r"C:\Windows\System32\dxgi.dll")
print(f"Windows' dxgi.dll: {len(system)} exports; PushFPS Native's: {len(ours)}")
missing = sorted(system - ours)
for n in missing:
    print(f"FAIL missing export: {n}")
if not system:
    print("FAIL no exports read from Windows' dxgi.dll")
    sys.exit(1)
sys.exit(1 if missing else 0)
