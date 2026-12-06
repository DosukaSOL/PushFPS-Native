// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The settings file, the anti-cheat lists and the pacing: pure parts, checked without Windows.
#include "../../src/core/AntiCheat.h"
#include "../../src/core/DepthChooser.h"
#include "../../src/core/Pacing.h"
#include "../../src/core/Settings.h"

#include <cmath>
#include <cstdio>
#include <tuple>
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
    {
        // Adaptive frame generation: 45 FPS on a 120 Hz screen shows 8 frames every 3 game frames, one
        // output interval apart across pairs; 30 FPS at 120 Hz shows A and three made frames at quarters.
        pfn::OutputClock c;
        double t[4];
        int shown = 0;
        bool even = true;
        double last = -1;
        for (int pairIndex = 0; pairIndex < 30; ++pairIndex) {
            const int n = c.ticks(120.0 / 45.0, 4, t);
            for (int k = 0; k < n; ++k) {
                const double at = pairIndex + t[k];
                if (last >= 0 && std::fabs((at - last) - 45.0 / 120.0) > 1e-6 && !(t[k] == 0 && std::fabs(at - last - 45.0 / 120.0) < 0.03)) even = false;
                last = at;
            }
            shown += n;
            c.next();
        }
        check(shown == 80 && even, "adaptive: 45 FPS at 120 Hz shows 80 frames for 30, one refresh apart");
        pfn::OutputClock q;
        const int n = q.ticks(4.0, 4, t);
        check(n == 4 && t[0] == 0 && std::fabs(t[1] - 0.25) < 1e-9 && std::fabs(t[3] - 0.75) < 1e-9, "adaptive: 30 FPS at 120 Hz is frame A and three quarters");
        check(q.ticks(1.0, 4, t) == 0, "adaptive: a game at the target rate gets no frames made");
    }
    {
        // The scene's depth buffer among a shadow map (another size) and the interface's.
        using C = pfn::DepthChooser;
        C c;
        const C::Key shadow = 0x1000, scene = 0x2000;
        auto frame = [&](float clearTo, bool uiClear, int weaponDraws) {
            c.bind(shadow, false);
            c.clear(shadow, 1.0f);
            for (int k = 0; k < 500; ++k) c.draw();
            c.bind(scene, true);
            bool before = c.clear(scene, clearTo);
            for (int k = 0; k < 300; ++k) c.draw();
            if (uiClear) before = c.clear(scene, clearTo) || before;
            for (int k = 0; k < weaponDraws; ++k) c.draw();
            const bool present = c.atPresent();
            const int conv = c.convention();
            c.endFrame();
            return std::make_tuple(before, present, conv);
        };
        frame(1.0f, false, 0);
        check(c.chosen() == scene, "depth: the scene's buffer is chosen, not the shadow map with more draws");
        auto [b1, p1, c1] = frame(1.0f, false, 0);
        check(!b1 && p1 && c1 == C::kStandard, "depth: copied at Present, near 0");
        auto [b2, p2, c2] = frame(0.0f, false, 0);
        check(p2 && c2 == C::kReversed, "depth: cleared to 0 is reversed (near 1)");
        auto [b3, p3, c3] = frame(1.0f, true, 20);
        check(b3 && !p3 && c3 == C::kStandard, "depth: cleared after the scene for a weapon: copied before that clear");
        C n;
        n.bind(scene, true);
        for (int k = 0; k < 10; ++k) n.draw();
        n.endFrame();
        n.bind(scene, true);
        for (int k = 0; k < 10; ++k) n.draw();
        check(n.atPresent() && n.convention() == C::kUnknown, "depth: a buffer never seen cleared is not used");
        C none;
        none.bind(shadow, false);
        for (int k = 0; k < 10; ++k) none.draw();
        check(none.endFrame() == 0 && !none.atPresent(), "depth: no buffer of the back buffer's size, no depth");
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
