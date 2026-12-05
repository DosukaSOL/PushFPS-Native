// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Native HDR: an SDR picture shown on an HDR screen with brighter highlights, written once in plain
// C++. src/shaders/present.hlsl does the same statements; tests/unit/HdrReferenceTests.cpp checks
// the properties a user relies on (black stays black, nothing goes backwards, white lands where the
// settings say, colours keep their hue, nothing passes the peak). Change both together.
//
//   decode():  the game's SDR value to linear light, as a display with the chosen gamma would show it.
//   expand():  linear SDR (1 = SDR white) to nits. Luminance below the knee is paper white times the
//              value; above it the gain rises smoothly so SDR white reaches the peak. The pixel's colour
//              is scaled as a whole (same hue), saturation can be raised, and the brightest channel is
//              held at the peak.
#pragma once
#include <algorithm>
#include <cmath>

namespace pfn::hdr {

struct Settings {
    float paperNits = 200.0f;      // what SDR white's mid tones are shown at (80..500)
    float peakNits = 1000.0f;      // the brightest highlight (paper..10000), the screen's peak by default
    float highlights = 0.5f;       // 0: only the very top expands; 1: expansion starts at half of SDR white
    float saturation = 1.0f;       // 1: as the game made it
    int gamma = 1;                 // 0: sRGB curve, 1: gamma 2.2 (most games are made on 2.2 screens)
};

inline float decode(float c, int gamma) {
    c = std::clamp(c, 0.0f, 1.0f);
    if (gamma == 0) return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    return std::pow(c, 2.2f);
}

inline float encode(float l, int gamma) {
    l = std::clamp(l, 0.0f, 1.0f);
    if (gamma == 0) return l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f;
    return std::pow(l, 1.0f / 2.2f);
}

inline float luminance(const float rgb[3]) { return 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2]; }

inline float knee(const Settings& s) { return 1.0f - 0.5f * std::clamp(s.highlights, 0.0f, 1.0f) - 0.05f; }

// How much brighter than paper white a luminance y (0..1) is shown: 1 below the knee, peak/paper at 1.
inline float gain(float y, const Settings& s) {
    const float ratio = std::max(s.peakNits / s.paperNits, 1.0f);
    const float k = knee(s);
    float w = std::clamp((y - k) / (1.0f - k), 0.0f, 1.0f);
    w = w * w * (3.0f - 2.0f * w);                      // smoothstep: no kink at the knee
    return 1.0f + (ratio - 1.0f) * w;
}

// Linear SDR in, nits out.
inline void expand(const float in[3], float out[3], const Settings& s) {
    float c[3] = {std::max(in[0], 0.0f), std::max(in[1], 0.0f), std::max(in[2], 0.0f)};
    const float y = luminance(c);
    if (s.saturation != 1.0f && y > 0.0f)
        for (float& v : c) v = std::max(y + (v - y) * s.saturation, 0.0f);
    const float scale = s.paperNits * gain(std::min(y, 1.0f), s);
    float top = 0.0f;
    for (int k = 0; k < 3; ++k) { out[k] = c[k] * scale; top = std::max(top, out[k]); }
    if (top > s.peakNits)
        for (int k = 0; k < 3; ++k) out[k] *= s.peakNits / top;
}

// SMPTE ST 2084, for an HDR10 output.
inline float pqEncode(float nits) {
    const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float y = std::pow(std::clamp(nits / 10000.0f, 0.0f, 1.0f), m1);
    return std::pow((c1 + c2 * y) / (1.0f + c3 * y), m2);
}

inline float pqDecode(float e) {
    const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float p = std::pow(std::clamp(e, 0.0f, 1.0f), 1.0f / m2);
    return 10000.0f * std::pow(std::max(p - c1, 0.0f) / (c2 - c3 * p), 1.0f / m1);
}

}  // namespace pfn::hdr
