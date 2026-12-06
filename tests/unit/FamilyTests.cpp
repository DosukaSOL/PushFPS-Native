// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What PushFPS's Native mode relies on (docs/FAMILY_CONTRACT.md), held here so that a change in PushFPS
// Native that would break it fails this test: the shared list of games (app.ini), and the settings keys
// PushFPS writes into a game's settings file.
//
// PushFPS's side is in its include/veyra/ui/PushNativeFiles.h. What it does with the two files is written
// out below in this test's own words (`theirs`): it reads the notice and the games, and when it saves the
// list it writes exactly those again; it changes one setting by replacing that key's line and keeping
// every other line.
#include <cstdio>
#include <string>
#include <vector>

#include "../../src/core/AppList.h"
#include "../../src/core/Settings.h"

using namespace pfn;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); }
}

namespace theirs {
// The list as PushFPS's Native mode reads it and writes it back.
struct List { bool accepted = false; std::vector<std::string> games; };
List read(const std::string& text) {
    List a;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line == "AcceptedSafetyNotice=1") a.accepted = true;
        else if (line.rfind("Game=", 0) == 0 && line.size() > 5 && a.games.size() < 500) a.games.push_back(line.substr(5));
    }
    return a;
}
std::string write(const List& a) {
    std::string text = "; PushFPS Native app: the games you added.\n";
    if (a.accepted) text += "AcceptedSafetyNotice=1\n";
    for (const std::string& g : a.games) text += "Game=" + g + "\n";
    return text;
}
// One setting changed in a game's settings file: that key's line replaced where it is (or added at the
// end), every other line kept.
std::string withValue(const std::string& text, const std::string& key, const std::string& value) {
    std::string out;
    bool done = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (line.rfind(key + "=", 0) == 0) {
            if (!done) out += key + "=" + value + "\n";
            done = true;
        } else {
            out += line + "\n";
        }
    }
    if (!done) out += key + "=" + value + "\n";
    return out;
}
}  // namespace theirs

int main() {
    // ---- The shared list, both ways
    {
        const std::string fromPushFps = "; PushFPS Native app: the games you added.\nAcceptedSafetyNotice=1\nGame=C:\\Games\\One\\one.exe\nGame=D:\\Spiele\\Zw\xc3\xb6lf\\zwoelf.exe\r\n";
        const applist::Shared a = applist::parseShared(fromPushFps);
        check(a.accepted && a.games.size() == 2 && a.games[0] == "C:\\Games\\One\\one.exe" && a.games[1] == "D:\\Spiele\\Zw\xc3\xb6lf\\zwoelf.exe", "the list as PushFPS writes it is read whole");
        applist::Shared mine;
        mine.accepted = true;
        mine.games = {"C:\\Games\\One\\one.exe", "E:\\Epic\\Meadow\\meadow.exe", "C:\\Games\\With Space\\a b.exe"};
        const std::string text = applist::writeShared(mine);
        const theirs::List t = theirs::read(text);
        check(t.accepted && t.games == mine.games, "the list as PushFPS Native writes it is read whole by PushFPS");
        check(text == theirs::write(t), "and PushFPS saving it again writes the very same file: nothing in it is PushFPS Native's alone");
        // Every line of the file is one PushFPS's reader knows, or a comment.
        size_t pos = 0;
        bool known = true;
        while (pos < text.size()) {
            const size_t end = text.find('\n', pos);
            const std::string line = text.substr(pos, end - pos);
            pos = end + 1;
            known = known && (line.empty() || line[0] == ';' || line == "AcceptedSafetyNotice=1" || line.rfind("Game=", 0) == 0);
        }
        check(known, "app.ini holds only the notice and the games");
        applist::Shared none;
        check(!theirs::read(applist::writeShared(none)).accepted && theirs::read(applist::writeShared(none)).games.empty(), "an empty list: the notice not read, no games");
        applist::Shared odd;
        odd.games = {"C:\\ok.exe", "C:\\two\nlines.exe", "", "C:\\ok.exe"};
        check(theirs::read(applist::writeShared(odd)).games == std::vector<std::string>{"C:\\ok.exe", "C:\\ok.exe"} && applist::parseShared(applist::writeShared(odd)).games.size() == 1,
              "a path with a line break never gets into the file, and a game listed twice is read once");
    }
    // ---- What is this app's alone survives PushFPS saving the list (it is in another file)
    {
        applist::View v;
        v.folded = 0x155;
        v.findGames = false;
        v.goal = 2;
        v.hidden = {"C:\\Games\\Hidden\\h.exe"};
        applist::View back;
        applist::readView(applist::writeView(v), back);
        check(back.folded == 0x155 && !back.findGames && back.goal == 2 && back.hidden == v.hidden, "the view comes back as written");
        // A build before app-view.ini kept these lines in app.ini: they are read from there once.
        applist::View old;
        applist::readView("AcceptedSafetyNotice=1\nFolded=5\nFindGames=0\nGoal=0\nGame=C:\\a.exe\nHidden=C:\\b.exe\n", old);
        check(old.folded == 5 && !old.findGames && old.goal == 0 && old.hidden == std::vector<std::string>{"C:\\b.exe"}, "the view's lines in an older app.ini are still read");
        applist::View wild;
        applist::readView("Folded=999999\nGoal=77\n", wild);
        check(wild.folded <= 0x7FF && wild.goal == 2, "values out of range are brought into range");
        // The view file holds no game of the shared list and no notice: PushFPS's reader finds nothing in it.
        check(!theirs::read(applist::writeView(v)).accepted && theirs::read(applist::writeView(v)).games.empty(), "nothing in the view file is a line of the shared list");
    }
    // ---- The settings keys PushFPS writes, in the form it writes them
    {
        Settings base;
        base.gamePath = "C:\\Games\\One\\one.exe";
        base.recordQuality = 3;
        base.enhance = true;
        std::string text = settings_file::write(base);
        struct Line { const char* key; const char* value; };
        const Line lines[] = {{"Enabled", "0"}, {"FrameGeneration", "3"}, {"Pacing", "1"}, {"HoldStillPixels", "0"}, {"NativeHDR", "1"}, {"PaperWhite", "250"},
                              {"PeakBrightness", "1000"}, {"Highlights", "0.75"}, {"Sharpen", "0.40"}, {"Saturation", "1.20"}, {"FPSLimit", "60"}, {"PerformanceOverlay", "1"},
                              {"StartupNotice", "0"}};
        for (const Line& l : lines) text = theirs::withValue(text, l.key, l.value);
        const Settings s = settings_file::parse(text);
        check(!s.enabled && s.fgMultiplier == 3 && s.pacing == 1 && !s.holdStill && s.hdr, "Enabled, FrameGeneration, Pacing, HoldStillPixels, NativeHDR");
        check(s.paperNits > 249 && s.paperNits < 251 && s.peakNits > 999 && s.peakNits < 1001 && s.highlights > 0.74f && s.highlights < 0.76f, "PaperWhite, PeakBrightness, Highlights");
        check(s.sharpen > 0.39f && s.sharpen < 0.41f && s.saturation > 1.19f && s.saturation < 1.21f && s.fpsLimit == 60 && s.perfOverlay && !s.startupNotice,
              "Sharpen, Saturation, FPSLimit, PerformanceOverlay, StartupNotice");
        check(s.gamePath == "C:\\Games\\One\\one.exe" && s.recordQuality == 3 && s.enhance, "and everything PushFPS does not know of is still in the file: whose game it is, the recording's quality, the enhancement");
        // The ends of the ranges PushFPS offers for each key are values PushFPS Native takes as they are.
        {
            auto with = [&](const char* key, const char* value) { return settings_file::parse(theirs::withValue(settings_file::write(Settings{}), key, value)); };
            check(with("FrameGeneration", "1").fgMultiplier == 1 && with("FrameGeneration", "4").fgMultiplier == 4, "FrameGeneration 1 to 4");
            check(with("PaperWhite", "80").paperNits == 80.0f && with("PaperWhite", "500").paperNits == 500.0f, "PaperWhite 80 to 500");
            check(with("PeakBrightness", "0").peakNits == 0.0f && with("PeakBrightness", "200").peakNits == 200.0f && with("PeakBrightness", "10000").peakNits == 10000.0f, "PeakBrightness 0 (the screen's own), 200 to 10000");
            check(with("Highlights", "0.00").highlights == 0.0f && with("Highlights", "1.00").highlights == 1.0f, "Highlights 0 to 1");
            check(with("Sharpen", "0.00").sharpen == 0.0f && with("Sharpen", "1.00").sharpen == 1.0f, "Sharpen 0 to 1");
            check(with("Saturation", "0.00").saturation == 0.0f && with("Saturation", "2.00").saturation == 2.0f, "Saturation 0 to 2");
            check(with("FPSLimit", "0").fpsLimit == 0 && with("FPSLimit", "20").fpsLimit == 20 && with("FPSLimit", "500").fpsLimit == 500, "FPSLimit 0 (off), 20 to 500");
            check(with("Pacing", "0").pacing == 0 && with("Pacing", "1").pacing == 1, "Pacing 0 and 1");
        }
        // A file PushFPS made from nothing (a game PushFPS Native's app never saw) reads with defaults.
        std::string fresh;
        fresh = theirs::withValue(fresh, "FrameGeneration", "2");
        fresh = theirs::withValue(fresh, "Enabled", "1");
        const Settings f = settings_file::parse(fresh);
        check(f.enabled && f.fgMultiplier == 2 && f.gamePath.empty() && f.recordRate == 0, "a settings file PushFPS began holds its two lines and defaults for the rest");
        // The keys' names as they stand in PushFPS's table: each one is a line PushFPS Native writes.
        const std::string written = settings_file::write(Settings{});
        for (const Line& l : lines) check(written.find(std::string("\n") + l.key + "=") != std::string::npos || written.rfind(std::string(l.key) + "=", 0) == 0, std::string("PushFPS Native writes the key ") + l.key);
    }
    std::printf(failures ? "%d of %d FAILED\n" : "all %d passed\n", failures ? failures : checks, checks);
    return failures ? 1 : 0;
}
