#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""The website's link preview (1200 x 630): the logo and one line, on the PushFPS graphite.
Run after make_logo.py: python3 scripts/brand/make_og.py --font <a Barlow or Inter TTF/OTF>"""
import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]

ap = argparse.ArgumentParser()
ap.add_argument("--font", required=True)
a = ap.parse_args()
W, H = 1200, 630
img = Image.new("RGBA", (W, H), (14, 16, 19, 255))
d = ImageDraw.Draw(img)
# The icon's corner marks, large and faint, framing the picture.
m, arm, th = 40, 120, 10
for cx, cy, sx, sy in ((m, m, 1, 1), (W - m, m, -1, 1), (m, H - m, 1, -1), (W - m, H - m, -1, -1)):
    d.rectangle([min(cx, cx + sx * arm), min(cy, cy + sy * th), max(cx, cx + sx * arm), max(cy, cy + sy * th)], fill=(232, 235, 238, 255))
    d.rectangle([min(cx, cx + sx * th), min(cy, cy + sy * arm), max(cx, cx + sx * th), max(cy, cy + sy * arm)], fill=(232, 235, 238, 255))
logo = Image.open(ROOT / "assets" / "pushfps-native-logo.png").convert("RGBA")
lw = 640
logo = logo.resize((lw, int(logo.height * lw / logo.width)), Image.LANCZOS)
img.alpha_composite(logo, ((W - lw) // 2, 120))
text = "Frame generation, HDR and a live menu for single-player PC games"
size = 40
while True:
    font = ImageFont.truetype(a.font, size)
    tw = d.textlength(text, font=font)
    if tw <= W - 240 or size <= 20:
        break
    size -= 1
d.text(((W - tw) / 2, 120 + logo.height + 46), text, font=font, fill=(200, 206, 213, 255))
img.convert("RGB").save(ROOT / "website" / "assets" / "og-image.png", optimize=True)
print("written")
