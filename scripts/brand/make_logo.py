#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""PushFPS Native's logo and icon, from PushFPS's own artwork.

The icon is PushFPS's two chevrons on the dark tile, inside a frame of four corner marks: the same
mark, set inside the picture of a game. The wordmark is PushFPS's logo with "Native" under it.

Inputs: assets/source/pushfps-logo.png and -light.png (PushFPS's logo, GPL-3.0, same owner) and a
heavy italic font (Inter Display ExtraBold Italic, SIL OFL 1.1, not kept in the repository; pass its
path with --font). Writes assets/pushfps-native-icon.png (1024), assets/pushfps-native.ico (16-256),
assets/pushfps-native-logo.png and -logo-light.png, and the website's copies.
Run: python3 scripts/brand/make_logo.py --font /usr/share/fonts/opentype/inter/InterDisplay-ExtraBoldItalic.otf
"""
import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
# PushFPS's chevrons, traced from its logo (logo pixel coordinates), as in PushFPS's make_icon.py.
FIRST = [(1065, 208), (1099, 208), (1139, 256), (1097, 311), (1040, 338), (1102, 256)]
SECOND = [(1121, 207), (1148, 207), (1188, 255), (1145, 311), (1119, 310), (1160, 254)]
TOP_GREEN = (178, 247, 82)
BOTTOM_GREEN = (108, 236, 6)
TILE = (12, 14, 18)
FRAME = (232, 235, 238)
SS = 4


def gradient(w, h):
    g = Image.new("RGBA", (w, h))
    px = g.load()
    for y in range(h):
        t = y / max(h - 1, 1)
        c = tuple(int(TOP_GREEN[i] + (BOTTOM_GREEN[i] - TOP_GREEN[i]) * t) for i in range(3))
        for x in range(w):
            px[x, y] = c + (255,)
    return g


def chevrons(size, fill):
    xs = [x for x, _ in FIRST + SECOND]
    ys = [y for _, y in FIRST + SECOND]
    x0, y0, x1, y1 = min(xs), min(ys), max(xs), max(ys)
    S = size * SS
    scale = S * fill / max(x1 - x0, y1 - y0)
    ox = S / 2 - (x0 + x1) / 2 * scale
    oy = S / 2 - (y0 + y1) / 2 * scale
    mask = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(mask)
    for poly in (FIRST, SECOND):
        d.polygon([(ox + x * scale, oy + y * scale) for x, y in poly], fill=255)
    top = min(oy + y * scale for y in ys)
    bottom = max(oy + y * scale for y in ys)
    g = gradient(S, S)
    # The gradient runs over the chevrons' own height, as in PushFPS's icon.
    g = g.resize((S, max(int(bottom - top), 1))).crop((0, 0, S, max(int(bottom - top), 1)))
    full = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    full.paste(g, (0, int(top)))
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    out.paste(full, (0, 0), mask)
    return out


def icon(size=1024):
    S = size * SS
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, S - 1, S - 1), radius=int(S * 0.215), fill=TILE + (255,))
    # Four corner marks: the frame of the game's picture.
    m, arm, th = S * 0.205, S * 0.15, S * 0.052
    for cx, cy, sx, sy in ((m, m, 1, 1), (S - m, m, -1, 1), (m, S - m, 1, -1), (S - m, S - m, -1, -1)):
        d.rectangle([min(cx, cx + sx * arm), min(cy, cy + sy * th), max(cx, cx + sx * arm), max(cy, cy + sy * th)], fill=FRAME + (255,))
        d.rectangle([min(cx, cx + sx * th), min(cy, cy + sy * arm), max(cx, cx + sx * th), max(cy, cy + sy * arm)], fill=FRAME + (255,))
    ch = chevrons(size, 0.43)
    img.alpha_composite(ch, (int(S * 0.022), int(S * 0.012)))   # optical centre: the first chevron's tail is light
    return img.resize((size, size), Image.LANCZOS)


def wordmark(source, font_path, ink):
    logo = Image.open(source).convert("RGBA")
    W, H = logo.size
    band = int(H * 0.36)
    out = Image.new("RGBA", (W, H + band), (0, 0, 0, 0))
    out.alpha_composite(logo, (0, 0))
    font = ImageFont.truetype(font_path, int(band * 0.86))
    text = "Native"
    d = ImageDraw.Draw(out)
    bbox = d.textbbox((0, 0), text, font=font)
    tw = bbox[2] - bbox[0]
    # Right-aligned under the end of "FPS" (x 1040 in the logo), sitting just below the swoosh.
    x = 1040 - tw - bbox[0]
    y = H - int(band * 0.22) - bbox[1]
    d.text((x, y), text, font=font, fill=ink)
    return out.crop(out.getbbox())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--font", required=True)
    a = ap.parse_args()
    assets = ROOT / "assets"
    web = ROOT / "website" / "assets"
    web.mkdir(parents=True, exist_ok=True)
    big = icon(1024)
    big.save(assets / "pushfps-native-icon.png")
    big.resize((512, 512), Image.LANCZOS).save(web / "icon-512.png")
    big.resize((180, 180), Image.LANCZOS).save(web / "apple-touch-icon.png")
    for s in (32, 64):
        big.resize((s, s), Image.LANCZOS).save(web / f"favicon-{s}.png")
    big.save(assets / "pushfps-native.ico", sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64), (128, 128), (256, 256)])
    dark = wordmark(assets / "source" / "pushfps-logo.png", a.font, (240, 241, 242, 255))
    light = wordmark(assets / "source" / "pushfps-logo-light.png", a.font, (22, 24, 28, 255))
    dark.save(assets / "pushfps-native-logo.png")
    light.save(assets / "pushfps-native-logo-light.png")
    for img, name in ((dark, "logo"), (light, "logo-light")):
        w = 760
        img.resize((w, int(img.height * w / img.width)), Image.LANCZOS).save(web / f"{name}.webp", quality=90, method=6)
    print("written")


if __name__ == "__main__":
    main()
