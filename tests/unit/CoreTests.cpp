// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The settings file, the anti-cheat lists and the pacing: pure parts, checked without Windows.
#include "../../src/core/AntiCheat.h"
#include "../../src/core/Pacing.h"
#include "../../src/core/Settings.h"

#include <cstdio>
#include <string>

static int failures = 0;
static void check(bool ok, const std::string& label) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label.c_str());
    if (!ok) ++failures;
}

int main() {
    using namespace pfn;
    {
        Settings s;
        s.fgMultiplier = 3; s.pacing = 1; s.hdr = true; s.paperNits = 240; s.peakNits = 1400; s.sharpen = 0.35f;
        s.fpsLimit = 72; s.menuKey = 0x24; s.menuCtrl = false; s.perfOverlay = true; s.saturation = 1.2f;
        const Settings r = settings_file::parse(settings_file::write(s));
        check(r.fgMultiplier == 3 && r.pacing == 1 && r.hdr && r.paperNits == 240 && r.peakNits == 1400 &&
              std::fabs(r.sharpen - 0.35f) < 1e-6f && r.fpsLimit == 72 && r.menuKey == 0x24 && !r.menuCtrl &&
              r.perfOverlay && std::fabs(r.saturation - 1.2f) < 1e-6f,
              "settings written and read back are the same");
    }
    {
        Settings s;
        s.fgMode = 1; s.fgTarget = 144; s.fastMotion = 2; s.useDepth = false; s.lowLatency = true;
        const Settings r = settings_file::parse(settings_file::write(s));
        check(r.fgMode == 1 && r.fgTarget == 144 && r.fastMotion == 2 && !r.useDepth && r.lowLatency,
              "adaptive frame generation, fast motion, depth and Lower delay are written and read back");
        const Settings d = settings_file::parse("FrameGenerationMode=7\nFrameGenerationTarget=9\nFastMotion=-3\n");
        check(d.fgMode == 1 && d.fgTarget == 30 && d.fastMotion == 0 && d.useDepth && !d.lowLatency,
              "their values out of range are brought into range; the rest keep their defaults");
    }
    {
        const Settings r = settings_file::parse("FrameGeneration=9\nPaperWhite=5\nPeakBrightness=99999\nSharpen=abc\nFPSLimit=-4\nMenuKey=0\n");
        check(r.fgMultiplier == 4 && r.paperNits == 80 && r.peakNits == 10000 && r.sharpen == 0 && r.fpsLimit == 0 && r.menuKey == 0x4E,
              "out-of-range values are brought into range, and words where numbers belong keep the default");
    }
    {
        const Settings r = settings_file::parse(std::string("\0\xff\xfe garbage\n=\n==\n[x]\nFrameGeneration\nFrameGeneration=2", 60));
        check(r.fgMultiplier == 2, "broken lines are skipped");
        const Settings d = settings_file::parse("");
        check(d.fgMultiplier == 1 && !d.hdr && d.enabled, "an empty file gives the defaults: frame generation and HDR off");
        const Settings big = settings_file::parse(std::string(1 << 20, 'x'));
        check(big.fgMultiplier == 1, "a huge file without lines is harmless");
    }
    {
        check(anticheat::fromName("EasyAntiCheat").found, "the Easy Anti-Cheat folder is found");
        check(anticheat::fromName("EasyAntiCheat_EOS_Setup.exe").found, "the Easy Anti-Cheat installer is found");
        check(anticheat::fromName("BEClient_x64.dll").found, "BattlEye's module is found");
        check(anticheat::fromName("DayZ_BE.exe").found, "a BattlEye launcher is found");
        check(anticheat::fromName("pb").found, "the PunkBuster folder is found");
        check(anticheat::fromExe("cs2.exe").found, "Counter-Strike 2 is an online game with VAC");
        check(anticheat::fromExe("VALORANT-Win64-Shipping.exe").found, "Valorant is found by its executable");
        check(!anticheat::fromName("Cyberpunk2077.exe").found, "a single-player game's executable is not");
        check(!anticheat::fromName("bin").found && !anticheat::fromName("pbr_textures").found && !anticheat::fromName("D3D12").found && !anticheat::fromName("Research").found,
              "ordinary folders are not");
        check(!anticheat::fromExe("witcher3.exe").found, "The Witcher 3 is not blocked");
    }
    {
        FramePacer p;
        double t = 0;
        for (int k = 0; k < 200; ++k) { p.realFrame(t); t += 1.0 / 40.0; }
        check(std::fabs(p.interval() - 1.0 / 40.0) < 1e-4, "the pacer follows a steady 40 FPS");
        p.realFrame(t + 0.1);                 // one hitch of 100 ms
        check(p.interval() < 1.0 / 40.0 * 1.15, "one hitch moves it only a little");
        t += 0.1;
        for (int k = 0; k < 60; ++k) { t += 1.0 / 60.0; p.realFrame(t); }
        check(std::fabs(p.interval() - 1.0 / 60.0) < 1e-3, "a new steady rate is followed within a second");
        p.realFrame(t + 1.0);
        check(p.interval() == 0.0, "a pause starts again");
        check(p.dueAfter(1, 2) == 0.0, "with no interval known the in-between frame is due at once");
        FramePacer q;
        double u = 0;
        for (int k = 0; k < 100; ++k) { q.realFrame(u); u += 0.03; }
        check(std::fabs(q.dueAfter(2, 3) - 0.01) < 1e-4 && std::fabs(q.dueAfter(3, 3) - 0.02) < 1e-4, "3X spreads the frames a third apart");
    }
    {
        FrameLimiter l;
        double t = 0, waited = 0;
        for (int k = 0; k < 100; ++k) { const double w = l.wait(t, 50); waited += w; t += w + 0.001; }
        check(std::fabs(t - 100 * 0.02) < 0.03, "a 50 FPS limit holds a fast game to 50 frames a second");
        FrameLimiter m;
        double u = 0;
        for (int k = 0; k < 10; ++k) { m.wait(u, 50); u += 0.05; }   // a slow game: 20 FPS
        check(m.wait(u, 50) == 0.0, "a slow game is never held back further");
        check(m.wait(u, 0) == 0.0, "no limit, no wait");
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
