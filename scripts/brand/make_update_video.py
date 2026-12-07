#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
"""The video for an update (1920 x 1080, 30 frames a second, about 50 seconds).

The introduction video's own logo intro (make_intro_video.py), then what is new in the release, one thing
a scene, each on a bar of the music; the safety rule; the links. The music is not the introduction's: a
track is fitted to the film's bars with fit_music() (its tempo is measured, it is stretched without
changing its pitch, and its drop is put where the logo intro ends).

  python3 scripts/brand/make_update_video.py --shots <the build's pictures> --music <track> --out film.mp4 [--drop 9.84]
  python3 scripts/brand/make_update_video.py --shots <...> --still 20.5 frame.png

Every picture of the interface is the build's own photograph (the `screenshots` branch): the menu cut to
the menu itself (the strip at its foot shows the build machine's frame rates), the app with the build's
test games, which the film says under each such picture. Nothing here draws an interface. The music, the
pictures and the film are not kept in the repository.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_intro_video as M  # noqa: E402

W, H, FPS = M.W, M.H, M.FPS
BEAT, DROP, TOTAL, bar = M.BEAT, M.DROP, M.TOTAL, M.bar
MENU_BOX_HD = (439, 187, 1481, 856)       # the menu in a 1920 x 1080 picture, without its foot strip
MENU_BOX = (222, 78, 1058, 612)           # and in a 1280 x 720 one
SHARE_BOX = (330, 856, 1270, 1366)        # the "Share these settings" card with a preset read, in the app's tall picture
PAGE_BOX = (330, 130, 1270, 660)          # a game's page: Install, the Optimise band, the "This game" card
ARGS = None
VERSION = "1.2"


@lru_cache(None)
def shot(name):
    return Image.open(Path(ARGS.shots) / f"{name}.png").convert("RGBA")


@lru_cache(None)
def framed(key, width, crop=None):
    """A picture with a soft shadow and the icon's corner marks round it (the introduction film's frame)."""
    im = shot(key)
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
    corner = Image.new("RGBA", out.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(corner)
    arm, th, g = 46, 7, 18
    for (x, y, sx, sy) in ((pad - g, pad - g, 1, 1), (pad + width + g, pad - g, -1, 1),
                           (pad - g, pad + h + g, 1, -1), (pad + width + g, pad + h + g, -1, -1)):
        d.rectangle([min(x, x + sx * arm), min(y, y + sy * th), max(x, x + sx * arm), max(y, y + sy * th)], fill=M.GREEN + (255,))
        d.rectangle([min(x, x + sx * th), min(y, y + sy * arm), max(x, x + sx * th), max(y, y + sy * arm)], fill=M.GREEN + (255,))
    out.alpha_composite(corner)
    return out, pad


M.framed = framed       # the introduction film's feature() frames its pictures with this one


def feature(title, sub, key, side="right", crop=None, width=1040, note=None):
    def scene(lt):
        img = M.feature(lt, 3.87, title, sub, key, side=side, crop=crop, width=width)
        if note:
            a = M.out_cubic(M.at(lt, 0.5, 1.0))
            M.text(img, (W / 2, H - 64), note, M.REG(24), M.MUTED, 0.85 * a, "ma")
        return img
    return scene


TEST_GAMES = "The app, photographed by the build with its test games"


def title(lt):
    img = M.canvas()
    fr, pad = framed("app-site-1", 900)
    a = M.out_cubic(M.at(lt, 0.15, 0.7))
    img.alpha_composite(M.fade(fr, a * 0.95), (W - 60 - fr.width + pad, (H - fr.height) // 2 + 30 + int((1 - a) * 40)))
    a1 = M.out_cubic(M.at(lt, 0.0, 0.4))
    M.text(img, (120, 250 + (1 - a1) * 20), "PushFPS Native", M.HEAD(96), M.TEXT, a1)
    M.text(img, (120, 360 + (1 - a1) * 20), VERSION, M.HEAD(170), M.GREEN, a1)
    a2 = M.out_cubic(M.at(lt, BEAT, BEAT + 0.4))
    M.text(img, (124, 580 + (1 - a2) * 16), "Finds your games.", M.SEMI(50), M.TEXT, a2)
    a3 = M.out_cubic(M.at(lt, 2 * BEAT, 2 * BEAT + 0.4))
    M.text(img, (124, 648 + (1 - a3) * 16), "Proposes its own settings.", M.SEMI(50), M.TEXT, a3)
    M.text(img, (W - 60 - (fr.width - 2 * pad) // 2, H - 64), TEST_GAMES, M.REG(24), M.MUTED, 0.85 * M.out_cubic(M.at(lt, 0.6, 1.1)), "ma")
    return img


def any_card(lt):
    """What it asks of a graphics card: said as what it asks for, which is not a list of cards it ran on."""
    img = M.canvas()
    a = M.out_cubic(M.at(lt, 0.0, 0.4))
    M.text(img, (W / 2, 230 + (1 - a) * 18), "No new graphics card needed.", M.HEAD(104), M.TEXT, a, "ma")
    names = [("NVIDIA.", 0), ("AMD.", 1), ("Intel.", 2)]
    f = M.HEAD(120)
    widths = [f.getlength(n) for n, _ in names]
    gap = 56
    x = (W - (sum(widths) + gap * 2)) / 2
    for (n, k), w in zip(names, widths):
        p = M.out_cubic(M.at(lt, BEAT * (k + 1), BEAT * (k + 1) + 0.25))
        M.text(img, (x, 420 + (1 - p) * 20), n, f, M.GREEN, p)
        x += w + gap
    b = M.out_cubic(M.at(lt, 4 * BEAT, 4 * BEAT + 0.5))
    M.text(img, (W / 2, 640 + (1 - b) * 14), "Any card that runs Direct3D 11.", M.SEMI(48), M.TEXT, b, "ma")
    c = M.out_cubic(M.at(lt, 5 * BEAT, 5 * BEAT + 0.5))
    M.text(img, (W / 2, 716 + (1 - c) * 14), "Frame generation 2X to 4X, in games that have none of their own.", M.REG(38), M.MUTED, c, "ma")
    M.small_logo(img, 110, 90, 0.9 * a)
    return img


def words(lt):
    img = M.canvas()
    items = [("Free.", M.TEXT), ("Open source.", M.TEXT), ("No account.", M.TEXT), ("No telemetry.", M.GREEN)]
    for i, (s, col) in enumerate(items):
        p = M.out_cubic(M.at(lt, i * BEAT, i * BEAT + 0.25))
        M.text(img, (W / 2, 260 + i * 140 + (1 - p) * 20), s, M.HEAD(110), col, p, "ma")
    return img


SCENES = [
    (0.0, DROP, M.intro),
    (bar(0), bar(2), title),
    (bar(2), bar(4), feature("It finds your games", "Read from the stores' own records on your PC. Red: not in it yet. Green: PushFPS Native is in.",
                             "app-site-1", crop=(0, 0, 900, 562), width=1040, note=TEST_GAMES)),
    (bar(4), bar(6), feature("Optimise this game", "It reads your PC and how the game really runs, then proposes the settings. Undo puts them back.",
                             "app-site-1", side="left", crop=PAGE_BOX, width=1040, note=TEST_GAMES)),
    (bar(6), bar(8), any_card),
    (bar(8), bar(10), feature("A new menu in the game", "Ctrl+Shift+N. Cards that fold. Frame generation 2X to 4X, or adaptive.",
                              "hd-tab0-2", crop=MENU_BOX_HD)),
    (bar(10), bar(12), feature("AI picture enhancement", "NVIDIA's model over every frame. For RTX cards with PushFPS installed. Off until you switch it on.",
                               "hd-tab6-2", side="left", crop=MENU_BOX_HD)),
    (bar(12), bar(14), feature("Record it your way", "Near lossless or your own bit rate. Long recordings in parts with no frame missing.",
                               "tab5-2", crop=MENU_BOX)),
    (bar(14), bar(16), feature("Share settings. Get help.", "Settings as a few lines of text. And a report for whoever helps you, without your name.",
                               "app-share-1", side="left", crop=SHARE_BOX, width=1040, note=TEST_GAMES)),
    (bar(16), bar(18), M.safety),
    (bar(18), bar(19), words),
    (bar(19), TOTAL, M.ending),
]
M.SCENES = SCENES


def frame_at(t):
    for a, b, f in SCENES:
        if a <= t < b or (b == TOTAL and t >= a): return f(t - a).convert("RGB")


def render_scene(k, out_dir):
    a, b, f = SCENES[k]
    path = out_dir / f"scene{k:02d}.mp4"; tmp = out_dir / f"scene{k:02d}.part.mp4"
    start, end = round(a * FPS), round(b * FPS)
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
                          "-r", str(FPS), "-i", "-", "-c:v", "libx264", "-preset", "veryfast", "-crf", "17",
                          "-pix_fmt", "yuv420p", str(tmp)], stdin=subprocess.PIPE)
    for i in range(start, end):
        p.stdin.write(f(i / FPS - a).convert("RGB").tobytes())
    p.stdin.close()
    if p.wait() == 0: os.replace(tmp, path)
    return path


# ---------------------------------------------------------------- the music, fitted to the film's bars
def decode(path, rate=22050):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-ac", "1", "-ar", str(rate), "-f", "f32le", "-"],
                         check=True, capture_output=True).stdout
    return np.frombuffer(raw, dtype=np.float32), rate


def measure(path):
    """The track's beat length in seconds, and where its drop is (where it turns loud and stays loud)."""
    x, rate = decode(path)
    hop, win = 256, 1024
    frames = 1 + (len(x) - win) // hop
    idx = np.arange(win)[None, :] + hop * np.arange(frames)[:, None]
    spec = np.abs(np.fft.rfft(x[idx] * np.hanning(win), axis=1))
    flux = np.maximum(0, np.diff(np.log1p(spec * 50), axis=0)).sum(axis=1)
    flux = np.maximum(flux - np.convolve(flux, np.ones(87) / 87, mode="same"), 0)
    fps = rate / hop
    # Tempo: the beat length between 150 and 100 a minute whose pulse train fits the onsets best,
    # searched finely (a thousandth of a beat matters over fifty seconds).
    t = np.arange(len(flux)) / fps
    best = (0.0, 0.5)
    for beat in np.arange(60 / 150, 60 / 100, 0.00005):
        c = abs(np.sum(flux * np.exp(-2j * np.pi * (t % beat) / beat)))
        if c > best[0]: best = (c, beat)
    beat = best[1]
    # The drop: loudness in steps of 20 ms. The first moment at which it reaches half of the track's
    # usual loudness and holds it for the next 150 ms, after a second that stayed under a third of it.
    step = int(0.02 * rate)
    rms = np.sqrt(np.mean(x[: len(x) // step * step].reshape(-1, step) ** 2, axis=1))
    usual = np.median(rms[len(rms) // 3:])
    drop = None
    for k in range(50, len(rms) - 8):
        if rms[k] >= 0.5 * usual and rms[k: k + 8].mean() >= 0.5 * usual and rms[k - 50: k].mean() < 0.35 * usual:
            drop = k * 0.02
            break
    return beat, drop, len(x) / rate


def fit_music(src, out):
    """`src` stretched to the film's beat and placed so that its drop is at the end of the logo intro."""
    beat, drop, length = measure(src)
    if ARGS.drop: drop = float(ARGS.drop)
    if drop is None: raise SystemExit("no drop found in the track: give --drop <seconds>")
    tempo = beat / BEAT                               # above 1: the track is slower than the film and is sped up
    if not 0.9 < tempo < 1.1: raise SystemExit(f"the track's beat ({beat:.4f} s) is too far from the film's ({BEAT} s)")
    at_ = drop / tempo                                # where the drop is once stretched
    shift = DROP - at_
    print(f"track: beat {beat:.4f} s ({60 / beat:.2f} a minute), drop at {drop:.3f} s, {length:.1f} s long")
    print(f"fitted: tempo x{tempo:.4f}, the drop moves {shift:+.3f} s to {DROP} s")
    chain = f"atempo={tempo:.6f}"
    chain += f",adelay={int(round(shift * 1000))}:all=1" if shift >= 0 else f",atrim=start={-shift:.4f},asetpts=PTS-STARTPTS,afade=t=in:st=0:d=0.05"
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(src), "-af", chain, "-ar", "48000", str(out)], check=True)
    return out


def main():
    global ARGS
    ap = argparse.ArgumentParser()
    ap.add_argument("--shots", required=True)
    ap.add_argument("--music")
    ap.add_argument("--out", default="pushfps-native-update.mp4")
    ap.add_argument("--still", nargs=2)
    ap.add_argument("--scenes")
    ap.add_argument("--measure", action="store_true", help="only say what the track's beat and drop are")
    ap.add_argument("--drop", help="where the track's drop is, in seconds, when it is not found by itself")
    ARGS = ap.parse_args()
    if ARGS.measure:
        print(measure(ARGS.music)); return
    if ARGS.still:
        frame_at(float(ARGS.still[0])).save(ARGS.still[1]); return
    out_dir = Path(ARGS.out).parent / "scenes"; out_dir.mkdir(parents=True, exist_ok=True)
    todo = [int(x) for x in ARGS.scenes.split(",")] if ARGS.scenes else range(len(SCENES))
    for k in todo: print("scene", k, render_scene(k, out_dir), flush=True)
    missing = [k for k in range(len(SCENES)) if not (out_dir / f"scene{k:02d}.mp4").exists()]
    if missing:
        print("scenes not rendered yet:", missing); return
    (out_dir / "list.txt").write_text("".join(f"file 'scene{k:02d}.mp4'\n" for k in range(len(SCENES))))
    silent = out_dir / "silent.mp4"
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", str(out_dir / "list.txt"), "-c", "copy", str(silent)], check=True)
    if ARGS.music:
        fitted = fit_music(ARGS.music, out_dir / "music-fitted.wav")
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(silent), "-i", str(fitted), "-map", "0:v", "-map", "1:a",
                        "-c:v", "copy", "-c:a", "aac", "-b:a", "256k", "-af", f"volume=-2.2dB,afade=t=out:st={TOTAL - 1.2}:d=1.2",
                        "-t", str(TOTAL), "-movflags", "+faststart", ARGS.out], check=True)
    print("done", ARGS.out)


if __name__ == "__main__":
    main()
