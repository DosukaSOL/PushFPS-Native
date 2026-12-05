// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// Native HDR's reference (src/hdr/HdrReference.h): what a user relies on, checked over every setting.
#include "../../src/hdr/HdrReference.h"

#include <cstdio>
#include <string>

static int failures = 0;
static void check(bool ok, const std::string& label) {
    if (!ok) { std::printf("FAIL %s\n", label.c_str()); ++failures; }
}

int main() {
    using namespace pfn::hdr;
    int combos = 0;
    for (float paper : {80.0f, 200.0f, 400.0f})
        for (float peak : {400.0f, 1000.0f, 4000.0f})
            for (float hl : {0.0f, 0.5f, 1.0f})
                for (float sat : {0.8f, 1.0f, 1.4f})
                    for (int g : {0, 1}) {
                        if (peak < paper) continue;
                        Settings s{paper, peak, hl, sat, g};
                        const std::string tag = "paper " + std::to_string(int(paper)) + " peak " + std::to_string(int(peak)) +
                                                " highlights " + std::to_string(hl) + " sat " + std::to_string(sat) + " gamma " + std::to_string(g);
                        ++combos;
                        float o[3];
                        const float black[3] = {0, 0, 0};
                        expand(black, o, s);
                        check(o[0] == 0 && o[1] == 0 && o[2] == 0, "black stays black: " + tag);
                        const float white[3] = {1, 1, 1};
                        expand(white, o, s);
                        check(std::fabs(o[1] - peak) < peak * 1e-4f, "SDR white reaches the peak: " + tag);
                        // Mid grey (18 % linear) at paper white times its value: under the knee.
                        const float grey[3] = {0.18f, 0.18f, 0.18f};
                        expand(grey, o, s);
                        check(std::fabs(o[1] - 0.18f * paper) < 0.18f * paper * 1e-4f, "mid grey is paper white times its value: " + tag);
                        // Nothing goes backwards: a brighter grey is never shown darker.
                        float prev = -1;
                        bool mono = true;
                        for (int k = 0; k <= 1000; ++k) {
                            const float v = decode(float(k) / 1000.0f, g);
                            const float in[3] = {v, v, v};
                            expand(in, o, s);
                            if (o[1] < prev - 1e-3f) mono = false;
                            prev = o[1];
                        }
                        check(mono, "brighter in, brighter out: " + tag);
                        // Colours: hue kept (channel ratios unchanged at saturation 1), and the peak is never passed.
                        for (float r : {0.1f, 0.5f, 1.0f})
                            for (float gg : {0.0f, 0.3f, 0.9f})
                                for (float b : {0.05f, 0.6f, 1.0f}) {
                                    const float in[3] = {r, gg, b};
                                    expand(in, o, s);
                                    check(o[0] <= peak * 1.0001f && o[1] <= peak * 1.0001f && o[2] <= peak * 1.0001f, "never past the peak: " + tag);
                                    if (sat == 1.0f && r > 0) {
                                        check(std::fabs(o[1] / o[0] - gg / r) < 1e-3f && std::fabs(o[2] / o[0] - b / r) < 1e-3f, "same hue: " + tag);
                                    }
                                }
                    }
    // Encode and decode are each other's inverse; PQ too.
    for (int g : {0, 1})
        for (int k = 0; k <= 255; ++k) {
            const float c = float(k) / 255.0f;
            check(std::fabs(encode(decode(c, g), g) - c) < 1e-5f, "decode then encode gives the value back");
        }
    for (float nits : {0.0f, 0.1f, 1.0f, 80.0f, 203.0f, 1000.0f, 4000.0f, 10000.0f})
        check(std::fabs(pqDecode(pqEncode(nits)) - nits) < std::max(nits * 1e-3f, 1e-3f), "PQ round trip at " + std::to_string(nits));
    check(std::fabs(pqEncode(10000.0f) - 1.0f) < 1e-6f, "10000 nits is PQ 1");
    check(std::fabs(pqEncode(100.0f) - 0.508f) < 0.002f, "100 nits is PQ 0.508");
    std::printf("%d settings checked; %s\n", combos, failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
