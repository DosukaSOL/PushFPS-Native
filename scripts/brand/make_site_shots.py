#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""The README's and the website's pictures, from the build's photographs.

  python3 scripts/brand/make_site_shots.py <folder with the build's pictures (the screenshots branch)>

The menu pictures are cut to the menu itself: the strip at its foot shows the frame rates of the machine
that took the picture (a build machine without a graphics card), and those are not PushFPS Native's.
The app's pictures are taken whole; they show the build's test games, and their captions say so.
"""
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
MENU_BOX = (222, 78, 1058, 612)          # the menu in a 1280 x 720 picture, without its foot strip
MENU = {"fg": "tab0-2", "ai": "tab6-2", "hdr": "tab1-2", "picture": "tab2-2", "recording": "tab5-2", "overlay": "tab3-2", "about": "tab4-2"}
README_MENU = {"menu": "tab0-2", "menu-recording": "tab5-2", "menu-hdr": "tab1-2", "menu-picture": "tab2-2", "menu-ai": "tab6-2"}
APP = {"app": "app-game-1", "app-found": "app-found-1", "app-optimise": "app-optimise-1", "app-share": "app-share-1", "app-session": "app-session-1"}


def main():
    src = Path(sys.argv[1])
    for name, shot in MENU.items():
        im = Image.open(src / f"{shot}.png").convert("RGB")
        assert im.size == (1280, 720), (shot, im.size)
        im.crop(MENU_BOX).save(ROOT / f"website/assets/menu-{name}.webp", quality=86, method=6)
    for name, shot in README_MENU.items():
        Image.open(src / f"{shot}.png").convert("RGB").crop(MENU_BOX).save(ROOT / f"assets/screenshots/{name}.png", optimize=True)
    for name, shot in APP.items():
        f = src / f"{shot}.png"
        if not f.exists():
            print("not there, left as it is:", f.name)
            continue
        im = Image.open(f).convert("RGB")
        im.save(ROOT / f"assets/screenshots/{name}.png", optimize=True)
        im.save(ROOT / f"website/assets/{name}.webp", quality=86, method=6)
    print("done")


if __name__ == "__main__":
    main()
