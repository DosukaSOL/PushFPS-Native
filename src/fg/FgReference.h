// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The frame generation of PushFPS Native, written once in plain C++. The compute shaders in
// src/shaders/fg_*.hlsl do the same statements on the graphics card; tests/unit compares the two
// and measures this one against true in-between frames of drawn scenes. Change both together.
//
// What it does, for two real frames A (older) and B (newer) and a time t between them (0.5 for 2X):
//   1. luma(): a half-size luma picture of each frame, then smaller levels by 2x2 averages.
//   2. estimate(): block motion, coarse to fine, in blocks of 8 pixels of each level: a full search at
//      the coarsest level, then at each finer level the parent's vector and its neighbours' vectors as
//      candidates, each refined by single steps. The cost is the sum of absolute differences plus a
//      small price for leaving the predictor. At the finest level a parabola gives half-pixel detail.
//      Both directions are estimated: F (A to B) and G (B to A).
//   3. median(): a 3x3 median of each field.
//   4. interpolate(): for every output pixel three candidate motions (F at the pixel, the reverse of G
//      at the pixel, and none), each judged by a 5-point patch of the two half-size lumas along it;
//      none wins only when clearly better (a HUD standing still over a moving world); the chosen
//      motion samples A and B and weighs each side by how well the other field agrees with it there,
//      so a place one frame cannot see is taken from the frame that can.
//   5. With the game's depth buffer (nearness planes: larger is nearer), two motions that explain a
//      place about as well are told apart by depth: the one that lands on one surface in both frames,
//      and of two such the nearer, is in front; a side whose sample is nearer than the other's is
//      covered there and left out. Without depth, nothing of this applies.
//   6. A pair that cannot be followed (the coarse residual of a cut, from motion beyond the search or a
//      change between two textured pictures) shows the newer frame, or on request the nearer real
//      frame or a blend of the two. A cut out of a flat picture (a scene from black) shows the newer frame.
// Pure: no Windows, no graphics API.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace pfn::fg {

constexpr int kBlock = 8;             // block size in pixels of a level
constexpr int kMaxLevels = 5;
constexpr int kCoarseRange = 8;       // full search +-8 at the coarsest level
constexpr int kRefineSteps = 3;       // single-step refinements at each level
constexpr float kLambda = 0.05f;      // price per pixel of leaving the predictor (SAD is over 64 pixels)
constexpr float kZeroWins = 0.6f;     // "no motion" is taken when its patch error is under this share of the best moving one
inline constexpr float kZeroBias = 0.012f;
inline constexpr float kSameMotion = 0.01f;     // squared: motions a tenth of a pixel apart are one candidate   // a still candidate must beat motion by this much luma, not only by a share:
                                            // two good samples of fine texture disagree a little, a HUD not at all

struct Image {                        // RGB, display-encoded (0..1 for SDR), row-major
    int w = 0, h = 0;
    std::vector<float> rgb;           // 3 floats a pixel
    float* at(int x, int y) { return &rgb[(size_t(y) * size_t(w) + size_t(x)) * 3]; }
    const float* at(int x, int y) const { return &rgb[(size_t(y) * size_t(w) + size_t(x)) * 3]; }
};

struct Plane {                        // one float a pixel
    int w = 0, h = 0;
    std::vector<float> v;
    float at(int x, int y) const { return v[size_t(y) * size_t(w) + size_t(x)]; }
    float clamped(int x, int y) const {
        x = std::clamp(x, 0, w - 1);
        y = std::clamp(y, 0, h - 1);
        return v[size_t(y) * size_t(w) + size_t(x)];
    }
    // Bilinear at continuous coordinates where pixel centres are at integer + 0.5.
    float sample(float x, float y) const {
        const float fx = x - 0.5f, fy = y - 0.5f;
        const float x0f = std::floor(fx), y0f = std::floor(fy);
        const int x0 = int(x0f), y0 = int(y0f);
        const float ax = fx - x0f, ay = fy - y0f;
        const float a = clamped(x0, y0), b = clamped(x0 + 1, y0), c = clamped(x0, y0 + 1), d = clamped(x0 + 1, y0 + 1);
        return (a * (1 - ax) + b * ax) * (1 - ay) + (c * (1 - ax) + d * ax) * ay;
    }
};

struct Pyramid {
    Plane full;                        // luma at the picture's own size: what the per-pixel choice reads
    std::vector<Plane> levels;         // half size, quarter size, ...: what the motion search reads
};

struct Vec2 { float x = 0, y = 0; };

struct Field {                        // one vector a block, in pixels of the level it was made at
    int bw = 0, bh = 0, level = 0;
    std::vector<Vec2> v;
    Vec2 at(int i, int j) const {
        i = std::clamp(i, 0, bw - 1);
        j = std::clamp(j, 0, bh - 1);
        return v[size_t(j) * size_t(bw) + size_t(i)];
    }
    bool empty() const { return v.empty(); }
};

// Encoding of the frames: 0 display-encoded SDR (sRGB-style values), 1 linear scRGB (1.0 = 80 nits),
// 2 PQ (HDR10). Luma is taken in a perceptual space in every case.
inline float perceptual(float c, int encoding) {
    if (encoding == 1) return std::pow(std::clamp(c * 0.25f, 0.0f, 1.0f), 1.0f / 2.2f);
    return std::clamp(c, 0.0f, 1.0f);
}
inline float lumaOf(const float* rgb, int encoding) {
    return 0.2126f * perceptual(rgb[0], encoding) + 0.7152f * perceptual(rgb[1], encoding) + 0.0722f * perceptual(rgb[2], encoding);
}

inline int levelsFor(int halfW, int halfH) {
    int n = 1, w = halfW, h = halfH;
    while (n < kMaxLevels) {
        const int nw = (w + 1) / 2, nh = (h + 1) / 2;
        if (nw < 32 || nh < 18) break;
        w = nw; h = nh; ++n;
    }
    return n;
}

inline Plane halfLuma(const Image& im, int encoding) {
    Plane p;
    p.w = (im.w + 1) / 2;
    p.h = (im.h + 1) / 2;
    p.v.resize(size_t(p.w) * size_t(p.h));
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            float s = 0;
            for (int dy = 0; dy < 2; ++dy)
                for (int dx = 0; dx < 2; ++dx)
                    s += lumaOf(im.at(std::min(2 * x + dx, im.w - 1), std::min(2 * y + dy, im.h - 1)), encoding);
            p.v[size_t(y) * size_t(p.w) + size_t(x)] = s * 0.25f;
        }
    return p;
}

inline Plane fullLuma(const Image& im, int encoding) {
    Plane p;
    p.w = im.w;
    p.h = im.h;
    p.v.resize(size_t(p.w) * size_t(p.h));
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) p.v[size_t(y) * size_t(p.w) + size_t(x)] = lumaOf(im.at(x, y), encoding);
    return p;
}

// Half size from the full-size luma: the same 2 x 2 average as halfLuma.
inline Plane halve(const Plane& f) {
    Plane p;
    p.w = (f.w + 1) / 2;
    p.h = (f.h + 1) / 2;
    p.v.resize(size_t(p.w) * size_t(p.h));
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x)
            p.v[size_t(y) * size_t(p.w) + size_t(x)] =
                0.25f * (f.clamped(2 * x, 2 * y) + f.clamped(2 * x + 1, 2 * y) + f.clamped(2 * x, 2 * y + 1) +
                         f.clamped(2 * x + 1, 2 * y + 1));
    return p;
}

inline Plane down(const Plane& a) {
    Plane p;
    p.w = (a.w + 1) / 2;
    p.h = (a.h + 1) / 2;
    p.v.resize(size_t(p.w) * size_t(p.h));
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x)
            p.v[size_t(y) * size_t(p.w) + size_t(x)] =
                (a.clamped(2 * x, 2 * y) + a.clamped(2 * x + 1, 2 * y) + a.clamped(2 * x, 2 * y + 1) + a.clamped(2 * x + 1, 2 * y + 1)) * 0.25f;
    return p;
}

inline Pyramid pyramid(const Image& im, int encoding) {
    Pyramid out;
    out.full = fullLuma(im, encoding);
    out.levels.push_back(halve(out.full));
    const int n = levelsFor(out.levels[0].w, out.levels[0].h);
    for (int l = 1; l < n; ++l) out.levels.push_back(down(out.levels.back()));
    return out;
}

// Sum of absolute differences of the block at (x0, y0) of `from` against `to` moved by (dx, dy);
// every read is clamped to the picture.
inline float sad(const Plane& from, const Plane& to, int x0, int y0, int dx, int dy) {
    float s = 0;
    for (int y = 0; y < kBlock; ++y)
        for (int x = 0; x < kBlock; ++x)
            s += std::fabs(from.clamped(x0 + x, y0 + y) - to.clamped(x0 + x + dx, y0 + y + dy));
    return s;
}

inline int roundi(float v) { return int(std::floor(v + 0.5f)); }

// One level of the search for block (i, j). `pred` is the predictor, `cands` the candidates in order.
inline Vec2 searchBlock(const Plane& from, const Plane& to, int i, int j, Vec2 pred, const Vec2* cands, int count,
                        bool fullSearch, bool subPixel) {
    const int x0 = i * kBlock, y0 = j * kBlock;
    const int px = roundi(pred.x), py = roundi(pred.y);
    int bx = 0, by = 0;
    float best = 3.0e38f;
    auto consider = [&](int dx, int dy) {
        const float c = sad(from, to, x0, y0, dx, dy) + kLambda * float(std::abs(dx - px) + std::abs(dy - py));
        if (c < best) { best = c; bx = dx; by = dy; }
    };
    for (int k = 0; k < count; ++k) consider(roundi(cands[k].x), roundi(cands[k].y));
    if (fullSearch)
        for (int dy = -kCoarseRange; dy <= kCoarseRange; ++dy)
            for (int dx = -kCoarseRange; dx <= kCoarseRange; ++dx) consider(dx, dy);
    static constexpr int kStep[8][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}};
    for (int s = 0; s < kRefineSteps; ++s) {
        const int cx = bx, cy = by;
        for (const auto& st : kStep) consider(cx + st[0], cy + st[1]);
        if (bx == cx && by == cy) break;
    }
    Vec2 out{float(bx), float(by)};
    if (subPixel) {
        auto fit = [](float cm, float c0, float cp) {
            const float den = cm - 2 * c0 + cp;
            if (den <= 1e-6f) return 0.0f;
            return std::clamp((cm - cp) / (2 * den), -0.5f, 0.5f);
        };
        const float c0 = sad(from, to, x0, y0, bx, by);
        out.x += fit(sad(from, to, x0, y0, bx - 1, by), c0, sad(from, to, x0, y0, bx + 1, by));
        out.y += fit(sad(from, to, x0, y0, bx, by - 1), c0, sad(from, to, x0, y0, bx, by + 1));
    }
    return out;
}

// Motion from `from` to `to`, coarse to fine. `coarsest`, when given, receives the coarsest level's
// field (the cut test reads it).
inline Field estimate(const Pyramid& from, const Pyramid& to, Field* coarsest = nullptr) {
    const int n = int(std::min(from.levels.size(), to.levels.size()));
    Field parent;
    for (int l = n - 1; l >= 0; --l) {
        const Plane& A = from.levels[size_t(l)];
        const Plane& B = to.levels[size_t(l)];
        Field f;
        f.level = l;
        f.bw = (A.w + kBlock - 1) / kBlock;
        f.bh = (A.h + kBlock - 1) / kBlock;
        f.v.resize(size_t(f.bw) * size_t(f.bh));
        for (int j = 0; j < f.bh; ++j)
            for (int i = 0; i < f.bw; ++i) {
                Vec2 cands[4];
                int count = 0;
                cands[count++] = {0, 0};
                Vec2 pred{0, 0};
                if (l < n - 1) {
                    const Vec2 p = parent.at(i >> 1, j >> 1);
                    const Vec2 ph = parent.at((i >> 1) + ((i & 1) ? 1 : -1), j >> 1);
                    const Vec2 pv = parent.at(i >> 1, (j >> 1) + ((j & 1) ? 1 : -1));
                    cands[count++] = {p.x * 2, p.y * 2};
                    cands[count++] = {ph.x * 2, ph.y * 2};
                    cands[count++] = {pv.x * 2, pv.y * 2};
                    pred = {p.x * 2, p.y * 2};
                }
                f.v[size_t(j) * size_t(f.bw) + size_t(i)] = searchBlock(A, B, i, j, pred, cands, count, l == n - 1, l == 0);
            }
        if (l == n - 1 && coarsest) *coarsest = f;
        parent = std::move(f);
    }
    return parent;
}

inline float median9(std::array<float, 9> a) {
    std::sort(a.begin(), a.end());
    return a[4];
}

inline Field median(const Field& in) {
    Field out = in;
    for (int j = 0; j < in.bh; ++j)
        for (int i = 0; i < in.bw; ++i) {
            std::array<float, 9> xs{}, ys{};
            int k = 0;
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    const Vec2 v = in.at(i + di, j + dj);
                    xs[size_t(k)] = v.x;
                    ys[size_t(k)] = v.y;
                    ++k;
                }
            out.v[size_t(j) * size_t(in.bw) + size_t(i)] = {median9(xs), median9(ys)};
        }
    return out;
}

// The field at a picture position (source pixels), in source pixels. Level-0 blocks are 16 source
// pixels (8 half-size pixels); vectors are doubled from half-size pixels.
inline Vec2 fieldAt(const Field& f, float x, float y) {
    const float bs = float(kBlock * 2);
    const float gx = std::clamp(x / bs - 0.5f, 0.0f, float(f.bw - 1));
    const float gy = std::clamp(y / bs - 0.5f, 0.0f, float(f.bh - 1));
    const int i0 = int(gx), j0 = int(gy);
    const int i1 = std::min(i0 + 1, f.bw - 1), j1 = std::min(j0 + 1, f.bh - 1);
    const float ax = gx - float(i0), ay = gy - float(j0);
    const Vec2 a = f.at(i0, j0), b = f.at(i1, j0), c = f.at(i0, j1), d = f.at(i1, j1);
    const float vx = (a.x * (1 - ax) + b.x * ax) * (1 - ay) + (c.x * (1 - ax) + d.x * ax) * ay;
    const float vy = (a.y * (1 - ax) + b.y * ax) * (1 - ay) + (c.y * (1 - ax) + d.y * ax) * ay;
    return {vx * 2, vy * 2};
}

// Catmull-Rom weights; the sum of the four is 1. Sharper than bilinear, which blurs every sample that
// does not land on a pixel (a half-pixel position is a plain average of two neighbours).
inline void catmullRom(float a, float w[4]) {
    const float a2 = a * a, a3 = a2 * a;
    w[0] = -0.5f * a3 + a2 - 0.5f * a;
    w[1] = 1.5f * a3 - 2.5f * a2 + 1.0f;
    w[2] = -1.5f * a3 + 2.0f * a2 + 0.5f * a;
    w[3] = 0.5f * a3 - 0.5f * a2;
}

inline void sampleRgb(const Image& im, float x, float y, float out[3]) {
    const float fx = x - 0.5f, fy = y - 0.5f;
    const float x0f = std::floor(fx), y0f = std::floor(fy);
    const int x0 = int(x0f), y0 = int(y0f);
    float wx[4], wy[4];
    catmullRom(fx - x0f, wx);
    catmullRom(fy - y0f, wy);
    out[0] = out[1] = out[2] = 0;
    float lo[3] = {3.0e38f, 3.0e38f, 3.0e38f}, hi[3] = {-3.0e38f, -3.0e38f, -3.0e38f};
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const float* p = im.at(std::clamp(x0 - 1 + i, 0, im.w - 1), std::clamp(y0 - 1 + j, 0, im.h - 1));
            const float w = wx[i] * wy[j];
            for (int k = 0; k < 3; ++k) out[k] += w * p[k];
            if ((i == 1 || i == 2) && (j == 1 || j == 2))
                for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
        }
    // No ringing: never outside the four nearest pixels (Catmull-Rom overshoots at hard edges).
    for (int k = 0; k < 3; ++k) out[k] = std::clamp(out[k], lo[k], hi[k]);
}

inline void sampleRgbBilinear(const Image& im, float x, float y, float out[3]) {
    const float fx = x - 0.5f, fy = y - 0.5f;
    const float x0f = std::floor(fx), y0f = std::floor(fy);
    const int x0 = int(x0f), y0 = int(y0f);
    const float ax = fx - x0f, ay = fy - y0f;
    auto px = [&](int xx, int yy) { return im.at(std::clamp(xx, 0, im.w - 1), std::clamp(yy, 0, im.h - 1)); };
    const float *a = px(x0, y0), *b = px(x0 + 1, y0), *c = px(x0, y0 + 1), *d = px(x0 + 1, y0 + 1);
    for (int k = 0; k < 3; ++k) out[k] = (a[k] * (1 - ax) + b[k] * ax) * (1 - ay) + (c[k] * (1 - ax) + d[k] * ax) * ay;
}

// How well the two frames agree for motion v at time t, over a 3 x 3 patch of full-size luma (one pixel
// apart). Full size, because at half size two correct samples taken at different sub-pixel phases already
// disagree on fine texture, and a still candidate then wins in places that move.
inline float patchError(const Plane& la, const Plane& lb, float x, float y, Vec2 v, float t) {
    const float ax = x - t * v.x, ay = y - t * v.y;
    const float bx = x + (1 - t) * v.x, by = y + (1 - t) * v.y;
    float e = 0;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) e += std::fabs(la.sample(ax + i, ay + j) - lb.sample(bx + i, by + j));
    return e * (1.0f / 9.0f);
}

inline float agree(Vec2 a, Vec2 b, float tau) {
    const float dx = a.x - b.x, dy = a.y - b.y;
    const float d = std::sqrt(dx * dx + dy * dy) / tau;
    return 1.0f / (1.0f + d * d);
}

// How long each pixel has stood still: the number of real pairs in a row in which its luma changed by
// less than kStillEps. A HUD drawn by the game is the same value frame after frame; the world under a
// moving camera is not, and a chance match kStillPairs times in a row only happens where the picture is
// flat, where holding the pixel is harmless. (One pair is never enough: the same value twice is often
// chance, which is what PushFPS's "still rule" learned on natural pictures.)
constexpr float kStillEps = 0.004f;        // luma, perceptual 0..1
constexpr int kStillPairs = 5;             // pairs in a row before a pixel is held

struct Still {                             // one count a pixel, 0..255
    int w = 0, h = 0;
    std::vector<uint8_t> n;
    bool held(int x, int y) const {
        if (n.empty() || x < 0 || y < 0 || x >= w || y >= h) return false;
        return n[size_t(y) * size_t(w) + size_t(x)] >= kStillPairs;
    }
};

// Called once a real pair: la, lb the full-size lumas of the older and the newer frame.
inline void updateStill(Still& s, const Plane& la, const Plane& lb) {
    if (s.w != la.w || s.h != la.h) { s.w = la.w; s.h = la.h; s.n.assign(size_t(s.w) * size_t(s.h), 0); }
    for (size_t k = 0; k < s.n.size(); ++k)
        s.n[k] = std::fabs(la.v[k] - lb.v[k]) < kStillEps ? uint8_t(std::min(int(s.n[k]) + 1, 255)) : uint8_t(0);
}

constexpr float kDepthSame = 0.1f;         // nearness within this share of the nearer of two: one surface
constexpr float kDepthTie = 1.5f;          // patch errors within this factor: depth decides between two motions
constexpr float kDepthCovered = 0.25f;     // the weight left to a side whose sample is covered (nearer than the other's)

// The nearness of a depth plane at a continuous position: the texel there (no blending across edges).
inline float nearnessAt(const Plane& d, float x, float y) { return d.clamped(int(std::floor(x)), int(std::floor(y))); }
inline bool sameSurface(float a, float b) { return std::fabs(a - b) <= kDepthSame * std::max(std::max(a, b), 1e-6f); }

struct PixelResult { float rgb[3]; int choice; };   // 0 forward, 1 backward, 2 none, 3 held (stood still)

inline bool inside(const Image& im, float x, float y) {
    return x >= 0.0f && y >= 0.0f && x <= float(im.w) && y <= float(im.h);
}

inline PixelResult interpolatePixel(const Image& A, const Image& B, const Plane& la, const Plane& lb,
                                    const Field& F, const Field& G, int px, int py, float t,
                                    const Still* still = nullptr, const Plane* depthA = nullptr, const Plane* depthB = nullptr) {
    PixelResult r{};
    if (still && still->held(px, py)) {
        // Stood still for kStillPairs pairs: the real pixel, whatever the motion around it says.
        const float* a = A.at(px, py);
        const float* b = B.at(px, py);
        for (int k = 0; k < 3; ++k) r.rgb[k] = a[k] * (1 - t) + b[k] * t;
        r.choice = 3;
        return r;
    }
    const float x = float(px) + 0.5f, y = float(py) + 0.5f;
    const Vec2 vf = fieldAt(F, x, y);
    const Vec2 gb = fieldAt(G, x, y);
    const Vec2 vb{-gb.x, -gb.y};
    // Candidates closer than a tenth of a pixel to one already judged are the same candidate: judged once.
    // (Most of a picture moves as its neighbours do, so this halves the work there.)
    auto same = [](Vec2 a, Vec2 b) { const float dx = a.x - b.x, dy = a.y - b.y; return dx * dx + dy * dy < kSameMotion; };
    const float ef = patchError(la, lb, x, y, vf, t);
    const float eb = same(vf, vb) ? ef : patchError(la, lb, x, y, vb, t);
    int choice = ef <= eb ? 0 : 1;
    const bool depth = depthA && depthB;
    if (depth && !same(vf, vb) && std::max(ef, eb) <= kDepthTie * std::min(ef, eb) + 1e-4f) {
        // Both motions explain the place about as well: the one that lands on one surface in both
        // frames is the one seen here, and of two such the nearer is in front.
        const float fa = nearnessAt(*depthA, x - t * vf.x, y - t * vf.y), fb = nearnessAt(*depthB, x + (1 - t) * vf.x, y + (1 - t) * vf.y);
        const float ba = nearnessAt(*depthA, x - t * vb.x, y - t * vb.y), bb = nearnessAt(*depthB, x + (1 - t) * vb.x, y + (1 - t) * vb.y);
        const bool sf = sameSurface(fa, fb), sb = sameSurface(ba, bb);
        if (sf != sb) choice = sf ? 0 : 1;
        else if (sf && !sameSurface(fa + fb, ba + bb)) choice = (fa + fb) > (ba + bb) ? 0 : 1;
    }
    Vec2 v = choice == 0 ? vf : vb;
    const float em = std::min(ef, eb);
    if (!same(v, Vec2{0, 0})) {
        const float e0 = patchError(la, lb, x, y, Vec2{0, 0}, t);
        if (e0 + kZeroBias < kZeroWins * em) { choice = 2; v = {0, 0}; }
    }
    r.choice = choice;
    float a[3], b[3];
    const float axp = x - t * v.x, ayp = y - t * v.y, bxp = x + (1 - t) * v.x, byp = y + (1 - t) * v.y;
    sampleRgb(A, axp, ayp, a);
    sampleRgb(B, bxp, byp, b);
    float wa = 1 - t, wb = t;
    if (choice != 2) {
        const float tau = 2.0f + 0.1f * std::sqrt(v.x * v.x + v.y * v.y);
        const Vec2 fa = fieldAt(F, axp, ayp);                 // where A's pixel there moves
        const Vec2 gbv = fieldAt(G, bxp, byp);                // where B's pixel there came from (reversed)
        wa *= agree(fa, v, tau);
        wb *= agree(Vec2{-gbv.x, -gbv.y}, v, tau);
        // A side whose sample lies outside its picture saw nothing there (content entering or leaving
        // at the edge), and a side whose sample lands on a held pixel would paste a still HUD into a
        // place that moves: either side is left out while the other can serve.
        const bool aOut = !inside(A, axp, ayp) || (still && still->held(int(std::floor(axp)), int(std::floor(ayp))));
        const bool bOut = !inside(B, bxp, byp) || (still && still->held(int(std::floor(bxp)), int(std::floor(byp))));
        if (aOut && !bOut) wa = 0;
        if (bOut && !aOut) wb = 0;
        // With depth: a side whose sample is nearer than the other's has something in front of the
        // surface the motion carries there (it is covered in that frame): it counts for a quarter.
        // (Not nothing: at an edge a motion half a pixel off lands on the wrong side.)
        if (depth && !aOut && !bOut) {
            const float na = nearnessAt(*depthA, axp, ayp), nb = nearnessAt(*depthB, bxp, byp);
            if (!sameSurface(na, nb)) {
                if (na > nb) wa *= kDepthCovered;
                else wb *= kDepthCovered;
            }
        }
        const float sum = wa + wb;
        if (sum < 1e-4f) { wa = 1 - t; wb = t; }
    }
    const float s = wa + wb;
    for (int k = 0; k < 3; ++k) r.rgb[k] = (a[k] * wa + b[k] * wb) / s;
    return r;
}

// A cut: even with the best motion found at the coarsest level, the two frames disagree about as much
// as two unrelated pictures. Means are taken out (a fade is not a cut) and the residual is measured
// against how much each picture varies, so a busy scene and a dark one are judged alike. Motion of any
// size leaves a residual well under the pictures' own variation; two unrelated pictures leave about as
// much again. One thread group does this on the graphics card from the coarsest level and its field.
struct CutMeasure { float residual = 0, variation = 0, contrast = 1; };   // contrast: the flatter picture's variation over the busier one's

inline CutMeasure coarseResidual(const Pyramid& a, const Pyramid& b, const Field& coarse) {
    const Plane& pa = a.levels.back();
    const Plane& pb = b.levels.back();
    double ma = 0, mb = 0;
    for (float v : pa.v) ma += v;
    for (float v : pb.v) mb += v;
    ma /= double(pa.v.size());
    mb /= double(pb.v.size());
    double da = 0, db = 0;
    for (float v : pa.v) da += std::fabs(v - ma);
    for (float v : pb.v) db += std::fabs(v - mb);
    double s = 0;
    long count = 0;
    for (int y = 0; y < pa.h; ++y)
        for (int x = 0; x < pa.w; ++x) {
            const Vec2 v = coarse.at(x / kBlock, y / kBlock);
            s += std::fabs((pa.clamped(x, y) - ma) - (pb.clamped(x + roundi(v.x), y + roundi(v.y)) - mb));
            ++count;
        }
    CutMeasure m;
    m.residual = float(s / double(count));
    m.variation = float(0.5 * (da / double(pa.v.size()) + db / double(pb.v.size())));
    return m;
}

constexpr float kCutShare = 0.5f;          // residual above this share of the pictures' variation: a cut
constexpr float kCutContrast = 0.25f;      // one picture four times flatter than the other: a cut (a scene from black)
constexpr float kCutFloor = 0.02f;         // and above this much luma (two flat pictures are never a cut)

inline bool isCut(const CutMeasure& m) {
    if (m.variation < kCutFloor * 0.5f) return false;                 // two flat pictures (black to black)
    if (m.contrast < kCutContrast) return true;
    return m.residual > kCutFloor * 0.5f && m.residual > kCutShare * m.variation;
}

// A cut found by the residual rather than by the pictures' contrast: the motion is beyond the search
// (a fast turn) or the scene changed between two textured pictures. Either way nothing can be made
// in between, and Settings::fastMotion says what is shown instead.
inline bool isFast(const CutMeasure& m) { return isCut(m) && !(m.variation >= kCutFloor * 0.5f && m.contrast < kCutContrast); }

// What is shown for a pair whose motion is too fast to follow (Settings::fastMotion).
enum FastResponse { kFastGenerate = 0, kFastRepeat = 1, kFastBlend = 2 };   // generate: the newer frame, as before

// Brightness: a fade or an exposure change between the two frames would mislead every comparison, so
// the newer frame's luma is mapped onto the older one's (same mean, same mean deviation, measured at
// the coarsest level) before anything is compared. The colours that are blended are never changed.
struct Gain { float g = 1, o = 0; };

inline Gain gainOnto(const Plane& target, const Plane& source) {      // source * g + o looks like target
    double mt = 0, ms = 0;
    for (float v : target.v) mt += v;
    for (float v : source.v) ms += v;
    mt /= double(target.v.size());
    ms /= double(source.v.size());
    double dt = 0, ds = 0;
    for (float v : target.v) dt += std::fabs(v - mt);
    for (float v : source.v) ds += std::fabs(v - ms);
    dt /= double(target.v.size());
    ds /= double(source.v.size());
    Gain k;
    k.g = ds > 1e-4 ? float(std::clamp(dt / ds, 0.5, 2.0)) : 1.0f;
    k.o = float(mt - double(k.g) * ms);
    return k;
}

inline Plane mapped(const Plane& p, Gain k) {
    Plane q = p;
    for (float& v : q.v) v = v * k.g + k.o;
    return q;
}

inline Pyramid mapped(const Pyramid& p, Gain k) {
    Pyramid q;
    q.full = mapped(p.full, k);
    for (const Plane& l : p.levels) q.levels.push_back(mapped(l, k));
    return q;
}

// Everything that is worked out once a real pair, whatever the number of frames made between them.
struct Analysis {
    bool cut = false;
    bool fast = false;                     // a cut by the residual (isFast): the fast-motion response applies
    CutMeasure measure;
    Pyramid pa, pbA;                       // A's luma, and B's luma in A's brightness
    Field forward, backward;               // F (A to B) and G (B to A), median filtered
};

inline Analysis analyze(const Image& A, const Image& B, int encoding = 0) {
    Analysis an;
    an.pa = pyramid(A, encoding);
    const Pyramid pb = pyramid(B, encoding);
    an.pbA = mapped(pb, gainOnto(an.pa.levels.back(), pb.levels.back()));
    const Pyramid paB = mapped(an.pa, gainOnto(pb.levels.back(), an.pa.levels.back()));
    Field coarse;
    Field forward = estimate(an.pa, an.pbA, &coarse);
    an.measure = coarseResidual(an.pa, an.pbA, coarse);
    {
        const CutMeasure raw = coarseResidual(an.pa, pb, coarse);   // only for the two pictures' own variation
        auto dev = [](const Plane& p) {
            double m = 0, d = 0;
            for (float v : p.v) m += v;
            m /= double(p.v.size());
            for (float v : p.v) d += std::fabs(v - m);
            return d / double(p.v.size());
        };
        const double da = dev(an.pa.levels.back()), db = dev(pb.levels.back());
        an.measure.variation = raw.variation;
        an.measure.contrast = float(std::max(da, db) > 1e-6 ? std::min(da, db) / std::max(da, db) : 1.0);
    }
    an.cut = isCut(an.measure);
    an.fast = isFast(an.measure);
    if (an.cut) return an;
    an.forward = median(forward);
    an.backward = median(estimate(pb, paB));
    return an;
}

// One frame at time t (0 < t < 1) between A and B. `still` is the history after this pair
// (updateStill(still, A's luma, B's luma) already called), or null for none.
// `fast`: what a pair too fast to follow gets (FastResponse). `depthA` / `depthB`: the two frames'
// nearness planes (larger is nearer), or null for none.
inline Image interpolate(const Analysis& an, const Image& A, const Image& B, float t, const Still* still = nullptr, int fast = kFastGenerate,
                         const Plane* depthA = nullptr, const Plane* depthB = nullptr) {
    Image out;
    out.w = A.w;
    out.h = A.h;
    if (an.cut) {
        if (an.fast && fast == kFastRepeat) out.rgb = t < 0.5f ? A.rgb : B.rgb;
        else if (an.fast && fast == kFastBlend) {
            out.rgb.resize(A.rgb.size());
            for (size_t k = 0; k < out.rgb.size(); ++k) out.rgb[k] = A.rgb[k] * (1 - t) + B.rgb[k] * t;
        } else out.rgb = B.rgb;
        return out;
    }
    out.rgb.resize(A.rgb.size());
    const bool depth = depthA && depthB && depthA->w == A.w && depthA->h == A.h && depthB->w == A.w && depthB->h == A.h;
    for (int y = 0; y < A.h; ++y)
        for (int x = 0; x < A.w; ++x) {
            const PixelResult r = interpolatePixel(A, B, an.pa.full, an.pbA.full, an.forward, an.backward, x, y, t, still, depth ? depthA : nullptr,
                                                   depth ? depthB : nullptr);
            float* o = out.at(x, y);
            o[0] = r.rgb[0]; o[1] = r.rgb[1]; o[2] = r.rgb[2];
        }
    return out;
}

struct Generated { Image image; bool cut = false; bool fast = false; CutMeasure measure; Field forward, backward; };

inline Generated generate(const Image& A, const Image& B, float t, int encoding = 0, const Still* still = nullptr, int fast = kFastGenerate,
                          const Plane* depthA = nullptr, const Plane* depthB = nullptr) {
    const Analysis an = analyze(A, B, encoding);
    Generated g;
    g.image = interpolate(an, A, B, t, still, fast, depthA, depthB);
    g.cut = an.cut;
    g.fast = an.fast;
    g.measure = an.measure;
    g.forward = an.forward;
    g.backward = an.backward;
    return g;
}

inline double psnr(const Image& a, const Image& b) {
    double s = 0;
    for (size_t k = 0; k < a.rgb.size(); ++k) { const double d = double(a.rgb[k]) - double(b.rgb[k]); s += d * d; }
    const double mse = s / double(a.rgb.size());
    return mse <= 1e-12 ? 99.0 : 10.0 * std::log10(1.0 / mse);
}

}  // namespace pfn::fg
