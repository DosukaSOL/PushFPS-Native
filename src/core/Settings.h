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

#include "../enhance/EnhanceRules.h"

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
    bool evenTiming = false;      // Even frame timing: a pair's frames are spread from the arrival plus a learned delay
                                  // (Pacing.h PresentPhase), where frames wait for their moment (VRR pacing, adaptive)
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
    int menuFolded = 0x7C;        // which of the menu's cards are folded, a bit each (0 frame generation, 1 AI picture
                                  // enhancement, 2 HDR, 3 picture, 4 recording, 5 readout and keys, 6 about): the first two open
    int menuKey = 0x4E;           // N
    bool menuCtrl = true;
    bool menuShift = true;
    bool menuAlt = false;
    // The game these settings are for: its program's true path (UTF-8). Empty in a file an older version
    // wrote. Not a setting: it names the file's game (GameProfile.h), and is written back as it was read.
    std::string gamePath;
    // Recording (videos go to recordFolder, or Videos\PushFPS Native when it is empty)
    std::string recordFolder;     // UTF-8; set by the app's folder picker
    int recordSize = 1080;        // 0 the game's own, else the short side: 2160, 1440, 1080, 720
    bool recordTall = false;      // 9:16 (TikTok, Shorts, Reels)
    bool recordFill = true;       // tall: fill the picture (cut at the sides) instead of fitting it whole
    int recordQuality = 1;        // 0 best, 1 high, 2 smaller files, 3 near lossless (constant quality: large files)
    int recordFps = 60;           // frames a second in the file: 30, 60, 120, or 0 every frame shown
    bool recordHevc = false;      // HEVC (smaller files where the graphics card encodes it) instead of H.264
    bool recordGameSound = true;  // the game's own sound (Windows 10 2004 or newer)
    bool recordMic = false;       // the microphone, as a second sound track
    bool replay = false;          // instant replay: the last replaySeconds always kept, saved with a key
    int replaySeconds = 60;
    int compareLayout = 0;        // comparison clips: 0 split, 1 side by side, 2 vertical (9:16), 3 reveal
    int compareSeconds = 30;      // 10..120, 0 until stopped
    int compareHeight = 0;        // split and reveal: 0 automatic (at most 1440 high), 1080, 1440, 2160
    int comparePicture = 1;       // 0 standard, 1 high, 2 near lossless
    float compareRevealEvery = 3.0f;
    bool compareLabels = true;    // the two labels on a comparison clip (what each side is, and its frame rate)
    // Recording, for people who want the encoder their way (PushFPS's advanced recording settings). With
    // recordRate 0 none of the three after it is used: the picture quality above decides.
    int recordRate = 0;           // 0 automatic, 1 a bit rate of your own, 2 a constant bit rate, 3 constant quality
    int recordMbps = 40;          // for 1 and 2
    int recordLevel = 85;         // for 3: the encoder's quality scale, 50 to 100
    int recordKeyframe = 0;       // seconds between keyframes; 0 the encoder's own
    int recordSpeed = 0;          // 0 the encoder's own, 1 faster, 2 balanced, 3 better
    int recordAudioKbps = 192;    // 96, 128, 160 or 192
    int recordSplitMinutes = 0;   // a new file every so many minutes; 0 one file
    int recordSplitMb = 0;        // a new file every so many megabytes; 0 no limit
    bool compareAsk = true;       // the comparison key shows the clip's settings first (the menu's button always does)
    bool recordAsk = true;        // the menu's Record button shows the recording's settings first (the key never does)
    // AI picture enhancement: a neural model re-lights each of the game's frames. Off unless switched on;
    // needs an NVIDIA RTX card and the model an installed PushFPS has (src/enhance/EnhanceRules.h).
    bool enhance = false;
    int enhanceSize = 0;          // the size the model works at: 0 at most 1080 lines, 1 at most 1440, 2 the picture's own
    int enhanceModel = 0;         // where the model's file holds two: 0 the faster one, 1 the fuller one
    enhance::Controls look;       // the look (tone, detail) and the fine-tuning, whole percentages as PushFPS has them
    // For this session only (never written to the file): the split view of the menu's picture tabs.
    bool compare = false;

    // Everything PushFPS Native adds, off: the game's frames as they come. For a session that was shut
    // off (an anti-cheat was loaded into the game); never written to the file.
    void switchEverythingOff() {
        enabled = false;
        fgMultiplier = 1;
        useDepth = false;
        lowLatency = false;
        evenTiming = false;
        hdr = false;
        enhance = false;
        sharpen = 0.0f;
        brightness = contrast = saturation = 1.0f;
        fpsLimit = 0;
        perfOverlay = false;
        startupNotice = false;
        replay = false;
        compare = false;
    }

    void clamp() {
        fgMultiplier = std::clamp(fgMultiplier, 1, 4);
        enhanceSize = std::clamp(enhanceSize, 0, 2);
        enhanceModel = std::clamp(enhanceModel, 0, 1);
        look = look.clamped();
        if (recordFolder.size() > 1024) recordFolder.clear();
        if (gamePath.size() > 4096) gamePath.clear();
        for (char& c : gamePath)
            if (static_cast<unsigned char>(c) < 32) c = '_';
        for (char& c : recordFolder)
            if (static_cast<unsigned char>(c) < 32) c = '_';
        recordSize = recordSize <= 0 ? 0 : recordSize >= 2160 ? 2160 : recordSize >= 1440 ? 1440 : recordSize >= 1080 ? 1080 : 720;
        recordQuality = std::clamp(recordQuality, 0, 3);
        recordRate = std::clamp(recordRate, 0, 3);
        recordMbps = std::clamp(recordMbps, 2, 160);
        recordLevel = std::clamp(recordLevel, 50, 100);
        recordKeyframe = std::clamp(recordKeyframe, 0, 10);
        recordSpeed = std::clamp(recordSpeed, 0, 3);
        recordAudioKbps = recordAudioKbps <= 96 ? 96 : recordAudioKbps <= 128 ? 128 : recordAudioKbps <= 160 ? 160 : 192;
        recordSplitMinutes = std::clamp(recordSplitMinutes, 0, 240);
        recordSplitMb = recordSplitMb <= 0 ? 0 : std::clamp(recordSplitMb, 100, 100000);
        recordFps = recordFps <= 0 ? 0 : recordFps <= 30 ? 30 : recordFps <= 60 ? 60 : 120;
        replaySeconds = std::clamp(replaySeconds, 10, 600);
        compareLayout = std::clamp(compareLayout, 0, 3);
        compareSeconds = compareSeconds <= 0 ? 0 : std::clamp(compareSeconds, 10, 120);
        compareHeight = compareHeight <= 0 ? 0 : compareHeight >= 2160 ? 2160 : compareHeight >= 1440 ? 1440 : 1080;
        comparePicture = std::clamp(comparePicture, 0, 2);
        compareRevealEvery = std::clamp(compareRevealEvery, 1.0f, 30.0f);
        menuFolded &= 0x7F;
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
        else if (k == "EvenTiming") s.evenTiming = toBool(v, s.evenTiming);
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
        else if (k == "RecordFolder") s.recordFolder = v;
        else if (k == "GamePath") s.gamePath = v;
        else if (k == "RecordSize" && toInt(v, i)) s.recordSize = i;
        else if (k == "RecordTall") s.recordTall = toBool(v, s.recordTall);
        else if (k == "RecordFill") s.recordFill = toBool(v, s.recordFill);
        else if (k == "RecordQuality" && toInt(v, i)) s.recordQuality = i;
        else if (k == "RecordFPS" && toInt(v, i)) s.recordFps = i;
        else if (k == "RecordHEVC") s.recordHevc = toBool(v, s.recordHevc);
        else if (k == "RecordGameSound") s.recordGameSound = toBool(v, s.recordGameSound);
        else if (k == "RecordMicrophone") s.recordMic = toBool(v, s.recordMic);
        else if (k == "InstantReplay") s.replay = toBool(v, s.replay);
        else if (k == "InstantReplaySeconds" && toInt(v, i)) s.replaySeconds = i;
        else if (k == "CompareLayout" && toInt(v, i)) s.compareLayout = i;
        else if (k == "CompareSeconds" && toInt(v, i)) s.compareSeconds = i;
        else if (k == "CompareHeight" && toInt(v, i)) s.compareHeight = i;
        else if (k == "ComparePicture" && toInt(v, i)) s.comparePicture = i;
        else if (k == "CompareRevealEvery" && toFloat(v, f)) s.compareRevealEvery = f;
        else if (k == "CompareAsk") s.compareAsk = toBool(v, s.compareAsk);
        else if (k == "CompareLabels") s.compareLabels = toBool(v, s.compareLabels);
        else if (k == "RecordRate" && toInt(v, i)) s.recordRate = i;
        else if (k == "RecordMbps" && toInt(v, i)) s.recordMbps = i;
        else if (k == "RecordLevel" && toInt(v, i)) s.recordLevel = i;
        else if (k == "RecordKeyframe" && toInt(v, i)) s.recordKeyframe = i;
        else if (k == "RecordSpeed" && toInt(v, i)) s.recordSpeed = i;
        else if (k == "RecordAudioKbps" && toInt(v, i)) s.recordAudioKbps = i;
        else if (k == "RecordSplitMinutes" && toInt(v, i)) s.recordSplitMinutes = i;
        else if (k == "RecordSplitMb" && toInt(v, i)) s.recordSplitMb = i;
        else if (k == "RecordAsk") s.recordAsk = toBool(v, s.recordAsk);
        else if (k == "MenuFolded" && toInt(v, i)) s.menuFolded = i;
        else if (k == "AIPictureEnhancement") s.enhance = toBool(v, s.enhance);
        else if (k == "EnhanceSize" && toInt(v, i)) s.enhanceSize = i;
        else if (k == "EnhanceModel" && toInt(v, i)) s.enhanceModel = i;
        else if (k == "EnhanceTone" && toInt(v, i)) s.look.tone = i;
        else if (k == "EnhanceDetail" && toInt(v, i)) s.look.detail = i;
        else if (k == "EnhanceStrength" && toInt(v, i)) s.look.total = i;
        else if (k == "EnhanceBrighten" && toInt(v, i)) s.look.brighten = i;
        else if (k == "EnhanceDarken" && toInt(v, i)) s.look.darken = i;
        else if (k == "EnhanceColor" && toInt(v, i)) s.look.color = i;
        else if (k == "EnhanceShadows" && toInt(v, i)) s.look.shadows = i;
        else if (k == "EnhanceMidtones" && toInt(v, i)) s.look.midtones = i;
        else if (k == "EnhanceHighlights" && toInt(v, i)) s.look.highlights = i;
        else if (k == "EnhanceHue" && toInt(v, i)) s.look.hue = i;
        else if (k == "EnhanceMaxBrighten" && toInt(v, i)) s.look.maxBrighten = i;
        else if (k == "EnhanceMaxDarken" && toInt(v, i)) s.look.maxDarken = i;
    }
    s.clamp();
    return s;
}

inline std::string write(const Settings& in) {
    Settings s = in;
    s.clamp();
    char buf[4096];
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
                  "MenuAlt=%d\n"
                  "RecordSize=%d\n"
                  "RecordTall=%d\n"
                  "RecordFill=%d\n"
                  "RecordQuality=%d\n"
                  "RecordFPS=%d\n"
                  "RecordHEVC=%d\n"
                  "RecordGameSound=%d\n"
                  "RecordMicrophone=%d\n"
                  "InstantReplay=%d\n"
                  "InstantReplaySeconds=%d\n"
                  "CompareLayout=%d\n"
                  "CompareSeconds=%d\n"
                  "CompareHeight=%d\n"
                  "ComparePicture=%d\n"
                  "CompareRevealEvery=%.1f\n",
                  s.enabled, s.fgMultiplier, s.pacing, s.holdStill, s.fgMode, s.fgTarget, s.fastMotion, s.useDepth, s.lowLatency, s.hdr, s.paperNits, s.peakNits, s.highlights,
                  s.hdrSaturation, s.gamma, s.sharpen, s.brightness, s.contrast, s.saturation, s.fpsLimit, s.perfOverlay,
                  s.perfCorner, s.startupNotice, s.menuScale, s.menuKey, s.menuCtrl, s.menuShift, s.menuAlt, s.recordSize, s.recordTall,
                  s.recordFill, s.recordQuality, s.recordFps, s.recordHevc, s.recordGameSound, s.recordMic, s.replay, s.replaySeconds, s.compareLayout,
                  s.compareSeconds, s.compareHeight, s.comparePicture, double(s.compareRevealEvery));
    char more[768];
    std::snprintf(more, sizeof more,
                  "AIPictureEnhancement=%d\n"
                  "EnhanceSize=%d\n"
                  "EnhanceModel=%d\n"
                  "EnhanceTone=%d\n"
                  "EnhanceDetail=%d\n"
                  "EnhanceStrength=%d\n"
                  "EnhanceBrighten=%d\n"
                  "EnhanceDarken=%d\n"
                  "EnhanceColor=%d\n"
                  "EnhanceShadows=%d\n"
                  "EnhanceMidtones=%d\n"
                  "EnhanceHighlights=%d\n"
                  "EnhanceHue=%d\n"
                  "EnhanceMaxBrighten=%d\n"
                  "EnhanceMaxDarken=%d\n"
                  "CompareAsk=%d\n"
                  "RecordAsk=%d\n"
                  "MenuFolded=%d\n"
                  "EvenTiming=%d\n",
                  s.enhance, s.enhanceSize, s.enhanceModel, s.look.tone, s.look.detail, s.look.total, s.look.brighten, s.look.darken, s.look.color, s.look.shadows,
                  s.look.midtones, s.look.highlights, s.look.hue, s.look.maxBrighten, s.look.maxDarken, s.compareAsk, s.recordAsk, s.menuFolded, s.evenTiming);
    const std::string recording = "CompareLabels=" + std::to_string(int(s.compareLabels)) + "\nRecordRate=" + std::to_string(s.recordRate) + "\nRecordMbps=" + std::to_string(s.recordMbps) +
                                  "\nRecordLevel=" + std::to_string(s.recordLevel) + "\nRecordKeyframe=" + std::to_string(s.recordKeyframe) + "\nRecordSpeed=" + std::to_string(s.recordSpeed) +
                                  "\nRecordAudioKbps=" + std::to_string(s.recordAudioKbps) + "\nRecordSplitMinutes=" + std::to_string(s.recordSplitMinutes) + "\nRecordSplitMb=" +
                                  std::to_string(s.recordSplitMb) + "\n";
    return std::string(buf) + more + recording + "RecordFolder=" + s.recordFolder + "\n" + (s.gamePath.empty() ? std::string() : "GamePath=" + s.gamePath + "\n");
}

// Whether a text is a settings file as write() makes one (it always names these two keys), and not one
// that was cut off, written over by something else or filled with noise. parse() reads either and falls
// back to the defaults; the app keeps a copy of a file that is not one before it writes a clean file in
// its place, so nothing a person might want back is thrown away.
inline bool looksWritten(const std::string& text) {
    if (text.find('\0') != std::string::npos) return false;
    auto names = [&](const char* key) {
        const size_t n = std::strlen(key);
        for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + 1)) {
            if (at != 0 && text[at - 1] != '\n') continue;
            size_t after = at + n;
            while (after < text.size() && (text[after] == ' ' || text[after] == '\t')) ++after;
            if (after < text.size() && text[after] == '=') return true;
        }
        return false;
    };
    return names("Enabled") && names("FrameGeneration");
}

}  // namespace settings_file
}  // namespace pfn
