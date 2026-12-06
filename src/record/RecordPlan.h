// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What a recording is, without Windows (tested on its own): its size and shape, its bit rate, where
// each layout of a comparison clip puts the two pictures, where the reveal line is, the file names,
// and which pieces of the instant replay are kept. The same choices as PushFPS's recorder.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace pfn::rec {

// ---- Sizes
struct Size { int w = 0, h = 0; };
struct Rect { float x = 0, y = 0, w = 0, h = 0; };        // in output pixels

constexpr int even(int v) { return v - (v & 1); }

// Settings::recordSize: 0 the game's own, else the short side (2160, 1440, 1080, 720). Never larger
// than the game's picture (nothing is enlarged); even sides, as the encoders need.
// `tall`: a 9:16 picture (TikTok, Shorts, Reels) whose short side is the width.
inline Size outputSize(int gameW, int gameH, int recordSize, bool tall) {
    gameW = std::max(gameW, 2);
    gameH = std::max(gameH, 2);
    if (tall) {
        // The width is the short side: the size chosen (1080 when the game's own), at most the game's height.
        const int w = std::max(even(std::min(recordSize > 0 ? recordSize : 1080, gameH)), 2);
        return {w, std::max(even(int(std::lround(double(w) * 16.0 / 9.0))), 2)};
    }
    if (recordSize <= 0 || recordSize >= std::min(gameW, gameH)) return {std::max(even(gameW), 2), std::max(even(gameH), 2)};
    const double k = double(recordSize) / double(std::min(gameW, gameH));
    return {std::max(even(int(std::lround(gameW * k))), 2), std::max(even(int(std::lround(gameH * k))), 2)};
}

// Where a picture `srcW` x `srcH` goes in an output `outW` x `outH`: fitted whole (bars) or filling it
// (the middle, cut at the sides). The part of the source used is given as a source rectangle.
struct Placement { Rect dst; Rect src; };
inline Placement place(float srcW, float srcH, float outW, float outH, bool fill) {
    Placement p;
    const float sa = srcW / srcH, oa = outW / outH;
    if (fill) {
        p.dst = {0, 0, outW, outH};
        if (sa > oa) { const float w = srcH * oa; p.src = {(srcW - w) * 0.5f, 0, w, srcH}; }
        else { const float h = srcW / oa; p.src = {0, (srcH - h) * 0.5f, srcW, h}; }
    } else {
        p.src = {0, 0, srcW, srcH};
        if (sa > oa) { const float h = outW / sa; p.dst = {0, (outH - h) * 0.5f, outW, h}; }
        else { const float w = outH * sa; p.dst = {(outW - w) * 0.5f, 0, w, outH}; }
    }
    return p;
}

// ---- Bit rate (PushFPS's standard rule: about 0.3 bits a pixel, frames above 60 a second count half)
constexpr int kMaxMbps = 160;
inline int autoMbps(int w, int h, int fps, bool hevc, int scalePercent = 100) {
    const double rate = std::min(fps, 60) + std::max(fps - 60, 0) * 0.5;
    const double mbps = double(w) * h * rate * 0.3 * (hevc ? 0.65 : 1.0) / 1e6;
    const long standard = std::clamp<long>(std::lround(mbps), hevc ? 8 : 10, kMaxMbps);
    const int scale = std::clamp(scalePercent, 25, 200);
    if (scale == 100) return int(standard);
    return int(std::clamp<long>(std::lround(double(standard) * scale / 100.0), hevc ? 4 : 5, kMaxMbps));
}
// Settings::recordQuality: 0 best (a third more), 1 high (standard), 2 smaller files (half).
inline int qualityPercent(int quality) { return quality == 0 ? 133 : quality == 2 ? 50 : 100; }

// ---- Comparison clips
enum Layout { kSplit = 0, kSideBySide = 1, kVertical = 2, kReveal = 3 };
// The two pictures' places in the output, and their source rectangles. `original` is the game's own
// frame, `made` PushFPS Native's; in the split and the reveal both cover the whole output and `line`
// (a share of the width) says where one ends.
struct CompareGeometry {
    Size out;
    Rect originalDst, originalSrc, madeDst, madeSrc;
    float line = 0.5f;        // a share of the width: split, the original left of it; reveal, PushFPS Native left of it
};
inline Size compareSize(int gameW, int gameH, int layout, int clipHeight) {
    if (layout == kVertical) return {1080, 1920};
    // Automatic: at most 1440 high (a 4K clip at a high frame rate outruns the encoder); a chosen
    // height for the split and the reveal; never enlarged.
    const int cap = (layout == kSplit || layout == kReveal) && clipHeight > 0 ? clipHeight : 1440;
    Size s = outputSize(gameW, gameH, std::min(cap, std::min(gameW, gameH)), false);
    if (layout == kSideBySide) s.h = std::max(even(int(std::lround(s.w * 9.0 / 16.0))), 2);    // two pictures side by side on a 16:9 canvas
    return s;
}
inline CompareGeometry compareGeometry(int gameW, int gameH, int layout, int clipHeight, double seconds, double revealEvery);

// PushFPS's reveal: a line sweeps across every `every` seconds, easing in and out (smootherstep), and
// holds; its place follows from the frame's time alone.
inline double revealEvery(double seconds) { return std::isfinite(seconds) ? std::clamp(seconds, 1.0, 30.0) : 3.0; }
inline double revealSweep(double every) { return std::clamp(0.3 * revealEvery(every), 0.5, 1.2); }
// The share of the width that shows PushFPS Native, from the left: 0 holding the original, up to 1
// over a sweep, a hold, back to 0.
inline double revealPosition(double seconds, double every) {
    if (!(seconds > 0) || !std::isfinite(seconds)) return 0.0;
    const double e = revealEvery(every), sweep = revealSweep(every), hold = e - sweep;
    double u = std::fmod(seconds, 2.0 * e);
    const bool back = u >= e;
    if (back) u -= e;
    double p = 0.0;
    if (u > hold) {
        const double x = std::min(1.0, (u - hold) / sweep);
        p = x * x * x * (x * (6.0 * x - 15.0) + 10.0);
    }
    return back ? 1.0 - p : p;
}

inline CompareGeometry compareGeometry(int gameW, int gameH, int layout, int clipHeight, double seconds, double revealEverySeconds) {
    CompareGeometry g;
    g.out = compareSize(gameW, gameH, layout, clipHeight);
    const float W = float(g.out.w), H = float(g.out.h), sw = float(gameW), sh = float(gameH);
    switch (layout) {
    case kSideBySide: {
        // Each whole picture at half the width, on black, a little below the middle so the labels fit above.
        const Placement l = place(sw, sh, W * 0.5f, H, false);
        g.originalDst = l.dst;
        g.originalSrc = l.src;
        g.madeDst = {l.dst.x + W * 0.5f, l.dst.y, l.dst.w, l.dst.h};
        g.madeSrc = l.src;
        break;
    }
    case kVertical: {
        // Two halves of a 1080 x 1920 picture, each the middle of the frame at 9:8, original on top.
        const Placement half = place(sw, sh, W, H * 0.5f, true);
        g.originalDst = {0, 0, W, H * 0.5f};
        g.originalSrc = half.src;
        g.madeDst = {0, H * 0.5f, W, H * 0.5f};
        g.madeSrc = half.src;
        break;
    }
    default: {
        g.originalDst = g.madeDst = {0, 0, W, H};
        g.originalSrc = g.madeSrc = {0, 0, sw, sh};
        // The reveal's line runs from 0 (the original everywhere) to 1 (PushFPS Native everywhere); the
        // split's stands in the middle.
        g.line = layout == kReveal ? float(revealPosition(seconds, revealEverySeconds)) : 0.5f;
        break;
    }
    }
    return g;
}

// A comparison clip at a chosen picture quality: 0 standard (the bit rate), 1 high and 2 near lossless
// (constant quality: the encoder spends what each frame needs).
inline int compareQualityLevel(int picture) { return picture == 2 ? 14 : picture == 1 ? 18 : 0; }

// Where the reveal's line is drawn for a picture `width` wide and a line `lineWidth` wide: at 0 and 1
// the whole line is off the picture (it slides in over the left edge and out over the right one).
inline float revealCentre(float position, float width, float lineWidth) {
    return std::clamp(position, 0.0f, 1.0f) * (width + lineWidth) - lineWidth * 0.5f;
}

// ---- Files
// "PushFPS Native 2026-12-06 10-42-05 Game.mp4" (the game's program name without .exe, characters a
// file name cannot hold replaced).
inline std::string safeName(const std::string& in) {
    std::string o;
    for (char c : in) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 32 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') o += '_';
        else o += c;
    }
    while (!o.empty() && (o.back() == '.' || o.back() == ' ')) o.pop_back();
    if (o.size() > 60) o.resize(60);
    return o.empty() ? std::string("Game") : o;
}
inline std::string fileName(const char* kind, int year, int month, int day, int hour, int minute, int second, const std::string& game) {
    char t[64];
    std::snprintf(t, sizeof t, "%04d-%02d-%02d %02d-%02d-%02d", year, month, day, hour, minute, second);
    std::string n = std::string("PushFPS Native ") + t + " " + safeName(game);
    if (kind && *kind) n += std::string(" ") + kind;
    return n + ".mp4";
}

// ---- Markers: "0:01:05.3  label" lines in a text file beside the recording.
inline std::string markerTime(double seconds) {
    const long tenths = std::lround(std::max(seconds, 0.0) * 10.0);
    char b[32];
    std::snprintf(b, sizeof b, "%ld:%02ld:%02ld.%ld", tenths / 36000, (tenths / 600) % 60, (tenths / 10) % 60, tenths % 10);
    return b;
}

// ---- Instant replay: the game is recorded into pieces of `pieceSeconds`; a save joins the newest
// pieces that together hold at least `seconds` (the piece being written is closed first). Returns how
// many of the newest finished pieces to join, given their lengths, newest last.
inline size_t replayPieces(const std::vector<double>& lengths, double seconds) {
    double total = 0;
    size_t n = 0;
    for (size_t k = lengths.size(); k-- > 0;) {
        total += lengths[k];
        ++n;
        if (total >= seconds) break;
    }
    return n;
}
// How many pieces to keep on disk while the replay runs: enough for `seconds` plus the one being written.
inline size_t replayKeep(double seconds, double pieceSeconds) { return size_t(std::ceil(seconds / std::max(pieceSeconds, 1.0))) + 1; }

}  // namespace pfn::rec
