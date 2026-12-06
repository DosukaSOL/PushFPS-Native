// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement on the graphics card against its reference (src/enhance/EnhanceRules.h), from the
// pictures PushFPS Native wrote in test mode for a few frames:
//
//   enh_game_NNNN    the game's frame
//   enh_given_NNNN   what the model was given (the frame at the model's size, encoded)
//   enh_answer_NNNN  what came back (in the build: from the stand-in for the model, tests/games/FakeModel.h)
//   enh_result_NNNN  the enhanced frame
//   enh_controls_NNNN.txt  the controls it was made with
//   enh_motion_NNNN  the motion the model was given with the frame (two half floats a pixel of the model's)
//   enh_modelmotion_NNNN  the motion the model's stand-in found in its hands, read back on its own device
//
// The motion: from the second frame on it is the reference's (enhance::motionFor over the frame
// generation's reference analysis of this frame and the one before), and what the stand-in was handed is
// bit for bit what PushFPS Native worked out.
//
// Three things are checked for every frame: what was given is the frame brought to the model's size and
// encoded as the reference does it; the answer is the stand-in's answer to exactly that picture (so the
// picture reached the model and came back unshifted, with the strengths asked for); and the result is the
// reference's result for that answer. Usage: CheckEnhance <folder> [--expect-change] [--motion] [--least N]
// (--motion: the motion must have been checked for at least two frames).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "../../src/enhance/EnhanceRules.h"
#include "../games/FakeModel.h"

using namespace pfn::enhance;
namespace fs = std::filesystem;

namespace {

struct Picture {
    unsigned w = 0, h = 0;
    std::vector<float> v;       // stored values 0..1, r g b
    bool ok() const { return w && h && v.size() == size_t(w) * h * 3; }
    Rgb at(int x, int y) const {
        const size_t i = (size_t(clampIndex(y, h)) * w + size_t(clampIndex(x, w))) * 3;
        return {v[i], v[i + 1], v[i + 2]};
    }
};

// enh_<what>_NNNN_WxH_fmtF.raw: 28 R8G8B8A8, 87 B8G8R8A8.
bool load(const fs::path& path, Picture& out) {
    const std::string name = path.filename().string();
    unsigned index = 0, w = 0, h = 0, format = 0;
    char what[32] = {};
    if (std::sscanf(name.c_str(), "enh_%31[a-z]_%u_%ux%u_fmt%u.raw", what, &index, &w, &h, &format) != 5) return false;
    if (std::strcmp(what, "motion") == 0 || std::strcmp(what, "modelmotion") == 0) return false;    // read by loadMotion
    if (format != 28 && format != 87) {
        std::printf("%s: format %u is not one this check reads\n", name.c_str(), format);
        return false;
    }
    std::ifstream f(path, std::ios::binary);
    std::vector<unsigned char> bytes(size_t(w) * h * 4);
    if (!f.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()))) return false;
    out.w = w;
    out.h = h;
    out.v.resize(size_t(w) * h * 3);
    for (size_t p = 0; p < size_t(w) * h; ++p) {
        const unsigned char* px = &bytes[p * 4];
        out.v[p * 3 + 0] = float(format == 87 ? px[2] : px[0]) / 255.0f;
        out.v[p * 3 + 1] = float(px[1]) / 255.0f;
        out.v[p * 3 + 2] = float(format == 87 ? px[0] : px[2]) / 255.0f;
    }
    return true;
}

float halfToFloat(unsigned short v) {
    const int e = (v >> 10) & 31, m = v & 1023;
    const float sign = (v & 0x8000) ? -1.0f : 1.0f;
    if (e == 0) return sign * std::ldexp(float(m), -24);
    if (e == 31) return sign * (m ? 0.0f : 65504.0f);
    return sign * std::ldexp(float(m + 1024), e - 25);
}

// enh_motion_NNNN_WxH_fmt34.raw: R16G16_FLOAT.
struct MotionFile {
    unsigned w = 0, h = 0;
    std::vector<unsigned char> bytes;
    pfn::fg::Vec2 at(unsigned x, unsigned y) const {
        unsigned short v[2];
        std::memcpy(v, &bytes[(size_t(y) * w + x) * 4], 4);
        return {halfToFloat(v[0]), halfToFloat(v[1])};
    }
};
bool loadMotion(const fs::path& path, MotionFile& out) {
    const std::string name = path.filename().string();
    unsigned index = 0, format = 0;
    char what[32] = {};
    if (std::sscanf(name.c_str(), "enh_%31[a-z]_%u_%ux%u_fmt%u.raw", what, &index, &out.w, &out.h, &format) != 5 || format != 34) return false;
    std::ifstream f(path, std::ios::binary);
    out.bytes.resize(size_t(out.w) * out.h * 4);
    return bool(f.read(reinterpret_cast<char*>(out.bytes.data()), std::streamsize(out.bytes.size())));
}

pfn::fg::Image imageOf(const Picture& p) {
    pfn::fg::Image im;
    im.w = int(p.w);
    im.h = int(p.h);
    im.rgb = p.v;
    return im;
}

struct Tally {
    double worst = 0, sum = 0;
    size_t values = 0, off = 0;     // off: more than one step of 255 apart
    void add(float got, float expected) {
        const double d = std::abs(double(got) - double(expected)) * 255.0;
        worst = std::max(worst, d);
        sum += d;
        ++values;
        if (d > 1.01) ++off;
    }
    void add(Rgb got, Rgb expected) {
        add(got.r, expected.r);
        add(got.g, expected.g);
        add(got.b, expected.b);
    }
    double mean() const { return values ? sum / double(values) : 0; }
    double share() const { return values ? double(off) / double(values) : 0; }
    // Within rounding: nothing far off, and hardly anything more than one step off.
    bool good(double worstAllowed, double shareAllowed) const { return values > 0 && worst <= worstAllowed && share() <= shareAllowed; }
    void print(const char* what) const {
        std::printf("    %-34s worst %.2f, mean %.3f, more than one step off %.3f %%\n", what, worst, mean(), share() * 100.0);
    }
};

float channel(Rgb c, int k) { return k == 0 ? c.r : k == 1 ? c.g : c.b; }

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: CheckEnhance <folder> [--expect-change] [--motion] [--least N]\n");
        return 2;
    }
    const fs::path dir = argv[1];
    bool expectChange = false, wantMotion = false;
    int least = 1;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--expect-change")) expectChange = true;
        else if (!std::strcmp(argv[i], "--motion")) wantMotion = true;
        else if (!std::strcmp(argv[i], "--least") && i + 1 < argc) least = std::atoi(argv[++i]);
    }
    std::map<unsigned, std::map<std::string, fs::path>> frames;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        const std::string name = e.path().filename().string();
        unsigned index = 0;
        char what[32] = {};
        if (std::sscanf(name.c_str(), "enh_%31[a-z]_%u", what, &index) == 2 && name.find(".part") == std::string::npos) frames[index][what] = e.path();
    }
    int checked = 0, failed = 0, motions = 0;
    for (const auto& [index, files] : frames) {
        if (!files.count("result")) continue;       // written last: a frame without it was cut off by the game's end
        Picture game, given, answer, result;
        if (!files.count("game") || !files.count("given") || !files.count("answer") || !files.count("controls") || !load(files.at("game"), game) ||
            !load(files.at("given"), given) || !load(files.at("answer"), answer) || !load(files.at("result"), result)) {
            std::printf("frame %u: a picture is missing or cannot be read\n", index);
            ++failed;
            continue;
        }
        Controls c;
        int split = 0;
        {
            std::ifstream f(files.at("controls"));
            if (!(f >> c.tone >> c.detail >> c.total >> c.brighten >> c.darken >> c.color >> c.shadows >> c.midtones >> c.highlights >> c.hue >> c.maxBrighten >> c.maxDarken >>
                  split)) {
                std::printf("frame %u: its controls cannot be read\n", index);
                ++failed;
                continue;
            }
        }
        if (result.w != game.w || result.h != game.h || answer.w != given.w || answer.h != given.h || given.w > game.w || given.h > game.h) {
            std::printf("frame %u: sizes do not fit (game %ux%u, model %ux%u, result %ux%u)\n", index, game.w, game.h, given.w, given.h, result.w, result.h);
            ++failed;
            continue;
        }
        const unsigned W = game.w, H = game.h, mw = given.w, mh = given.h;
        std::printf("frame %u: %ux%u, the model at %ux%u, tone %d detail %d strength %d%s\n", index, W, H, mw, mh, c.tone, c.detail, c.total, split ? ", split view" : "");

        // 1. What the model was given.
        std::vector<Rgb> low(size_t(mw) * mh);
        Tally givenTally;
        for (unsigned y = 0; y < mh; ++y) {
            const Tap ty = tapFor(y, mh, H);
            for (unsigned x = 0; x < mw; ++x) {
                const Tap tx = tapFor(x, mw, W);
                Rgb stored{};
                for (int j = 0; j < 2; ++j)
                    for (int i = 0; i < 2; ++i)
                        stored = stored + game.at(tx.first + i, ty.first + j) * ((i ? tx.share : 1.0f - tx.share) * (j ? ty.share : 1.0f - ty.share));
                const Rgb picture = srgbDecode(Rgb{std::clamp(stored.r, 0.0f, 1.0f), std::clamp(stored.g, 0.0f, 1.0f), std::clamp(stored.b, 0.0f, 1.0f)});
                low[size_t(y) * mw + x] = picture;
                givenTally.add(given.at(int(x), int(y)), quantize8(encodeProxy(picture)));
            }
        }
        // 2. The stand-in's answer to it.
        Tally answerTally;
        const float tone = float(c.tone) / 100.0f, structure = float(c.detail) / 100.0f;
        for (unsigned y = 0; y < mh; ++y)
            for (unsigned x = 0; x < mw; ++x) {
                const Rgb g = given.at(int(x), int(y)), a = answer.at(int(x), int(y));
                for (int k = 0; k < 3; ++k) answerTally.add(channel(a, k), quantize8(fakemodel::answer(channel(g, k), k, x, y, tone, structure)));
            }
        // 3. The enhanced frame.
        std::vector<Rgb> change(size_t(mw) * mh);
        for (size_t p = 0; p < change.size(); ++p) {
            const int x = int(p % mw), y = int(p / mw);
            change[p] = decode(low[p], srgbDecode(given.at(x, y)), srgbDecode(answer.at(x, y))) - low[p];
        }
        const bool sameSize = mw == W && mh == H;
        Tally resultTally, leftTally;
        double moved = 0;
        size_t movedCount = 0;
        for (unsigned y = 0; y < H; ++y) {
            const Tap ty = tapFor(y, H, mh);
            for (unsigned x = 0; x < W; ++x) {
                const Rgb stored = game.at(int(x), int(y));
                const Rgb got = result.at(int(x), int(y));
                if (c.clamped().total == 0 || (split && x < W / 2)) {
                    leftTally.add(got, stored);
                    continue;
                }
                const Rgb base = srgbDecode(stored);
                const Tap tx = tapFor(x, W, mw);
                Rgb delta{};
                float weights = 0;
                for (int j = 0; j < 2; ++j)
                    for (int i = 0; i < 2; ++i) {
                        const size_t q = size_t(clampIndex(ty.first + j, mh)) * mw + size_t(clampIndex(tx.first + i, mw));
                        const float w = guideWeight((i ? tx.share : 1.0f - tx.share) * (j ? ty.share : 1.0f - ty.share), base, low[q], sameSize);
                        delta = delta + change[q] * w;
                        weights += w;
                    }
                delta = delta * (1.0f / std::max(weights, 1e-6f));
                const Rgb expected = quantize8(srgbEncode(compose(base, delta, c)));
                resultTally.add(got, expected);
                moved += (std::abs(got.r - stored.r) + std::abs(got.g - stored.g) + std::abs(got.b - stored.b)) * 255.0 / 3.0;
                ++movedCount;
            }
        }
        // 4. The motion the model was given, from the second frame on (the first has no frame before it here).
        bool motionGood = true;
        // (Only where the test says the frames follow each other at one size: --motion.)
        if (wantMotion && files.count("motion") && frames.count(index - 1) && frames.at(index - 1).count("game")) {
            MotionFile motion, handed;
            Picture before;
            if (!loadMotion(files.at("motion"), motion) || motion.w != mw || motion.h != mh || !load(frames.at(index - 1).at("game"), before) || before.w != W || before.h != H) {
                std::printf("    the motion, or the frame before, cannot be read\n");
                motionGood = false;
            } else {
                const auto an = pfn::fg::analyze(imageOf(before), imageOf(game), 0);
                size_t off = 0;
                double worst = 0, sum = 0, size = 0;
                for (unsigned y = 0; y < mh; ++y)
                    for (unsigned x = 0; x < mw; ++x) {
                        const pfn::fg::Vec2 expected = motionFor(an.backward, an.cut, x, y, Size{mw, mh}, Size{W, H}), got = motion.at(x, y);
                        const double d = std::max(std::abs(double(got.x) - double(expected.x)), std::abs(double(got.y) - double(expected.y)));
                        worst = std::max(worst, d);
                        sum += d;
                        size += std::max(std::abs(double(expected.x)), std::abs(double(expected.y)));
                        if (d > 0.1) ++off;
                    }
                const double n = double(mw) * double(mh), share = double(off) / n;
                std::printf("    %-34s worst %.2f px, mean %.4f px, more than a tenth of a pixel off %.3f %%; the reference's motion is %.2f px on average%s\n",
                            "the motion given to the model:", worst, sum / n, share * 100.0, size / n, an.cut ? " (a cut: none)" : "");
                // Vectors come from a search over blocks: a block the card and the reference decide differently
                // by rounding is rare, a wrong direction, scale or place would be everywhere.
                if (share > 0.02) motionGood = false;
                ++motions;
                // What reached the model: the very same values.
                if (!files.count("modelmotion") || !loadMotion(files.at("modelmotion"), handed) || handed.bytes != motion.bytes) {
                    std::printf("    the motion the model's stand-in was handed is not what PushFPS Native worked out%s\n", files.count("modelmotion") ? "" : " (it wrote none)");
                    motionGood = false;
                }
            }
        }
        givenTally.print("given to the model:");
        answerTally.print("the stand-in's answer:");
        if (resultTally.values) resultTally.print("the enhanced frame:");
        if (leftTally.values) leftTally.print("left as the game made it:");
        const double movedMean = movedCount ? moved / double(movedCount) : 0;
        std::printf("    the enhanced part differs from the game's frame by %.2f steps on average\n", movedMean);
        bool good = givenTally.good(2.0, 0.002) && answerTally.good(2.0, 0.002) && (!resultTally.values || resultTally.good(4.0, 0.01)) &&
                    (!leftTally.values || leftTally.good(0.0, 0.0)) && motionGood;
        if (expectChange && movedMean < 0.5) {
            std::printf("    the enhancement changed nothing\n");
            good = false;
        }
        if (!good) {
            std::printf("    NOT as the reference\n");
            ++failed;
        }
        ++checked;
    }
    std::printf("%d frames checked, %d not as the reference; the motion of %d frames checked\n", checked, failed, motions);
    if (wantMotion && motions < 2) {
        std::printf("the motion given to the model was checked for fewer than 2 frames\n");
        return 1;
    }
    if (checked < least) {
        std::printf("fewer than %d frames were written\n", least);
        return 1;
    }
    return failed ? 1 : 0;
}
