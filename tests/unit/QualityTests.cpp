// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The measurements of a made frame (src/fg/Quality.h): that a fault in one place shows where an average
// hides it.
#include <cstdio>
#include <string>

#include "../../src/fg/Quality.h"

using namespace pfn;
using namespace pfn::quality;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); }
}
static fg::Image picture(int w, int h) {
    fg::Image m;
    m.w = w;
    m.h = h;
    m.rgb.resize(size_t(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float* p = m.at(x, y);
            p[0] = 0.2f + 0.6f * float((x / 4 + y / 4) % 2);          // a pattern with structure inside every block
            p[1] = float(x) / float(w);
            p[2] = float(y) / float(h);
        }
    return m;
}

int main() {
    const fg::Image a = picture(320, 180);
    check(worstPlace(a, a) == 99.0 && ssim(a, a) > 0.9999 && fg::psnr(a, a) == 99.0, "the same picture twice: nothing differs anywhere");

    // An object left out: 20 x 20 pixels of 57600 are something else.
    fg::Image lost = a;
    for (int y = 100; y < 120; ++y)
        for (int x = 200; x < 220; ++x) {
            float* p = lost.at(x, y);
            p[0] = p[1] = p[2] = 1.0f - p[0];
        }
    const double whole = fg::psnr(a, lost), place = worstPlace(a, lost);
    check(whole > 20.0 && place < whole - 10.0, "an object left out hardly moves the frame's PSNR (" + std::to_string(whole) + " dB) and shows in the worst place (" + std::to_string(place) + " dB)");
    check(ssim(a, lost) < 0.999 && ssim(a, lost) > 0.9, "it lowers the structural similarity a little, as a small part of the picture");

    // The whole picture a little off: every place alike.
    fg::Image dim = a;
    for (float& v : dim.rgb) v *= 0.97f;
    check(worstPlace(a, dim) > fg::psnr(a, dim) - 6.0, "a small error everywhere: the worst place is not far from the average");
    check(ssim(a, dim) > 0.99, "and the structure is still there");

    // Structure gone, brightness kept: the average error can be the same while the picture is another.
    fg::Image flat = a;
    for (int y = 0; y < flat.h; ++y)
        for (int x = 0; x < flat.w; ++x) flat.at(x, y)[0] = 0.5f;
    check(ssim(a, flat) < 0.8, "a pattern wiped out is told by the structural similarity");

    // Other sizes; sizes that do not match.
    const fg::Image odd = picture(333, 187);
    check(worstPlace(odd, odd) == 99.0 && ssim(odd, odd) > 0.9999, "a size that is no multiple of the places or the blocks");
    check(worstPlace(a, odd) == 0.0 && ssim(a, odd) == 0.0 && worstPlace(picture(8, 4), picture(8, 4)) == 0.0, "two sizes, or a picture smaller than the places, measure as nothing in common");

    // Over a run.
    {
        std::vector<double> v;
        for (int k = 0; k < 100; ++k) v.push_back(40.0);
        for (int k = 0; k < 5; ++k) v[size_t(k * 7)] = 20.0;                 // five bad frames in a hundred
        const Spread s = spreadOf(v);
        check(s.count == 100 && s.mean == 39.0 && s.worstTenth == 30.0 && s.worst == 20.0, "five bad frames in a hundred: the mean says 39, the worst tenth says 30");
        const Spread one = spreadOf({35.0});
        check(one.count == 1 && one.mean == 35.0 && one.worstTenth == 35.0, "one value is its own worst tenth");
        check(spreadOf({}).count == 0, "no values");
    }
    std::printf(failures ? "%d of %d FAILED\n" : "all %d passed\n", failures ? failures : checks, checks);
    return failures ? 1 : 0;
}
