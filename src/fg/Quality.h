// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// How close a made frame is to the frame that should have been there, measured so that a fault in one
// place shows (tests/unit/QualityTests.cpp). An average over a whole frame hides an object that was left
// out or doubled: it is a few thousand pixels of two million. So besides the frame's PSNR:
//
//   worstPlace   the PSNR of the least accurate of 16 x 9 places of the picture;
//   ssim         structural similarity of the brightness, in 8 x 8 blocks (1 = the same picture);
//   worstTenth   over a run: the mean of the worst tenth of the frames, not the mean of all.
//
// These are measurements. What they are worth depends on what they are measured on: on the build
// machine that is a drawn test scene on a software renderer, and says nothing about a real game.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

#include "FgReference.h"

namespace pfn::quality {

inline constexpr int kPlacesX = 16, kPlacesY = 9;

inline double psnrOf(double squares, double count) {
    if (count <= 0) return 99.0;
    const double mse = squares / count;
    return mse <= 1e-12 ? 99.0 : std::min(99.0, 10.0 * std::log10(1.0 / mse));
}

// The PSNR of the least accurate of kPlacesX x kPlacesY places.
inline double worstPlace(const fg::Image& a, const fg::Image& b) {
    if (a.w != b.w || a.h != b.h || a.w < kPlacesX || a.h < kPlacesY) return 0.0;
    double worst = 99.0;
    for (int ty = 0; ty < kPlacesY; ++ty)
        for (int tx = 0; tx < kPlacesX; ++tx) {
            const int x0 = a.w * tx / kPlacesX, x1 = a.w * (tx + 1) / kPlacesX, y0 = a.h * ty / kPlacesY, y1 = a.h * (ty + 1) / kPlacesY;
            double s = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    const float* p = a.at(x, y);
                    const float* q = b.at(x, y);
                    for (int c = 0; c < 3; ++c) { const double d = double(p[c]) - double(q[c]); s += d * d; }
                }
            worst = std::min(worst, psnrOf(s, double(x1 - x0) * double(y1 - y0) * 3.0));
        }
    return worst;
}

inline double luma(const float* p) { return 0.2126 * double(p[0]) + 0.7152 * double(p[1]) + 0.0722 * double(p[2]); }

// Structural similarity of the brightness: the mean over 8 x 8 blocks (the usual constants for values 0..1).
inline double ssim(const fg::Image& a, const fg::Image& b) {
    if (a.w != b.w || a.h != b.h || a.w < 8 || a.h < 8) return 0.0;
    const double c1 = 0.01 * 0.01, c2 = 0.03 * 0.03;
    double sum = 0;
    int blocks = 0;
    for (int y0 = 0; y0 + 8 <= a.h; y0 += 8)
        for (int x0 = 0; x0 + 8 <= a.w; x0 += 8) {
            double ma = 0, mb = 0, aa = 0, bb = 0, ab = 0;
            for (int y = y0; y < y0 + 8; ++y)
                for (int x = x0; x < x0 + 8; ++x) {
                    const double p = luma(a.at(x, y)), q = luma(b.at(x, y));
                    ma += p;
                    mb += q;
                    aa += p * p;
                    bb += q * q;
                    ab += p * q;
                }
            ma /= 64.0;
            mb /= 64.0;
            const double va = std::max(0.0, aa / 64.0 - ma * ma), vb = std::max(0.0, bb / 64.0 - mb * mb), cov = ab / 64.0 - ma * mb;
            sum += ((2 * ma * mb + c1) * (2 * cov + c2)) / ((ma * ma + mb * mb + c1) * (va + vb + c2));
            ++blocks;
        }
    return blocks ? sum / blocks : 0.0;
}

// Over a run: the mean of all values, and the mean of the worst tenth (the lowest; at least one value).
struct Spread {
    double mean = 0, worstTenth = 0, worst = 0;
    int count = 0;
};
inline Spread spreadOf(std::vector<double> values) {
    Spread s;
    s.count = int(values.size());
    if (values.empty()) return s;
    std::sort(values.begin(), values.end());
    double sum = 0;
    for (double v : values) sum += v;
    s.mean = sum / double(values.size());
    const size_t tenth = std::max<size_t>(1, values.size() / 10);
    double low = 0;
    for (size_t k = 0; k < tenth; ++k) low += values[k];
    s.worstTenth = low / double(tenth);
    s.worst = values.front();
    return s;
}

}  // namespace pfn::quality
