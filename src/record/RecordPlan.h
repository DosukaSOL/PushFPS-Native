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
// Settings::recordQuality: 0 best (a third more), 1 high (standard), 2 smaller files (half), 3 near lossless.
inline int qualityPercent(int quality) { return quality == 0 || quality == 3 ? 133 : quality == 2 ? 50 : 100; }

// ---- What the encoder is asked for
// The encoder's own quality scale runs to 100; these two levels are PushFPS's "high" and "near lossless".
constexpr int kLevelHigh = 85, kLevelNearLossless = 95;
struct Encoding {
    int mbps = 30;            // the bit rate; with a quality level, what the file is expected to come to at most
    int quality = 0;          // 0: by the bit rate; 1..100: constant quality at this level (the encoder spends what each frame needs)
    bool constant = false;    // a constant bit rate (streaming sites ask for one); else the rate may rise to twice it for a moment
    int keyframeSeconds = 0;  // 0: the encoder's own choice
    int speed = -1;           // -1: the encoder's own; else its quality-against-speed scale, 0 fastest to 100 best
    int audioKbps = 192;
    bool operator==(const Encoding&) const = default;
};
// A recording's, from the settings: `quality` 0 best, 1 high, 2 smaller files, 3 near lossless; `rate` 0
// automatic (the quality decides), 1 a bit rate of the person's own, 2 the same held constant, 3 constant
// quality at `level`. Everything is brought into what an encoder takes.
inline Encoding recordEncoding(int w, int h, int fps, bool hevc, int quality, int rate, int ownMbps, int level, int keyframeSeconds, int speed, int audioKbps) {
    Encoding e;
    e.mbps = autoMbps(w, h, fps, hevc, qualityPercent(quality));
    if (rate == 1 || rate == 2) {
        e.mbps = std::clamp(ownMbps, 2, kMaxMbps);
        e.constant = rate == 2;
    } else if (rate == 3) {
        e.quality = std::clamp(level, 50, 100);
    } else if (quality == 0) {
        e.quality = kLevelHigh;
    } else if (quality == 3) {
        e.quality = kLevelNearLossless;
    }
    e.keyframeSeconds = std::clamp(keyframeSeconds, 0, 10);
    e.speed = speed == 1 ? 0 : speed == 2 ? 50 : speed == 3 ? 100 : -1;
    e.audioKbps = audioKbps <= 96 ? 96 : audioKbps <= 128 ? 128 : audioKbps <= 160 ? 160 : 192;
    return e;
}

// ---- Room on the drive
// How much is left on the drive a file is written to, against what the file writes. Low: less than ten
// minutes' worth, or 2 GB: said once. Full: less than half a minute's worth, or 300 MB: the recording is
// stopped and saved while there is still room to finish its file; the instant replay is switched off.
enum class Room { Fine, Low, Full };
inline Room roomLeft(uint64_t freeBytes, int mbps) {
    const uint64_t second = uint64_t(std::clamp(mbps, 1, 400)) * 125000ull;
    if (freeBytes < std::max<uint64_t>(300000000ull, second * 30)) return Room::Full;
    if (freeBytes < std::max<uint64_t>(2000000000ull, second * 600)) return Room::Low;
    return Room::Fine;
}

// ---- A recording in parts: a new file every so many minutes, or megabytes
// Whether the part being written ends here: it has run for the time asked (seconds; 0 not by time), or
// holds the bytes asked (0 no limit; within a second's worth: the size is looked at as frames come).
// Never a part shorter than `least` seconds, whatever the numbers say.
constexpr double kPartLeast = 2.0;
inline uint64_t megabytes(int mb) { return mb > 0 ? uint64_t(mb) * 1000000ull : 0; }
inline bool partEnds(double partSeconds, uint64_t partBytes, double splitSeconds, uint64_t splitBytes, double least = kPartLeast) {
    if (partSeconds < least) return false;
    if (splitSeconds > 0 && partSeconds >= splitSeconds) return true;
    return splitBytes > 0 && partBytes >= splitBytes;
}
// Whether the next part's encoder is opened now, `lead` seconds before the part is expected to end: by
// its time, or by its size at the rate the file has grown so far. (Opening an encoder takes a moment, and
// the next part must be ready when this one ends.)
inline bool partSoon(double partSeconds, uint64_t partBytes, double splitSeconds, uint64_t splitBytes, double lead, double least = kPartLeast) {
    if (partSeconds + lead < least) return false;
    if (splitSeconds > 0 && partSeconds + lead >= splitSeconds) return true;
    if (splitBytes == 0 || partSeconds <= 0) return false;
    const double rate = double(partBytes) / partSeconds;
    return double(partBytes) + rate * lead >= double(splitBytes);
}
// The file names of a recording's parts: the first keeps the recording's name, the others carry their number.
inline std::string partName(const std::string& first, int part) {
    if (part <= 1) return first;
    const size_t dot = first.rfind('.');
    const std::string stem = dot == std::string::npos ? first : first.substr(0, dot), ending = dot == std::string::npos ? std::string() : first.substr(dot);
    return stem + " part " + std::to_string(part) + ending;
}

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
inline int compareQualityLevel(int picture) { return picture == 2 ? kLevelNearLossless : picture == 1 ? kLevelHigh : 0; }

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
