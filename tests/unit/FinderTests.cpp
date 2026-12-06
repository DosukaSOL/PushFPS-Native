// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Finding a game's own program (src/core/GameFinder.h): Steam's library list and manifests, and the
// program behind a starter, with the folders of real kinds of games written out.
#include <cstdio>
#include <string>
#include <vector>

#include "../../src/core/GameFinder.h"

using namespace pfn::finder;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

static Candidate c(const std::string& rel, unsigned long long mb, bool graphics = false) {
    Candidate x;
    x.rel = rel;
    x.size = mb * 1024 * 1024;
    x.graphics = graphics;
    return x;
}

int main() {
    const unsigned long long little = 300 * 1024;

    // ---- An Unreal Engine game as Steam installs it (a starter in the top folder, the game itself three folders down)
    {
        const std::vector<Candidate> below = {
            c("Harbor\\Binaries\\Win64\\MeadowKeep.exe", 420),
            c("Engine\\Binaries\\Win64\\CrashReportClient.exe", 18),
            c("Engine\\Binaries\\Win64\\EpicWebHelper.exe", 120),
            c("Harbor\\Binaries\\Win64\\CrashReportClient.exe", 18),
        };
        check(realProgram("MeadowKeep.exe", little, false, below) == "Harbor\\Binaries\\Win64\\MeadowKeep.exe", "an Unreal starter: the game's own program is found");
        check(realProgram("meadowkeep.EXE", little, false, below) == "Harbor\\Binaries\\Win64\\MeadowKeep.exe", "whatever the case of the names");
        check(realProgram("MeadowKeep.exe", 420ull * 1024 * 1024, false, below).empty(), "a large program is not a starter");
        check(realProgram("MeadowKeep.exe", little, true, below).empty(), "a program that links a graphics library is the game itself");
    }
    {
        // The usual Unreal names: <Game>.exe starts <Game>\Binaries\Win64\<Game>-Win64-Shipping.exe.
        const std::vector<Candidate> below = {
            c("Game\\Binaries\\Win64\\Game-Win64-Shipping.exe", 90, true),
            c("Game\\Binaries\\Win64\\Game-Win64-Test.exe", 95, true),
            c("Game\\Binaries\\Win32\\Game-Win32-Shipping.exe", 70, true),
            c("Engine\\Binaries\\Win64\\UnrealCEFSubProcess.exe", 9),
            c("Engine\\Extras\\Redist\\en-us\\UE4PrereqSetup_x64.exe", 40),
        };
        check(realProgram("Game.exe", little, false, below) == "Game\\Binaries\\Win64\\Game-Win64-Shipping.exe", "the 64-bit shipping build of the same name");
        // A starter called something else: one project, one shipping build.
        check(realProgram("Play.exe", little, false, below) == "Game\\Binaries\\Win64\\Game-Win64-Shipping.exe", "a starter of another name, one project below");
    }
    {
        // Doubt: two projects with a program each, neither named like the starter. Nothing is chosen.
        const std::vector<Candidate> below = {c("One\\Binaries\\Win64\\One-Win64-Shipping.exe", 90, true), c("Two\\Binaries\\Win64\\Two-Win64-Shipping.exe", 90, true)};
        check(realProgram("Start.exe", little, false, below).empty(), "two games below and no name to go by: nothing is chosen");
        check(realProgram("Two.exe", little, false, below) == "Two\\Binaries\\Win64\\Two-Win64-Shipping.exe", "the name decides");
    }
    {
        // Not starters.
        check(realProgram("Game.exe", little, false, {}).empty(), "a Unity game (a little program, the engine in a DLL beside it): nothing below, nothing changed");
        check(realProgram("witcher3.exe", 60ull * 1024 * 1024, true, {c("x\\Binaries\\Win64\\other.exe", 90, true)}).empty(), "a game's own program stays what it is");
        const std::vector<Candidate> onlyHelpers = {c("Engine\\Binaries\\Win64\\CrashReportClient.exe", 18, true), c("Game\\Binaries\\Win64\\CrashReportClient.exe", 18, true),
                                                    c("Game\\Binaries\\Win64\\GameLauncher.exe", 30, true), c("Game\\Binaries\\Win64\\EasyAntiCheat_Setup.exe", 12)};
        check(realProgram("Game.exe", little, false, onlyHelpers).empty(), "helpers, launchers and set-up programs are never the game");
        const std::vector<Candidate> elsewhere = {c("bin\\x64\\Game.exe", 90, true), c("Game\\Binaries\\Win64\\sub\\Game.exe", 90, true), c("Game\\Binaries\\Linux\\Game.exe", 90, true),
                                                  c("Binaries\\Win64\\Game.exe", 90, true)};
        check(realProgram("Game.exe", little, false, elsewhere).empty(), "only <project>\\Binaries\\<Windows platform>\\<file>.exe counts");
        check(realProgram("Game.exe", little, false, {c("Game\\Binaries\\Win64\\Game.exe", 2)}).empty(), "a little program below that links no graphics library is not taken for the game");
        check(realProgram("Game.exe", little, false, {c("Game\\Binaries\\Win64\\Game.exe", 2, true)}) == "Game\\Binaries\\Win64\\Game.exe", "a little one that links a graphics library is");
    }
    check(helperName("CrashReportClient.exe") && helperName("UnityCrashHandler64.exe") && helperName("SkyrimSELauncher.exe") && helperName("vc_redist.x64.exe") &&
              !helperName("MeadowKeep.exe") && !helperName("witcher3.exe") && !helperName("eldenring.exe"),
          "helper names");

    // ---- Steam's library list, both layouts
    {
        const std::string now =
            "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Program Files (x86)\\\\Steam\"\n\t\t\"label\"\t\t\"\"\n\t\t\"apps\"\n\t\t{\n\t\t\t\"4242420\"\t\t\"81234567890\"\n\t\t}\n\t}\n"
            "\t\"1\"\n\t{\n\t\t\"path\"\t\t\"D:\\\\SteamLibrary\"\n\t\t\"apps\"\n\t\t{\n\t\t}\n\t}\n}\n";
        const std::vector<std::string> p = libraryPaths(now);
        check(p.size() == 2 && p[0] == "C:\\Program Files (x86)\\Steam" && p[1] == "D:\\SteamLibrary", "libraryfolders.vdf as Steam writes it now");
        const std::string old = "\"LibraryFolders\"\n{\n\t\"TimeNextStatsReport\"\t\t\"1600000000\"\n\t\"ContentStatsID\"\t\t\"123\"\n\t\"1\"\t\t\"E:\\\\Games\\\\Steam\"\n\t\"2\"\t\t\"F:\\\\More\"\n}\n";
        const std::vector<std::string> q = libraryPaths(old);
        check(q.size() == 2 && q[0] == "E:\\Games\\Steam" && q[1] == "F:\\More", "and as it wrote it before");
        check(libraryPaths("").empty() && libraryPaths("\"path\"").empty() && libraryPaths("\"path\" \"").empty() && libraryPaths(std::string(100000, '"')).empty(), "cut off, empty and nonsense: no libraries");
        check(libraryPaths("\"path\" \"D:\\\\A\" \"path\" \"d:\\\\a\"").size() == 1, "the same library twice is one");
    }
    // ---- App manifests
    {
        const std::string acf = "\"AppState\"\n{\n\t\"appid\"\t\t\"4242420\"\n\t\"name\"\t\t\"Meadow Keep\"\n\t\"StateFlags\"\t\t\"4\"\n\t\"installdir\"\t\t\"Meadow Keep\"\n}\n";
        const Manifest m = manifestOf(acf);
        check(m.appid == 4242420 && m.name == "Meadow Keep" && m.installdir == "Meadow Keep" && m.installed && !notAGame(m), "a game's manifest");
        check(!manifestOf("\"AppState\"\n{\n\t\"appid\"\t\t\"7\"\n\t\"StateFlags\"\t\t\"1026\"\n\t\"installdir\"\t\t\"x\"\n}\n").installed, "a game that is still downloading is not installed");
        check(manifestOf("").appid == 0 && manifestOf("\"appid\" \"abc\"").appid == 0 && manifestOf("\"appid\" \"99999999999\"").appid == 0, "no app ID, no game");
        Manifest redist;
        redist.appid = 228980;
        redist.name = "Steamworks Common Redistributables";
        redist.installdir = "Steamworks Shared";
        Manifest escape = m;
        escape.installdir = "..\\..\\Windows";
        check(notAGame(redist) && notAGame(escape), "Steam's own redistributables are not a game, and a folder name that leaves the library is not taken");
    }
    // ---- What Steam starts
    {
        pfn::steam::Facts f;
        auto launch = [&](int index, const std::string& exe, const std::string& os) {
            pfn::steam::Launch l;
            l.index = index;
            l.executable = exe;
            l.oslist = os;
            f.launch.push_back(l);
        };
        launch(2, "bin/x64/Game.exe", "windows");
        launch(0, "Game.exe", "windows");
        launch(1, "Game.sh", "linux");
        launch(3, "GAME.EXE", "");
        launch(4, "..\\other\\evil.exe", "windows");
        launch(5, "C:\\Windows\\System32\\cmd.exe", "windows");
        launch(6, "\\\\server\\share\\x.exe", "");
        launch(7, "run.bat", "windows");
        launch(8, ".\\tools\\Config.exe", "windows,linux");
        const std::vector<std::string> p = pfn::steam::windowsPrograms(f);
        check(p.size() == 3 && p[0] == "Game.exe" && p[1] == "bin\\x64\\Game.exe" && p[2] == "tools\\Config.exe",
              "what Steam starts on Windows, in its order, once each; nothing that leaves the game's folder and nothing that is not a program");
    }

    std::printf("%d checks\n", checks);
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
