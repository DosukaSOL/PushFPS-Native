// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The settings file, the anti-cheat lists and the pacing: pure parts, checked without Windows.
#include "../../src/core/AntiCheat.h"
#include "../../src/core/DepthChooser.h"
#include "../../src/core/Pacing.h"
#include "../../src/core/Redact.h"
#include "../../src/core/Settings.h"
#include "../../src/core/Sha256.h"
#include "../../src/record/AudioTimeline.h"
#include "../../src/record/RecordPlan.h"

#include <algorithm>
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
        s.fgMode = 1; s.fgTarget = 144; s.fastMotion = 2; s.useDepth = false; s.lowLatency = true; s.evenTiming = true;
        const Settings r = settings_file::parse(settings_file::write(s));
        check(r.fgMode == 1 && r.fgTarget == 144 && r.fastMotion == 2 && !r.useDepth && r.lowLatency && r.evenTiming,
              "adaptive frame generation, fast motion, depth, Lower delay and Even frame timing are written and read back");
        Settings off = r;
        off.switchEverythingOff();
        check(!off.evenTiming, "a session that was shut off waits for nothing");
        const Settings d = settings_file::parse("FrameGenerationMode=7\nFrameGenerationTarget=9\nFastMotion=-3\n");
        check(d.fgMode == 1 && d.fgTarget == 30 && d.fastMotion == 0 && d.useDepth && !d.lowLatency && !d.evenTiming,
              "their values out of range are brought into range; the rest keep their defaults");
    }
    {
        Settings s;
        check(!s.enhance && s.look == enhance::Controls{} && s.enhanceSize == 0, "AI picture enhancement is off, and its look neutral, unless set");
        s.enhance = true; s.enhanceSize = 1; s.enhanceModel = 1;
        s.look.tone = 70; s.look.detail = 80; s.look.total = 150; s.look.brighten = 60; s.look.darken = 120; s.look.color = 90;
        s.look.shadows = 30; s.look.midtones = 110; s.look.highlights = 190; s.look.hue = 0; s.look.maxBrighten = 25; s.look.maxDarken = 40;
        const Settings r = settings_file::parse(settings_file::write(s));
        check(r.enhance && r.enhanceSize == 1 && r.enhanceModel == 1 && r.look == s.look, "AI picture enhancement's switch, size, model and look are written and read back");
        const Settings d = settings_file::parse("AIPictureEnhancement=1\nEnhanceTone=900\nEnhanceStrength=-5\nEnhanceSize=7\nEnhanceMaxDarken=250\nEnhanceHue=abc\n");
        check(d.enhance && d.look.tone == 100 && d.look.total == 0 && d.enhanceSize == 2 && d.look.maxDarken == 100 && d.look.hue == 100,
              "its values out of range are brought into range; one that is no number keeps its default");
        Settings off = r;
        off.switchEverythingOff();
        check(!off.enhance, "a session that was shut off has no AI picture enhancement");
        check(settings_file::write(s).size() < 3500, "the settings file stays well inside what the writer holds");
    }
    {
        const Settings r = settings_file::parse("FrameGeneration=9\nPaperWhite=5\nPeakBrightness=99999\nSharpen=abc\nFPSLimit=-4\nMenuKey=0\n");
        check(r.fgMultiplier == 4 && r.paperNits == 80 && r.peakNits == 10000 && r.sharpen == 0 && r.fpsLimit == 0 && r.menuKey == 0x4E,
              "out-of-range values are brought into range, and words where numbers belong keep the default");
    }
    {
        static const char kBroken[] = "\0\xff\xfe garbage\n=\n==\n[x]\nFrameGeneration\nFrameGeneration=2";
        const Settings r = settings_file::parse(std::string(kBroken, sizeof kBroken - 1));
        check(r.fgMultiplier == 2, "broken lines are skipped");
        const Settings d = settings_file::parse("");
        check(d.fgMultiplier == 1 && !d.hdr && d.enabled, "an empty file gives the defaults: frame generation and HDR off");
        const Settings big = settings_file::parse(std::string(1 << 20, 'x'));
        check(big.fgMultiplier == 1, "a huge file without lines is harmless");
    }
    {
        // What the app keeps a copy of before it writes a clean file: anything write() did not make.
        Settings s;
        check(settings_file::looksWritten(settings_file::write(s)), "a file as written is taken for a settings file");
        s.enabled = false;
        const std::string off = settings_file::write(s);
        check(settings_file::looksWritten(off) && !settings_file::parse(off).enabled, "switched off, written and read back: off");
        check(settings_file::looksWritten("Enabled = 0\nFrameGeneration\t= 2\n"), "a file edited by hand, with spaces before the equals signs, still is one");
        check(!settings_file::looksWritten(""), "an empty file is not a settings file");
        check(!settings_file::looksWritten(std::string(4096, 'x')), "noise is not a settings file");
        check(!settings_file::looksWritten("Enabled=1\n"), "a file cut off after its first line is not one");
        check(!settings_file::looksWritten("NotEnabled=1\nMyFrameGeneration=2\n"), "a key inside another word does not count");
        check(!settings_file::looksWritten("Enabled\nFrameGeneration\n"), "keys without values do not count");
        std::string nul = settings_file::write(Settings{});
        nul[10] = '\0';
        check(!settings_file::looksWritten(nul), "a file with a zero byte in it is not one");
        static const char kBrokenFile[] = "\0\xff\xfe garbage\n=\n==\n[x]\nFrameGeneration\nFrameGeneration=2";
        const std::string broken(kBrokenFile, sizeof kBrokenFile - 1);
        Settings fromBroken = settings_file::parse(broken);
        fromBroken.enabled = false;
        const std::string clean = settings_file::write(fromBroken);
        check(!settings_file::looksWritten(broken) && settings_file::looksWritten(clean) && !settings_file::parse(clean).enabled,
              "a damaged file, read, switched off and written: a clean file that says off");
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
        // Even frame timing: a game at 60 FPS (2X), its frames ready 1.5 to 4.5 ms after they arrive. Spread from
        // the moment each is ready, the gaps between the frames shown vary with that time; spread from the
        // arrival plus the learned delay they hardly vary, and no frame waits longer than the cap.
        unsigned seed = 12345;
        auto noise = [&]() { seed = seed * 1664525u + 1013904223u; return double(seed >> 8) / double(1u << 24); };   // 0..1
        const double interval = 1.0 / 60.0;
        PresentPhase phase;
        double lastPlain = -1, lastEven = -1, sumPlain = 0, sumPlain2 = 0, sumEven = 0, sumEven2 = 0, worstExtra = 0;
        int gaps = 0;
        for (int k = 0; k < 3000; ++k) {
            const double arrived = k * interval;
            const double took = 0.0015 + 0.003 * noise() * noise();       // mostly short, now and then long: 95 % within 3.6 ms
            const double ready = arrived + took;
            phase.observe(arrived, took, interval / 4);
            const double plain = ready;
            const double even = std::max(ready, arrived + phase.wait(interval, interval / 2));
            worstExtra = std::max(worstExtra, even - plain);
            if (k > 300) {
                for (int f = 0; f < 2; ++f) {
                    const double p = plain + f * interval / 2, e = even + f * interval / 2;
                    if (lastPlain >= 0) {
                        const double gp = (p - lastPlain) * 1000, ge = (e - lastEven) * 1000;
                        sumPlain += gp; sumPlain2 += gp * gp; sumEven += ge; sumEven2 += ge * ge; ++gaps;
                    }
                    lastPlain = p; lastEven = e;
                }
            }
        }
        const double sdPlain = std::sqrt(sumPlain2 / gaps - (sumPlain / gaps) * (sumPlain / gaps));
        const double sdEven = std::sqrt(sumEven2 / gaps - (sumEven / gaps) * (sumEven / gaps));
        check(phase.delay() > 0.0033 && phase.delay() < 0.0039, "even timing: the delay is what almost every frame is ready within");
        check(sdEven < sdPlain * 0.5, "even timing: the gaps between frames vary less than half as much");
        check(worstExtra <= interval / 4 + 1e-9, "even timing: no frame waits longer than the cap");
    }
    {
        PresentPhase p;
        double t = 0;
        for (int k = 0; k < 120; ++k) { p.observe(t, 0.003, 0.004); t += 0.01; }
        check(std::fabs(p.delay() - 0.003) < 1e-9, "even timing: steady readings give that delay");
        p.observe(t, 0.0035, 0.004); t += 0.01;
        check(p.delay() >= 0.003 - 1e-12, "even timing: one reading changes little");
        for (int k = 0; k < 10; ++k) { p.observe(t, 0.0039, 0.004); t += 0.01; }
        check(std::fabs(p.delay() - 0.0039) < 1e-9, "even timing: a longer delay is taken at once");
        for (int k = 0; k < 10; ++k) { p.observe(t, 0.009, 0.004); t += 0.01; }
        check(std::fabs(p.delay() - 0.004) < 1e-9, "even timing: never more than the cap");
        for (int k = 0; k < 100; ++k) { p.observe(t, 0.001, 0.004); t += 0.01; }
        check(p.delay() > 0.002, "even timing: a shorter delay comes down slowly");
        for (int k = 0; k < 100; ++k) { p.observe(t, 0.001, 0.004); t += 0.01; }
        check(std::fabs(p.delay() - 0.001) < 1e-9, "even timing: and does come down");
        for (int k = 0; k < 10; ++k) { p.observe(t, 0.002, 0.004); t += 0.01; }
        const double kept = p.delay();
        for (int k = 0; k < 15; ++k) { t += 0.2; p.observe(t, 0.0001, 0.004); }     // five readings a second (a menu)
        check(std::fabs(p.delay() - kept) < 1e-12 && kept > 0.0015, "even timing: a few readings a second keep it as it is");
        t += 0.3;
        p.observe(t, 0.003, 0.004);
        check(p.delay() == 0.0, "even timing: after a pause it starts again");
        PresentPhase w;
        for (int k = 0; k < 60; ++k) w.observe(k * 0.02, 0.005, 0.005);
        check(std::fabs(w.wait(0.02, 0.01) - 0.005) < 1e-9, "even timing: a pair with room waits the whole delay");
        check(std::fabs(w.wait(0.02, 0.015) - 0.003) < 1e-9, "even timing: a pair that would end too late waits less");
        check(w.wait(0.02, 0.019) == 0.0 && w.wait(0.0, 0.0) == 0.0, "even timing: no room, or no interval known: no wait");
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
    {
        pfn::Settings r;
        r.recordFolder = "D:\\Clips\\Ünïcode";
        r.recordSize = 1440;
        r.recordTall = true;
        r.recordFps = 120;
        r.replay = true;
        r.replaySeconds = 90;
        r.compareLayout = 3;
        r.compareSeconds = 0;
        r.comparePicture = 2;
        const pfn::Settings back = pfn::settings_file::parse(pfn::settings_file::write(r));
        check(back.recordFolder == r.recordFolder && back.recordSize == 1440 && back.recordTall && back.recordFps == 120 && back.replay && back.replaySeconds == 90 &&
                  back.compareLayout == 3 && back.compareSeconds == 0 && back.comparePicture == 2,
              "recording settings survive the file");
        const pfn::Settings odd = pfn::settings_file::parse("RecordSize=1234\nRecordFPS=75\nCompareSeconds=5\nInstantReplaySeconds=99999\nRecordFolder=a\tb\n");
        check(odd.recordSize == 1080 && odd.recordFps == 120 && odd.compareSeconds == 10 && odd.replaySeconds == 600 && odd.recordFolder.find('\t') == std::string::npos,
              "recording settings out of range are brought into range");
    }
    {
        // Sound packets on the recording's clock: jitter laid end to end, a gap filled with silence,
        // an overlap dropped, and every frame handed out once.
        pfn::rec::AudioTimeline a;
        a.start(1000000);
        std::vector<int16_t> pk(480 * 2, 7), out;
        a.push(1000000, pk.data(), 480);                     // 0 .. 10 ms
        a.push(1000000 + 100000 + 3000, pk.data(), 480);     // 10.3 ms: jitter, laid at 10 ms
        a.push(1000000 + 500000, pk.data(), 480);            // 50 ms: a gap of 30 ms before it
        a.push(1000000 + 520000, pk.data(), 480);            // 52 ms: overlaps by 8 ms, laid at 60 ms (jitter)
        const int64_t first = a.take(1000000 + 1000000, out);  // up to 100 ms
        bool ok = first == 0 && out.size() == 4800u * 2;
        size_t loud = 0;
        for (size_t f = 0; f < out.size() / 2; ++f) loud += out[f * 2] != 0;
        ok = ok && loud == 480 * 4 && out[959 * 2] == 7 && out[960 * 2] == 0 && out[2400 * 2] == 7 && out[3359 * 2] == 7 && out[3360 * 2] == 0;
        check(ok, "audio: jitter laid end to end, a gap filled with silence, frames handed out once (" + std::to_string(loud) + " loud)");
        a.push(1000000 + 500000, pk.data(), 480);            // 50 ms, long handed out: dropped
        a.take(1000000 + 1200000, out);
        size_t loud2 = 0;
        for (size_t f = 0; f < out.size() / 2; ++f) loud2 += out[f * 2] != 0;
        check(loud2 == 0 && a.position() == 5760, "audio: a packet for time already handed out is dropped");
    }
    {
        using namespace pfn::rec;
        const Size s = outputSize(3840, 2160, 1080, false), t = outputSize(2560, 1440, 0, true), own = outputSize(1281, 721, 0, false);
        check(s.w == 1920 && s.h == 1080 && t.w == 1080 && t.h == 1920 && own.w == 1280 && own.h == 720, "recording sizes: short side, 9:16, even, never enlarged");
        const CompareGeometry sbs = compareGeometry(1920, 1080, kSideBySide, 0, 0, 3), v = compareGeometry(1920, 1080, kVertical, 0, 0, 3);
        check(sbs.out.w == 1920 && sbs.out.h == 1080 && sbs.madeDst.x == 960 && sbs.originalDst.w == 960 && v.out.w == 1080 && v.out.h == 1920 &&
                  std::fabs(v.originalSrc.w - 1215) < 1 && v.madeDst.y == 960,
              "comparison layouts: side by side halves, vertical 9:8 crops of the middle");
        check(revealPosition(0.5, 3) == 0 && revealPosition(3.0, 3) == 1.0 && revealPosition(5.0, 3) == 1.0 && revealPosition(6.0, 3) == 0.0 &&
                  revealPosition(2.55, 3) > 0.4 && revealPosition(2.55, 3) < 0.6,
              "reveal: holds, sweeps with ease, holds, sweeps back");
        check(fileName("comparison", 2026, 12, 6, 9, 5, 3, "My:Game?") == "PushFPS Native 2026-12-06 09-05-03 My_Game_ comparison.mp4", "recording file names");
        check(markerTime(3725.26) == "1:02:05.3", "marker times");
        check(replayPieces({10, 10, 10, 4}, 30) == 4 && replayPieces({10, 10, 10, 10}, 30) == 3 && replayPieces({5}, 60) == 1 && replayKeep(60, 10) == 7,
              "instant replay: the newest pieces that hold the length asked for");
        check(autoMbps(1920, 1080, 60, false) == 37 && autoMbps(3840, 2160, 120, false) == 160 && autoMbps(1280, 720, 30, false) == 10, "recording bit rate rule");
        // What the encoder is asked for. Automatic: the picture quality decides.
        {
            const Encoding high = recordEncoding(1920, 1080, 60, false, 1, 0, 40, 85, 0, 0, 192);
            check(high.mbps == 37 && high.quality == 0 && !high.constant && high.keyframeSeconds == 0 && high.speed == -1 && high.audioKbps == 192, "high: the standard bit rate, the encoder's own choices");
            const Encoding best = recordEncoding(1920, 1080, 60, false, 0, 0, 40, 85, 0, 0, 192);
            check(best.quality == kLevelHigh && best.mbps == 49, "best: constant quality, a third more allowed");
            const Encoding lossless = recordEncoding(1920, 1080, 60, false, 3, 0, 40, 85, 0, 0, 192);
            check(lossless.quality == kLevelNearLossless && lossless.quality > best.quality, "near lossless: constant quality at its highest level");
            const Encoding smaller = recordEncoding(1920, 1080, 60, false, 2, 0, 40, 85, 0, 0, 192);
            check(smaller.mbps == 19 && smaller.quality == 0, "smaller files: half the bit rate");
            // The person's own.
            const Encoding own = recordEncoding(1920, 1080, 60, false, 1, 1, 25, 85, 2, 3, 128);
            check(own.mbps == 25 && own.quality == 0 && !own.constant && own.keyframeSeconds == 2 && own.speed == 100 && own.audioKbps == 128, "a bit rate of one's own, keyframes every two seconds, the better encoder setting, 128 kbit sound");
            const Encoding constant = recordEncoding(1920, 1080, 60, false, 0, 2, 12, 85, 0, 1, 96);
            check(constant.mbps == 12 && constant.constant && constant.quality == 0 && constant.speed == 0 && constant.audioKbps == 96, "a constant bit rate: the picture quality above is not used");
            const Encoding level = recordEncoding(1920, 1080, 60, false, 2, 3, 12, 70, 0, 2, 160);
            check(level.quality == 70 && !level.constant && level.speed == 50 && level.audioKbps == 160, "constant quality at a level of one's own");
            const Encoding wild = recordEncoding(1920, 1080, 60, false, 1, 1, 100000, 500, 99, 9, 1);
            check(wild.mbps == kMaxMbps && wild.keyframeSeconds == 10 && wild.speed == -1 && wild.audioKbps == 96, "values out of range are brought into what an encoder takes");
            const Encoding low = recordEncoding(1920, 1080, 60, false, 1, 3, -5, 1, -3, -1, 1000);
            check(low.quality == 50 && low.keyframeSeconds == 0 && low.audioKbps == 192, "and from below");
            check(compareQualityLevel(0) == 0 && compareQualityLevel(1) == kLevelHigh && compareQualityLevel(2) == kLevelNearLossless, "a comparison clip's picture quality on the same scale");
        }
        // Room on the drive.
        check(roomLeft(500000000000ull, 40) == Room::Fine && roomLeft(1999999999ull, 10) == Room::Low && roomLeft(299999999ull, 10) == Room::Full, "2 GB left is low, 300 MB is full");
        check(roomLeft(11000000000ull, 160) == Room::Low && roomLeft(12100000000ull, 160) == Room::Fine, "at a high bit rate, less than ten minutes' worth is low");
        check(roomLeft(590000000ull, 160) == Room::Full && roomLeft(610000000ull, 160) == Room::Low, "and less than half a minute's worth is full");
        check(roomLeft(0, 0) == Room::Full && roomLeft(UINT64_MAX, 100000) == Room::Fine, "nothing left, and a drive that does not say");
        // A recording in parts.
        check(!partEnds(600, 5000000000ull, 0, 0), "one file unless asked otherwise");
        check(!partEnds(599.9, 0, 600, 0) && partEnds(600.0, 0, 600, 0), "a new file every ten minutes");
        check(megabytes(2000) == 2000000000ull && megabytes(0) == 0 && megabytes(-5) == 0 && megabytes(100000) == 100000000000ull, "megabytes as bytes");
        check(!partEnds(30, 1999000000ull, 0, megabytes(2000)) && partEnds(30, 2000000000ull, 0, megabytes(2000)), "a new file every 2000 megabytes");
        check(partEnds(61, 100, 60, megabytes(4000)) && partEnds(10, 4000000000ull, 3600, megabytes(4000)), "whichever comes first");
        check(!partEnds(1.5, 9000000000ull, 0, megabytes(100)) && !partEnds(0, 0, 1, 0) && partEnds(1.5, 0, 1, 0, 0.5), "never a part shorter than two seconds (the tests ask for less)");
        // The next part's encoder is opened a moment ahead.
        check(!partSoon(596.9, 0, 600, 0, 3) && partSoon(597.0, 0, 600, 0, 3) && !partSoon(600, 0, 0, 0, 3), "three seconds before a part's time is up");
        check(!partSoon(100, 1900000000ull, 0, megabytes(2000), 3) && partSoon(100, 1950000000ull, 0, megabytes(2000), 3), "or before its size is reached, at the rate the file has grown");
        check(!partSoon(0, 0, 0, megabytes(2000), 3) && !partSoon(0.1, 5000000000ull, 1, megabytes(100), 0.5), "never for a part that has only just begun");
        check(partName("PushFPS Native 2026-12-06 09-05-03 Game.mp4", 1) == "PushFPS Native 2026-12-06 09-05-03 Game.mp4" &&
                  partName("PushFPS Native 2026-12-06 09-05-03 Game.mp4", 2) == "PushFPS Native 2026-12-06 09-05-03 Game part 2.mp4" && partName("clip", 12) == "clip part 12",
              "the parts' file names: the first keeps the recording's, the others carry their number");
    }
    {
        // The recording settings for people who want the encoder their way: kept, and brought into range.
        Settings s;
        s.recordQuality = 3;
        s.recordRate = 2;
        s.recordMbps = 60;
        s.recordLevel = 70;
        s.recordKeyframe = 2;
        s.recordSpeed = 3;
        s.recordAudioKbps = 128;
        s.recordSplitMinutes = 15;
        s.recordSplitMb = 4000;
        s.compareLabels = false;
        const Settings b = settings_file::parse(settings_file::write(s));
        check(b.recordQuality == 3 && b.recordRate == 2 && b.recordMbps == 60 && b.recordLevel == 70 && b.recordKeyframe == 2 && b.recordSpeed == 3 && b.recordAudioKbps == 128 &&
                  b.recordSplitMinutes == 15 && b.recordSplitMb == 4000 && !b.compareLabels,
              "the advanced recording settings come back as written");
        const Settings wild = settings_file::parse("Enabled=1\nFrameGeneration=1\nRecordQuality=9\nRecordRate=7\nRecordMbps=99999\nRecordLevel=3\nRecordKeyframe=50\nRecordSpeed=-2\nRecordAudioKbps=150\n"
                                                   "RecordSplitMinutes=100000\nRecordSplitMb=5\n");
        check(wild.recordQuality == 3 && wild.recordRate == 3 && wild.recordMbps == 160 && wild.recordLevel == 50 && wild.recordKeyframe == 10 && wild.recordSpeed == 0 &&
                  wild.recordAudioKbps == 160 && wild.recordSplitMinutes == 240 && wild.recordSplitMb == 100,
              "and are brought into range when a file says otherwise");
        const Settings old = settings_file::parse("Enabled=1\nFrameGeneration=2\nRecordQuality=0\n");
        check(old.recordRate == 0 && old.recordSplitMinutes == 0 && old.recordSplitMb == 0 && old.compareLabels && old.recordAudioKbps == 192 && old.recordKeyframe == 0,
              "a settings file from before they existed records exactly as it did");
    }
    {
        // SHA-256: the standard's own examples (FIPS 180-4 / NIST's test vectors), and data fed in pieces.
        using pfn::Sha256;
        check(Sha256::of("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 of nothing");
        check(Sha256::of("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 of abc");
        check(Sha256::of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
              "SHA-256 of the 448-bit example");
        check(Sha256::of(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "SHA-256 of a million letters");
        bool pieces = true;
        const std::string data = std::string(300, 'x') + "PushFPS Native" + std::string(77, '\0') + "end";
        for (size_t step = 1; step <= 130; ++step) {
            Sha256 s;
            for (size_t at = 0; at < data.size(); at += step) s.add(data.data() + at, std::min(step, data.size() - at));
            pieces = pieces && s.hex() == Sha256::of(data);
        }
        check(pieces, "SHA-256 fed in pieces of every size is the same hash");
        bool lengths = true;        // every length round a block's edge has its own hash, and each is 64 hex digits
        std::string before;
        for (size_t n = 50; n <= 70; ++n) {
            const std::string h = Sha256::of(std::string(n, 'q'));
            lengths = lengths && h.size() == 64 && h != before;
            before = h;
        }
        check(lengths, "SHA-256 round the padding's edge");
    }
    // ---- A log line never holds the Windows user's name (Redact.h) ----
    {
        using pfn::redact::withoutUserFolder;
        const std::string profile = "C:\\Users\\Ann Example";
        check(withoutUserFolder("PushFPS in C:\\Users\\Ann Example\\AppData\\Local\\Programs\\PushFPS, RTX 50", profile) ==
                  "PushFPS in %USERPROFILE%\\AppData\\Local\\Programs\\PushFPS, RTX 50",
              "the user's folder is written as %USERPROFILE%");
        check(withoutUserFolder("a c:\\users\\ANN EXAMPLE\\x and C:/Users/Ann Example/y", profile) == "a %USERPROFILE%\\x and %USERPROFILE%/y",
              "whatever the case of its letters and whichever slash, every time it stands in the line");
        check(withoutUserFolder("\\\\?\\C:\\Users\\Ann Example\\Videos\\clip.mp4", profile) == "\\\\?\\%USERPROFILE%\\Videos\\clip.mp4", "behind the long-path prefix too");
        check(withoutUserFolder("the folder C:\\Users\\Ann Example", profile) == "the folder %USERPROFILE%" &&
                  withoutUserFolder("\"C:\\Users\\Ann Example\"", profile) == "\"%USERPROFILE%\"",
              "at the end of the line and before a quote");
        check(withoutUserFolder("C:\\Users\\Ann Examples\\x", profile) == "C:\\Users\\Ann Examples\\x", "another user's folder that only begins the same is left alone");
        check(withoutUserFolder("D:\\Games\\Some Game\\game.exe", profile) == "D:\\Games\\Some Game\\game.exe", "a path elsewhere is left as it is");
        check(withoutUserFolder("x C:\\Users\\Ann Example\\y", "C:\\Users\\Ann Example\\") == "x %USERPROFILE%\\y", "a folder given with its last slash");
        check(withoutUserFolder("C:\\x", "C:\\") == "C:\\x" && withoutUserFolder("anything", "") == "anything", "no folder, or a drive's root: nothing changes");
        const std::string accented = "C:\\Users\\Zo\xc3\xab";
        check(withoutUserFolder("at C:\\Users\\Zo\xc3\xab\\Saved Games", accented) == "at %USERPROFILE%\\Saved Games", "a name with letters outside ASCII");
        check(withoutUserFolder("at C:\\Users\\Zo\xc3\xab\xc3\xab\\x", accented) == "at C:\\Users\\Zo\xc3\xab\xc3\xab\\x", "and a longer name of that kind is another folder");
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
