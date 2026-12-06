// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What a game ran at (src/core/SessionReport.h): the samples of a session summed up, the file written and
// read back, files that are not such a file, and the names of a game's own libraries.
#include <cmath>
#include <cstdio>
#include <string>

#include "../../src/core/SessionReport.h"

using namespace pfn::session_report;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}
static bool about(float a, float b, float within) { return std::fabs(a - b) <= within; }

static Sample second(float fps, int multiplier = 1, float fgMs = 0, bool enhance = false, float enhanceMs = 0) {
    Sample s;
    s.gameFps = fps;
    s.shownFps = fps * float(multiplier);
    s.fgRunning = multiplier > 1;
    s.multiplier = multiplier;
    s.fgMs = fgMs;
    s.enhanceRunning = enhance;
    s.enhanceMs = enhanceMs;
    s.modelWidth = enhance ? 1920 : 0;
    s.modelHeight = enhance ? 1080 : 0;
    return s;
}

int main() {
    // ---- Steps: the middle and a low value without keeping the samples
    {
        Steps<1000> s;
        check(s.at(0.5f) == 0, "nothing counted is nothing");
        for (int k = 1; k <= 100; ++k) s.add(float(k));
        check(about(s.at(0.5f), 51.5f, 1.0f) && about(s.at(0.1f), 11.5f, 1.0f) && about(s.at(0.0f), 1.5f, 0.01f), "the middle and the low tenth of 1 to 100");
        s.add(-5.0f);
        s.add(std::nanf(""));
        check(s.total == 100, "a value below nothing and one that is no number are not counted");
        s.add(1.0e9f);
        check(s.total == 101 && about(s.at(1.0f), 999.5f, 0.01f), "a value beyond the last step goes into the last step");
    }

    // ---- A session summed up
    {
        Collector c;
        // Ten minutes at about 72, with a slow stretch at 48, frame generation at 2X costing about 1.4 ms.
        for (int k = 0; k < 510; ++k) c.second(second(70.0f + float(k % 5), 2, 1.4f + 0.02f * float(k % 3)));
        for (int k = 0; k < 90; ++k) c.second(second(48.0f, 2, 1.6f));
        // A loading screen and the game in the background: not the game's frame rate.
        for (int k = 0; k < 30; ++k) c.second(second(0.2f));
        Report r;
        c.summarise(r);
        check(r.have() && r.seconds == 600, "a second in which the game drew next to nothing is not counted");
        check(about(r.gameFps, 72.0f, 2.0f), "the middle second is the game's frame rate");
        check(about(r.gameFpsLow, 48.5f, 1.0f), "the low is a slow second, nine in ten were faster");
        check(r.multiplier == 2 && !r.adaptive && about(r.fgMs, 1.42f, 0.1f) && about(r.shownFps, 144.0f, 5.0f), "frame generation as it ran: 2X and its middle cost");
        check(!r.enhanceRan && r.enhanceMs == 0 && r.modelHeight == 0, "what did not run cost nothing");
    }
    {
        Collector c;
        for (int k = 0; k < 300; ++k) c.second(second(60.0f, 1, 0, true, 9.3f));
        for (int k = 0; k < 20; ++k) c.second(second(140.0f));
        Report r;
        c.summarise(r);
        check(r.multiplier == 1 && r.fgMs == 0, "frame generation off most of the time is off");
        check(r.enhanceRan && about(r.enhanceMs, 9.3f, 0.2f) && r.modelWidth == 1920 && r.modelHeight == 1080, "AI picture enhancement as it ran: its middle wait and the model's size");
    }
    {
        Collector c;
        for (int k = 0; k < 200; ++k) c.second(second(90.0f));
        for (int k = 0; k < 10; ++k) c.second(second(60.0f, 1, 0, true, 12.0f));
        Report r;
        c.summarise(r);
        check(!r.enhanceRan && r.enhanceMs == 0, "a moment of trying the enhancement out is not the session");
    }
    {
        Collector c;
        Sample s = second(50.0f, 3, 2.0f);
        s.adaptive = true;
        for (int k = 0; k < 100; ++k) c.second(s);
        for (int k = 0; k < 40; ++k) c.second(second(50.0f, 2, 1.5f));
        Report r;
        c.summarise(r);
        check(r.multiplier == 3 && r.adaptive, "the multiplier in use most of the time, and that it was adaptive");
        Collector none;
        Report empty;
        none.summarise(empty);
        check(!empty.have() && empty.gameFps == 0, "no samples: no session");
    }

    // ---- The file, there and back
    {
        Report r;
        r.revision = kRevision;
        r.version = "1.2.0";
        r.when = 1796600000ull;
        r.seconds = 1234;
        r.api = "Direct3D 12";
        r.width = 3840;
        r.height = 2160;
        r.gameHdr = false;
        r.fullscreen = true;
        r.gameFps = 71.5f;
        r.gameFpsLow = 48.5f;
        r.refreshHz = 143.98f;
        r.displayHdr = true;
        r.displayPeak = 1000.0f;
        r.card = "A Graphics Card 5070";
        r.vendor = 0x10DE;
        r.memoryMb = 12288;
        r.multiplier = 2;
        r.adaptive = false;
        r.fgMs = 1.45f;
        r.shownFps = 143.5f;
        r.enhanceRan = true;
        r.enhanceMs = 9.3f;
        r.modelWidth = 1920;
        r.modelHeight = 1080;
        r.hdrOn = true;
        r.ownDlss = true;
        r.ownFrameGen = true;
        const std::string text = write(r);
        const Report b = parse(text);
        check(b.have() && b.version == r.version && b.when == r.when && b.seconds == r.seconds && b.api == r.api && b.width == 3840 && b.height == 2160 && !b.gameHdr &&
                  b.fullscreen,
              "the game, as written");
        check(about(b.gameFps, 71.5f, 0.05f) && about(b.gameFpsLow, 48.5f, 0.05f) && about(b.refreshHz, 143.98f, 0.005f) && b.displayHdr && about(b.displayPeak, 1000.0f, 0.5f),
              "its frame rate and the screen, as written");
        check(b.card == r.card && b.vendor == 0x10DE && b.memoryMb == 12288, "the card, as written");
        check(b.multiplier == 2 && !b.adaptive && about(b.fgMs, 1.45f, 0.005f) && about(b.shownFps, 143.5f, 0.05f) && b.enhanceRan && about(b.enhanceMs, 9.3f, 0.05f) &&
                  b.modelWidth == 1920 && b.modelHeight == 1080 && b.hdrOn,
              "PushFPS Native's parts, as written");
        check(b.ownDlss && !b.ownFsr && !b.ownXess && b.ownFrameGen, "the game's own libraries, as written");
        check(text.find("\\") == std::string::npos && text.find(":/") == std::string::npos, "no path is in the file");
        check(write(b) == text, "written again, it is the same file");
        // A card's name with a line break in it cannot add a line of its own.
        r.card = "Card\nGameFps=999\rSeconds=1";
        const Report odd = parse(write(r));
        check(about(odd.gameFps, 71.5f, 0.05f) && odd.seconds == 1234 && odd.card.find('\n') == std::string::npos, "a name with a line break in it stays one line");
        // Every cut of the file is read without a fault (the sanitizers watch), and none claims more than it holds.
        int claimed = 0;
        for (size_t n = 0; n + 2 < text.size(); ++n) claimed += parse(text.substr(0, n)).have() ? 1 : 0;
        check(claimed == 0, "a file that was cut off anywhere is no report (its last line says it is whole)");
    }

    // ---- Files that are not such a file
    {
        check(!parse("").have() && !parse("garbage").have() && !parse("Seconds=100\nGameFps=60\nEnd=1\n").have(), "no revision: no report");
        check(!parse("Revision=0\nSeconds=100\nEnd=1\n").have() && !parse("Revision=abc\nSeconds=100\nEnd=1\n").have(), "a revision that is none: no report");
        check(!parse("Revision=1\nSeconds=100\n").have(), "no last line: no report");
        const Report later = parse("Revision=7\nSeconds=100\nGameFps=60.0\nSomethingNew=1\nEnd=1\n");
        check(later.have() && later.revision == 7 && about(later.gameFps, 60.0f, 0.01f), "a file of a later kind is read as far as its lines are known");
        const Report odd = parse("Revision=1\nSeconds=100\nGameFps=-5\nGameFpsLow=1e9\nWidth=99999999\nMultiplier=9\nRefreshHz=abc\nVendor=70000\nFgMs=1.2.3\nEnhanceMs=\nEnd=1\n");
        check(odd.have() && odd.gameFps == 0 && odd.gameFpsLow == 0 && odd.width == 0 && odd.multiplier == 1 && odd.refreshHz == 0 && odd.vendor == 0 && odd.fgMs == 0 &&
                  odd.enhanceMs == 0,
              "a value that makes no sense is left at nothing, not believed");
        check(!parse("Revision=1\nSeconds=0\nEnd=1\n").have(), "a session of no seconds is none");
        std::string huge(70 * 1024, 'x');
        check(!parse("Revision=1\nSeconds=5\nEnd=1\n" + huge).have(), "a file far too large is not one of ours");
        check(parse("Revision=1\r\nSeconds=50\r\nApi=Vulkan\r\nEnd=1\r\n").api == "Vulkan", "Windows' line ends are read");
    }

    // ---- The game's own libraries
    {
        check(isDlss("nvngx_dlss.dll") && isDlss("sl.dlss.dll") && !isDlss("nvngx_dlssg.dll") && !isDlss("dxgi.dll"), "DLSS's library, not its frame generation's");
        check(isFsr("amd_fidelityfx_dx12.dll") && isFsr("ffx_fsr2_api_x64.dll") && isFsr("ffx_fsr3upscaler_x64.dll") && !isFsr("d3d12.dll"), "FSR's libraries");
        check(isXess("libxess.dll") && !isXess("libxess_fg.dll"), "XeSS's library, not its frame generation's");
        check(isFrameGen("nvngx_dlssg.dll") && isFrameGen("sl.dlss_g.dll") && isFrameGen("libxess_fg.dll") && isFrameGen("amd_fidelityfx_framegeneration_dx12.dll") &&
                  isFrameGen("ffx_frameinterpolation_x64.dll") && !isFrameGen("nvngx_dlss.dll") && !isFrameGen("amd_fidelityfx_dx12.dll"),
              "frame generation of the game's own");
    }

    // ---- For people
    {
        check(ago(1000, 1030) == "a moment ago" && ago(1000, 1000 + 600) == "10 minutes ago" && ago(1000, 1000 + 3 * 3600) == "3 hours ago" && ago(1000, 1000 + 5 * 86400) == "5 days ago",
              "how long ago, in words");
        check(ago(0, 1000) == "at a time not known" && ago(2000, 1000) == "at a time not known", "a time that is none, or lies ahead");
        check(lasted(40) == "40 seconds" && lasted(600) == "10 minutes" && lasted(7500) == "2 hours 5 minutes", "how long, in words");
    }

    std::printf("%d checks\n", checks);
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
