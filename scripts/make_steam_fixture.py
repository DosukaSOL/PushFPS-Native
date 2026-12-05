#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""A pretend Steam library for the Windows test of PushFPS Native's Steam check.

    make_steam_fixture.py <library folder> <game.exe to copy> [v41|v42]

Makes <library>\\steamapps\\common\\<game>\\ with a copy of the game for each case, its app manifest,
and Steam's app info cache in <library>\\appcache (the library's parent is where PushFPS Native looks
when the registry names no Steam folder). Written apart from the C++ reader on purpose: two writers
of the same format that agree are a better check than one.
"""
import os
import shutil
import struct
import sys

GAMES = {
    # folder: (app id, name, categories, extra keys in "common")
    "VacGame": (730001, "A VAC Game", [1, 8, 36], {}),
    "OnlineToo": (730002, "Single-player with online", [2, 1, 36, 38], {}),
    "SinglePlayer": (730003, "Single-player only", [2, 22], {}),
    "MultiOnly": (730004, "Multiplayer only", [1, 36, 27], {}),
}


def shard_of(appid):
    h = appid & 0xFFFFFFFF
    h ^= h >> 16
    h = (h * 0x85EBCA6B) & 0xFFFFFFFF
    h ^= h >> 13
    h = (h * 0xC2B2AE35) & 0xFFFFFFFF
    h ^= h >> 16
    return h & 0xFF


class Strings:
    def __init__(self):
        self.items = []

    def index(self, s):
        if s not in self.items:
            self.items.append(s)
        return self.items.index(s)


def kv(node, strings):
    """node: (key, value) where value is str, int or a list of nodes. Keys go through the string table."""
    key, value = node
    k = struct.pack("<I", strings.index(key)) if strings else key.encode() + b"\0"
    if isinstance(value, list):
        return b"\x00" + k + b"".join(kv(c, strings) for c in value) + b"\x08"
    if isinstance(value, int):
        return b"\x02" + k + struct.pack("<i", value)
    return b"\x01" + k + value.encode() + b"\0"


def record(appid, name, categories, extra):
    common = [("name", name), ("type", "Game"), ("category", [("category_%d" % c, "1") for c in categories])]
    common += list(extra.items())
    return ("appinfo", [("appid", appid), ("common", common)])


def write_v42(folder, apps):
    os.makedirs(folder, exist_ok=True)
    by_shard = {}
    for appid, node in apps:
        by_shard.setdefault(shard_of(appid), []).append((appid, node))
    for shard, entries in by_shard.items():
        strings = Strings()
        index = b""
        data = b""
        for appid, node in entries:
            blob = b"\xee" * 20 + kv(node, strings) + b"\x08"
            summary = struct.pack("<IIQB", 1, 1700000000, 0, 0) + b"\x11" * 20 + struct.pack("<IIBI", 1, 0, 0, 0)
            summary += struct.pack("<iiiB", 4, 0, 0, 0) + b"\0"
            index += struct.pack("<IIII", appid, len(data), len(blob), len(summary)) + summary
            data += blob
        table = b"".join(s.encode() + b"\0" for s in strings.items)
        header = struct.pack("<IIIIIIIIIII", 0x0756442A, 1, shard, 256, len(entries), len(index), len(strings.items), len(table), len(data), 0, 0)
        with open(os.path.join(folder, "appinfo_%02x.vdf" % shard), "wb") as f:
            f.write(header + index + table + data)


def write_v41(path, apps):
    strings = Strings()
    body = b""
    for appid, node in apps:
        entry = struct.pack("<IIQ", 2, 1700000000, 0) + b"\xab" * 20 + struct.pack("<I", 1) + b"\xcd" * 20 + kv(node, strings) + b"\x08"
        body += struct.pack("<II", appid, len(entry)) + entry
    body += struct.pack("<I", 0)
    head_size = 16
    table_at = head_size + len(body)
    table = struct.pack("<I", len(strings.items)) + b"".join(s.encode() + b"\0" for s in strings.items)
    with open(path, "wb") as f:
        f.write(struct.pack("<IIq", 0x07564429, 1, table_at) + body + table)


def main():
    library, game_exe = sys.argv[1], sys.argv[2]
    version = sys.argv[3] if len(sys.argv) > 3 else "v42"
    steamapps = os.path.join(library, "steamapps")
    apps = []
    for folder, (appid, name, cats, extra) in GAMES.items():
        game_dir = os.path.join(steamapps, "common", folder)
        os.makedirs(game_dir, exist_ok=True)
        shutil.copy2(game_exe, os.path.join(game_dir, os.path.basename(game_exe)))
        with open(os.path.join(steamapps, "appmanifest_%d.acf" % appid), "w", encoding="utf-8") as f:
            f.write('"AppState"\n{\n\t"appid"\t\t"%d"\n\t"Universe"\t\t"1"\n\t"name"\t\t"%s"\n\t"installdir"\t\t"%s"\n}\n' % (appid, name, folder))
        apps.append((appid, record(appid, name, cats, extra)))
    appcache = os.path.join(library, "appcache")
    if os.path.isdir(appcache):
        shutil.rmtree(appcache)
    if version == "v42":
        write_v42(os.path.join(appcache, "appinfo"), apps)
    else:
        os.makedirs(appcache, exist_ok=True)
        write_v41(os.path.join(appcache, "appinfo.vdf"), apps)
    print("pretend Steam library (%s) in %s" % (version, library))


if __name__ == "__main__":
    main()
