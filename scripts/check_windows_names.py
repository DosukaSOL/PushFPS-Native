#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""<windows.h> turns the words near, far and small into macros (rpcndr.h: `#define small char`), so a
variable of one of those names compiles everywhere but with Microsoft's own headers. It has stopped a
build three times. This looks through the project's own C and C++ files, comments and text left out, and
fails for any of the three used as a name. Usage: check_windows_names.py [repository root]"""
import re
import sys
from pathlib import Path

WORDS = ("near", "far", "small")
FOLDERS = ("src", "launcher", "tests")
ENDINGS = (".h", ".hpp", ".c", ".cpp", ".inl")

# A comment, a string or a character: replaced by blanks so that line numbers stay.
TOKEN = re.compile(
    r'//[^\n]*|/\*.*?\*/|R"([^()\s]{0,16})\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'',
    re.S,
)
NAME = re.compile(r"\b(" + "|".join(WORDS) + r")\b")


def blank(match: re.Match) -> str:
    return re.sub(r"[^\n]", " ", match.group(0))


def main() -> int:
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    found = 0
    files = 0
    for folder in FOLDERS:
        for path in sorted((root / folder).rglob("*")):
            if path.suffix not in ENDINGS or not path.is_file():
                continue
            files += 1
            code = TOKEN.sub(blank, path.read_text(encoding="utf-8", errors="replace"))
            for number, line in enumerate(code.split("\n"), 1):
                for m in NAME.finditer(line):
                    print(f"{path.relative_to(root)}:{number}: `{m.group(1)}` is a macro in <windows.h>: use another name")
                    found += 1
    if found:
        return 1
    print(f"windows names: {files} files, none uses near, far or small as a name")
    return 0


if __name__ == "__main__":
    sys.exit(main())
