// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What a game ran at, measured from inside it (tested on its own: tests/unit/SessionTests.cpp).
//
// PushFPS Native sits inside the game, so it knows what no program outside does: the game's own frame
// rate, its size, whether it draws in HDR, the screen it is shown on, the card, and what PushFPS Native's
// own parts cost there. Once a second it takes a sample; every half minute and when the game closes it
// writes the summary of the session into its own data folder, beside the game's settings file. The app
// shows it on the game's page, and "Optimise this game" works from it (src/core/Optimizer.h).
//
// Nothing of it leaves the PC, and nothing in it says who plays: no path, no user name, no account. It is
// numbers, the card's and the screen's facts, and the names of a few libraries of the game's own.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace pfn::session_report {

constexpr int kRevision = 1;
constexpr unsigned kWorthKeeping = 20;      // a session of fewer measured seconds says too little: it replaces no older one

struct Report {
    int revision = 0;                // 0: there is none (or it could not be read)
    std::string version;             // PushFPS Native's
    unsigned long long when = 0;     // when it was written, seconds since 1970 (UTC)
    unsigned seconds = 0;            // measured seconds (the game was drawing)
    // The game
    std::string api;                 // "Direct3D 12", "Vulkan", ...
    unsigned width = 0, height = 0;  // the picture the game hands over
    bool gameHdr = false;            // the game itself draws in HDR
    bool fullscreen = false;
    float gameFps = 0;               // its own frame rate: the middle second of the session
    float gameFpsLow = 0;            // a slow second: nine in ten were faster
    // The screen it was shown on
    float refreshHz = 0;
    bool displayHdr = false;         // "Use HDR" is on in Windows for it
    float displayPeak = 0;           // nits, as the screen says
    // The card
    std::string card;                // its name as Windows gives it
    unsigned vendor = 0;             // PCI vendor: 0x10DE NVIDIA, 0x1002 AMD, 0x8086 Intel
    unsigned memoryMb = 0;           // its own memory
    // PushFPS Native's parts, as they ran
    int multiplier = 1;              // frame generation: what was in use most of the time (1: off)
    bool adaptive = false;
    float fgMs = 0;                  // the middle cost of making the frames of one pair, milliseconds; 0: it did not run
    float shownFps = 0;              // frames shown a second, the middle second
    bool enhanceRan = false;         // AI picture enhancement ran
    float enhanceMs = 0;             // the middle wait for the model's answer; 0: it did not run
    unsigned modelWidth = 0, modelHeight = 0;       // the size the model worked at
    bool hdrOn = false;              // Native HDR was shown
    // Libraries of the game's own that were loaded: the game has that upscaler or frame generation (whether
    // it is switched on in the game's options is the game's to know).
    bool ownDlss = false, ownFsr = false, ownXess = false, ownFrameGen = false;

    bool have() const { return revision >= 1 && seconds > 0; }
};

// ---- Collecting: one sample a second -------------------------------------------------------------------------

// The middle value and a low one of many samples, without keeping them: counted into steps.
template <size_t N> struct Steps {
    std::array<uint32_t, N> count{};
    uint64_t total = 0;
    float step = 1.0f;       // the width of one step
    void add(float v) {
        if (!(v >= 0)) return;      // also refuses NaN
        const size_t at = std::min<size_t>(N - 1, size_t(v / step));
        if (count[at] < 0xFFFFFFFFu) ++count[at];
        ++total;
    }
    // The value below which `share` of the samples lie (0.5: the middle one). The middle of its step.
    float at(float share) const {
        if (total == 0) return 0;
        const uint64_t want = std::min<uint64_t>(total - 1, uint64_t(double(total) * double(share)));
        uint64_t seen = 0;
        for (size_t k = 0; k < N; ++k) {
            seen += count[k];
            if (seen > want) return (float(k) + 0.5f) * step;
        }
        return (float(N) - 0.5f) * step;
    }
};

struct Sample {
    float gameFps = 0, shownFps = 0;
    bool fgRunning = false;
    int multiplier = 1;
    bool adaptive = false;
    float fgMs = 0;
    bool enhanceRunning = false;
    float enhanceMs = 0;
    unsigned modelWidth = 0, modelHeight = 0;
    bool hdrOn = false;
};

class Collector {
public:
    Collector() {
        gameFps_.step = 1.0f;
        shownFps_.step = 1.0f;
        fgMs_.step = 0.05f;
        enhanceMs_.step = 0.1f;
    }
    // One second of the game. A second in which the game drew next to nothing (a loading screen, the
    // game in the background) is not the game's frame rate and is left out.
    void second(const Sample& s) {
        if (!(s.gameFps >= 1.0f)) return;
        if (seconds_ < 0xFFFFFFFFu) ++seconds_;
        gameFps_.add(s.gameFps);
        shownFps_.add(s.shownFps);
        if (s.fgRunning && s.multiplier >= 2 && s.multiplier <= 4) {
            ++multiplierSeconds_[s.multiplier];
            if (s.adaptive) ++adaptiveSeconds_;
            if (s.fgMs > 0) fgMs_.add(s.fgMs);
        } else {
            ++multiplierSeconds_[1];
        }
        if (s.enhanceRunning) {
            ++enhanceSeconds_;
            if (s.enhanceMs > 0) enhanceMs_.add(s.enhanceMs);
            modelWidth_ = s.modelWidth;
            modelHeight_ = s.modelHeight;
        }
        if (s.hdrOn) ++hdrSeconds_;
    }
    unsigned seconds() const { return seconds_; }
    // The session so far, into the parts of `r` that are measured (the rest of `r` is the caller's: what the
    // game, the screen and the card are).
    void summarise(Report& r) const {
        r.revision = kRevision;
        r.seconds = seconds_;
        r.gameFps = gameFps_.at(0.5f);
        r.gameFpsLow = gameFps_.at(0.1f);
        r.shownFps = shownFps_.at(0.5f);
        int most = 1;
        for (int m = 2; m <= 4; ++m)
            if (multiplierSeconds_[m] > multiplierSeconds_[most]) most = m;
        r.multiplier = most;
        r.adaptive = most > 1 && adaptiveSeconds_ * 2 > multiplierSeconds_[2] + multiplierSeconds_[3] + multiplierSeconds_[4];
        r.fgMs = most > 1 ? fgMs_.at(0.5f) : 0.0f;
        // "Ran" when it ran for a tenth of the session or more: a moment of trying it out is not the session.
        r.enhanceRan = enhanceSeconds_ > 0 && enhanceSeconds_ * 10 >= seconds_;
        r.enhanceMs = r.enhanceRan ? enhanceMs_.at(0.5f) : 0.0f;
        r.modelWidth = r.enhanceRan ? modelWidth_ : 0;
        r.modelHeight = r.enhanceRan ? modelHeight_ : 0;
        r.hdrOn = hdrSeconds_ * 2 > seconds_;
    }

private:
    unsigned seconds_ = 0;
    Steps<1000> gameFps_, shownFps_;
    Steps<2000> fgMs_;           // to 100 ms in steps of 0.05
    Steps<2000> enhanceMs_;      // to 200 ms in steps of 0.1
    unsigned multiplierSeconds_[5] = {};
    unsigned adaptiveSeconds_ = 0, enhanceSeconds_ = 0, hdrSeconds_ = 0;
    unsigned modelWidth_ = 0, modelHeight_ = 0;
};

// ---- The file ------------------------------------------------------------------------------------------------------

namespace detail {

// One line of text for the file: no line breaks, no control characters, at most 120 bytes.
inline std::string oneLine(const std::string& v) {
    std::string out;
    for (unsigned char c : v) {
        if (out.size() >= 120) break;
        out += c < 0x20 || c == 0x7F ? ' ' : char(c);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// A number written with a point whatever the PC's language says a decimal mark is.
inline std::string number(float v, int decimals) {
    if (!(v >= 0) || v > 1.0e9f) v = 0;
    const long long scale = decimals == 2 ? 100 : decimals == 1 ? 10 : 1;
    const long long whole = static_cast<long long>(double(v) * double(scale) + 0.5);
    std::string s = std::to_string(whole / scale);
    if (decimals > 0) {
        std::string frac = std::to_string(whole % scale);
        while (int(frac.size()) < decimals) frac = "0" + frac;
        s += "." + frac;
    }
    return s;
}

inline bool readNumber(const std::string& v, float& out) {
    if (v.empty() || v.size() > 24) return false;
    double whole = 0, frac = 0, scale = 1;
    bool point = false, digit = false;
    for (char c : v) {
        if (c == '.' && !point) { point = true; continue; }
        if (c < '0' || c > '9') return false;
        digit = true;
        if (point) { scale /= 10; frac += (c - '0') * scale; }
        else whole = whole * 10 + (c - '0');
    }
    if (!digit || whole > 1.0e9) return false;
    out = float(whole + frac);
    return true;
}

inline bool readWhole(const std::string& v, unsigned long long& out, unsigned long long most) {
    if (v.empty() || v.size() > 20) return false;
    unsigned long long n = 0;
    for (char c : v) {
        if (c < '0' || c > '9') return false;
        const unsigned long long d = unsigned(c - '0');
        if (d > most || n > (most - d) / 10) return false;
        n = n * 10 + d;
    }
    out = n;
    return true;
}

}  // namespace detail

inline std::string write(const Report& r) {
    using detail::number;
    using detail::oneLine;
    std::string t = "; PushFPS Native: what this game ran at in its last session, measured inside the game.\n"
                    "; Read by the app (the game's page, \"Optimise this game\"). Nothing here leaves this PC.\n";
    auto line = [&](const char* key, const std::string& value) { t += std::string(key) + "=" + value + "\n"; };
    auto flag = [&](const char* key, bool value) { t += std::string(key) + (value ? "=1\n" : "=0\n"); };
    line("Revision", std::to_string(kRevision));
    line("Version", oneLine(r.version));
    line("Written", std::to_string(r.when));
    line("Seconds", std::to_string(r.seconds));
    line("Api", oneLine(r.api));
    line("Width", std::to_string(r.width));
    line("Height", std::to_string(r.height));
    flag("GameHdr", r.gameHdr);
    flag("Fullscreen", r.fullscreen);
    line("GameFps", number(r.gameFps, 1));
    line("GameFpsLow", number(r.gameFpsLow, 1));
    line("RefreshHz", number(r.refreshHz, 2));
    flag("DisplayHdr", r.displayHdr);
    line("DisplayPeak", number(r.displayPeak, 0));
    line("Card", oneLine(r.card));
    line("Vendor", std::to_string(r.vendor));
    line("MemoryMb", std::to_string(r.memoryMb));
    line("Multiplier", std::to_string(r.multiplier));
    flag("Adaptive", r.adaptive);
    line("FgMs", number(r.fgMs, 2));
    line("ShownFps", number(r.shownFps, 1));
    flag("EnhanceRan", r.enhanceRan);
    line("EnhanceMs", number(r.enhanceMs, 1));
    line("ModelWidth", std::to_string(r.modelWidth));
    line("ModelHeight", std::to_string(r.modelHeight));
    flag("NativeHdr", r.hdrOn);
    flag("OwnDlss", r.ownDlss);
    flag("OwnFsr", r.ownFsr);
    flag("OwnXess", r.ownXess);
    flag("OwnFrameGen", r.ownFrameGen);
    // The last line: a file without it was cut off, and is no report.
    t += "End=1\n";
    return t;
}

// What a file says. Anything that is not such a file gives a report with revision 0; a value that makes no
// sense is left at nothing rather than believed.
inline Report parse(const std::string& text) {
    Report r;
    if (text.size() > 64 * 1024) return r;
    int revision = 0;
    bool whole_ = false;      // its last line is there
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string l = text.substr(pos, end - pos);
        pos = end + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.empty() || l[0] == ';') continue;
        const size_t eq = l.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        const std::string k = l.substr(0, eq), v = l.substr(eq + 1);
        float f = 0;
        unsigned long long n = 0;
        auto whole = [&](unsigned long long most) { return detail::readWhole(v, n, most); };
        auto real = [&](float most) { return detail::readNumber(v, f) && f <= most; };
        auto yes = [&] { return v == "1"; };
        if (k == "Revision") { if (whole(1000)) revision = int(n); }
        else if (k == "Version") r.version = detail::oneLine(v);
        else if (k == "Written") { if (whole(0xFFFFFFFFFFull)) r.when = n; }
        else if (k == "Seconds") { if (whole(0xFFFFFFFFull)) r.seconds = unsigned(n); }
        else if (k == "Api") r.api = detail::oneLine(v);
        else if (k == "Width") { if (whole(65536)) r.width = unsigned(n); }
        else if (k == "Height") { if (whole(65536)) r.height = unsigned(n); }
        else if (k == "GameHdr") r.gameHdr = yes();
        else if (k == "Fullscreen") r.fullscreen = yes();
        else if (k == "GameFps") { if (real(100000.0f)) r.gameFps = f; }
        else if (k == "GameFpsLow") { if (real(100000.0f)) r.gameFpsLow = f; }
        else if (k == "RefreshHz") { if (real(2000.0f)) r.refreshHz = f; }
        else if (k == "DisplayHdr") r.displayHdr = yes();
        else if (k == "DisplayPeak") { if (real(100000.0f)) r.displayPeak = f; }
        else if (k == "Card") r.card = detail::oneLine(v);
        else if (k == "Vendor") { if (whole(0xFFFF)) r.vendor = unsigned(n); }
        else if (k == "MemoryMb") { if (whole(16 * 1024 * 1024)) r.memoryMb = unsigned(n); }
        else if (k == "Multiplier") { if (whole(4) && n >= 1) r.multiplier = int(n); }
        else if (k == "Adaptive") r.adaptive = yes();
        else if (k == "FgMs") { if (real(1000.0f)) r.fgMs = f; }
        else if (k == "ShownFps") { if (real(100000.0f)) r.shownFps = f; }
        else if (k == "EnhanceRan") r.enhanceRan = yes();
        else if (k == "EnhanceMs") { if (real(10000.0f)) r.enhanceMs = f; }
        else if (k == "ModelWidth") { if (whole(65536)) r.modelWidth = unsigned(n); }
        else if (k == "ModelHeight") { if (whole(65536)) r.modelHeight = unsigned(n); }
        else if (k == "NativeHdr") r.hdrOn = yes();
        else if (k == "OwnDlss") r.ownDlss = yes();
        else if (k == "OwnFsr") r.ownFsr = yes();
        else if (k == "OwnXess") r.ownXess = yes();
        else if (k == "OwnFrameGen") r.ownFrameGen = yes();
        else if (k == "End") whole_ = yes();
    }
    // A file of a later kind is read as far as this version knows its lines; one without a revision is no report.
    r.revision = revision >= 1 && whole_ ? revision : 0;
    if (r.revision == 0) r = Report{};
    return r;
}

// ---- The game's own upscaler and frame generation, by the libraries it loaded -----------------------------------
// File names only (lower case, without a folder). Loaded says the game has it, not that it is switched on.
inline bool isDlss(const std::string& n) { return n == "nvngx_dlss.dll" || n == "sl.dlss.dll"; }
inline bool isFsr(const std::string& n) {
    return n.rfind("amd_fidelityfx_", 0) == 0 || n.rfind("ffx_fsr", 0) == 0 || n == "ffx_backend_dx12_x64.dll" || n == "ffx_backend_vk_x64.dll";
}
inline bool isXess(const std::string& n) { return n == "libxess.dll" || n == "libxess_dx11.dll"; }
inline bool isFrameGen(const std::string& n) {
    return n == "nvngx_dlssg.dll" || n == "sl.dlss_g.dll" || n == "libxess_fg.dll" || n.rfind("amd_fidelityfx_framegeneration", 0) == 0 || n.rfind("ffx_frameinterpolation", 0) == 0;
}

// ---- For people ------------------------------------------------------------------------------------------------------

// How long ago, in words, for the app ("3 minutes ago", "yesterday", "12 days ago").
inline std::string ago(unsigned long long when, unsigned long long now) {
    if (when == 0 || now < when) return "at a time not known";
    const unsigned long long s = now - when;
    char b[48];
    if (s < 90) return "a moment ago";
    if (s < 3600 * 2) { std::snprintf(b, sizeof b, "%llu minutes ago", s / 60); return b; }
    if (s < 86400 * 2) { std::snprintf(b, sizeof b, "%llu hours ago", s / 3600); return b; }
    std::snprintf(b, sizeof b, "%llu days ago", s / 86400);
    return b;
}

// How long, in words ("40 seconds", "12 minutes", "2 hours 5 minutes").
inline std::string lasted(unsigned seconds) {
    char b[48];
    if (seconds < 120) std::snprintf(b, sizeof b, "%u seconds", seconds);
    else if (seconds < 7200) std::snprintf(b, sizeof b, "%u minutes", seconds / 60);
    else std::snprintf(b, sizeof b, "%u hours %u minutes", seconds / 3600, (seconds % 3600) / 60);
    return b;
}

}  // namespace pfn::session_report
