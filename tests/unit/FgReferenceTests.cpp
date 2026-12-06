// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The frame generation's reference (src/fg/FgReference.h) against true in-between frames of drawn
// scenes: a generated frame must be much closer to the truth than a blend of its two frames, a HUD
// that stands still must stay put, a still picture must come out unchanged, and a cut is not bridged.
#include "Scene.h"

#include <cstdio>
#include <string>

static int failures = 0;
static void check(bool ok, const std::string& label) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label.c_str());
    if (!ok) ++failures;
}

struct Result { double gen, blend, repeat, hudGen, hudBlend; };

// `history` real frames before the pair feed the still history the way the DLL feeds it, pair by pair.
static Result run(const char* name, const scene::Spec& s, int w = 480, int h = 272, int history = 0) {
    const auto a = scene::draw(w, h, s, 0.0f);
    const auto b = scene::draw(w, h, s, 1.0f);
    const auto truth = scene::draw(w, h, s, 0.5f);
    pfn::fg::Still still;
    for (int k = -history; k <= 0; ++k) {
        const auto p = scene::draw(w, h, s, float(k - 1)), q = scene::draw(w, h, s, float(k));
        if (k > -history) pfn::fg::updateStill(still, pfn::fg::fullLuma(p, 0), pfn::fg::fullLuma(q, 0));
    }
    if (history > 0) pfn::fg::updateStill(still, pfn::fg::fullLuma(a, 0), pfn::fg::fullLuma(b, 0));
    const auto g = pfn::fg::generate(a, b, 0.5f, 0, history > 0 ? &still : nullptr);
    const auto bl = scene::blend(a, b, 0.5f);
    Result r{pfn::fg::psnr(g.image, truth), pfn::fg::psnr(bl, truth), pfn::fg::psnr(b, truth),
             scene::hudError(g.image, truth), scene::hudError(bl, truth)};
    std::printf("%-28s generated %6.2f dB  blend %6.2f dB  repeat %6.2f dB", name, r.gen, r.blend, r.repeat);
    if (s.hud) std::printf("  HUD error %.4f (blend %.4f)", r.hudGen, r.hudBlend);
    std::printf("%s\n", g.cut ? "  [cut]" : "");
    return r;
}

int main() {
    {
        scene::Spec s;
        const auto a = scene::draw(320, 180, s, 0), b = scene::draw(320, 180, s, 1);
        const auto g = pfn::fg::generate(a, b, 0.5f);
        check(!g.cut && pfn::fg::psnr(g.image, a) > 60, "a still picture comes out unchanged");
    }
    for (float v : {3.0f, 8.0f, 17.5f, 32.0f}) {
        scene::Spec s; s.panX = v; s.panY = v * 0.37f;
        const auto r = run(("pan " + std::to_string(int(v)) + " px").c_str(), s);
        check(r.gen > r.blend + 6, "pan " + std::to_string(v) + ": generated beats a blend by more than 6 dB");
        check(r.gen > 30, "pan " + std::to_string(v) + ": generated above 30 dB");
    }
    {
        scene::Spec s; s.panX = 64; s.panY = -10;
        const auto r = run("fast pan 64 px", s);
        check(r.gen > r.blend + 4, "fast pan: generated beats a blend");
    }
    {
        scene::Spec s; s.panX = 12; s.object = true; s.objX = 140; s.objY = 80; s.objVx = -20; s.objVy = 6; s.objW = 90; s.objH = 70;
        const auto r = run("pan + object", s);
        check(r.gen > r.blend + 5, "pan with an object: generated beats a blend by more than 5 dB");
    }
    {
        scene::Spec s; s.panX = 14; s.panY = 3; s.hud = true;
        const auto bare = run("pan + HUD, no history", s);
        const auto r = run("pan + HUD, 8 frames of history", s, 480, 272, 8);
        check(r.hudGen < 0.01, "a HUD that stood still for 8 frames over a pan stays put (error under 0.01)");
        check(r.hudGen < 0.1 * bare.hudGen, "the still history takes the HUD error down tenfold");
        check(r.gen > r.blend + 6, "pan with a HUD: generated beats a blend");
        check(r.gen > bare.gen, "the still history does not cost the rest of the picture");
    }
    {
        scene::Spec s; s.panX = 9; s.panY = 2;
        const auto r = run("pan, 8 frames of history", s, 480, 272, 8);
        scene::Spec s0 = s;
        const auto r0 = run("pan, no history", s0);
        check(r.gen > r0.gen - 0.3, "a moving world holds no pixel: history changes nothing on a pan");
    }
    {
        scene::Spec s1; scene::Spec s2; s2.altScene = 1;
        const auto a = scene::draw(320, 180, s1, 0), b = scene::draw(320, 180, s2, 0);
        const auto g = pfn::fg::generate(a, b, 0.5f);
        check(g.cut && pfn::fg::psnr(g.image, b) > 90, "a cut is not bridged: the newer frame is shown");
        pfn::fg::Image black = a;
        for (float& c : black.rgb) c = 0;
        check(pfn::fg::generate(black, a, 0.5f).cut, "a scene out of black is a cut");
        check(!pfn::fg::generate(black, black, 0.5f).cut, "black to black is no cut");
    }
    for (float v : {3.0f, 17.5f, 64.0f}) {
        scene::Spec s; s.panX = v; s.panY = -v * 0.3f;
        const auto g = pfn::fg::generate(scene::draw(480, 272, s, 0), scene::draw(480, 272, s, 1), 0.5f);
        check(!g.cut, "pan " + std::to_string(v) + " is no cut");
    }
    {
        // 3X and 4X: frames at a third, two thirds, a quarter... from one analysis of the pair.
        scene::Spec s; s.panX = 15; s.panY = -5; s.object = true; s.objX = 200; s.objY = 90; s.objVx = 18; s.objVy = 8; s.objW = 80; s.objH = 60;
        const auto a = scene::draw(480, 272, s, 0), b = scene::draw(480, 272, s, 1);
        const auto an = pfn::fg::analyze(a, b);
        for (float t : {0.25f, 1.0f / 3.0f, 0.5f, 2.0f / 3.0f, 0.75f}) {
            const auto truth = scene::draw(480, 272, s, t);
            const double pg = pfn::fg::psnr(pfn::fg::interpolate(an, a, b, t), truth);
            const double pb = pfn::fg::psnr(scene::blend(a, b, t), truth);
            std::printf("t = %.3f                    generated %6.2f dB  blend %6.2f dB\n", t, pg, pb);
            check(pg > pb + 5, "a frame at t = " + std::to_string(t) + " beats a blend by more than 5 dB");
        }
    }
    {
        // A fade: the same pan with the newer frame 20 % darker. The truth is half way in both.
        scene::Spec s; s.panX = 10; s.panY = 4;
        auto a = scene::draw(480, 272, s, 0), b = scene::draw(480, 272, s, 1), truth = scene::draw(480, 272, s, 0.5f);
        for (float& c : b.rgb) c *= 0.8f;
        for (float& c : truth.rgb) c *= 0.9f;
        const auto g = pfn::fg::generate(a, b, 0.5f);
        const auto bl = scene::blend(a, b, 0.5f);
        const double pg = pfn::fg::psnr(g.image, truth), pb = pfn::fg::psnr(bl, truth);
        std::printf("%-28s generated %6.2f dB  blend %6.2f dB\n", "pan through a fade", pg, pb);
        check(!g.cut && pg > pb + 6, "a pan through a fade is followed, not cut");
    }
    {
        // Motion too fast to follow: marked, and then a real frame repeated or the two blended on request.
        scene::Spec slow, fast;
        slow.panX = 9; slow.panY = 3.3f;
        fast.panX = 260; fast.panY = 40;
        const auto sa = scene::draw(480, 272, slow, 0), sb = scene::draw(480, 272, slow, 1);
        const auto fa = scene::draw(480, 272, fast, 0), fb = scene::draw(480, 272, fast, 1);
        const auto gs = pfn::fg::generate(sa, sb, 0.5f, 0, nullptr, pfn::fg::kFastRepeat);
        const auto gf = pfn::fg::generate(fa, fb, 0.5f, 0, nullptr, pfn::fg::kFastGenerate);
        check(!gs.fast && !gs.cut, "a pan the search follows is not too fast");
        check(gf.fast && gf.cut && gf.image.rgb == fb.rgb, "a pan of 260 pixels a frame cannot be followed: the newer frame, as always");
        const auto rep = pfn::fg::generate(fa, fb, 0.25f, 0, nullptr, pfn::fg::kFastRepeat);
        const auto rep2 = pfn::fg::generate(fa, fb, 0.75f, 0, nullptr, pfn::fg::kFastRepeat);
        const auto bl = pfn::fg::generate(fa, fb, 0.5f, 0, nullptr, pfn::fg::kFastBlend);
        check(rep.image.rgb == fa.rgb && rep2.image.rgb == fb.rgb, "repeat: the nearer real frame");
        check(pfn::fg::psnr(bl.image, scene::blend(fa, fb, 0.5f)) >= 99.0, "blend: the two frames blended");
        check(pfn::fg::generate(sa, sb, 0.5f, 0, nullptr, pfn::fg::kFastBlend).image.rgb == gs.image.rgb, "a pair that is not too fast is made as always");
    }
    {
        // Depth: a box moving against the world's pan, so each side uncovers what the other hides.
        scene::Spec s;
        s.panX = -8; s.panY = 2; s.object = true; s.objX = 150; s.objY = 80; s.objVx = 10; s.objVy = 3; s.objW = 110; s.objH = 80;
        const int w = 480, h = 272;
        double withDepth = 0, without = 0;
        bool never = true;
        for (float t : {0.25f, 0.5f, 0.75f}) {
            const auto a = scene::draw(w, h, s, 0), b = scene::draw(w, h, s, 1), truth = scene::draw(w, h, s, t);
            const auto da = scene::depth(w, h, s, 0), db = scene::depth(w, h, s, 1);
            const double g0 = pfn::fg::psnr(pfn::fg::generate(a, b, t).image, truth);
            const double g1 = pfn::fg::psnr(pfn::fg::generate(a, b, t, 0, nullptr, pfn::fg::kFastGenerate, &da, &db).image, truth);
            std::printf("depth t = %.2f                generated %6.2f dB  with depth %6.2f dB\n", t, g0, g1);
            without += g0;
            withDepth += g1;
            never = never && g1 >= g0 - 0.02;
        }
        check(never && withDepth > without + 0.2, "with the game's depth every frame is at least as close to the truth, and together closer");
        const auto a = scene::draw(w, h, s, 0), b = scene::draw(w, h, s, 1);
        pfn::fg::Plane flat = scene::depth(w, h, scene::Spec{}, 0);
        for (float& v : flat.v) v = 0.05f;
        // One surface everywhere (a flat floor): no motion lands on two depths, so depth decides nothing.
        check(pfn::fg::psnr(pfn::fg::generate(a, b, 0.5f, 0, nullptr, 0, &flat, &flat).image, pfn::fg::generate(a, b, 0.5f).image) > 60.0,
              "a depth of one surface changes nothing");
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
