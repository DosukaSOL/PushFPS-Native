// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement: everything about it that needs no graphics card and no Windows.
//
// What the feature is. A neural model re-lights a finished frame (materials, skin, tone). The model is
// NVIDIA's, in one file of NVIDIA's (nvngx_dlssnr.dll) that PushFPS Native neither ships nor downloads: it
// uses the copy an installed PushFPS has (docs/AI_PICTURE_ENHANCEMENT.md). PushFPS Native's own part is
// everything around the model, and that is what this file describes:
//
//   the picture is brought to the size the model works at and encoded the way the model expects
//   (encodeProxy); the model's answer is turned back into the picture's own light (decode); what the model
//   changed (answer minus input) is shaped by the user's controls and laid over the full-size picture
//   (compose). The controls and their ranges are PushFPS's, so a look set there is the same look here.
//
// The functions below are the reference: the shaders (src/shaders/enh_*.hlsl) do the same in the same order,
// and the build compares the two picture by picture (tests/integration/CheckEnhance.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "../fg/FgReference.h"

namespace pfn::enhance {

// ---- The controls -------------------------------------------------------------------------------------

// Whole percentages, as the settings file holds them.
struct Controls {
    int tone = 100;         // the model's own tone strength, 0..100
    int detail = 100;       // the model's own structure strength, 0..100
    int total = 100;        // how much of the model's change is kept, 0..200 (100 as the model made it)
    int brighten = 100;     // how much of what it brightened, 0..200
    int darken = 100;       // how much of what it darkened, 0..200
    int color = 100;        // how far it may change colour strength, 0..200
    int shadows = 100, midtones = 100, highlights = 100;    // the change kept in the dark, middle and bright parts, 0..200
    int hue = 100;          // how far it may turn a hue, 0..200
    int maxBrighten = 0;    // a soft limit on brightening, share of black-to-white, 0..100 (0 none)
    int maxDarken = 0;      // the same for darkening
    bool operator==(const Controls&) const = default;

    Controls clamped() const {
        Controls c;
        c.tone = std::clamp(tone, 0, 100);
        c.detail = std::clamp(detail, 0, 100);
        c.total = std::clamp(total, 0, 200);
        c.brighten = std::clamp(brighten, 0, 200);
        c.darken = std::clamp(darken, 0, 200);
        c.color = std::clamp(color, 0, 200);
        c.shadows = std::clamp(shadows, 0, 200);
        c.midtones = std::clamp(midtones, 0, 200);
        c.highlights = std::clamp(highlights, 0, 200);
        c.hue = std::clamp(hue, 0, 200);
        c.maxBrighten = std::clamp(maxBrighten, 0, 100);
        c.maxDarken = std::clamp(maxDarken, 0, 100);
        return c;
    }
    // Nothing of the fine-tuning is in use: the model's change goes onto the picture as it is.
    bool fineNeutral() const {
        return total == 100 && brighten == 100 && darken == 100 && color == 100 && shadows == 100 && midtones == 100 && highlights == 100 && hue == 100 &&
               maxBrighten == 0 && maxDarken == 0;
    }
};

// The three looks of PushFPS's quick setup: the model's tone and structure strengths.
struct Look {
    const char* id;
    const char* label;
    int tone, detail;
};
inline constexpr Look kLooks[] = {{"subtle", "Subtle", 40, 50}, {"balanced", "Balanced", 70, 80}, {"strong", "Strong", 100, 100}};
inline constexpr int kLookCount = 3;
// The look these two values are, or -1 for values set by hand.
inline int lookOf(int tone, int detail) {
    for (int i = 0; i < kLookCount; ++i)
        if (kLooks[i].tone == tone && kLooks[i].detail == detail) return i;
    return -1;
}

// ---- The size the model works at ----------------------------------------------------------------------

// policy: 0 at most 1080 lines (PushFPS's default: the model's cost grows with the picture), 1 at most 1440,
// 2 the picture's own size. Even sizes, never larger than the picture, never under 64.
struct Size {
    unsigned w = 0, h = 0;
    bool operator==(const Size&) const = default;
};
// The most lines the model's picture has under a policy; 0: as many as the game's.
inline unsigned linesFor(int policy) { return policy <= 0 ? 1080u : policy == 1 ? 1440u : 0u; }
inline Size modelSizeWithin(unsigned width, unsigned height, unsigned cap) {
    Size s{width, height};
    if (cap && height > cap) {
        s.h = cap;
        s.w = unsigned(double(width) * double(cap) / double(height) + 0.5);
    }
    s.w = std::max(64u, s.w & ~1u);
    s.h = std::max(64u, s.h & ~1u);
    s.w = std::min(s.w, std::max(64u, width & ~1u));
    s.h = std::min(s.h, std::max(64u, height & ~1u));
    return s;
}
inline Size modelSize(unsigned width, unsigned height, int policy) { return modelSizeWithin(width, height, linesFor(policy)); }
// ---- The motion the model is given ----------------------------------------------------------------------
//
// The model keeps a history of the frames before, and has to be told where each place of the picture was a
// frame ago; told nothing, it lays its history over a picture that has moved, and the result shimmers. For
// each of the model's pixels: where that place was in the frame before, as an offset in the model's own
// pixels (x to the right, y down). Taken from the frame generation's backward field (the newer frame to the
// older: one vector for every block of 16 of the game's pixels, taken between blocks exactly as frame
// generation takes it). No motion for a pair that is a cut, and none where there is no frame before.
// enh_motion.hlsl does the same statements.
inline fg::Vec2 motionFor(const fg::Field& backward, bool cut, unsigned x, unsigned y, Size model, Size full) {
    if (cut || backward.empty() || !model.w || !model.h) return {};
    const float fx = (float(x) + 0.5f) * float(full.w) / float(model.w), fy = (float(y) + 0.5f) * float(full.h) / float(model.h);
    const fg::Vec2 v = fg::fieldAt(backward, fx, fy);
    return {v.x * float(model.w) / float(full.w), v.y * float(model.h) / float(full.h)};
}

// A picture smaller than this is not enhanced (the model has nothing to work with; and its smallest size).
inline bool sizeSuits(unsigned width, unsigned height) { return width >= 320 && height >= 180 && width <= 16384 && height <= 16384; }

// ---- The model's file ---------------------------------------------------------------------------------

// Which copy of the model file is used. Original: NVIDIA's own, with NVIDIA's signature, for RTX 50.
// CrossGeneration: the community's re-targeted copy that an installed PushFPS has among its optional
// extras, for RTX 20, 30 and 40 (and 50).
enum class Runtime { None, Original, CrossGeneration };

// The graphics card's generation, from its name as Windows gives it ("NVIDIA GeForce RTX 4070 Ti").
// 0: not an NVIDIA RTX card PushFPS Native knows (GTX, professional and future cards are not guessed at).
inline int rtxGeneration(unsigned vendorId, const wchar_t* description) {
    if (vendorId != 0x10DE || !description) return 0;
    for (const wchar_t* p = description; *p; ++p) {
        if (p[0] == L'R' && p[1] == L'T' && p[2] == L'X' && p[3] == L' ' && p[4] >= L'2' && p[4] <= L'5' && p[5] == L'0') return int(p[4] - L'0') * 10;
    }
    return 0;
}
// Which copy to use: the original where the card runs it and it is there, else the cross-generation copy.
inline Runtime chooseRuntime(int generation, bool haveOriginal, bool haveCrossGeneration) {
    if (generation == 50 && haveOriginal) return Runtime::Original;
    if (generation >= 20 && haveCrossGeneration) return Runtime::CrossGeneration;
    return Runtime::None;
}
// The model inside the file, chosen when the feature is made: the original has one (0); the
// cross-generation copy has a faster one (2) and a fuller one (1).
inline int renderPreset(Runtime r, int model) { return r == Runtime::CrossGeneration ? (model == 1 ? 1 : 2) : 0; }

// Why the feature is not running, for the menu and the log. Ok: it runs.
enum class Why {
    Ok,
    Off,                // not switched on
    Not64Bit,           // 32-bit game
    GameHdr,            // the game's own HDR picture (not handled yet)
    TooSmall,
    NoCard,             // not an NVIDIA RTX card
    NoPushFps,          // no installed PushFPS found
    NoFile,             // PushFPS is there, the model's file for this card is not
    NotNvidias,         // a file in the original's place without NVIDIA's signature
    NeedsSigned,        // the game runs with administrator rights: only files signed by NVIDIA are loaded there
    NoCore,             // NVIDIA's driver component (NGX) not found or not NVIDIA's
    Starting,
    StartFailed,        // a step of the start failed (the log has which, and the code)
    Stopped             // it ran and then failed or did not answer in time: off for this session
};
inline const char* text(Why w) {
    switch (w) {
    case Why::Ok: return "Running.";
    case Why::Off: return "Off.";
    case Why::Not64Bit: return "For 64-bit games only.";
    case Why::GameHdr: return "Not with a game's own HDR picture yet. (With Native HDR it works.)";
    case Why::TooSmall: return "The picture is too small.";
    case Why::NoCard: return "Needs an NVIDIA RTX graphics card (RTX 20 or newer).";
    case Why::NoPushFps: return "Needs PushFPS installed: the model is one of its files. PushFPS Native neither ships nor downloads it.";
    case Why::NoFile: return "PushFPS is installed, but not the model for this graphics card. In PushFPS, install AI picture enhancement (its optional extras).";
    case Why::NotNvidias: return "The model's file does not carry NVIDIA's signature: not used.";
    case Why::NeedsSigned:
        return "This game runs with administrator rights. There PushFPS Native loads only files signed by NVIDIA, and the model for this graphics card is not one.";
    case Why::NoCore: return "NVIDIA's driver component for it was not found. Update the graphics driver.";
    case Why::Starting: return "Starting (the first time takes a few seconds)...";
    case Why::StartFailed: return "Could not start on this PC. The log says where it stopped.";
    case Why::Stopped: return "Stopped for this session: the model failed or did not answer in time. The game goes on without it.";
    }
    return "";
}

// ---- The picture maths (linear light, 1.0 = white; one pixel at a time) --------------------------------

struct Rgb {
    float r = 0, g = 0, b = 0;
};
inline Rgb operator+(Rgb a, Rgb b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
inline Rgb operator-(Rgb a, Rgb b) { return {a.r - b.r, a.g - b.g, a.b - b.b}; }
inline Rgb operator*(Rgb a, float s) { return {a.r * s, a.g * s, a.b * s}; }
inline float luma(Rgb c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

inline float srgbEncode(float c) {
    c = std::max(c, 0.0f);
    return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}
inline float srgbDecode(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
inline Rgb srgbEncode(Rgb c) { return {srgbEncode(c.r), srgbEncode(c.g), srgbEncode(c.b)}; }
inline Rgb srgbDecode(Rgb c) { return {srgbDecode(c.r), srgbDecode(c.g), srgbDecode(c.b)}; }
// What an 8-bit texture keeps of a value.
inline float quantize8(float v) { return std::floor(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f) / 255.0f; }
inline Rgb quantize8(Rgb c) { return {quantize8(c.r), quantize8(c.g), quantize8(c.b)}; }

// The numbers below that the shaders use too carry the same names there (src/shaders/enh_common.hlsli), and
// scripts/check_shader_constants.py fails the build when a value differs.
inline constexpr float kShoulderStart = 0.75f;
inline constexpr float kShoulderRate = 5.778f;

// The picture as the model is given it: bright values are bent under 1 by a soft shoulder that starts at
// three quarters (so nothing clips), then sRGB-encoded for an 8-bit texture.
inline float shoulder(float x) { return x <= kShoulderStart ? x : kShoulderStart + (1.0f - kShoulderStart) * (1.0f - std::exp(-kShoulderRate * (x - kShoulderStart))); }
inline Rgb encodeProxy(Rgb original) {
    return srgbEncode(Rgb{shoulder(std::max(original.r, 0.0f)), shoulder(std::max(original.g, 0.0f)), shoulder(std::max(original.b, 0.0f))});
}

namespace detail {
inline float cbrtSigned(float x) { return x < 0 ? -std::cbrt(-x) : std::cbrt(x); }
struct M3 {
    float m[9];
};
inline Rgb mul(const M3& a, Rgb v) {
    return {a.m[0] * v.r + a.m[1] * v.g + a.m[2] * v.b, a.m[3] * v.r + a.m[4] * v.g + a.m[5] * v.b, a.m[6] * v.r + a.m[7] * v.g + a.m[8] * v.b};
}
// OkLab (Björn Ottosson's published matrices) and the BT.709 to ACEScg (AP1) pair.
inline constexpr M3 kRgbToLms{{0.4122214708f, 0.5363325363f, 0.0514459929f, 0.2119034982f, 0.6806995451f, 0.1073969566f, 0.0883024619f, 0.2817188376f, 0.6299787005f}};
inline constexpr M3 kLabFromLms{{0.2104542553f, 0.7936177850f, -0.0040720468f, 1.9779984951f, -2.4285922050f, 0.4505937099f, 0.0259040371f, 0.7827717662f, -0.8086757660f}};
inline constexpr M3 kLmsFromLab{{1.0f, 0.3963377774f, 0.2158037573f, 1.0f, -0.1055613458f, -0.0638541728f, 1.0f, -0.0894841775f, -1.2914855480f}};
inline constexpr M3 kRgbFromLms{{4.0767416621f, -3.3077115913f, 0.2309699292f, -1.2684380046f, 2.6097574011f, -0.3413193965f, -0.0041960863f, -0.7034186147f, 1.7076147010f}};
inline constexpr M3 kToAp1{{0.613097f, 0.339523f, 0.047379f, 0.070194f, 0.916354f, 0.013452f, 0.020616f, 0.109570f, 0.869815f}};
inline constexpr M3 kFromAp1{{1.705051f, -0.621792f, -0.083259f, -0.130256f, 1.140805f, -0.010548f, -0.024003f, -0.128969f, 1.152972f}};
inline Rgb toLab(Rgb c) {
    const Rgb lms = mul(kRgbToLms, c);
    return mul(kLabFromLms, Rgb{cbrtSigned(lms.r), cbrtSigned(lms.g), cbrtSigned(lms.b)});
}
inline Rgb fromLab(Rgb lab) {
    const Rgb l = mul(kLmsFromLab, lab);
    return mul(kRgbFromLms, Rgb{l.r * l.r * l.r, l.g * l.g * l.g, l.b * l.b * l.b});
}
inline Rgb clampAp1(Rgb c) {
    const Rgb a = mul(kToAp1, c);
    return mul(kFromAp1, Rgb{std::max(a.r, 0.0f), std::max(a.g, 0.0f), std::max(a.b, 0.0f)});
}
// `scaled` with the hue of `hueFrom`, its own lightness and colourfulness kept; inside the AP1 gamut.
inline Rgb withHueOf(Rgb scaled, Rgb hueFrom) {
    Rgb a = toLab(scaled);
    const Rgb b = toLab(hueFrom);
    const float ca = std::sqrt(a.g * a.g + a.b * a.b), cb = std::sqrt(b.g * b.g + b.b * b.b);
    const float k = cb == 0.0f ? 1.0f : ca / cb;
    a.g = b.g * k;
    a.b = b.b * k;
    return clampAp1(fromLab(a));
}
}  // namespace detail

// The model's answer, back in the picture's own light. `original`: the picture the proxy was made of
// (linear); `proxy` and `neural`: what the model was given and what it answered (decoded to linear).
// Brightness the shoulder took away from the proxy is given back to the answer, and the answer keeps its
// own hue while its brightness is restored.
inline Rgb decode(Rgb original, Rgb proxy, Rgb neural) {
    original = {std::max(original.r, 0.0f), std::max(original.g, 0.0f), std::max(original.b, 0.0f)};
    const float oy = luma(original), py = luma(proxy), ny = luma(neural);
    float ratio;
    if (oy < py) ratio = oy / py;
    else ratio = ny > 0.0f ? (ny + std::max(0.0f, oy - py)) / ny : 0.0f;
    return detail::withHueOf(neural * ratio, neural);
}

// ---- Laying the model's change over the picture ---------------------------------------------------------

inline float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// Brightness as the eye spaces it, for choosing a tonal range and for stating a limit.
inline constexpr float kPerceptualGamma = 2.2f;
inline float perceptual(float y) { return std::pow(std::max(y, 0.0f), 1.0f / kPerceptualGamma); }
inline float linearOf(float p) { return std::pow(std::max(p, 0.0f), kPerceptualGamma); }

inline constexpr float kColorKnee = 0.25f;
inline constexpr float kColorFloor = 0.02f;
// The colour part of the change times `color`. Above 100 % the part beyond tapers with the size of the
// change, measured against the pixel's own brightness: small changes are strengthened as asked, and what is
// added never passes (color - 1) * knee of that brightness.
inline Rgb colorDelta(Rgb base, Rgb delta, float color) {
    if (color == 1.0f) return delta;
    const float dy = luma(delta);
    const Rgb chroma{delta.r - dy, delta.g - dy, delta.b - dy};
    float gain = color;
    if (color > 1.0f) {
        const float level = std::max(luma(base), kColorFloor);
        const float peak = std::max(std::abs(chroma.r), std::max(std::abs(chroma.g), std::abs(chroma.b)));
        gain = 1.0f + (color - 1.0f) * kColorKnee / (kColorKnee + peak / level);
    }
    return {dy + chroma.r * gain, dy + chroma.g * gain, dy + chroma.b * gain};
}
// The change scaled by the picture's tonal range, and the part of its colour change that turns the hue
// scaled by `hue` (fully where the pixel has a colour of its own: its colourfulness against its brightness
// from kHueFrom to kHueTo).
inline constexpr float kHueFrom = 0.02f;
inline constexpr float kHueTo = 0.10f;
inline Rgb shapeDelta(Rgb base, Rgb delta, const Controls& c) {
    const float yb = luma(base);
    const float t = std::clamp(perceptual(yb), 0.0f, 1.0f);
    const float gain = float(c.shadows) / 100.0f * (1 - t) * (1 - t) + float(c.midtones) / 100.0f * 2 * t * (1 - t) + float(c.highlights) / 100.0f * t * t;
    delta = delta * gain;
    if (c.hue != 100) {
        const float dy = luma(delta);
        Rgb dc{delta.r - dy, delta.g - dy, delta.b - dy};
        const Rgb cb{base.r - yb, base.g - yb, base.b - yb};
        const float length = std::sqrt(cb.r * cb.r + cb.g * cb.g + cb.b * cb.b);
        const float weight = smoothstep(kHueFrom, kHueTo, length / std::max(std::abs(yb), 1e-4f));
        if (length > 1e-6f && weight > 0.0f) {
            const Rgb dir = cb * (1.0f / length);
            const float along = dc.r * dir.r + dc.g * dir.g + dc.b * dir.b;
            const float across = 1.0f + (float(c.hue) / 100.0f - 1.0f) * weight;
            dc = {along * dir.r + (dc.r - along * dir.r) * across, along * dir.g + (dc.g - along * dir.g) * across, along * dir.b + (dc.b - along * dir.b) * across};
            delta = {dy + dc.r, dy + dc.g, dy + dc.b};
        }
    }
    return delta;
}
// limit * tanh(x / limit) / x, written out from exp with a clamped argument (the intrinsic overshot on the
// software renderer), and from its series where x is small.
inline constexpr float kSoftSmall = 0.1f;
inline constexpr float kSoftMost = 10.0f;
inline float softKeep(float x) {
    return x < kSoftSmall ? 1.0f - x * x / 3.0f + 2.0f * x * x * x * x / 15.0f
                          : (1.0f - 2.0f / (std::exp(2.0f * std::min(x, kSoftMost)) + 1.0f)) / std::max(x, kSoftSmall);
}
// The soft limits on brightening and darkening: the change in the pixel's brightness is limited on the
// perceptual scale, and the whole change is scaled to match (by the first-order scale where brightness
// hardly changes, by the exact one from kCapBlendFrom to kCapBlendTo on).
inline constexpr float kCapBlendFrom = 0.01f;
inline constexpr float kCapBlendTo = 0.03f;
inline Rgb capDelta(Rgb base, Rgb delta, const Controls& c) {
    const float yb = luma(base), dy = luma(delta);
    const float cap = float(dy > 0 ? c.maxBrighten : c.maxDarken) / 100.0f;
    if (cap <= 0 || std::abs(dy) <= 1e-7f) return delta;
    const float pb = perceptual(yb), change = std::abs(perceptual(yb + dy) - pb);
    float keep = softKeep(change / cap);
    const float blend = smoothstep(kCapBlendFrom, kCapBlendTo, change);
    if (blend > 0) {
        const float limited = (dy > 0 ? 1.0f : -1.0f) * change * keep;
        const float exact = std::clamp((linearOf(pb + limited) - yb) / dy, 0.0f, 1.0f);
        keep = keep + (exact - keep) * blend;
    }
    return delta * keep;
}
// A darkening carried past what the model made can cross zero: below the unstrengthened value it goes on
// along a curve that stays above zero.
inline float shadowSafe(float base, float rawDelta, float requestedDelta) {
    const float anchorDelta = std::min(rawDelta, 0.0f);
    const float anchor = base + anchorDelta;
    if (base >= 0 && anchor > 0 && requestedDelta < anchorDelta) return anchor / (1.0f + (anchorDelta - requestedDelta) / anchor);
    return base + requestedDelta;
}

// The picture with the model's change on it. `base`: the full-size picture's pixel (linear); `delta`: what
// the model changed there (its answer minus its input, brought to this pixel).
inline Rgb compose(Rgb base, Rgb delta, const Controls& in) {
    const Controls c = in.clamped();
    if (c.total == 0) return base;
    const Rgb raw = delta;
    if (c.darken != 100 || c.brighten != 100) {
        const float d = float(c.darken) / 100.0f, b = float(c.brighten) / 100.0f;
        delta = {std::min(delta.r, 0.0f) * d + std::max(delta.r, 0.0f) * b, std::min(delta.g, 0.0f) * d + std::max(delta.g, 0.0f) * b,
                 std::min(delta.b, 0.0f) * d + std::max(delta.b, 0.0f) * b};
    }
    delta = colorDelta(base, delta, float(c.color) / 100.0f);
    const bool shape = c.shadows != 100 || c.midtones != 100 || c.highlights != 100 || c.hue != 100 || c.maxBrighten != 0 || c.maxDarken != 0;
    if (shape) delta = shapeDelta(base, delta, c);
    delta = delta * (float(c.total) / 100.0f);
    if (shape && (c.maxBrighten != 0 || c.maxDarken != 0)) delta = capDelta(base, delta, c);
    return {std::max(0.0f, shadowSafe(base.r, raw.r, delta.r)), std::max(0.0f, shadowSafe(base.g, raw.g, delta.g)), std::max(0.0f, shadowSafe(base.b, raw.b, delta.b))};
}

// Where pixel `i` of a picture `to` wide lies in a picture `from` wide (centres on centres), as the first of
// the two pixels around it and the share of the second. Used both ways: the frame brought to the model's
// size, and the model's change brought back to the frame's.
struct Tap {
    int first = 0;
    float share = 0;
};
inline Tap tapFor(unsigned i, unsigned to, unsigned from) {
    const float pos = (float(i) + 0.5f) * float(from) / float(to) - 0.5f;
    const float base = std::floor(pos);
    return {int(base), pos - base};
}
inline int clampIndex(int i, unsigned size) { return std::clamp(i, 0, int(size) - 1); }

inline constexpr float kGuideEdge = 16.0f;
// The weight of one of the four model-size pixels around a full-size pixel when the change is brought to
// it: its bilinear share, less where the picture there differs from the full-size pixel (so the change of
// one side of an edge is not laid over the other). `sameSize`: model and picture have one size.
inline float guideWeight(float bilinear, Rgb base, Rgb low, bool sameSize) {
    if (sameSize) return bilinear;
    const Rgb d{std::abs(base.r - low.r), std::abs(base.g - low.g), std::abs(base.b - low.b)};
    return bilinear / (1.0f + kGuideEdge * luma(d));
}

}  // namespace pfn::enhance
