// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// "Optimise this game": PushFPS Native's settings for one game on one PC, worked out from what is known
// of the PC, the game and the game's last session (tested on its own: tests/unit/OptimizerTests.cpp).
//
// A graphics card maker's app does this from its own laboratory: it has run each game it supports on
// each of its cards and hands out the result. PushFPS Native has no laboratory and downloads nobody's
// numbers. It has something a maker's app has not: it sits inside the game on this very PC, so it knows
// the frame rate the game really reaches here and what each of its own parts really costs on this card
// (src/core/SessionReport.h). So the first time, with no session yet, it goes by the hardware and says
// so; after the game has been played once it goes by what was measured.
//
// What it proposes is a list of changes, each with the value now, the value proposed and the reason in
// words, and nothing is changed until the person says so. It changes PushFPS Native's settings only. What
// would have to change in the game's own options (its graphics quality, its own upscaler) is said as
// advice: a game's options file is the game's, and is not written by guesswork.
//
// Never promised: a frame rate. Frame generation does not make a game run faster; it shows frames in
// between, and the rules below hold it back where that would do more harm than good.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "SessionReport.h"
#include "Settings.h"

namespace pfn::optimize {

enum class Goal { LowerDelay = 0, Balanced = 1, Quality = 2 };

// The PC, as the app reads it (launcher/Hardware.cpp). Anything not known is 0, empty or false.
struct Pc {
    std::string card;            // the graphics card's name as Windows gives it
    unsigned vendor = 0;         // 0x10DE NVIDIA, 0x1002 AMD, 0x8086 Intel
    unsigned memoryMb = 0;       // the card's own memory
    int rtxGeneration = 0;       // 20, 30, 40, 50 for an NVIDIA RTX card; 0 otherwise
    std::string processor;       // its name
    int threads = 0;             // logical processors
    unsigned ramMb = 0;
    unsigned screenWidth = 0, screenHeight = 0;
    float refreshHz = 0;
    bool hdrOn = false;          // "Use HDR" is on in Windows for the main screen
    float peakNits = 0;          // the screen's peak, as it says
};

// The game, as the app's scan knows it.
struct Game {
    bool x64 = true;
    bool direct3d11 = false;     // the game's depth can be used (Direct3D 11 only)
    std::string api;             // for people
};

struct Change {
    std::string key;             // which setting (the settings file's own name for it)
    std::string label;           // for people
    std::string from, to;        // the value now and the one proposed, in words
    std::string why;
};

struct Plan {
    Settings after;                    // the settings with every change made
    std::vector<Change> changes;       // only what differs from now
    std::vector<std::string> advice;   // what the game's own options, or Windows, would have to change
    std::string basis;                 // what it goes by, in one sentence
    bool measured = false;             // it goes by a session; false: by the hardware alone
};

// ---- The numbers the rules stand on ---------------------------------------------------------------------------

constexpr unsigned kSessionEnough = 60;       // a session shorter than this is not gone by
constexpr float kFramesNeedAtLeast = 40.0f;   // below this, frames made in between show their faults and the delay is felt
constexpr float kFramesNeverBelow = 30.0f;    // below this, none are made whatever the goal
constexpr float kFillsScreen = 0.92f;         // the game reaches this share of the screen's rate: nothing to add
constexpr float kHoldWithin = 1.25f;          // up to this much above half the screen's rate, the game is held at half (2X fills the screen evenly)
constexpr float kMakingMayTake = 0.35f;       // of one game frame's time, for all frames made for it
constexpr float kModelMayTake[3] = {0.0f, 0.30f, 0.50f};      // of one game frame's time, by goal

namespace detail {

inline std::string whole(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.0f", double(v));
    return b;
}
inline std::string oneDecimal(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f", double(v));
    return b;
}
inline const char* onOff(bool v) { return v ? "On" : "Off"; }

inline std::string framesText(const Settings& s) {
    if (s.fgMultiplier <= 1) return "Off";
    if (s.fgMode == 1) return s.fgTarget >= 30 ? "Adaptive, " + std::to_string(s.fgTarget) + " FPS" : "Adaptive, the screen's rate";
    return std::to_string(s.fgMultiplier) + "X";
}
inline std::string limitText(int fps) { return fps <= 0 ? "Off" : std::to_string(fps) + " FPS"; }
inline const char* sizeText(int policy) { return policy <= 0 ? "Up to 1080p" : policy == 1 ? "Up to 1440p" : "The game's own size"; }

// The pixels the model works on at a size policy, for a picture of w x h.
inline double modelPixels(unsigned w, unsigned h, int policy) {
    const enhance::Size m = enhance::modelSize(w, h, policy);
    return double(m.w) * double(m.h);
}

}  // namespace detail

// How many frames can be shown for each of the game's at `base` frames a second on a screen of `hz`: the
// most (2 to 4) that the screen can show, 1 when the screen cannot show two.
inline int multiplierFor(float base, float hz) {
    if (!(base > 0) || !(hz > 0)) return 1;
    const int m = int(std::floor(double(hz) * 1.03 / double(base)));
    return std::clamp(m, 1, 4);
}

inline Plan optimise(const Pc& pc, const Game& game, const session_report::Report& session, const Settings& now, Goal goal) {
    using namespace detail;
    Plan p;
    p.after = now;
    Settings& s = p.after;
    const int g = std::clamp(int(goal), 0, 2);
    const bool measured = session.have() && session.seconds >= kSessionEnough && session.gameFps >= 1.0f;
    p.measured = measured;

    // The screen: the one the game was shown on when that is known, else the PC's main one.
    const float hz = measured && session.refreshHz >= 20.0f ? session.refreshHz : pc.refreshHz >= 20.0f ? pc.refreshHz : 0.0f;
    const unsigned gameHeight = measured ? session.height : pc.screenHeight;
    const unsigned gameWidth = measured ? session.width : pc.screenWidth;
    const float base = measured ? session.gameFps : 0.0f;
    const float low = measured ? session.gameFpsLow : 0.0f;
    const float frameMs = base > 0 ? 1000.0f / base : 0.0f;

    if (measured) {
        p.basis = "From this game's last session on this PC (" + session_report::lasted(session.seconds) + "): the game itself ran at " + whole(base) + " FPS";
        if (low > 0 && low < base * 0.9f) p.basis += " (slow moments: " + whole(low) + ")";
        p.basis += " at " + std::to_string(session.width) + " x " + std::to_string(session.height);
        if (hz > 0) p.basis += " on a " + whole(hz) + " Hz screen";
        p.basis += ".";
    } else {
        p.basis = "From this PC's hardware alone";
        if (!pc.card.empty()) p.basis += " (" + pc.card + (hz > 0 ? ", a " + whole(hz) + " Hz screen" : "") + ")";
        p.basis += ": this game has not been played with PushFPS Native yet, or only for a moment. Play it for a few minutes and optimise again: "
                   "the proposal then goes by the frame rate the game really reaches here and by what each feature costs on this card.";
    }

    auto change = [&](const char* key, const char* label, const std::string& from, const std::string& to, const std::string& why) {
        if (from == to) return;
        p.changes.push_back(Change{key, label, from, to, why});
    };

    // ---- Frame generation -----------------------------------------------------------------------------------------
    // The game's own frame rate held at `held` (0: not held): where a limit is part of the proposal.
    int held = -1;      // -1: the limit is not this block's to decide
    std::string heldWhy;
    {
        const std::string before = framesText(now);
        std::string why;
        if (measured && hz > 0) {
            const int half = int(std::lround(double(hz) / 2.0));
            if (base < kFramesNeverBelow) {
                s.fgMultiplier = 1;
                why = "The game itself runs at " + whole(base) + " FPS here. Below about " + whole(kFramesNeverBelow) +
                      ", frames made in between show their faults and the game feels late: it needs more of its own frames first.";
            } else if (base >= hz * kFillsScreen) {
                s.fgMultiplier = 1;
                why = "The game already runs at " + whole(base) + " FPS on a " + whole(hz) + " Hz screen: there is no room to show frames in between, and making them would only add delay.";
            } else if (base < kFramesNeedAtLeast && goal != Goal::Quality) {
                s.fgMultiplier = 1;
                why = "The game itself runs at " + whole(base) + " FPS here. Frame generation suits games that already hold " + whole(kFramesNeedAtLeast) +
                      " or more; below that the delay is felt" + (goal == Goal::Balanced ? " (the Quality goal turns it on all the same)." : ".");
            } else {
                int m = multiplierFor(base, hz);
                if (m < 2 && goal == Goal::LowerDelay) {
                    s.fgMultiplier = 1;
                    why = "The game runs at " + whole(base) + " FPS, more than half of the screen's " + whole(hz) + " Hz: little would be gained, and the goal is the least delay.";
                } else if (m < 2 && base <= float(half) * kHoldWithin) {
                    // A little above half the screen's rate: held at half, two frames for each fill the screen evenly.
                    s.fgMultiplier = 2;
                    s.fgMode = 0;
                    held = half;
                    why = "The game runs at " + whole(base) + " FPS, a little above half of the screen's " + whole(hz) + " Hz. Held at " + std::to_string(half) +
                          ", two frames for each of the game's fill the screen evenly.";
                    heldWhy = "Half of the screen's " + whole(hz) + " Hz: with two frames shown for each of the game's, every shown frame is as long as the next.";
                } else if (m < 2) {
                    // Well between a half and all of the screen's rate: no whole number of frames fits.
                    s.fgMultiplier = 4;
                    s.fgMode = 1;
                    s.fgTarget = 0;
                    held = 0;
                    why = "The game runs at " + whole(base) + " FPS, between a half and all of the screen's " + whole(hz) +
                          " Hz: no whole number of frames fits. Adaptive makes each shown frame for its own moment and fills the screen's rate.";
                    heldWhy = "Adaptive follows the game's own frame rate: a limit would only take frames away.";
                } else {
                    if (goal == Goal::LowerDelay) m = 2;
                    // What making the frames costs here, when the session measured it: all of a pair's frames
                    // have to fit into a share of the game's own frame time.
                    float making = 0;
                    if (session.fgMs > 0 && session.multiplier >= 2) {
                        const float perFrame = session.fgMs / float(session.multiplier - 1);
                        while (m > 2 && perFrame * float(m - 1) > frameMs * kMakingMayTake) --m;
                        making = perFrame * float(m - 1);
                    }
                    s.fgMultiplier = m;
                    s.fgMode = 0;
                    why = whole(base) + " FPS from the game, times " + std::to_string(m) + ", is " + whole(base * float(m)) + " on a " + whole(hz) + " Hz screen";
                    why += goal == Goal::LowerDelay ? ": two frames for each of the game's is the least delay frame generation has." : ": the most the screen can show.";
                    if (low > 0 && low < kFramesNeedAtLeast) why += " In slow moments the game drops to " + whole(low) + " FPS: faults can show there.";
                    if (making > frameMs * kMakingMayTake)
                        p.advice.push_back("Making the frames takes about " + oneDecimal(making) + " ms of the " + oneDecimal(frameMs) +
                                           " ms the game takes for a frame on this card: the game's own frame rate is lower with frame generation on.");
                    // Held where the screen's rate is a whole number of the game's frames, when the game would outrun it.
                    const int even = int(std::lround(double(hz) / double(m)));
                    if (even >= 20 && base > float(even) * 1.02f) {
                        held = even;
                        heldWhy = "The game can run faster than " + std::to_string(even) + " FPS here, and " + std::to_string(even) + " times " + std::to_string(m) +
                                  " is the screen's rate: held there, every shown frame is as long as the next.";
                    } else if (now.fpsLimit > 0 && float(now.fpsLimit) < base * 0.9f && now.fpsLimit < even) {
                        held = 0;
                        heldWhy = "The limit holds the game below what it reaches and below what the screen can show with frames in between.";
                    }
                }
            }
            // A limit that was there for frame generation goes with it.
            if (s.fgMultiplier <= 1 && now.fgMultiplier > 1 && now.fpsLimit > 0 && float(now.fpsLimit) < hz * 0.9f) {
                held = 0;
                heldWhy = "The limit was there for frame generation, which this proposal turns off.";
            }
        } else if (!measured) {
            if (now.fgMultiplier > 1 && now.fgMode == 0 && hz > 0 && hz < 100.0f && now.fgMultiplier > 2) {
                s.fgMultiplier = 2;
                why = "On a " + whole(hz) + " Hz screen more than two frames for each of the game's can only be shown when the game runs below " + whole(hz / 3.0f) + " FPS, which is too slow for frame generation.";
            } else if (now.fgMultiplier <= 1 && goal != Goal::LowerDelay && hz >= 100.0f) {
                // A start, until the game's own frame rate is known: adaptive shows what the screen can,
                // whatever the game reaches, and makes no frame when the game fills the screen itself.
                s.fgMultiplier = 4;
                s.fgMode = 1;
                s.fgTarget = 0;
                why = "A start for a " + whole(hz) + " Hz screen, until this game's own frame rate is known: adaptive shows as many frames as the screen can, whatever the game reaches, and none "
                      "when the game fills the screen by itself. After a session this becomes a proposal for this game.";
            }
        }
        change("FrameGeneration", "Frame generation", before, framesText(s), why);
    }
    if (held >= 0 && held != now.fpsLimit) {
        s.fpsLimit = held;
        change("FpsLimit", "Frame rate limit for the game", limitText(now.fpsLimit), limitText(held), heldWhy);
    }

    // Lower delay goes with frame generation, which adds some (not for the Quality goal, where the game's own
    // frame rate comes first).
    if (s.fgMultiplier > 1 && !now.lowLatency && goal != Goal::Quality) {
        s.lowLatency = true;
        change("LowLatency", "Lower delay", "Off", "On",
               "Frame generation holds each of the game's frames back a little; with this the game starts its next frame only when the card is ready for it, which takes some of that delay away again.");
    }
    // The game's depth, where there is one to use.
    if (s.fgMultiplier > 1 && game.direct3d11 && !now.useDepth) {
        s.useDepth = true;
        change("UseDepth", "Use the game's depth", "Off", "On", "A Direct3D 11 game: with its depth, what is nearer stays in front where two motions meet.");
    }

    // ---- AI picture enhancement -------------------------------------------------------------------------------------
    {
        const bool can = game.x64 && pc.rtxGeneration >= 20;
        const bool gameDrawsHdr = measured && session.gameHdr;
        if (now.enhance && !can) {
            s.enhance = false;
            change("AIPictureEnhancement", "AI picture enhancement", "On", "Off",
                   !game.x64 ? "It runs in 64-bit games only, and this one is a 32-bit game." : "Its model runs on NVIDIA RTX cards only; this PC's card is not one PushFPS Native knows as such.");
        } else if (now.enhance && gameDrawsHdr) {
            s.enhance = false;
            change("AIPictureEnhancement", "AI picture enhancement", "On", "Off", "The game draws in HDR itself; the model works on SDR pictures, so it does not run there.");
        } else if (now.enhance && goal == Goal::LowerDelay) {
            s.enhance = false;
            change("AIPictureEnhancement", "AI picture enhancement", "On", "Off", "Every frame waits for the model's answer. For the least delay it is off.");
        } else if (now.enhance && measured && session.enhanceRan && session.enhanceMs > 0 && session.modelHeight > 0 && frameMs > 0) {
            // What it cost, measured: kept within a share of the game's own frame time, by working at a smaller size.
            const float may = frameMs * kModelMayTake[g];
            const double pixelsThen = double(session.modelWidth) * double(session.modelHeight);
            int size = now.enhanceSize;
            float cost = session.enhanceMs;
            // The cost at another size, taken as growing with the pixels the model works on.
            auto costAt = [&](int policy) { return pixelsThen > 0 ? float(double(session.enhanceMs) * modelPixels(gameWidth, gameHeight, policy) / pixelsThen) : session.enhanceMs; };
            cost = costAt(size);
            while (size > 0 && cost > may) {
                --size;
                cost = costAt(size);
            }
            if (size != now.enhanceSize) {
                s.enhanceSize = size;
                change("EnhanceSize", "AI picture enhancement: the model works at", sizeText(now.enhanceSize), sizeText(size),
                       "In the last session each frame waited " + oneDecimal(session.enhanceMs) + " ms for the model, of the " + oneDecimal(frameMs) +
                           " ms the game takes for a frame. At this size it is about " + oneDecimal(cost) + " ms; the picture stays as sharp, because the model's change is laid over the full-size picture.");
            }
            if (cost > may && size == 0) {
                if (goal == Goal::Balanced && cost > frameMs * 0.6f) {
                    s.enhance = false;
                    change("AIPictureEnhancement", "AI picture enhancement", "On", "Off",
                           "Even at its smallest size the model takes about " + oneDecimal(cost) + " ms of the game's " + oneDecimal(frameMs) + " ms for a frame on this card: it costs more than it gives here.");
                } else {
                    p.advice.push_back("AI picture enhancement takes about " + oneDecimal(cost) + " ms a frame here even at its smallest size. It stays on because you turned it on; the game's own frame rate is lower with it.");
                }
            }
        } else if (now.enhance && now.enhanceSize == 2 && gameHeight > 1440) {
            // Not measured (it did not run in the session, or there is none): the one thing known without measuring.
            s.enhanceSize = 0;
            change("EnhanceSize", "AI picture enhancement: the model works at", sizeText(2), sizeText(0),
                   "At " + std::to_string(gameWidth) + " x " + std::to_string(gameHeight) + " the model's work at the game's own size is about " +
                       whole(float(modelPixels(gameWidth, gameHeight, 2) / std::max(1.0, modelPixels(gameWidth, gameHeight, 0)))) +
                       " times that of \"Up to 1080p\", for a picture that is no sharper: its change is laid over the full-size picture either way.");
        }
        if (!now.enhance && can && !gameDrawsHdr && goal == Goal::Quality)
            p.advice.push_back("AI picture enhancement is off. This card can run it: turn it on in its card and play for a few minutes; optimising again then sizes it by what it really costs here.");
    }

    // ---- Native HDR ------------------------------------------------------------------------------------------------------
    {
        const bool screenHdr = measured ? session.displayHdr : pc.hdrOn;
        const bool gameDrawsHdr = measured && session.gameHdr;
        if (gameDrawsHdr && now.hdr) {
            s.hdr = false;
            change("NativeHDR", "Native HDR", "On", "Off", "The game draws in HDR itself: it is shown as it is.");
        } else if (!screenHdr && now.hdr) {
            s.hdr = false;
            change("NativeHDR", "Native HDR", "On", "Off", "\"Use HDR\" is off in Windows for this screen, so there is no HDR to show the game in.");
        } else if (screenHdr && !gameDrawsHdr && !now.hdr && goal == Goal::Quality) {
            s.hdr = true;
            change("NativeHDR", "Native HDR", "Off", "On",
                   measured ? "The screen is in HDR and the game draws in SDR: its mid tones stay where the game put them and its highlights get brighter, up to the screen's peak. It costs next to nothing."
                            : "The screen is in HDR: a game that draws in SDR is shown with brighter highlights, up to the screen's peak (a game that draws in HDR itself is shown as it is). It costs next to nothing.");
        } else if (screenHdr && !gameDrawsHdr && !now.hdr && goal == Goal::Balanced) {
            p.advice.push_back(measured ? "The screen is in HDR and this game draws in SDR. Native HDR can show it in HDR, with brighter highlights; it is a matter of taste, so it is left to you (the Quality goal turns it on)."
                                        : "This screen is in HDR. If the game has no HDR of its own, Native HDR can show it in HDR; it is a matter of taste, so it is left to you (the Quality goal turns it on).");
        }
        const float peak = measured && session.displayPeak > 0 ? session.displayPeak : pc.peakNits;
        if (!screenHdr && peak >= 600.0f)
            p.advice.push_back("This screen says it reaches " + whole(peak) + " nits, so it looks like an HDR screen with \"Use HDR\" off in Windows' display settings. With it on, Native HDR can show this game in HDR.");
    }

    // ---- What only the game's own options can change ----------------------------------------------------------------------
    if (measured) {
        if (base < kFramesNeedAtLeast) {
            std::string a = "The game itself runs at " + whole(base) + " FPS. To hold " + whole(kFramesNeedAtLeast) + " or more, lower its own graphics options a step";
            if (session.ownDlss || session.ownFsr || session.ownXess) {
                a += ", or turn on its own upscaler (";
                a += session.ownDlss ? "DLSS" : session.ownFsr ? "FSR" : "XeSS";
                a += " in the game's options) at Quality";
            }
            a += ": frame generation then has enough of the game's own frames to work from.";
            p.advice.push_back(a);
        }
        if (session.ownFrameGen && s.fgMultiplier > 1)
            p.advice.push_back("The game has frame generation of its own. If it is switched on in the game's options, use one of the two and not both: frames made from made frames add delay and faults.");
        if (pc.screenHeight > 0 && session.height > 0 && session.height < pc.screenHeight && session.fullscreen)
            p.advice.push_back("The game runs at " + std::to_string(session.width) + " x " + std::to_string(session.height) + " on a " + std::to_string(pc.screenWidth) + " x " +
                               std::to_string(pc.screenHeight) + " screen. If that is not on purpose, set the screen's own size in the game's options.");
    }

    s.clamp();
    return p;
}

inline const char* goalName(Goal g) { return g == Goal::LowerDelay ? "Lower delay" : g == Goal::Quality ? "Quality" : "Balanced"; }

}  // namespace pfn::optimize
