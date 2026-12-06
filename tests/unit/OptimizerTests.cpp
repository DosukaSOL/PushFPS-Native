// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// "Optimise this game" (src/core/Optimizer.h): what is proposed for games that run fast, slow and in
// between, on screens of several rates, for each goal, with and without a session to go by; that every
// change has a reason; and that a proposal taken leaves nothing more to propose.
#include <cstdio>
#include <string>

#include "../../src/core/Optimizer.h"

using namespace pfn;
using namespace pfn::optimize;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

static Pc pc(float hz, unsigned w = 3840, unsigned h = 2160, int rtx = 50, bool hdr = false) {
    Pc p;
    p.card = "A Graphics Card";
    p.vendor = rtx ? 0x10DE : 0x1002;
    p.rtxGeneration = rtx;
    p.memoryMb = 12288;
    p.threads = 16;
    p.ramMb = 32768;
    p.screenWidth = w;
    p.screenHeight = h;
    p.refreshHz = hz;
    p.hdrOn = hdr;
    p.peakNits = hdr ? 1000.0f : 0.0f;
    return p;
}

static session_report::Report played(float fps, float hz, unsigned w = 3840, unsigned h = 2160) {
    session_report::Report r;
    r.revision = session_report::kRevision;
    r.seconds = 900;
    r.gameFps = fps;
    r.gameFpsLow = fps * 0.9f;
    r.refreshHz = hz;
    r.width = w;
    r.height = h;
    r.api = "Direct3D 12";
    return r;
}

static const Change* changed(const Plan& p, const char* key) {
    for (const Change& c : p.changes)
        if (c.key == key) return &c;
    return nullptr;
}
static bool advises(const Plan& p, const char* words) {
    for (const std::string& a : p.advice)
        if (a.find(words) != std::string::npos) return true;
    return false;
}
// Every change says what it was, what it becomes and why, and the two differ.
static bool wellFormed(const Plan& p) {
    for (const Change& c : p.changes)
        if (c.key.empty() || c.label.empty() || c.from.empty() || c.to.empty() || c.from == c.to || c.why.size() < 20) return false;
    return !p.basis.empty();
}
// Taking the proposal leaves nothing more to propose for the same PC, game and session.
static bool settles(const Pc& p, const Game& g, const session_report::Report& r, const Plan& plan, Goal goal) { return optimise(p, g, r, plan.after, goal).changes.empty(); }

int main() {
    const Game game;
    const Settings fresh;

    // ---- How many frames a screen can show for each of the game's
    check(multiplierFor(60, 144) == 2 && multiplierFor(48, 144) == 3 && multiplierFor(36, 144) == 4 && multiplierFor(30, 240) == 4 && multiplierFor(72, 144) == 2,
          "the most whole frames the screen can show");
    check(multiplierFor(80, 144) == 1 && multiplierFor(60, 60) == 1 && multiplierFor(0, 144) == 1 && multiplierFor(60, 0) == 1, "none where the screen cannot show two");
    check(multiplierFor(29.97f, 59.94f) == 2 && multiplierFor(71.99f, 143.98f) == 2, "screens whose rate is a hair under a round number");

    // ---- With a session: the game's own frame rate decides
    {
        const Plan p = optimise(pc(144), game, played(60, 144), fresh, Goal::Balanced);
        check(p.measured && p.after.fgMultiplier == 2 && p.after.fgMode == 0 && changed(p, "FrameGeneration") && changed(p, "FrameGeneration")->to == "2X", "60 FPS on 144 Hz: two frames for each");
        check(changed(p, "FrameGeneration")->why.find("120") != std::string::npos && p.after.fpsLimit == 0 && !changed(p, "FpsLimit"), "its reason gives the sum; no limit where the game does not outrun the screen");
        check(p.after.lowLatency && changed(p, "LowLatency"), "lower delay goes with frame generation");
        check(wellFormed(p) && settles(pc(144), game, played(60, 144), p, Goal::Balanced), "every change has its reason, and taking the proposal leaves nothing to propose");
        check(p.basis.find("60 FPS") != std::string::npos && p.basis.find("3840 x 2160") != std::string::npos && p.basis.find("144 Hz") != std::string::npos, "what it goes by is said");
    }
    {
        const Plan three = optimise(pc(144), game, played(48, 144), fresh, Goal::Balanced);
        check(three.after.fgMultiplier == 3 && three.after.fpsLimit == 0, "48 FPS on 144 Hz: three for each");
        const Plan lower = optimise(pc(144), game, played(48, 144), fresh, Goal::LowerDelay);
        check(lower.after.fgMultiplier == 2 && changed(lower, "FrameGeneration")->why.find("least delay") != std::string::npos, "for the least delay: never more than two");
    }
    {
        const Plan slow = optimise(pc(144), game, played(36, 144), fresh, Goal::Balanced);
        check(slow.after.fgMultiplier == 1 && !changed(slow, "FrameGeneration") && advises(slow, "lower its own graphics options"), "36 FPS: not turned on, and the game's own options are named");
        Settings on = fresh;
        on.fgMultiplier = 2;
        const Plan off = optimise(pc(144), game, played(36, 144), on, Goal::Balanced);
        check(off.after.fgMultiplier == 1 && changed(off, "FrameGeneration") && changed(off, "FrameGeneration")->to == "Off" && changed(off, "FrameGeneration")->why.find("40") != std::string::npos,
              "36 FPS with frame generation on: turned off, with the reason");
        const Plan quality = optimise(pc(144), game, played(36, 144), fresh, Goal::Quality);
        check(quality.after.fgMultiplier == 4 && !quality.after.lowLatency && wellFormed(quality), "the Quality goal turns it on all the same (and leaves the game's frame rate alone)");
        const Plan never = optimise(pc(144), game, played(25, 144), on, Goal::Quality);
        check(never.after.fgMultiplier == 1 && advises(never, "25 FPS"), "25 FPS: off whatever the goal");
    }
    {
        Settings on = fresh;
        on.fgMultiplier = 2;
        on.fpsLimit = 72;
        const Plan full = optimise(pc(144), game, played(140, 144), on, Goal::Balanced);
        check(full.after.fgMultiplier == 1 && changed(full, "FrameGeneration")->why.find("already") != std::string::npos, "the game fills the screen itself: off");
        check(full.after.fpsLimit == 0 && changed(full, "FpsLimit") && changed(full, "FpsLimit")->to == "Off", "a limit that was there for frame generation goes with it");
        check(!full.after.lowLatency && settles(pc(144), game, played(140, 144), full, Goal::Balanced), "no lower delay without frame generation; settled");
    }
    {
        // A little above half the screen's rate: held at half.
        const Plan p = optimise(pc(144), game, played(80, 144), fresh, Goal::Balanced);
        check(p.after.fgMultiplier == 2 && p.after.fgMode == 0 && p.after.fpsLimit == 72 && changed(p, "FpsLimit") && changed(p, "FpsLimit")->to == "72 FPS", "80 FPS on 144 Hz: held at 72, two for each");
        check(wellFormed(p) && settles(pc(144), game, played(80, 144), p, Goal::Balanced), "well formed and settled");
        const Plan lower = optimise(pc(144), game, played(80, 144), fresh, Goal::LowerDelay);
        check(lower.after.fgMultiplier == 1 && lower.changes.empty(), "for the least delay it stays off there");
        // Well above half: adaptive.
        Settings limited = fresh;
        limited.fpsLimit = 100;
        const Plan a = optimise(pc(144), game, played(110, 144), limited, Goal::Balanced);
        check(a.after.fgMultiplier == 4 && a.after.fgMode == 1 && a.after.fgTarget == 0 && changed(a, "FrameGeneration")->to == "Adaptive, the screen's rate", "110 FPS on 144 Hz: adaptive");
        check(a.after.fpsLimit == 0 && changed(a, "FpsLimit"), "and no limit under adaptive");
        check(settles(pc(144), game, played(110, 144), a, Goal::Balanced), "settled");
        const Plan sixty = optimise(pc(100, 1920, 1080), game, played(60, 100, 1920, 1080), fresh, Goal::Balanced);
        check(sixty.after.fgMultiplier == 2 && sixty.after.fpsLimit == 50, "60 FPS on 100 Hz: held at 50");
        const Plan band = optimise(pc(144), game, played(74, 144), fresh, Goal::Balanced);
        check(band.after.fgMultiplier == 2 && band.after.fpsLimit == 72, "74 FPS on 144 Hz: two for each, held at 72 so that every frame is as long as the next");
        const Plan fast = optimise(pc(240, 2560, 1440), game, played(100, 240, 2560, 1440), fresh, Goal::Balanced);
        check(fast.after.fgMultiplier == 2 && fast.after.fpsLimit == 0, "100 FPS on 240 Hz: two for each, nothing to hold");
    }
    {
        // What making the frames costs, measured.
        session_report::Report r = played(48, 144);
        r.multiplier = 2;
        r.fgMs = 9.0f;
        const Plan p = optimise(pc(144), game, r, fresh, Goal::Balanced);
        check(p.after.fgMultiplier == 2 && advises(p, "Making the frames takes about 9.0 ms"), "three would fit the screen, but making them costs too much here: two, and the cost is said");
        r.fgMs = 1.5f;
        const Plan cheap = optimise(pc(144), game, r, fresh, Goal::Balanced);
        check(cheap.after.fgMultiplier == 3 && !advises(cheap, "Making the frames"), "where making them is cheap, three");
    }
    {
        // Slow moments are said.
        session_report::Report r = played(45, 144);
        r.gameFpsLow = 33;
        const Plan p = optimise(pc(144), game, r, fresh, Goal::Balanced);
        check(p.after.fgMultiplier == 3 && changed(p, "FrameGeneration")->why.find("33 FPS") != std::string::npos && p.basis.find("slow moments: 33") != std::string::npos, "slow moments are named in the reason and in what it goes by");
    }
    {
        Game d3d11;
        d3d11.direct3d11 = true;
        Settings noDepth = fresh;
        noDepth.useDepth = false;
        const Plan p = optimise(pc(144), d3d11, played(60, 144), noDepth, Goal::Balanced);
        check(p.after.useDepth && changed(p, "UseDepth"), "a Direct3D 11 game: its depth is used");
        const Plan other = optimise(pc(144), game, played(60, 144), noDepth, Goal::Balanced);
        check(!other.after.useDepth && !changed(other, "UseDepth"), "left alone where there is no depth to use");
    }

    // ---- AI picture enhancement
    {
        Settings on = fresh;
        on.enhance = true;
        on.enhanceSize = 2;
        session_report::Report r = played(70, 144);
        r.enhanceRan = true;
        r.enhanceMs = 9.3f;
        r.modelWidth = 3840;
        r.modelHeight = 2160;
        const Plan p = optimise(pc(144), game, r, on, Goal::Balanced);
        check(p.after.enhance && p.after.enhanceSize == 1 && changed(p, "EnhanceSize") && changed(p, "EnhanceSize")->why.find("9.3 ms") != std::string::npos,
              "the model at a 4K game's own size took 9.3 ms of 14.3: one size down, about 4 ms");
        check(wellFormed(p) && settles(pc(144), game, r, p, Goal::Balanced), "well formed and settled");
        session_report::Report fast = r;
        fast.gameFps = 200;
        fast.gameFpsLow = 180;
        const Plan smallest = optimise(pc(240), game, fast, on, Goal::Balanced);
        check(smallest.after.enhance && smallest.after.enhanceSize == 0 && advises(smallest, "even at its smallest size"), "a game at 200 FPS: the smallest size, kept on because it was turned on, and its cost said");
        session_report::Report heavy = fast;
        heavy.enhanceMs = 20.0f;
        const Plan off = optimise(pc(240), game, heavy, on, Goal::Balanced);
        check(!off.after.enhance && changed(off, "AIPictureEnhancement") && changed(off, "AIPictureEnhancement")->why.find("costs more than it gives") != std::string::npos,
              "where even the smallest size takes more than the game's own frame: off");
        const Plan lower = optimise(pc(144), game, r, on, Goal::LowerDelay);
        check(!lower.after.enhance && changed(lower, "AIPictureEnhancement"), "for the least delay it is off");
    }
    {
        Settings on = fresh;
        on.enhance = true;
        const Plan amd = optimise(pc(144, 3840, 2160, 0), game, played(70, 144), on, Goal::Balanced);
        check(!amd.after.enhance && changed(amd, "AIPictureEnhancement")->why.find("NVIDIA RTX") != std::string::npos, "not an NVIDIA RTX card: off, with the reason");
        Game old;
        old.x64 = false;
        const Plan inOld = optimise(pc(144), old, played(70, 144), on, Goal::Balanced);
        check(!inOld.after.enhance && changed(inOld, "AIPictureEnhancement")->why.find("64-bit") != std::string::npos, "a 32-bit game: off, with the reason");
        session_report::Report hdr = played(70, 144);
        hdr.gameHdr = true;
        const Plan inHdr = optimise(pc(144), game, hdr, on, Goal::Balanced);
        check(!inHdr.after.enhance && changed(inHdr, "AIPictureEnhancement")->why.find("HDR") != std::string::npos, "a game that draws in HDR: off, with the reason");
        // Not measured: the one thing known without measuring.
        on.enhanceSize = 2;
        const Plan unmeasured = optimise(pc(144), game, played(70, 144), on, Goal::Balanced);
        check(unmeasured.after.enhance && unmeasured.after.enhanceSize == 0 && changed(unmeasured, "EnhanceSize")->why.find("4 times") != std::string::npos,
              "on at a 4K game's own size, never measured: \"Up to 1080p\", a quarter of the work");
        on.enhanceSize = 2;
        const Plan fullHd = optimise(pc(144, 1920, 1080), game, played(70, 144, 1920, 1080), on, Goal::Balanced);
        check(fullHd.after.enhanceSize == 2 && !changed(fullHd, "EnhanceSize"), "at 1080p the game's own size is no more work: left alone");
        const Plan never = optimise(pc(144), game, played(70, 144), fresh, Goal::Quality);
        check(!never.after.enhance && !changed(never, "AIPictureEnhancement") && advises(never, "AI picture enhancement is off"), "never turned on unasked; the Quality goal says that it could be");
        const Plan quiet = optimise(pc(144), game, played(70, 144), fresh, Goal::Balanced);
        check(!advises(quiet, "AI picture enhancement is off"), "and the Balanced goal does not bring it up");
    }

    // ---- Native HDR
    {
        session_report::Report r = played(60, 144);
        r.displayHdr = true;
        r.displayPeak = 1000;
        const Plan quality = optimise(pc(144, 3840, 2160, 50, true), game, r, fresh, Goal::Quality);
        check(quality.after.hdr && changed(quality, "NativeHDR") && changed(quality, "NativeHDR")->to == "On", "an SDR game on a screen in HDR, Quality goal: on");
        const Plan balanced = optimise(pc(144, 3840, 2160, 50, true), game, r, fresh, Goal::Balanced);
        check(!balanced.after.hdr && advises(balanced, "matter of taste"), "Balanced goal: left to the person, and said");
        Settings on = fresh;
        on.hdr = true;
        session_report::Report own = r;
        own.gameHdr = true;
        const Plan gameHdr = optimise(pc(144, 3840, 2160, 50, true), game, own, on, Goal::Quality);
        check(!gameHdr.after.hdr && changed(gameHdr, "NativeHDR")->why.find("draws in HDR itself") != std::string::npos, "a game that draws in HDR itself: off");
        session_report::Report sdrScreen = played(60, 144);
        const Plan noHdr = optimise(pc(144), game, sdrScreen, on, Goal::Quality);
        check(!noHdr.after.hdr && changed(noHdr, "NativeHDR")->why.find("Use HDR") != std::string::npos, "the screen is not in HDR: off, with the reason");
        Pc capable = pc(144);
        capable.peakNits = 1000;
        const Plan hint = optimise(capable, game, sdrScreen, fresh, Goal::Balanced);
        check(advises(hint, "1000 nits"), "a screen that says it is bright with \"Use HDR\" off: said");
    }

    // ---- What only the game's own options can change
    {
        session_report::Report r = played(34, 144);
        r.ownDlss = true;
        r.ownFrameGen = true;
        Settings on = fresh;
        on.fgMultiplier = 2;
        const Plan p = optimise(pc(144), game, r, on, Goal::Quality);
        check(advises(p, "DLSS in the game's options") && advises(p, "frame generation of its own"), "a slow game with DLSS and frame generation of its own: both are named");
        session_report::Report lowRes = played(60, 144, 1920, 1080);
        lowRes.fullscreen = true;
        const Plan size = optimise(pc(144), game, lowRes, fresh, Goal::Balanced);
        check(advises(size, "1920 x 1080 on a 3840 x 2160 screen"), "a game in full screen below the screen's size: said");
    }

    // ---- Without a session: by the hardware alone, and it says so
    {
        const Plan p = optimise(pc(144), game, session_report::Report{}, fresh, Goal::Balanced);
        check(!p.measured && p.basis.find("hardware alone") != std::string::npos && p.basis.find("optimise again") != std::string::npos, "it says that it goes by the hardware, and what to do about it");
        check(p.after.fgMultiplier == 4 && p.after.fgMode == 1 && changed(p, "FrameGeneration")->to == "Adaptive, the screen's rate" && changed(p, "FrameGeneration")->why.find("A start") != std::string::npos,
              "a 144 Hz screen: adaptive as a start");
        check(wellFormed(p) && settles(pc(144), game, session_report::Report{}, p, Goal::Balanced), "well formed and settled");
        const Plan sixty = optimise(pc(60, 1920, 1080), game, session_report::Report{}, fresh, Goal::Balanced);
        check(sixty.after.fgMultiplier == 1 && !changed(sixty, "FrameGeneration"), "a 60 Hz screen: nothing is turned on blind");
        const Plan lower = optimise(pc(144), game, session_report::Report{}, fresh, Goal::LowerDelay);
        check(lower.after.fgMultiplier == 1 && lower.changes.empty(), "for the least delay: nothing");
        Settings four = fresh;
        four.fgMultiplier = 4;
        const Plan two = optimise(pc(60, 1920, 1080), game, session_report::Report{}, four, Goal::Balanced);
        check(two.after.fgMultiplier == 2 && changed(two, "FrameGeneration")->to == "2X", "four for each on a 60 Hz screen: two");
        session_report::Report moment = played(60, 144);
        moment.seconds = 30;
        const Plan brief = optimise(pc(144), game, moment, fresh, Goal::Balanced);
        check(!brief.measured && brief.basis.find("hardware alone") != std::string::npos, "a session of half a minute is not gone by");
        const Plan unknown = optimise(Pc{}, game, session_report::Report{}, fresh, Goal::Quality);
        check(unknown.changes.empty() && !unknown.basis.empty(), "a PC nothing is known of: nothing is proposed");
        const Plan hdrScreen = optimise(pc(144, 3840, 2160, 50, true), game, session_report::Report{}, fresh, Goal::Quality);
        check(hdrScreen.after.hdr && changed(hdrScreen, "NativeHDR"), "a screen in HDR, Quality goal: Native HDR on");
    }

    // ---- Many games, screens and goals: always well formed, always settled, never a setting out of range
    {
        int bad = 0;
        const float rates[] = {12, 24, 29, 30, 31, 39, 40, 41, 47, 55, 59, 60, 61, 72, 75, 89, 90, 100, 119, 120, 131, 143, 144, 165, 200, 239, 240, 300, 480};
        const float screens[] = {50, 59.94f, 60, 75, 100, 120, 143.98f, 144, 165, 240, 360};
        for (float hz : screens)
            for (float fps : rates)
                for (int g = 0; g < 3; ++g)
                    for (int start = 0; start < 4; ++start) {
                        Settings now;
                        now.fgMultiplier = start == 0 ? 1 : start + 1;
                        now.fpsLimit = start == 2 ? 60 : 0;
                        now.enhance = start == 3;
                        now.enhanceSize = start == 3 ? 2 : 0;
                        now.hdr = start == 1;
                        session_report::Report r = played(fps, hz);
                        r.multiplier = start == 0 ? 1 : start + 1;
                        r.fgMs = start == 0 ? 0.0f : 2.0f * float(start);
                        r.enhanceRan = start == 3;
                        r.enhanceMs = 6.0f;
                        r.modelWidth = 3840;
                        r.modelHeight = 2160;
                        const Pc p = pc(hz, 3840, 2160, g == 0 ? 0 : 40, start == 1);
                        const Plan plan = optimise(p, Game{}, r, now, Goal(g));
                        const Settings& a = plan.after;
                        const bool inRange = a.fgMultiplier >= 1 && a.fgMultiplier <= 4 && a.fpsLimit >= 0 && a.fpsLimit <= 1000 && a.enhanceSize >= 0 && a.enhanceSize <= 2 && (a.fgMode == 0 || a.fgMode == 1);
                        // Never frames from a game below 30, and never more shown than the screen has room for.
                        const bool sane = !(fps < kFramesNeverBelow && a.fgMultiplier > 1) && !(a.fgMultiplier > 1 && a.fgMode == 0 && fps * float(a.fgMultiplier) > hz * 1.3f && a.fpsLimit == 0);
                        if (!wellFormed(plan) || !inRange || !sane || !settles(p, Game{}, r, plan, Goal(g))) {
                            if (++bad <= 5) std::printf("  at %.2f FPS on %.2f Hz, goal %d, start %d: frames %d mode %d limit %d\n", double(fps), double(hz), g, start, a.fgMultiplier, a.fgMode, a.fpsLimit);
                        }
                    }
        check(bad == 0, "over 3800 combinations of game, screen, goal and starting point: well formed, in range, sane and settled");
    }

    std::printf("%d checks\n", checks);
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
