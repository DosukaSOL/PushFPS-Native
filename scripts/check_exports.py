#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""PushFPS Native's DLL must export everything the Windows library it stands in for exports (dxgi.dll,
d3d9.dll, d3d8.dll, opengl32.dll, and the Vulkan loader vulkan-1.dll where one is installed), or a
game that imports a missing one would not start. Compares `dumpbin /exports` of both, by name and by
ordinal for exports that have no name.

Usage: check_exports.py <pushfps-native.dll> <x64|x86>"""
import os
import re
import subprocess
import sys

LIBRARIES = ["dxgi.dll", "d3d9.dll", "d3d8.dll", "opengl32.dll", "vulkan-1.dll"]


def exports(path):
    out = subprocess.run(["dumpbin", "/exports", path], capture_output=True, text=True, check=True).stdout
    names, ordinals = set(), set()
    started = False
    for line in out.splitlines():
        if re.match(r"\s+ordinal\s+hint\s+RVA\s+name", line):
            started = True
            continue
        if not started:
            continue
        if line.strip().startswith("Summary"):
            break
        m = re.match(r"\s+(\d+)\s+[0-9A-Fa-f]+\s+(?:[0-9A-Fa-f]{8}\s+)?(\w+)", line)
        if m:
            names.add(m.group(2))
            continue
        m = re.match(r"\s+(\d+)\s+[0-9A-Fa-f]{8}\s+\[NONAME\]", line)
        if m:
            ordinals.add(int(m.group(1)))
    return names, ordinals


def main():
    ours_path, arch = sys.argv[1], sys.argv[2]
    system = r"C:\Windows\System32" if arch == "x64" else r"C:\Windows\SysWOW64"
    names, ordinals = exports(ours_path)
    failed = 0
    for lib in LIBRARIES:
        path = os.path.join(system, lib)
        if not os.path.exists(path):
            print(f"{lib}: not installed on this machine, not compared")
            continue
        sys_names, sys_ordinals = exports(path)
        if not sys_names:
            print(f"FAIL no exports read from {path}")
            failed += 1
            continue
        missing = sorted(sys_names - names)
        missing_ord = sorted(sys_ordinals - ordinals)
        print(f"{lib}: {len(sys_names)} named and {len(sys_ordinals)} unnamed exports; missing {len(missing)} and {len(missing_ord)}")
        for n in missing:
            print(f"FAIL {lib}: missing export {n}")
        for o in missing_ord:
            print(f"FAIL {lib}: missing export by ordinal {o}")
        failed += len(missing) + len(missing_ord)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
