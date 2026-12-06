// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The report a person can write about one game (src/core/Report.h): what gets into it, and that the
// user's name, the PC's name and the folders games are in do not.
#include <cstdio>
#include <string>

#include "../../src/core/Report.h"

using namespace pfn;
using namespace pfn::report;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); }
}
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

int main() {
    const std::string dots = "\xe2\x80\xa6";
    // ---- Paths are written as their last folder and file
    check(withShortPaths("installed in D:\\Games\\Some Game\\Binaries\\Win64\\game.exe (64-bit)") == "installed in " + dots + "\\Win64\\game.exe (64-bit)", "a program's path, with a space in a folder");
    check(withShortPaths("\"E:\\SteamLibrary\\steamapps\\common\\My Game\\dxgi.dll\" is ours") == "\"" + dots + "\\My Game\\dxgi.dll\" is ours", "a quoted path");
    check(withShortPaths("recording: C:\\Videos\\PushFPS Native\\clip 2026-12-06.mp4, 1920x1080") == "recording: " + dots + "\\PushFPS Native\\clip 2026-12-06.mp4, 1920x1080", "a recording's path, then more words");
    check(withShortPaths("folder D:\\Games\\Some Game") == "folder " + dots + "\\Some Game", "a folder alone, to the end of the line");
    check(withShortPaths("two: C:\\a\\b\\one.exe and D:\\c\\d\\two.dll.") == "two: " + dots + "\\b\\one.exe and " + dots + "\\d\\two.dll.", "two paths in a line");
    check(withShortPaths("C:\\game.exe") == dots + "\\game.exe" && withShortPaths("x C:\\top\\game.exe") == "x " + dots + "\\top\\game.exe", "short paths");
    check(withShortPaths("frame 12: 3.5 ms, ratio 16:9, time 12:30") == "frame 12: 3.5 ms, ratio 16:9, time 12:30", "a colon that is no drive changes nothing");
    check(withShortPaths("format R8G8B8A8, swap effect 4, flags 0x800") == "format R8G8B8A8, swap effect 4, flags 0x800", "a line without a path is as it was");
    check(withShortPaths("%USERPROFILE%\\AppData\\Local\\PushFPS Native\\logs\\game.exe.log") == "%USERPROFILE%\\AppData\\Local\\PushFPS Native\\logs\\game.exe.log", "the user's folder, already written as %USERPROFILE%, is left as it is");
    check(withShortPaths("on \\\\HOME-NAS\\Games\\Some Game\\game.exe now") == "on " + dots + "\\Some Game\\game.exe now" && withShortPaths("\\\\HOME-NAS\\game.exe") == dots + "\\game.exe", "a path on another computer: the computer's name goes too");
    check(withShortPaths("saved %USERPROFILE%\\Videos\\My Own Folder\\clip.mp4, 12 MB") == "saved " + dots + "\\My Own Folder\\clip.mp4, 12 MB", "a folder of the user's own, under their folder");
    check(withShortPaths("game in %USERPROFILE%\\Games\\Some Game\\game.exe") == "game in " + dots + "\\Some Game\\game.exe" && withShortPaths("%USERPROFILE%\\Videos") == dots + "\\Videos", "a game and a folder in the user's folder");
    check(withShortPaths("%USERPROFILE%\\AppData\\Local\\Programs\\PushFPS Native\\PushFPS Native.exe") == "%USERPROFILE%\\AppData\\Local\\Programs\\PushFPS Native\\PushFPS Native.exe", "the installed app's own place stays");
    check(withShortPaths("%USERPROFILE%\\AppData\\Local\\PushFPS Native Other\\x.txt") == dots + "\\PushFPS Native Other\\x.txt", "a folder that only begins like PushFPS Native's is not its own");
    check(withShortPaths("a\\\\b and c\\d") == "a\\\\b and c\\d", "backslashes that begin no path change nothing");
    check(!has(withShortPaths("D:\\Private Folder\\Secret Name\\Game\\bin\\g.exe"), "Private") && !has(withShortPaths("D:\\Private Folder\\Secret Name\\Game\\bin\\g.exe"), "Secret"), "nothing above the last folder is left");

    // ---- Names
    check(withoutWord("user Robin on ROBIN-PC, robin's game, Robins", "Robin", "(user)") == "user (user) on ROBIN-PC, (user)'s game, Robins", "a name as a whole word, whatever its case; not inside another word");
    check(withoutWord("PC DESKTOP-AB12CD here", "desktop-ab12cd", "(this PC)") == "PC (this PC) here", "the PC's name");
    check(withoutWord("an a in a line", "a", "X") == "an a in a line" && withoutWord("text", "", "X") == "text", "a name too short to be one is left alone");

    // ---- The end of a log
    check(tail("a\nb\nc\nd\n", 2) == "c\nd\n" && tail("a\nb\nc\nd", 2) == "c\nd" && tail("one\n", 5) == "one\n" && tail("", 3).empty() && tail("a\nb\n", 0).empty(), "the last lines of a text");

    // ---- A whole report
    {
        Parts p;
        p.version = "1.2.0";
        p.when = "2026-12-07 01:15";
        p.profile = "C:\\Users\\Ann Example";
        p.user = "Ann Example";
        p.computer = "ANNS-PC";
        p.pc = "A graphics card, 12 GB\nA 144 Hz screen";
        p.game = "game.exe";
        p.found = "Direct3D 12, 64-bit\nPushFPS Native 1.2.0 is installed as dxgi.dll";
        p.settings = "Enabled=1\nFrameGeneration=2\nGamePath=D:\\Games\\Some Game\\game.exe\nRecordFolder=C:\\Users\\Ann Example\\Videos\\Mine\nSharpen=0.30\n";
        p.session = "Api=Direct3D 12\nGameFps=72.0\nEnd=1\n";
        std::string log;
        for (int k = 0; k < 400; ++k) log += "[" + std::to_string(k) + "] line " + std::to_string(k) + "\n";
        log += "[400] swapchain: Direct3D 12 in D:\\Games\\Some Game\\game.exe for Ann Example on ANNS-PC\n";
        log += "[401] settings from C:\\Users\\Ann Example\\AppData\\Local\\PushFPS Native\\games\\game.exe.ini\n";
        log += "[402] recording: saved C:\\Users\\Ann Example\\Videos\\Holiday With Friends\\clip.mp4\n";
        log += "[403] another mod was kept: \\\\ANNS-NAS\\mods\\reshade\\dxgi.chain.dll\n";
        p.gameLog = log;
        p.appLog = "install D:\\Games\\Some Game\\game.exe: 0\n";
        const std::string r = compose(p);
        check(has(r, "PushFPS Native 1.2.0") && has(r, "2026-12-07 01:15") && has(r, "A 144 Hz screen") && has(r, "The game: game.exe") && has(r, "installed as dxgi.dll"), "the app, the PC, the game and what was found are in it");
        check(has(r, "FrameGeneration=2") && has(r, "Sharpen=0.30") && has(r, "GameFps=72.0"), "the settings and the session are in it");
        check(!has(r, "GamePath") && !has(r, "RecordFolder") && !has(r, "Videos\\Mine"), "the two settings that are folders are not");
        check(!has(r, "Ann") && !has(r, "ANNS-PC") && !has(r, "Users\\"), "the user's name, the PC's name and the user's folder are nowhere in it");
        check(!has(r, "D:\\Games") && has(r, dots + "\\Some Game\\game.exe"), "the game's folder is written as its last part");
        check(has(r, "%USERPROFILE%\\AppData\\Local\\PushFPS Native\\games\\game.exe.ini"), "PushFPS Native's own files are named under %USERPROFILE%");
        check(has(r, "[403]") && has(r, "[250] line 250") && !has(r, "[150] line 150"), "the last two hundred lines of the game's log, not the whole log");
        check(!has(r, "Videos\\Holiday") && has(r, dots + "\\Holiday With Friends\\clip.mp4") && !has(r, "NAS") && !has(r, "mods\\"), "what is above a file's own folder, and another computer's name, are not in it");
        check(has(r, dots + "\\reshade\\dxgi.chain.dll"), "what is left of such a path is its last folder and file");
        check(has(r, "Nothing was sent to anyone"), "it says what it is");
        Parts none;
        none.game = "g.exe";
        check(has(compose(none), "(nothing)"), "a part that is not there is said to be nothing");
    }
    std::printf(failures ? "%d of %d FAILED\n" : "all %d passed\n", failures ? failures : checks, checks);
    return failures ? 1 : 0;
}
