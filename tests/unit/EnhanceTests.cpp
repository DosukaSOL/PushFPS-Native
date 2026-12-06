// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement's rules and picture maths (src/enhance/EnhanceRules.h): what must hold whatever the
// model answers. A model that changes nothing leaves the picture as it was; neutral controls change
// nothing; every control does what its name says and no more; limits are limits; the size, the file and
// the reasons are chosen as documented.
#include <cstdio>
#include <string>

#include "../../src/enhance/EnhanceRules.h"

using namespace pfn::enhance;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}
static float dist(Rgb a, Rgb b) { return std::max(std::abs(a.r - b.r), std::max(std::abs(a.g - b.g), std::abs(a.b - b.b))); }

struct Generator {
    unsigned long long s;
    float next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return float((s >> 40) & 0xFFFF) / 65535.0f;
    }
};

int main() {
    // ---- Encoding for the model, and back ----
    {
        float worst = 0, worstBright = 0;
        Generator g{7};
        for (int i = 0; i < 20000; ++i) {
            const Rgb c{g.next(), g.next(), g.next()};
            const Rgb p = srgbDecode(encodeProxy(c));
            // A model that answers with exactly what it was given.
            const float d = dist(decode(c, p, p), c);
            if (std::max(c.r, std::max(c.g, c.b)) <= 0.75f) worst = std::max(worst, d);
            else worstBright = std::max(worstBright, d);
        }
        check(worst < 2e-3f, "a model that changes nothing leaves the picture as it was, below the shoulder (worst " + std::to_string(worst) + ")");
        // Above the shoulder each channel was bent by itself and brightness is given back as one factor, so
        // a very bright, very saturated pixel comes back a little off: within 8 % of white at the worst.
        check(worstBright < 0.08f, "and close to it in the highlights the shoulder bent (worst " + std::to_string(worstBright) + ")");
        check(std::abs(shoulder(0.75f) - 0.75f) < 1e-7f && shoulder(0.5f) == 0.5f && shoulder(1.0f) < 1.0f && shoulder(50.0f) <= 1.0f, "the shoulder starts at three quarters and stays under 1");
        float last = 0;
        bool rising = true;
        for (int i = 0; i <= 2000; ++i) {
            const float v = shoulder(float(i) / 1000.0f);
            rising = rising && v >= last;
            last = v;
        }
        check(rising, "the shoulder never falls");
        const Rgb e = encodeProxy(Rgb{-1.0f, 0.0f, 100.0f});
        check(e.r == 0.0f && e.g == 0.0f && e.b <= 1.0f && e.b > 0.99f, "anything is encoded into 0..1");
        check(std::abs(srgbDecode(srgbEncode(0.3f)) - 0.3f) < 1e-5f && std::abs(srgbEncode(1.0f) - 1.0f) < 1e-5f, "sRGB there and back");
        check(quantize8(0.5f) == 128.0f / 255.0f && quantize8(-1.0f) == 0.0f && quantize8(2.0f) == 1.0f, "eight bits: to the nearest step");
        // A brighter answer makes a brighter picture, a black answer a black one.
        const Rgb c{0.2f, 0.3f, 0.1f};
        const Rgb p = srgbDecode(encodeProxy(c));
        check(luma(decode(c, p, p * 1.5f)) > luma(c) * 1.3f, "a brighter answer gives a brighter picture");
        check(luma(decode(c, p, Rgb{})) == 0.0f, "a black answer gives black, not a division by nothing");
        const Rgb d0 = decode(Rgb{}, Rgb{}, Rgb{});
        check(d0.r == 0 && d0.g == 0 && d0.b == 0, "black in, black out");
    }

    // ---- The controls ----
    {
        Generator g{11};
        float worstNeutral = 0;
        bool zeroIsBase = true, halfBetween = true, brightenOnly = true, darkenOnly = true, neverNegative = true, capHolds = true, zonesHold = true;
        for (int i = 0; i < 20000; ++i) {
            const Rgb base{g.next(), g.next(), g.next()};
            const Rgb delta{(g.next() - 0.5f) * 0.4f, (g.next() - 0.5f) * 0.4f, (g.next() - 0.5f) * 0.4f};
            Controls c;
            const Rgb full = compose(base, delta, c);
            const Rgb want{std::max(0.0f, base.r + delta.r), std::max(0.0f, base.g + delta.g), std::max(0.0f, base.b + delta.b)};
            worstNeutral = std::max(worstNeutral, dist(full, want));
            c.total = 0;
            zeroIsBase = zeroIsBase && dist(compose(base, delta, c), base) == 0.0f;
            c = Controls{};
            c.total = 50;
            const Rgb half = compose(base, delta, c);
            const Rgb mid{std::max(0.0f, base.r + delta.r * 0.5f), std::max(0.0f, base.g + delta.g * 0.5f), std::max(0.0f, base.b + delta.b * 0.5f)};
            halfBetween = halfBetween && dist(half, mid) < 1e-5f;
            // "Brighten" at 0: nothing gets brighter than the picture was; "darken" at 0: nothing darker.
            c = Controls{};
            c.brighten = 0;
            const Rgb nb = compose(base, delta, c);
            brightenOnly = brightenOnly && nb.r <= base.r + 1e-6f && nb.g <= base.g + 1e-6f && nb.b <= base.b + 1e-6f;
            c = Controls{};
            c.darken = 0;
            const Rgb nd = compose(base, delta, c);
            darkenOnly = darkenOnly && nd.r >= base.r - 1e-6f && nd.g >= base.g - 1e-6f && nd.b >= base.b - 1e-6f;
            // Everything at its strongest: still a picture.
            c = Controls{};
            c.total = c.brighten = c.darken = c.color = c.shadows = c.midtones = c.highlights = c.hue = 200;
            const Rgb strong = compose(base, delta, c);
            neverNegative = neverNegative && strong.r >= 0 && strong.g >= 0 && strong.b >= 0 && strong.r == strong.r && strong.g == strong.g && strong.b == strong.b;
            // A limit of 10 % on brightening and darkening: the brightness moves at most that far, on the scale it is stated on.
            // (Asked of the limit itself: after it, a channel that would go below black is held at black,
            // which is not the limit's doing.)
            c = Controls{};
            c.maxBrighten = c.maxDarken = 10;
            const Rgb capped = capDelta(base, delta * 2.0f, c);
            const float moved = std::abs(perceptual(luma(base) + luma(capped)) - perceptual(luma(base)));
            capHolds = capHolds && moved <= 0.10f + 0.002f;
            // Shadows at 0: a dark pixel keeps (nearly) its own value; highlights at 0: a bright one does.
            c = Controls{};
            c.shadows = 0;
            const Rgb dark = base * 0.002f;
            zonesHold = zonesHold && dist(compose(dark, delta * 0.01f, c), dark) < dist(compose(dark, delta * 0.01f, Controls{}), dark) + 1e-7f;
        }
        check(worstNeutral < 1e-6f, "neutral controls put the model's change on the picture as it is");
        check(zeroIsBase, "strength 0 is the picture itself, exactly");
        check(halfBetween, "strength 50 % is half the change");
        check(brightenOnly, "brighten at 0: nothing is brighter than the picture was");
        check(darkenOnly, "darken at 0: nothing is darker than the picture was");
        check(neverNegative, "everything at 200 % is still a picture (no negative, no not-a-number)");
        check(capHolds, "a 10 % limit on brightening and darkening holds, at double strength too");
        check(zonesHold, "shadows at 0 keeps dark pixels");
    }
    {
        // Colour above 100 %: small changes get what was asked, and what is added never passes a quarter
        // of the pixel's brightness per 100 % asked.
        const Rgb base{0.4f, 0.4f, 0.4f};
        const Rgb lesser{0.004f, -0.002f, -0.002f}, large{0.5f, -0.25f, -0.25f};
        const Rgb s2 = colorDelta(base, lesser, 2.0f), l2 = colorDelta(base, large, 2.0f);
        const float sGain = (s2.r - luma(s2)) / (lesser.r - luma(lesser));
        check(sGain > 1.9f && sGain <= 2.0f, "a small colour change at 200 % is nearly doubled");
        const float added = std::abs((l2.r - luma(l2)) - (large.r - luma(large)));
        check(added <= kColorKnee * luma(base) + 1e-6f, "a large one adds at most a quarter of the pixel's brightness");
        check(dist(colorDelta(base, large, 1.0f), large) == 0.0f, "100 % is the change itself");
        const Rgb zero = colorDelta(base, large, 0.0f);
        check(std::abs(zero.r - zero.g) < 1e-6f && std::abs(zero.g - zero.b) < 1e-6f, "0 % keeps only the change in brightness");
        // Hue at 0: a coloured pixel's colour changes only along its own hue.
        Controls c;
        c.hue = 0;
        const Rgb red{0.6f, 0.1f, 0.1f};
        const Rgb turned = shapeDelta(red, Rgb{0.0f, 0.1f, -0.1f}, c);
        const Rgb dir{red.r - luma(red), red.g - luma(red), red.b - luma(red)};
        const Rgb tc{turned.r - luma(turned), turned.g - luma(turned), turned.b - luma(turned)};
        const float cross = std::abs(tc.r * dir.g - tc.g * dir.r) + std::abs(tc.g * dir.b - tc.b * dir.g);
        check(cross < 1e-4f, "hue at 0: the colour changes along the pixel's own hue only");
        check(softKeep(0.0f) == 1.0f && softKeep(50.0f) > 0.0f && softKeep(50.0f) < 0.11f && std::abs(softKeep(0.1f) - softKeep(0.0999f)) < 1e-3f, "the soft limit's curve is continuous and bounded");
        check(shadowSafe(0.2f, -0.1f, -0.5f) > 0.0f && shadowSafe(0.2f, -0.1f, -0.05f) == 0.2f - 0.05f && shadowSafe(0.2f, 0.1f, 0.3f) == 0.5f, "darkening past the model's own stays above black; everything else is plain");
        check(guideWeight(0.25f, base, base, false) == 0.25f && guideWeight(0.25f, base, Rgb{1, 1, 1}, false) < 0.03f && guideWeight(0.25f, base, Rgb{1, 1, 1}, true) == 0.25f,
              "the change of the other side of an edge counts for little; at one size, plain");
    }
    {
        Controls c;
        c.tone = 500;
        c.total = -4;
        c.maxDarken = 300;
        const Controls k = c.clamped();
        check(k.tone == 100 && k.total == 0 && k.maxDarken == 100 && Controls{}.fineNeutral() && !c.fineNeutral(), "the controls are kept in range");
        check(lookOf(40, 50) == 0 && lookOf(70, 80) == 1 && lookOf(100, 100) == 2 && lookOf(41, 50) == -1, "the three looks, and values set by hand");
    }

    // ---- Size, file, card ----
    {
        check(modelSize(3840, 2160, 0) == Size{1920, 1080}, "4K at the default: 1080 lines");
        check(modelSize(3840, 2160, 1) == Size{2560, 1440} && modelSize(3840, 2160, 2) == Size{3840, 2160}, "4K at 1440 lines and at its own size");
        check(modelSize(1920, 1080, 0) == Size{1920, 1080} && modelSize(1280, 720, 1) == Size{1280, 720}, "a picture is never enlarged");
        check(modelSize(3440, 1440, 0) == Size{2580, 1080} && modelSize(1367, 769, 2) == Size{1366, 768}, "wide pictures keep their shape; sizes are even");
        check(modelSize(100, 30, 2).w >= 64 && modelSize(100, 30, 2).h >= 64, "never under 64");
        check(sizeSuits(1280, 720) && !sizeSuits(200, 100) && !sizeSuits(40000, 2000), "what is too small or absurd is left alone");
        check(rtxGeneration(0x10DE, L"NVIDIA GeForce RTX 5070") == 50 && rtxGeneration(0x10DE, L"NVIDIA GeForce RTX 3060 Ti") == 30 &&
                  rtxGeneration(0x10DE, L"NVIDIA GeForce RTX 2080 SUPER") == 20 && rtxGeneration(0x10DE, L"NVIDIA GeForce RTX 4070 Laptop GPU") == 40,
              "the card's generation from its name");
        check(rtxGeneration(0x10DE, L"NVIDIA GeForce GTX 1080") == 0 && rtxGeneration(0x1002, L"AMD Radeon RX 9070 XT") == 0 && rtxGeneration(0x10DE, L"NVIDIA RTX A4000") == 0 &&
                  rtxGeneration(0x10DE, nullptr) == 0 && rtxGeneration(0x10DE, L"NVIDIA GeForce RTX 6090") == 0,
              "other cards are not guessed at");
        check(chooseRuntime(50, true, true) == Runtime::Original && chooseRuntime(50, false, true) == Runtime::CrossGeneration && chooseRuntime(40, true, true) == Runtime::CrossGeneration,
              "RTX 50 takes NVIDIA's original where it is there; older cards the cross-generation copy");
        check(chooseRuntime(40, true, false) == Runtime::None && chooseRuntime(0, true, true) == Runtime::None && chooseRuntime(50, false, false) == Runtime::None,
              "no copy for the card: none (the original is never tried on a card it is not for)");
        check(renderPreset(Runtime::Original, 0) == 0 && renderPreset(Runtime::Original, 1) == 0 && renderPreset(Runtime::CrossGeneration, 0) == 2 && renderPreset(Runtime::CrossGeneration, 1) == 1,
              "the model inside the file");
        bool allSay = true;
        for (int w = 0; w <= int(Why::Stopped); ++w) allSay = allSay && text(Why(w))[0] != 0;
        check(allSay, "every reason has its words");
        check(modelSizeWithin(320, 184, 92) == Size{160, 92} && modelSizeWithin(320, 184, 0) == Size{320, 184} && linesFor(0) == 1080 && linesFor(1) == 1440 && linesFor(2) == 0,
              "the size rule with any number of lines (the build's tests use a small one)");
    }

    // ---- Between the frame's size and the model's ----
    {
        // The same size: every pixel is itself.
        bool same = true;
        for (unsigned i = 0; i < 320; ++i) {
            const Tap t = tapFor(i, 320, 320);
            same = same && t.first == int(i) && t.share == 0.0f;
        }
        check(same, "at one size a pixel is taken from itself alone");
        // Half the size: each model pixel is the mean of two frame pixels, each frame pixel a quarter and
        // three quarters of two model pixels.
        const Tap down = tapFor(5, 160, 320), upEven = tapFor(10, 320, 160), upOdd = tapFor(11, 320, 160);
        check(down.first == 10 && std::abs(down.share - 0.5f) < 1e-6f, "to half the size: the two pixels under it, in equal shares");
        check(upEven.first == 4 && std::abs(upEven.share - 0.75f) < 1e-6f && upOdd.first == 5 && std::abs(upOdd.share - 0.25f) < 1e-6f, "back to the full size: a quarter and three quarters");
        // Any two sizes: the two pixels are neighbours, the share is within 0..1, and the first and last
        // pixels stay inside once clamped.
        bool sane = true;
        for (unsigned to : {64u, 160u, 333u, 1920u})
            for (unsigned from : {64u, 184u, 1080u, 2160u})
                for (unsigned i = 0; i < to; ++i) {
                    const Tap t = tapFor(i, to, from);
                    sane = sane && t.share >= 0.0f && t.share < 1.0f && t.first >= -1 && t.first <= int(from) - 1 && clampIndex(t.first, from) >= 0 &&
                           clampIndex(t.first + 1, from) <= int(from) - 1;
                }
        check(sane, "between any two sizes the two pixels taken are neighbours inside the picture");
        // The change is laid along the picture's edges: a model pixel on the other side of an edge counts for less.
        const Rgb white{1, 1, 1}, black{0, 0, 0};
        check(guideWeight(0.5f, white, white, false) == 0.5f && guideWeight(0.5f, white, black, false) < 0.05f && guideWeight(0.5f, white, black, true) == 0.5f,
              "a model pixel across an edge counts for little; at one size there is nothing to weigh");
    }

    // ---- The motion the model is given ----
    {
        namespace fg = pfn::fg;
        // A field of 20 x 12 blocks is a picture of 320 x 192 (a block is 16 of the game's pixels); its
        // vectors are in half-size pixels, so (3, -1.5) is (6, -3) of the game's.
        fg::Field even;
        even.bw = 20;
        even.bh = 12;
        even.v.assign(size_t(even.bw) * even.bh, fg::Vec2{3.0f, -1.5f});
        const Size full{320, 192}, half{160, 96};
        const fg::Vec2 same = motionFor(even, false, 100, 50, full, full), smaller = motionFor(even, false, 50, 25, half, full);
        check(std::abs(same.x - 6.0f) < 1e-5f && std::abs(same.y + 3.0f) < 1e-5f, "at the picture's own size the motion is the field's, in the picture's pixels");
        check(std::abs(smaller.x - 3.0f) < 1e-5f && std::abs(smaller.y + 1.5f) < 1e-5f, "at half the size it is half as long: the model's own pixels");
        const fg::Vec2 cut = motionFor(even, true, 100, 50, full, full), none = motionFor(fg::Field{}, false, 100, 50, full, full);
        check(cut.x == 0 && cut.y == 0 && none.x == 0 && none.y == 0, "a new scene, or no frame before: no motion");
        // A field whose left half moves and right half stands: a model pixel takes the motion of its own
        // place in the picture, at any size of the model.
        fg::Field split = even;
        for (int j = 0; j < split.bh; ++j)
            for (int i = 0; i < split.bw; ++i) split.v[size_t(j) * split.bw + i] = i < 10 ? fg::Vec2{4.0f, 0.0f} : fg::Vec2{0.0f, 0.0f};
        bool placed = true;
        for (Size model : {full, half, Size{106, 64}}) {
            const fg::Vec2 left = motionFor(split, false, model.w / 4, model.h / 2, model, full), right = motionFor(split, false, model.w * 3 / 4, model.h / 2, model, full);
            const float scale = float(model.w) / float(full.w);
            placed = placed && std::abs(left.x - 8.0f * scale) < 1e-4f && left.y == 0 && right.x == 0 && right.y == 0;
        }
        check(placed, "each of the model's pixels gets the motion of its own place in the picture");
        // It is the frame generation's own reading of the field (fg::fieldAt) at the pixel's centre.
        fg::Field ramp = even;
        for (int j = 0; j < ramp.bh; ++j)
            for (int i = 0; i < ramp.bw; ++i) ramp.v[size_t(j) * ramp.bw + i] = fg::Vec2{float(i) * 0.25f, float(j) * -0.5f};
        bool read = true;
        for (unsigned y = 0; y < half.h; y += 7)
            for (unsigned x = 0; x < half.w; x += 5) {
                const fg::Vec2 got = motionFor(ramp, false, x, y, half, full), at = fg::fieldAt(ramp, (float(x) + 0.5f) * 2.0f, (float(y) + 0.5f) * 2.0f);
                read = read && std::abs(got.x - at.x * 0.5f) < 1e-5f && std::abs(got.y - at.y * 0.5f) < 1e-5f;
            }
        check(read, "between blocks the motion is read as the frame generation reads it");
    }

    if (failures) std::printf("%d FAILED of %d checks\n", failures, checks);
    else std::printf("all passed (%d checks)\n", checks);
    return failures ? 1 : 0;
}
