#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""PushFPS Native's introduction video (1920 x 1080, 30 frames a second, about 49 seconds).

A short logo intro (the icon's corner marks lock onto the picture, PushFPS's chevrons run in, the wordmark
follows), then why running inside the game makes the picture and the made frames more accurate than working on a
captured video, the in-game menu's tabs, the app, the safety rule and the links. Every scene starts on a bar of
the music (a 124 BPM track made for this video; its drop at 7.87 s is the end of the logo intro).

  python3 scripts/brand/make_intro_video.py --menu <dir of tab0-2.png ...> --app <app window.png> \
      --music <track.mp3> --out <film.mp4>
  python3 scripts/brand/make_intro_video.py ... --still 20.5 frame.png

The pictures are PushFPS Native's own: the CI's photographs of its menu (the `screenshots` branch) and its app
window photographed by PushFPS's screenshot workflow. Nothing here draws an interface. The music, the pictures and
the film are not kept in the repository.
"""
from __future__ import annotations

import argparse
import math
import os
import subprocess
import sys
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts/brand"))
import make_logo as L  # noqa: E402

W, H, FPS = 1920, 1080, 30
INK = (14, 16, 19)
PANEL = (22, 26, 32)
LINE = (38, 43, 51)
TEXT = (236, 239, 243)
MUTED = (154, 163, 174)
GREEN = (141, 242, 55)
GREEN_HI = (178, 247, 82)
AMBER = (255, 189, 84)
FONTS = ROOT / "website/fonts"

BEAT = 0.4841
DROP = 7.869
def bar(n): return DROP + n * 4 * BEAT
TOTAL = 49.6
ARGS = None


def font(name, size): return ImageFont.truetype(str(FONTS / name), size)
def HEAD(size): return font("BarlowSemiCondensed-ExtraBoldItalic.woff2", size)
def SEMI(size): return font("Barlow-SemiBold.woff2", size)
def REG(size): return font("Barlow-Regular.woff2", size)
def MED(size): return font("Barlow-Medium.woff2", size)


def clamp01(x): return 0.0 if x < 0 else 1.0 if x > 1 else x
def at(t, a, b): return clamp01((t - a) / (b - a))
def out_cubic(x): return 1 - (1 - x) ** 3
def out_expo(x): return 1.0 if x >= 1 else 1 - 2 ** (-10 * x)
def in_out(x): return 4 * x ** 3 if x < .5 else 1 - (-2 * x + 2) ** 3 / 2
def out_back(x, k=1.5): return 1 + (k + 1) * (x - 1) ** 3 + k * (x - 1) ** 2


def canvas(): return Image.new("RGBA", (W, H), INK + (255,))


def text(img, xy, s, f, fill=TEXT, alpha=1.0, anchor="la"):
    if alpha <= 0.01: return
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    ImageDraw.Draw(layer).text(xy, s, font=f, fill=fill + (int(255 * alpha),), anchor=anchor)
    img.alpha_composite(layer)


def wrap(s, f, width):
    words, lines, cur = s.split(), [], ""
    for w in words:
        nxt = (cur + " " + w).strip()
        if f.getlength(nxt) <= width or not cur: cur = nxt
        else: lines.append(cur); cur = w
    if cur: lines.append(cur)
    return lines


def glow(img, cx, cy, r, color, alpha):
    if alpha <= 0.01 or r < 4: return
    g = Image.new("L", (int(r * 2), int(r * 2)), 0)
    ImageDraw.Draw(g).ellipse([r * .5, r * .5, r * 1.5, r * 1.5], fill=255)
    g = g.filter(ImageFilter.GaussianBlur(r * .22))
    layer = Image.new("RGBA", g.size, color + (0,)); layer.putalpha(g.point(lambda v: int(v * alpha)))
    img.alpha_composite(layer, (int(cx - r), int(cy - r)))


def fade(im, a):
    if a >= 1: return im
    im = im.copy(); im.putalpha(im.getchannel("A").point(lambda v: int(v * a))); return im


# ---------------------------------------------------------------- the logo's parts (make_logo.py's geometry)
@lru_cache(None)
def chevron_sprites(size):
    """The two chevrons apart, each with the logo's gradient, on a square of `size` (make_logo.chevrons' layout)."""
    pts = L.FIRST + L.SECOND
    xs = [x for x, _ in pts]; ys = [y for _, y in pts]
    x0, y0, x1, y1 = min(xs), min(ys), max(xs), max(ys)
    S = size * 4
    scale = S * 0.43 / max(x1 - x0, y1 - y0)
    ox = S / 2 - (x0 + x1) / 2 * scale; oy = S / 2 - (y0 + y1) / 2 * scale
    top = oy + y0 * scale; bottom = oy + y1 * scale
    g = L.gradient(S, max(int(bottom - top), 1))
    full = Image.new("RGBA", (S, S), (0, 0, 0, 0)); full.paste(g, (0, int(top)))
    out = []
    for poly in (L.FIRST, L.SECOND):
        mask = Image.new("L", (S, S), 0)
        ImageDraw.Draw(mask).polygon([(ox + x * scale, oy + y * scale) for x, y in poly], fill=255)
        im = Image.new("RGBA", (S, S), (0, 0, 0, 0)); im.paste(full, (0, 0), mask)
        out.append(im.resize((size, size), Image.LANCZOS))
    return tuple(out)


@lru_cache(None)
def logo_image(height):
    im = Image.open(ROOT / "assets/pushfps-native-logo.png").convert("RGBA")
    return im.resize((int(im.width * height / im.height), height), Image.LANCZOS)


def corner_marks(img, cx, cy, size, offset=0.0, color=(232, 235, 238), alpha=1.0, which=(0, 1, 2, 3), each_offset=None):
    """The icon's four corner marks around a square of `size` centred on (cx, cy)."""
    d = ImageDraw.Draw(img)
    m, arm, th = size * 0.0, size * 0.183, size * 0.064
    half = size / 2
    for k, (sx, sy) in enumerate(((1, 1), (-1, 1), (1, -1), (-1, -1))):
        if k not in which: continue
        off = (each_offset[k] if each_offset else offset)
        x = cx - sx * (half + off); y = cy - sy * (half + off)
        col = color + (int(255 * alpha),)
        d.rectangle([min(x, x + sx * arm), min(y, y + sy * th), max(x, x + sx * arm), max(y, y + sy * th)], fill=col)
        d.rectangle([min(x, x + sx * th), min(y, y + sy * arm), max(x, x + sx * th), max(y, y + sy * arm)], fill=col)


# ---------------------------------------------------------------- scene 0: the logo intro
def beat_before_drop(k): return DROP - k * BEAT


def intro(t):
    img = canvas()
    cx, cy = W / 2, 470
    F = 360                                   # the frame's size while it stands alone
    # The icon group moves left and shrinks as the wordmark comes (from 5.0 s).
    m = in_out(at(t, 4.97, 5.93))
    lg = logo_image(300)
    total_w = F * 0.7 + 50 + lg.width
    gx = cx + (cx - total_w / 2 + F * 0.35 - cx) * m
    k = 1 - 0.3 * m
    size = F * k
    # Searching: a small green square blinks on the first beats.
    if t < 1.5:
        for b in (beat_before_drop(16), beat_before_drop(15), beat_before_drop(14)):
            p = at(t, b, b + 0.3)
            if 0 < p < 1:
                s = 10 + 8 * out_cubic(p)
                ImageDraw.Draw(img).rectangle([cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2], fill=GREEN + (int(255 * (1 - p)),))
    # The corner marks fly in from the screen's corners and lock on, one a beat.
    locks = [beat_before_drop(13), beat_before_drop(12), beat_before_drop(11), beat_before_drop(10)]
    offs = []
    shown = []
    for i, b in enumerate(locks):
        p = out_expo(at(t, b - 0.38, b))
        offs.append((1 - p) * 900)
        if t >= b - 0.38: shown.append(i)
    pulse = math.exp(-max(0, t - locks[-1]) * 6) if t >= locks[-1] else 0
    corner_marks(img, gx, cy, size * (1 + 0.04 * pulse), which=shown, each_offset=offs)
    # PushFPS's chevrons run in through the frame: the first on a beat, the second on the next.
    c1, c2 = chevron_sprites(512)
    csize = int(size * 1.42)
    if t >= beat_before_drop(9) - 0.3:
        for spr, b in ((c1, beat_before_drop(9)), (c2, beat_before_drop(8))):
            p = out_back(at(t, b - 0.3, b))
            if p <= 0: continue
            s = spr.resize((csize, csize), Image.LANCZOS)
            dx = (1 - p) * -size * 0.9
            img.alpha_composite(fade(s, clamp01(p * 1.5)), (int(gx - csize / 2 + dx + size * 0.03), int(cy - csize / 2)))
    glow(img, gx, cy, 300 * k, GREEN, 0.35 * math.exp(-max(0, t - beat_before_drop(7)) * 2.2) * (t >= beat_before_drop(7)))
    # The wordmark is wiped in from the left.
    if m > 0:
        x0 = int(gx + size * 0.5 + 50); y0 = int(cy - lg.height / 2 + 6)
        w = int(lg.width * out_cubic(at(t, 5.2, 6.1)))
        if w > 0: img.alpha_composite(lg.crop((0, 0, w, lg.height)), (x0, y0))
    a = out_cubic(at(t, beat_before_drop(3), beat_before_drop(2)))
    text(img, (W / 2, 690 + (1 - a) * 14), "Frame generation and HDR, inside your PC games.", MED(44), MUTED, a, "ma")
    # The last beats brighten; the drop flashes.
    rise = at(t, beat_before_drop(1), DROP)
    glow(img, W / 2, cy, 900, GREEN, 0.16 * rise ** 2)
    return img


# ---------------------------------------------------------------- shared pieces
@lru_cache(None)
def menu(n):
    return Image.open(Path(ARGS.menu) / f"tab{n}-2.png").convert("RGBA")


@lru_cache(None)
def app_shot():
    im = Image.open(ARGS.app).convert("RGBA")
    a = np.array(im.convert("RGB")).astype(int)
    # The window only (the photograph has some desktop around it): the title bar is the longest light run
    # near the top, and the window ends where the desktop's blue begins under it.
    best = (0, 0, 0)
    for y in range(0, 12):
        row = list((a[y].min(axis=1) > 225).astype(int)) + [0]
        s0 = None
        for x, v in enumerate(row):
            if v and s0 is None: s0 = x
            if not v and s0 is not None:
                if x - s0 > best[0]: best = (x - s0, s0, x)
                s0 = None
    _, x0, x1 = best
    mid = a[:, (x0 + x1) // 2]
    blue = np.where((mid[:, 2] > 90) & (mid[:, 2] > mid[:, 0] + 50))[0]
    bottom = int(blue[blue > 100].min()) if len(blue[blue > 100]) else im.height
    return im.crop((x0, 0, x1, bottom))


@lru_cache(None)
def framed(key, width, crop=None):
    im = menu(key) if isinstance(key, int) else app_shot()
    if crop: im = im.crop(crop)
    if im.height * width / im.width > 720: width = int(im.width * 720 / im.height)
    h = int(im.height * width / im.width)
    im = im.resize((width, h), Image.LANCZOS)
    pad = 70
    out = Image.new("RGBA", (width + pad * 2, h + pad * 2), (0, 0, 0, 0))
    sh = Image.new("L", out.size, 0); ImageDraw.Draw(sh).rectangle([pad, pad + 16, pad + width, pad + h + 16], fill=140)
    shadow = Image.new("RGBA", out.size, (0, 0, 0, 0)); shadow.putalpha(sh.filter(ImageFilter.GaussianBlur(24)))
    out.alpha_composite(shadow)
    out.alpha_composite(im, (pad, pad))
    # The icon's corner marks around the picture: what PushFPS Native works on.
    corner = Image.new("RGBA", out.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(corner)
    arm, th, g = 46, 7, 18
    for (x, y, sx, sy) in ((pad - g, pad - g, 1, 1), (pad + width + g, pad - g, -1, 1),
                           (pad - g, pad + h + g, 1, -1), (pad + width + g, pad + h + g, -1, -1)):
        d.rectangle([min(x, x + sx * arm), min(y, y + sy * th), max(x, x + sx * arm), max(y, y + sy * th)], fill=GREEN + (255,))
        d.rectangle([min(x, x + sx * th), min(y, y + sy * arm), max(x, x + sx * th), max(y, y + sy * arm)], fill=GREEN + (255,))
    out.alpha_composite(corner)
    return out, pad


def small_logo(img, x, y, alpha):
    lg = logo_image(56)
    img.alpha_composite(fade(lg, alpha), (int(x), int(y)))


def feature(lt, dur, title, sub, key, side="right", crop=None, width=1040):
    """A screenshot framed by the icon's corner marks, with its words beside it."""
    img = canvas()
    fr, pad = framed(key, width, crop)
    a = out_cubic(at(lt, 0.0, 0.45))
    k = 1.0 + 0.02 * (lt / dur)
    fw, fh = int(fr.width * k), int(fr.height * k)
    frk = fr.resize((fw, fh), Image.LANCZOS)
    room = W - 60 - 110 - 640 - 60          # the picture's side: everything but the words' column
    inner = fw - 2 * pad
    fx = (W - 60 - inner - pad - max(0, (room - inner) // 2)) if side == "right" else (60 - pad + max(0, (room - inner) // 2))
    fy = (H - fh) // 2 + 20
    fx += int((1 - a) * (80 if side == "right" else -80))
    img.alpha_composite(fade(frk, a), (fx, fy))
    col_w = 640
    tx = 110 if side == "right" else W - 110 - col_w
    hf, sf = HEAD(78), REG(34)
    tl, sl = wrap(title, hf, col_w), wrap(sub, sf, col_w)
    block = len(tl) * 84 + 28 + len(sl) * 48
    ty = H // 2 + 20 - block // 2
    a1 = out_cubic(at(lt, 0.12, 0.55)); a2 = out_cubic(at(lt, 0.32, 0.8))
    y = ty
    for ln in tl:
        text(img, (tx, y + (1 - a1) * 16), ln, hf, TEXT, a1); y += 84
    y += 28
    for ln in sl:
        text(img, (tx, y + (1 - a2) * 16), ln, sf, MUTED, a2); y += 48
    small_logo(img, tx if side == "right" else W - 120 - logo_image(56).width, 90, 0.9 * out_cubic(at(lt, 0.2, 0.7)))
    return img


# ---------------------------------------------------------------- scene 1: PushFPS, now native
def now_native(lt):
    img = canvas()
    fr, pad = framed(0, 860)
    a = out_cubic(at(lt, 0.15, 0.7))
    img.alpha_composite(fade(fr, a * 0.95), (W - 60 - fr.width + pad, (H - fr.height) // 2 + 30 + int((1 - a) * 40)))
    a1 = out_cubic(at(lt, 0.0, 0.4))
    hf = HEAD(120)
    text(img, (120, 300 + (1 - a1) * 20), "PushFPS.", hf, TEXT, a1)
    a2 = out_cubic(at(lt, BEAT, BEAT + 0.4))
    text(img, (120, 430 + (1 - a2) * 20), "Now native.", hf, GREEN, a2)
    a3 = out_cubic(at(lt, 2 * BEAT, 2 * BEAT + 0.5))
    for i, ln in enumerate(wrap("Everything PushFPS does, injected straight into your single-player PC games.", REG(36), 640)):
        text(img, (124, 600 + i * 50 + (1 - a3) * 14), ln, REG(36), MUTED, a3)
    return img


# ---------------------------------------------------------------- scenes 2 and 3: why native is more accurate
def node(img, cx, cy, w, h, label, active, alpha, accent=GREEN, sub=None):
    if alpha <= 0.01: return
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    border = accent if active else LINE
    d.rounded_rectangle([cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2], 16, fill=PANEL + (255,), outline=border + (255,), width=3 if active else 2)
    d.text((cx, cy - (10 if sub else 0)), label, font=SEMI(34), fill=(TEXT if active else (200, 205, 212)) + (255,), anchor="mm")
    if sub: d.text((cx, cy + 26), sub, font=REG(24), fill=MUTED + (255,), anchor="mm")
    img.alpha_composite(fade(layer, alpha))


def flow(img, x0, x1, y, t, clean, alpha, period=0.36, speed=520.0, jitter=False):
    """Frames travelling along an arrow: crisp green squares, or after a capture card, softer grey ones."""
    if alpha <= 0.01: return
    d = ImageDraw.Draw(img)
    d.line([x0, y, x1 - 14, y], fill=LINE + (int(255 * alpha),), width=4)
    d.polygon([(x1, y), (x1 - 18, y - 11), (x1 - 18, y + 11)], fill=LINE + (int(255 * alpha),))
    n = int((x1 - x0) / (period * speed)) + 2
    for i in range(n):
        x = x0 + ((t * speed + i * period * speed) % (x1 - x0 - 30))
        if clean:
            d.rectangle([x - 9, y - 9, x + 9, y + 9], fill=GREEN + (int(255 * alpha),))
        else:
            s = 9
            col = (150, 158, 168)
            d.rectangle([x - s, y - s, x + s, y + s], fill=col + (int(170 * alpha),))
            if jitter and i % 3 == 0:   # a captured frame shown twice: the same picture again
                d.rectangle([x - s - 26, y - s, x + s - 26, y + s], fill=col + (int(90 * alpha),))


def capture_path(lt, dim=0.0):
    img = canvas()
    a = out_cubic(at(lt, 0.0, 0.4))
    text(img, (W / 2, 150 + (1 - a) * 16), "PushFPS works on what a capture card sees.", HEAD(70), TEXT, a, "ma")
    y = 470
    xs = [300, 720, 1200, 1620]
    labels = [("Console", None), ("Capture card", "HDMI in, video out"), ("Video", "at the card's rate"), ("PushFPS", None)]
    for i, (lab, sub) in enumerate(labels):
        na = out_cubic(at(lt, 0.25 + 0.22 * i, 0.6 + 0.22 * i)) * (1 - 0.55 * dim)
        node(img, xs[i], y, 300 if i != 3 else 260, 130, lab, i == 3, na, sub=sub)
    for i in range(3):
        fa = out_cubic(at(lt, 0.5 + 0.22 * i, 0.9 + 0.22 * i)) * (1 - 0.55 * dim)
        flow(img, xs[i] + 150 + 10, xs[i + 1] - 150 - 10, y, lt, clean=(i == 0), alpha=fa, jitter=(i >= 1))
    b = out_cubic(at(lt, 1.6, 2.1)) * (1 - dim)
    for i, ln in enumerate(wrap("It has to find the game's frames in the captured video: the picture has already left the console, at the card's own rate.", REG(36), 1300)):
        text(img, (W / 2, 690 + i * 50 + (1 - b) * 14), ln, REG(36), MUTED, b, "ma")
    return img


def native_path(lt):
    img = canvas()
    a = out_cubic(at(lt, 0.0, 0.4))
    text(img, (W / 2, 150 + (1 - a) * 16), "PushFPS Native works on what the game makes.", HEAD(70), TEXT, a, "ma")
    y = 470
    xs = [420, 960, 1500]
    labels = [("PC game", None), ("PushFPS Native", "inside the game"), ("Your screen", None)]
    for i, (lab, sub) in enumerate(labels):
        na = out_cubic(at(lt, 0.2 + 0.25 * i, 0.55 + 0.25 * i))
        node(img, xs[i], y, 330 if i == 1 else 280, 130, lab, i == 1, na, sub=sub)
    for i in range(2):
        fa = out_cubic(at(lt, 0.45 + 0.25 * i, 0.85 + 0.25 * i))
        flow(img, xs[i] + 165 + 10, xs[i + 1] - 165 - 10, y, lt, clean=True, alpha=fa, period=0.26)
    glow(img, xs[1], y, 260, GREEN, 0.18 * out_cubic(at(lt, 0.8, 1.4)))
    b = out_cubic(at(lt, 1.4, 1.9))
    for i, ln in enumerate(wrap("Every frame, straight from the game, the moment it is made: one file beside the game's .exe.", REG(36), 1300)):
        text(img, (W / 2, 690 + i * 50 + (1 - b) * 14), ln, REG(36), MUTED, b, "ma")
    return img


def accuracy(lt):
    img = canvas()
    a = out_cubic(at(lt, 0.0, 0.4))
    text(img, (W / 2, 200 + (1 - a) * 16), "So the picture is more accurate.", HEAD(84), TEXT, a, "ma")
    a2 = out_cubic(at(lt, BEAT, BEAT + 0.4))
    text(img, (W / 2, 300 + (1 - a2) * 16), "And so are the frames it makes.", HEAD(84), GREEN, a2, "ma")
    items = ["The game's own frames, at full resolution and colour",
             "The exact moment of every frame: nothing to guess",
             "Still pixels, such as the HUD, stay real"]
    for i, s in enumerate(items):
        p = out_cubic(at(lt, 1.2 + 0.4 * i, 1.6 + 0.4 * i))
        y = 520 + i * 92
        x = 560
        ImageDraw.Draw(img).rectangle([x, y + 10, x + 18, y + 28], fill=GREEN + (int(255 * p),))
        text(img, (x + 46 + (1 - p) * 20, y), s, MED(40), TEXT, p)
    return img


# ---------------------------------------------------------------- safety, words, end
def safety(lt):
    img = canvas()
    a = out_cubic(at(lt, 0.0, 0.4))
    d = ImageDraw.Draw(img)
    # A warning triangle drawn in the brand's amber.
    cx, cy, r = W / 2, 250, 64
    tri = [(cx, cy - r), (cx + r * 1.1, cy + r * 0.8), (cx - r * 1.1, cy + r * 0.8)]
    d.polygon(tri, fill=AMBER + (int(255 * a),))
    d.rectangle([cx - 6, cy - 22, cx + 6, cy + 26], fill=INK + (int(255 * a),))
    d.rectangle([cx - 6, cy + 36, cx + 6, cy + 48], fill=INK + (int(255 * a),))
    text(img, (W / 2, 370 + (1 - a) * 14), "Single-player games without anti-cheat only.", HEAD(76), AMBER, a, "ma")
    b = out_cubic(at(lt, 0.5, 1.0))
    lines = wrap("It runs inside the game, so anti-cheat cannot tell it from a cheat, and accounts get banned. "
                 "PushFPS Native refuses to install where it finds anti-cheat, but it cannot know every game.", REG(38), 1300)
    for i, ln in enumerate(lines):
        text(img, (W / 2, 520 + i * 54 + (1 - b) * 14), ln, REG(38), TEXT, b, "ma")
    c = out_cubic(at(lt, 1.6, 2.0))
    text(img, (W / 2, 760), "When in doubt, leave it out.", SEMI(40), MUTED, c, "ma")
    return img


def words(lt):
    img = canvas()
    items = [("Free.", TEXT), ("Open source.", TEXT), ("No account.", TEXT), ("Never online.", GREEN)]
    for i, (s, col) in enumerate(items):
        p = out_cubic(at(lt, i * BEAT, i * BEAT + 0.25))
        text(img, (W / 2, 260 + i * 140 + (1 - p) * 20), s, HEAD(110), col, p, "ma")
    return img


def ending(lt):
    img = canvas()
    lg = logo_image(300)
    a = out_cubic(at(lt, 0.0, 0.5))
    img.alpha_composite(fade(lg, a), ((W - lg.width) // 2, 170 + int((1 - a) * 20)))
    hit = DROP + 20 * 4 * BEAT - bar(19)
    glow(img, W / 2, 320, 700, GREEN, 0.22 * math.exp(-max(0, lt - hit) * 2.5) * (lt >= hit))
    b = out_cubic(at(lt, 0.5, 1.0))
    text(img, (W / 2, 560 + (1 - b) * 14), "Download it free for Windows", SEMI(52), TEXT, b, "ma")
    c = out_cubic(at(lt, 0.8, 1.3))
    text(img, (W / 2, 660), "dosukasol.github.io/PushFPS-Native", MED(42), GREEN, c, "ma")
    text(img, (W / 2, 726), "github.com/DosukaSOL/PushFPS-Native", MED(42), MUTED, c, "ma")
    out_ = at(lt, TOTAL - bar(19) - 0.9, TOTAL - bar(19))
    if out_ > 0:
        img = Image.blend(img, canvas(), out_)
    return img


SCENES = [
    (0.0, DROP, intro),
    (bar(0), bar(2), now_native),
    (bar(2), bar(4), capture_path),
    (bar(4), bar(6), native_path),
    (bar(6), bar(8), accuracy),
    (bar(8), bar(10), lambda lt: feature(lt, 3.87, "Frame generation, 2X to 4X",
                                         "A 60 FPS game fills a 120 or 240 Hz screen. V-Sync or VRR pacing, and a frame rate limit.",
                                         0, crop=(340, 44, 926, 676))),
    (bar(10), bar(12), lambda lt: feature(lt, 3.87, "Native HDR",
                                          "SDR games in HDR on any graphics card, with your paper white, peak brightness and highlights.",
                                          1, side="left", crop=(340, 44, 926, 676))),
    (bar(12), bar(14), lambda lt: feature(lt, 3.87, "Tuned while you play",
                                          "Ctrl+Shift+N opens the menu over the game: sharpening, colour, a frame rate readout.",
                                          2, crop=(340, 44, 926, 676))),
    (bar(14), bar(16), lambda lt: feature(lt, 3.87, "One click into a game",
                                          "Add the game, install, play. Remove leaves it exactly as it was.",
                                          "app", side="left", width=960)),
    (bar(16), bar(18), safety),
    (bar(18), bar(19), words),
    (bar(19), TOTAL, ending),
]


def render_scene(k, out_dir):
    a, b, f = SCENES[k]
    path = out_dir / f"scene{k:02d}.mp4"; tmp = out_dir / f"scene{k:02d}.part.mp4"
    start, end = round(a * FPS), round(b * FPS)          # frame numbers on the film's own clock
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
                          "-r", str(FPS), "-i", "-", "-c:v", "libx264", "-preset", "veryfast", "-crf", "17",
                          "-pix_fmt", "yuv420p", str(tmp)], stdin=subprocess.PIPE)
    for i in range(start, end):
        p.stdin.write(f(i / FPS - a).convert("RGB").tobytes())
    p.stdin.close()
    if p.wait() == 0: os.replace(tmp, path)
    return path


def frame_at(t):
    for a, b, f in SCENES:
        if a <= t < b or (b == TOTAL and t >= a): return f(t - a).convert("RGB")


def main():
    global ARGS
    ap = argparse.ArgumentParser()
    ap.add_argument("--menu", required=True)
    ap.add_argument("--app", required=True)
    ap.add_argument("--music")
    ap.add_argument("--out", default="pushfps-native-intro.mp4")
    ap.add_argument("--still", nargs=2)
    ap.add_argument("--scenes")
    ARGS = ap.parse_args()
    if ARGS.still:
        frame_at(float(ARGS.still[0])).save(ARGS.still[1]); return
    out_dir = Path(ARGS.out).parent / "scenes"; out_dir.mkdir(parents=True, exist_ok=True)
    todo = [int(x) for x in ARGS.scenes.split(",")] if ARGS.scenes else range(len(SCENES))
    for k in todo: print("scene", k, render_scene(k, out_dir), flush=True)
    (out_dir / "list.txt").write_text("".join(f"file 'scene{k:02d}.mp4'\n" for k in range(len(SCENES))))
    silent = out_dir / "silent.mp4"
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", str(out_dir / "list.txt"), "-c", "copy", str(silent)], check=True)
    if ARGS.music:
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(silent), "-i", ARGS.music, "-map", "0:v", "-map", "1:a",
                        "-c:v", "copy", "-c:a", "aac", "-b:a", "256k", "-af", f"volume=-2.2dB,afade=t=out:st={TOTAL - 1.2}:d=1.2",
                        "-t", str(TOTAL), "-movflags", "+faststart", ARGS.out], check=True)
    print("done", ARGS.out)


if __name__ == "__main__":
    main()
