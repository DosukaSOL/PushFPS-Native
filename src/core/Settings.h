// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Everything a user can change, with its range, and the settings file: one INI file a game,
// %LOCALAPPDATA%\PushFPS Native\games\<exe name>.ini, read and written by the in-game menu and by the
// launcher. Pure: parse() and write() take and give text; nothing here touches a file.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace pfn {

struct Settings {
    bool enabled = true;          // master switch: off = PushFPS Native shows the game untouched
    // Frame generation
    int fgMultiplier = 1;         // 1 off, 2, 3 or 4: frames shown for every frame the game makes
    int pacing = 0;               // 0 V-Sync (no tearing), 1 VRR / tearing (G-SYNC, FreeSync)
    bool holdStill = true;        // keep pixels that stood still for several frames (HUDs) real
    int fgMode = 0;               // 0 the multiplier above, 1 adaptive: as many frames as reach fgTarget per second
    int fgTarget = 0;             // adaptive: frames shown per second; 0 the screen's own refresh rate
    int fastMotion = 0;           // motion too fast to follow: 0 make frames anyway, 1 repeat a real frame, 2 blend the two
    bool useDepth = true;         // use the game's depth buffer to tell what is in front, when PushFPS Native finds one
    bool lowLatency = false;      // Lower delay: the game's next frame starts once the card has finished the one before
    // Native HDR
    bool hdr = false;             // SDR game on an HDR screen: brighter highlights (needs Windows HDR on)
    float paperNits = 200.0f;
    float peakNits = 0.0f;        // 0: the screen's own peak
    float highlights = 0.5f;
    float hdrSaturation = 1.0f;
    int gamma = 1;                // 0 sRGB, 1 gamma 2.2
    // Picture
    float sharpen = 0.0f;
    float brightness = 1.0f;
    float contrast = 1.0f;
    float saturation = 1.0f;
    // Frame rate limit (the game's own frames)
    int fpsLimit = 0;             // 0 off
    // Overlay
    bool perfOverlay = false;
    int perfCorner = 0;           // 0 top left, 1 top right, 2 bottom left, 3 bottom right
    bool startupNotice = true;
    float menuScale = 1.0f;
    int menuKey = 0x4E;           // N
    bool menuCtrl = true;
    bool menuShift = true;
    bool menuAlt = false;
    // For this session only (never written to the file): the split view of the menu's picture tabs.
    bool compare = false;

    void clamp() {
        fgMultiplier = std::clamp(fgMultiplier, 1, 4);
        pacing = std::clamp(pacing, 0, 1);
        fgMode = std::clamp(fgMode, 0, 1);
        fgTarget = fgTarget <= 0 ? 0 : std::clamp(fgTarget, 30, 500);
        fastMotion = std::clamp(fastMotion, 0, 2);
        paperNits = std::clamp(paperNits, 80.0f, 500.0f);
        peakNits = peakNits <= 0.0f ? 0.0f : std::clamp(peakNits, 200.0f, 10000.0f);
        highlights = std::clamp(highlights, 0.0f, 1.0f);
        hdrSaturation = std::clamp(hdrSaturation, 0.5f, 1.5f);
        gamma = std::clamp(gamma, 0, 1);
        sharpen = std::clamp(sharpen, 0.0f, 1.0f);
        brightness = std::clamp(brightness, 0.5f, 2.0f);
        contrast = std::clamp(contrast, 0.5f, 1.5f);
        saturation = std::clamp(saturation, 0.0f, 2.0f);
        fpsLimit = fpsLimit <= 0 ? 0 : std::clamp(fpsLimit, 20, 500);
        perfCorner = std::clamp(perfCorner, 0, 3);
        menuScale = std::clamp(menuScale, 0.75f, 2.0f);
        // A menu key must be a key a game rarely uses alone and that GetAsyncKeyState can read.
        if (menuKey < 0x08 || menuKey > 0xFE) menuKey = 0x4E;
    }
};

namespace settings_file {

inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

inline bool toBool(const std::string& v, bool fallback) {
    if (v == "1" || v == "true" || v == "on" || v == "yes") return true;
    if (v == "0" || v == "false" || v == "off" || v == "no") return false;
    return fallback;
}

inline bool toFloat(const std::string& v, float& out) {
    if (v.empty() || v.size() > 32) return false;
    char* end = nullptr;
    const double d = std::strtod(v.c_str(), &end);
    if (end == v.c_str() || *end != '\0' || !(d == d) || d > 1e9 || d < -1e9) return false;
    out = float(d);
    return true;
}

inline bool toInt(const std::string& v, int& out) {
    if (v.empty() || v.size() > 12) return false;
    char* end = nullptr;
    const long l = std::strtol(v.c_str(), &end, 0);
    if (end == v.c_str() || *end != '\0' || l > 1000000 || l < -1000000) return false;
    out = int(l);
    return true;
}

// Reads what it knows and ignores the rest (unknown keys, other sections, broken lines). A value out
// of range is brought into range; a value that is not a number keeps the default.
inline Settings parse(const std::string& text) {
    Settings s;
    size_t pos = 0;
    int lines = 0;
    while (pos < text.size() && lines < 4096) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string line = trim(text.substr(pos, end - pos));
        pos = end + 1;
        ++lines;
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq));
        const std::string v = trim(line.substr(eq + 1));
        float f = 0;
        int i = 0;
        if (k == "Enabled") s.enabled = toBool(v, s.enabled);
        else if (k == "FrameGeneration" && toInt(v, i)) s.fgMultiplier = i;
        else if (k == "Pacing" && toInt(v, i)) s.pacing = i;
        else if (k == "HoldStillPixels") s.holdStill = toBool(v, s.holdStill);
        else if (k == "FrameGenerationMode" && toInt(v, i)) s.fgMode = i;
        else if (k == "FrameGenerationTarget" && toInt(v, i)) s.fgTarget = i;
        else if (k == "FastMotion" && toInt(v, i)) s.fastMotion = i;
        else if (k == "UseDepth") s.useDepth = toBool(v, s.useDepth);
        else if (k == "LowerDelay") s.lowLatency = toBool(v, s.lowLatency);
        else if (k == "NativeHDR") s.hdr = toBool(v, s.hdr);
        else if (k == "PaperWhite" && toFloat(v, f)) s.paperNits = f;
        else if (k == "PeakBrightness" && toFloat(v, f)) s.peakNits = f;
        else if (k == "Highlights" && toFloat(v, f)) s.highlights = f;
        else if (k == "HDRSaturation" && toFloat(v, f)) s.hdrSaturation = f;
        else if (k == "GameGamma" && toInt(v, i)) s.gamma = i;
        else if (k == "Sharpen" && toFloat(v, f)) s.sharpen = f;
        else if (k == "Brightness" && toFloat(v, f)) s.brightness = f;
        else if (k == "Contrast" && toFloat(v, f)) s.contrast = f;
        else if (k == "Saturation" && toFloat(v, f)) s.saturation = f;
        else if (k == "FPSLimit" && toInt(v, i)) s.fpsLimit = i;
        else if (k == "PerformanceOverlay") s.perfOverlay = toBool(v, s.perfOverlay);
        else if (k == "PerformanceCorner" && toInt(v, i)) s.perfCorner = i;
        else if (k == "StartupNotice") s.startupNotice = toBool(v, s.startupNotice);
        else if (k == "MenuScale" && toFloat(v, f)) s.menuScale = f;
        else if (k == "MenuKey" && toInt(v, i)) s.menuKey = i;
        else if (k == "MenuCtrl") s.menuCtrl = toBool(v, s.menuCtrl);
        else if (k == "MenuShift") s.menuShift = toBool(v, s.menuShift);
        else if (k == "MenuAlt") s.menuAlt = toBool(v, s.menuAlt);
    }
    s.clamp();
    return s;
}

inline std::string write(const Settings& in) {
    Settings s = in;
    s.clamp();
    char buf[2048];
    std::snprintf(buf, sizeof buf,
                  "; PushFPS Native settings for one game. The in-game menu (Ctrl+Shift+N unless changed) writes this file.\n"
                  "[PushFPS Native]\n"
                  "Enabled=%d\n"
                  "FrameGeneration=%d\n"
                  "Pacing=%d\n"
                  "HoldStillPixels=%d\n"
                  "FrameGenerationMode=%d\n"
                  "FrameGenerationTarget=%d\n"
                  "FastMotion=%d\n"
                  "UseDepth=%d\n"
                  "LowerDelay=%d\n"
                  "NativeHDR=%d\n"
                  "PaperWhite=%.0f\n"
                  "PeakBrightness=%.0f\n"
                  "Highlights=%.2f\n"
                  "HDRSaturation=%.2f\n"
                  "GameGamma=%d\n"
                  "Sharpen=%.2f\n"
                  "Brightness=%.2f\n"
                  "Contrast=%.2f\n"
                  "Saturation=%.2f\n"
                  "FPSLimit=%d\n"
                  "PerformanceOverlay=%d\n"
                  "PerformanceCorner=%d\n"
                  "StartupNotice=%d\n"
                  "MenuScale=%.2f\n"
                  "MenuKey=%d\n"
                  "MenuCtrl=%d\n"
                  "MenuShift=%d\n"
                  "MenuAlt=%d\n",
                  s.enabled, s.fgMultiplier, s.pacing, s.holdStill, s.fgMode, s.fgTarget, s.fastMotion, s.useDepth, s.lowLatency, s.hdr, s.paperNits, s.peakNits, s.highlights,
                  s.hdrSaturation, s.gamma, s.sharpen, s.brightness, s.contrast, s.saturation, s.fpsLimit, s.perfOverlay,
                  s.perfCorner, s.startupNotice, s.menuScale, s.menuKey, s.menuCtrl, s.menuShift, s.menuAlt);
    return buf;
}

}  // namespace settings_file
}  // namespace pfn
