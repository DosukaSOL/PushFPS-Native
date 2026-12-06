// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Reads a video PushFPS Native recorded from a test game (with Windows' own decoder) and checks it:
// its size, frames and times, that every frame is the test scene (a real frame or a frame between two),
// and for comparison clips that the original side is the game's own frames at the game's own rate
// beside PushFPS Native's.
//   CheckRecording <file.mp4> <record|split|sidebyside|vertical|reveal|replay> <game width> <game height> [--bgra]
//                  [--after <the part before.mp4>]   a recording in parts: this part goes on where that one ended
//                  [--no-labels]                     a comparison clip made without its two labels
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../../src/record/RecordPlan.h"
#include "../games/TestCommon.h"

using Microsoft::WRL::ComPtr;
using pfn::fg::Image;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

struct Decoded {
    int w = 0, h = 0;
    std::vector<Image> frames;
    std::vector<long long> times;
    int soundStreams = 0;
};

static bool decode(const std::wstring& path, Decoded& d) {
    ComPtr<IMFAttributes> a;
    MFCreateAttributes(&a, 1);
    a->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    ComPtr<IMFSourceReader> r;
    if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), a.Get(), &r))) return false;
    for (DWORD i = 0;; ++i) {
        ComPtr<IMFMediaType> t;
        if (FAILED(r->GetNativeMediaType(i, 0, &t))) break;
        GUID major{};
        t->GetGUID(MF_MT_MAJOR_TYPE, &major);
        if (major == MFMediaType_Audio) ++d.soundStreams;
    }
    ComPtr<IMFMediaType> out;
    MFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (FAILED(r->SetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, out.Get()))) return false;
    ComPtr<IMFMediaType> cur;
    r->GetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &cur);
    UINT32 w = 0, h = 0;
    MFGetAttributeSize(cur.Get(), MF_MT_FRAME_SIZE, &w, &h);
    MFVideoArea aperture{};
    if (SUCCEEDED(cur->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&aperture), sizeof aperture, nullptr))) {
        d.w = int(aperture.Area.cx);
        d.h = int(aperture.Area.cy);
    } else {
        d.w = int(w);
        d.h = int(h);
    }
    for (int n = 0; n < 2000; ++n) {
        DWORD flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> s;
        if (FAILED(r->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &ts, &s))) break;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!s) continue;
        ComPtr<IMFMediaBuffer> b;
        if (FAILED(s->ConvertToContiguousBuffer(&b))) continue;
        BYTE* p = nullptr;
        LONG pitch = LONG(w) * 4;
        ComPtr<IMF2DBuffer> b2;
        bool locked2d = SUCCEEDED(b.As(&b2)) && SUCCEEDED(b2->Lock2D(&p, &pitch));
        DWORD len = 0;
        if (!locked2d && FAILED(b->Lock(&p, nullptr, &len))) continue;
        Image im;
        im.w = d.w;
        im.h = d.h;
        im.rgb.resize(size_t(d.w) * d.h * 3);
        for (int y = 0; y < d.h; ++y)
            for (int x = 0; x < d.w; ++x) {
                const BYTE* q = p + LONG(y) * pitch + x * 4;          // BGRA
                for (int c = 0; c < 3; ++c) im.rgb[(size_t(y) * d.w + x) * 3 + c] = float(q[2 - c]) / 255.0f;
            }
        if (locked2d) b2->Unlock2D();
        else b->Unlock();
        d.frames.push_back(std::move(im));
        d.times.push_back(ts);
    }
    return true;
}

// The part of an image inside a rectangle, scaled to w x h by area averaging (so a picture recorded
// at another size can be compared with the scene).
static Image crop(const Image& im, float x0, float y0, float cw, float ch, int w, int h) {
    Image o;
    o.w = w;
    o.h = h;
    o.rgb.assign(size_t(w) * h * 3, 0.0f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int sx = std::clamp(int(x0 + (x + 0.5f) * cw / w), 0, im.w - 1), sy = std::clamp(int(y0 + (y + 0.5f) * ch / h), 0, im.h - 1);
            for (int c = 0; c < 3; ++c) o.rgb[(size_t(y) * w + x) * 3 + c] = im.rgb[(size_t(sy) * im.w + sx) * 3 + c];
        }
    return o;
}

static double mean(const Image& im) {
    double s = 0;
    for (float v : im.rgb) s += v;
    return im.rgb.empty() ? 0 : s / double(im.rgb.size());
}

int main(int argc, char** argv) {
    if (argc < 5) { std::printf("usage: CheckRecording <file.mp4> <kind> <game width> <game height> [--bgra]\n"); return 2; }
    const std::string file = argv[1], kind = argv[2];
    testgame::Args a;
    a.width = std::atoi(argv[3]);
    a.height = std::atoi(argv[4]);
    std::string after;
    bool noLabels = false;
    for (int k = 5; k < argc; ++k) {
        const std::string arg = argv[k];
        if (arg == "--bgra") a.bgra = true;
        else if (arg == "--no-labels") noLabels = true;
        else if (arg == "--after" && k + 1 < argc) after = argv[++k];
    }
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) { std::printf("FAIL Media Foundation\n"); return 1; }
    Decoded d;
    const std::wstring wpath(file.begin(), file.end());
    check(decode(wpath, d), "the file opens with Windows' own reader");
    std::printf("%s: %dx%d, %zu frames, %d sound tracks\n", file.c_str(), d.w, d.h, d.frames.size(), d.soundStreams);
    check(d.frames.size() >= 15, "it holds at least 15 frames (" + std::to_string(d.frames.size()) + ")");
    bool increasing = true;
    long long biggestGap = 0;
    for (size_t k = 1; k < d.times.size(); ++k) {
        if (increasing && d.times[k] <= d.times[k - 1]) std::printf("frame %zu at %lld, after one at %lld\n", k, d.times[k], d.times[k - 1]);
        increasing = increasing && d.times[k] > d.times[k - 1];
        biggestGap = std::max(biggestGap, d.times[k] - d.times[k - 1]);
    }
    for (size_t k = 0; k < d.times.size() && k < 6; ++k) std::printf("  frame %zu: %.1f ms, mean %.3f\n", k, double(d.times[k]) / 10000.0, mean(d.frames[k]));
    check(increasing, "its frame times only increase");
    {
        // How evenly the frames lie in time: the usual step, and the three longest with where they are. (A
        // file that begins with a long step, or has one where two pieces were joined, shows here.)
        std::vector<std::pair<long long, size_t>> steps;
        for (size_t k = 1; k < d.times.size(); ++k) steps.push_back({d.times[k] - d.times[k - 1], k});
        if (steps.size() >= 4) {
            std::vector<long long> sorted;
            for (const auto& s : steps) sorted.push_back(s.first);
            std::sort(sorted.begin(), sorted.end());
            std::sort(steps.begin(), steps.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            std::printf("  the usual step between frames %.1f ms; the longest: %.0f ms before frame %zu, %.0f ms before frame %zu, %.0f ms before frame %zu (of %zu)\n",
                        double(sorted[sorted.size() / 2]) / 10000.0, double(steps[0].first) / 10000.0, steps[0].second, double(steps[1].first) / 10000.0, steps[1].second,
                        double(steps[2].first) / 10000.0, steps[2].second, d.times.size());
        }
    }
    if (kind == "replay") check(biggestGap < 4000000, "no gap between the joined pieces (largest " + std::to_string(biggestGap / 10000) + " ms)");

    // The truth: the scene at every quarter frame of the test game's first 150 frames, at the game's size.
    std::vector<Image> truth;
    for (int q = 0; q < 150 * 4; ++q) truth.push_back(scene::draw(a.width, a.height, testgame::spec(), float(q) / 4.0f));
    auto best = [&](const Image& im, const std::vector<Image>& set, int& which) {
        double top = 0;
        which = -1;
        for (size_t k = 0; k < set.size(); ++k) {
            const double p = pfn::fg::psnr(im, set[k]);
            if (p > top) { top = p; which = int(k); }
        }
        return top;
    };
    const float W = float(d.w), H = float(d.h), gw = float(a.width), gh = float(a.height);

    if (kind == "record" || kind == "replay") {
        check(d.w == a.width - (a.width & 1) && d.h == a.height - (a.height & 1), "the recording is the game's size");
        int scene = 0;
        for (const Image& f : d.frames) {
            int which = 0;
            if (best(crop(f, 0, 0, W, H, a.width, a.height), truth, which) > 18.0) ++scene;
        }
        check(scene * 10 >= int(d.frames.size()) * 9, "every frame is the test scene at some moment (" + std::to_string(scene) + " of " + std::to_string(d.frames.size()) + ")");
        if (!after.empty() && !d.frames.empty()) {
            // A recording in parts: the part before ends where this one begins. The scene's moment (in
            // quarters of a game frame) of that part's last frame and of this part's first: one shown
            // frame apart, with nothing missing between them. An encoder opened between the two parts, as
            // it once was, left a hole of several frames here.
            Decoded b;
            check(decode(std::wstring(after.begin(), after.end()), b) && !b.frames.empty(), "the part before opens");
            if (!b.frames.empty()) {
                int last = 0, first = 0, lastBut = 0;
                best(crop(b.frames.back(), 0, 0, float(b.w), float(b.h), a.width, a.height), truth, last);
                best(crop(d.frames.front(), 0, 0, W, H, a.width, a.height), truth, first);
                if (b.frames.size() > 1) best(crop(b.frames[b.frames.size() - 2], 0, 0, float(b.w), float(b.h), a.width, a.height), truth, lastBut);
                std::printf("  the part before ends at scene moment %.2f (the frame before it %.2f); this part begins at %.2f\n", last / 4.0, lastBut / 4.0, first / 4.0);
                // (On the build machine every joint is two quarter frames, one shown frame at 2X: seen in
                // fifteen joints of two runs. Three allows for a match that is a quarter off.)
                check(first > last, "this part begins after the frame the part before ended with (no frame twice)");
                check(first - last <= 3, "and right after it: nothing is missing between the two parts (" + std::to_string(first - last) + " quarter frames)");
            }
        }
    } else if (kind == "split" || kind == "reveal") {
        // The left and right thirds, away from the labels at the top and the line in the middle.
        int leftScene = 0, rightScene = 0, leftRepeats = 0, rightRepeats = 0;
        double lastLeft = -1, lastRight = -1;
        const int cw = int(gw * 0.3f), ch = int(gh * 0.7f);
        std::vector<Image> truthL, truthR;
        for (const Image& t : truth) {
            truthL.push_back(crop(t, 0, gh * 0.3f, gw * 0.3f, gh * 0.7f, cw, ch));
            truthR.push_back(crop(t, gw * 0.7f, gh * 0.3f, gw * 0.3f, gh * 0.7f, cw, ch));
        }
        // The top left corner, where the first label stands (a dark badge) unless the clip was made
        // without labels: then it is the scene there too.
        const int tw = int(gw * 0.3f), th = int(gh * 0.25f);
        double cornerWorst = 99, cornerSum = 0, leftSum = 0;
        for (const Image& f : d.frames) {
            const Image L = crop(f, 0, H * 0.3f, W * 0.3f, H * 0.7f, cw, ch);
            const Image R = crop(f, W * 0.7f, H * 0.3f, W * 0.3f, H * 0.7f, cw, ch);
            int wl = 0, wr = 0;
            const double pl = best(L, truthL, wl), pr = best(R, truthR, wr);
            leftScene += pl > 18.0;
            rightScene += pr > 18.0;
            leftSum += pl;
            if (wl >= 0) {
                const double corner = pfn::fg::psnr(crop(f, 0, 0, W * 0.3f, H * 0.25f, tw, th), crop(truth[size_t(wl)], 0, 0, gw * 0.3f, gh * 0.25f, tw, th));
                cornerWorst = std::min(cornerWorst, corner);
                cornerSum += corner;
            }
            const double ml = mean(L), mr = mean(R);
            if (lastLeft >= 0 && std::fabs(ml - lastLeft) < 0.0015) ++leftRepeats;
            if (lastRight >= 0 && std::fabs(mr - lastRight) < 0.0015) ++rightRepeats;
            lastLeft = ml;
            lastRight = mr;
        }
        const int n = int(d.frames.size());
        std::printf("  left side repeats %d, right %d\n", leftRepeats, rightRepeats);
        const double cornerMean = n ? cornerSum / n : 0.0, leftMean = n ? leftSum / n : 0.0;
        std::printf("  the top left corner against the scene: %.1f dB on average, %.1f at worst; the picture below it: %.1f dB\n", cornerMean, cornerWorst, leftMean);
        // A label is a dark badge over a good part of that corner: with one, the corner is far from the
        // scene; without, it is the scene as the rest of the picture is.
        // (On the build machine: 17 dB with the label against 35 for the picture; 36 without it.)
        if (noLabels && kind == "split")
            check(n > 0 && cornerMean > leftMean - 5.0, "without labels the top left corner is the scene as well (" + std::to_string(int(cornerMean)) + " dB, the picture " + std::to_string(int(leftMean)) + ")");
        else if (kind == "split")
            check(n > 0 && cornerMean < leftMean - 8.0, "the original's label stands in the top left corner (" + std::to_string(int(cornerMean)) + " dB against the bare scene, the picture " + std::to_string(int(leftMean)) + ")");
        check(leftScene * 10 >= n * 8 && rightScene * 10 >= n * 8,
              "both sides show the test scene (" + std::to_string(leftScene) + " and " + std::to_string(rightScene) + " of " + std::to_string(n) + ")");
        if (kind == "split")
            check(leftRepeats * 4 >= n && rightRepeats * 2 < n,
                  "the original side holds each game frame while PushFPS Native's moves on (" + std::to_string(leftRepeats) + " repeats left, " +
                      std::to_string(rightRepeats) + " right)");
    } else if (kind == "sidebyside" || kind == "vertical") {
        const pfn::rec::CompareGeometry g = pfn::rec::compareGeometry(a.width, a.height, kind == "vertical" ? pfn::rec::kVertical : pfn::rec::kSideBySide, 0, 0, 3);
        check(d.w == g.out.w && d.h == g.out.h, "the clip's size (" + std::to_string(d.w) + "x" + std::to_string(d.h) + ")");
        int both = 0;
        for (const Image& f : d.frames) {
            const Image o = crop(f, g.originalDst.x, g.originalDst.y + g.originalDst.h * 0.3f, g.originalDst.w, g.originalDst.h * 0.7f, 64, 32);
            const Image m = crop(f, g.madeDst.x, g.madeDst.y + g.madeDst.h * 0.3f, g.madeDst.w, g.madeDst.h * 0.7f, 64, 32);
            both += mean(o) > 0.05 && mean(m) > 0.05;
            if (&f == &d.frames.front()) std::printf("  first frame: original side %.3f, PushFPS Native side %.3f, whole %.3f\n", mean(o), mean(m), mean(f));
        }
        check(both * 10 >= int(d.frames.size()) * 9, "both pictures are in their places in every frame (" + std::to_string(both) + ")");
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
