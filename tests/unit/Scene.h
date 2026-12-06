// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// Drawn test scenes for the frame generation: every picture is a function of continuous time, so the
// true in-between frame of any two frames can be drawn and compared with what was generated.
// The test games (tests/games) draw these same frames on the CPU and show them through a swapchain.
#pragma once
#include "../../src/fg/FgReference.h"

#include <cmath>
#include <algorithm>
#include <cstdint>

namespace scene {

inline float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return float(h & 0xffffff) / float(0xffffff);
}
inline float smooth(float t) { return t * t * (3 - 2 * t); }
inline float noise(float x, float y, int seed) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int ix = int(fx), iy = int(fy);
    const float ax = smooth(x - fx), ay = smooth(y - fy);
    const float a = hash(ix, iy, seed), b = hash(ix + 1, iy, seed), c = hash(ix, iy + 1, seed), d = hash(ix + 1, iy + 1, seed);
    return (a * (1 - ax) + b * ax) * (1 - ay) + (c * (1 - ax) + d * ax) * ay;
}
inline float fractal(float x, float y, int seed) {
    float s = 0, amp = 0.5f, f = 1.0f / 64.0f;
    for (int o = 0; o < 4; ++o) { s += amp * noise(x * f, y * f, seed + o * 17); amp *= 0.5f; f *= 2.0f; }
    return s;
}
// A world texture: fractal colours with a few sharp-edged stripes (edges are what motion search needs).
inline void world(float x, float y, float out[3]) {
    out[0] = 0.15f + 0.7f * fractal(x, y, 1);
    out[1] = 0.15f + 0.7f * fractal(x + 913.0f, y - 211.0f, 2);
    out[2] = 0.15f + 0.7f * fractal(x - 377.0f, y + 529.0f, 3);
    // Soft-edged stripes (about 1.5 px of edge): sharp but not aliased, as an anti-aliased game draws.
    const float d = std::fmod(std::fabs(x * 0.031f + y * 0.017f), 1.0f) / 0.0354f;   // in pixels across the stripe
    const float k = std::clamp(std::min(d, 3.0f - d) / 1.5f, 0.0f, 1.0f) * (d < 3.0f ? 1.0f : 0.0f);
    const float m = 1.0f - 0.65f * k;
    out[0] *= m; out[1] *= m; out[2] *= m;
}

struct Spec {
    float panX = 0, panY = 0;              // world motion per frame, pixels
    bool object = false;                   // a textured box moving on its own
    float objX = 0, objY = 0, objVx = 0, objVy = 0, objW = 0, objH = 0;
    bool hud = false;                      // a crosshair and a bar standing still
    int altScene = 0;                      // a different world (for a cut)
};

inline bool inHud(int w, int h, float x, float y) {
    const float cx = float(w) * 0.5f, cy = float(h) * 0.5f;
    const bool crossH = std::fabs(y - cy) < 1.5f && std::fabs(x - cx) < 14 && std::fabs(x - cx) > 4;
    const bool crossV = std::fabs(x - cx) < 1.5f && std::fabs(y - cy) < 14 && std::fabs(y - cy) > 4;
    const bool bar = x > 20 && x < 20 + float(w) * 0.25f && y > float(h) - 30 && y < float(h) - 18;
    return crossH || crossV || bar;
}

inline pfn::fg::Image draw(int w, int h, const Spec& s, float t) {
    pfn::fg::Image im;
    im.w = w; im.h = h;
    im.rgb.resize(size_t(w) * size_t(h) * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float px = float(x) + 0.5f, py = float(y) + 0.5f;
            float c[3];
            world(px + s.panX * t + float(s.altScene) * 5000.0f, py + s.panY * t, c);
            if (s.object) {
                const float ox = s.objX + s.objVx * t, oy = s.objY + s.objVy * t;
                if (px >= ox && px < ox + s.objW && py >= oy && py < oy + s.objH) {
                    const float u = px - ox, v = py - oy;
                    c[0] = 0.9f * fractal(u * 3.0f, v * 3.0f, 9);
                    c[1] = 0.2f + 0.6f * fractal(u * 3.0f + 50, v * 3.0f, 10);
                    c[2] = 0.1f;
                    if (u < 2 || v < 2 || u > s.objW - 2 || v > s.objH - 2) { c[0] = c[1] = c[2] = 0.95f; }
                }
            }
            if (s.hud && inHud(w, h, px, py)) { c[0] = 0.98f; c[1] = 0.98f; c[2] = 0.98f; }
            float* o = im.at(x, y);
            o[0] = c[0]; o[1] = c[1]; o[2] = c[2];
        }
    return im;
}

// The scene's depth as nearness (larger is nearer, as PushFPS Native reads a game's depth buffer):
// the world far away (a little nearer towards the bottom, like a floor), the box near; the HUD is
// drawn after the scene and has no depth, as in a game.
inline pfn::fg::Plane depth(int w, int h, const Spec& s, float t) {
    pfn::fg::Plane d;
    d.w = w; d.h = h;
    d.v.resize(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float px = float(x) + 0.5f, py = float(y) + 0.5f;
            float n = 0.05f + 0.02f * py / float(h);
            if (s.object) {
                const float ox = s.objX + s.objVx * t, oy = s.objY + s.objVy * t;
                if (px >= ox && px < ox + s.objW && py >= oy && py < oy + s.objH) n = 0.5f;
            }
            d.v[size_t(y) * size_t(w) + size_t(x)] = n;
        }
    return d;
}

inline pfn::fg::Image blend(const pfn::fg::Image& a, const pfn::fg::Image& b, float t) {
    pfn::fg::Image o = a;
    for (size_t k = 0; k < o.rgb.size(); ++k) o.rgb[k] = a.rgb[k] * (1 - t) + b.rgb[k] * t;
    return o;
}

// Mean absolute error over the HUD's pixels only.
inline double hudError(const pfn::fg::Image& a, const pfn::fg::Image& b) {
    double s = 0;
    int n = 0;
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x)
            if (inHud(a.w, a.h, float(x) + 0.5f, float(y) + 0.5f)) {
                for (int k = 0; k < 3; ++k) s += std::fabs(a.at(x, y)[k] - b.at(x, y)[k]);
                n += 3;
            }
    return n ? s / n : 0;
}

}  // namespace scene
