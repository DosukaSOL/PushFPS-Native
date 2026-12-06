// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Which programs on a PC are games (src/core/GameSources.h): the stores' own records as they stand on a
// disk and in the registry, with made-up games, and folders laid out the way the engines lay games out.
// Nothing that is not a game may come out of any of them.
#include <cstdio>
#include <string>
#include <vector>

#include "../../src/core/GameSources.h"

using namespace pfn::sources;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

// A record of the Epic Games Launcher, as it writes one (the fields that matter, and a few that do not).
static std::string epicItem(const std::string& name, const std::string& folder, const std::string& exe, const std::string& categories = "\"public\", \"games\", \"applications\"",
                            const std::string& more = "") {
    return "{\n\t\"FormatVersion\": 0,\n\t\"bIsIncompleteInstall\": false,\n\t\"LaunchCommand\": \"\",\n\t\"LaunchExecutable\": \"" + exe +
           "\",\n\t\"ManifestLocation\": \"C:\\\\ProgramData\\\\Epic\\\\EpicGamesLauncher\\\\Data\\\\Manifests\",\n\t\"bIsApplication\": true,\n\t\"bIsExecutable\": true,\n"
           "\t\"BaseURLs\": [],\n\t\"BuildLabel\": \"Live\",\n\t\"AppCategories\": [" + categories + "],\n\t\"ChunkDbs\": [],\n\t\"DisplayName\": \"" + name +
           "\",\n\t\"InstallationGuid\": \"0123456789ABCDEF0123456789ABCDEF\",\n\t\"InstallLocation\": \"" + folder +
           "\",\n\t\"InstallSize\": 1234567890,\n\t\"AppName\": \"Meadow\",\n\t\"CatalogItemId\": \"abc\",\n\t\"MainGameAppName\": \"Meadow\"" + more + "\n}";
}

int main() {
    // ---- The JSON reader
    {
        json::Value v;
        check(json::parse("{\"a\": 1, \"b\": [true, false, null, \"x\\ny\"], \"c\": {\"d\": -2.5e1}}", v) && v.kind == json::Value::Kind::Object, "an object is read");
        check(v.get("a") && v.get("a")->number == 1 && v.get("b") && v.get("b")->items.size() == 4 && v.get("b")->items[3].text == "x\ny", "its members are what was written");
        check(v.get("c") && v.get("c")->get("d") && v.get("c")->get("d")->number == -25, "a number with a fraction and an exponent");
        check(v.str("a").empty() && !v.yes("a") && v.get("missing") == nullptr, "a member of another kind is neither text nor true; a missing one is missing");
        check(json::parse("\xEF\xBB\xBF{\"n\": \"\\u00e9\\u20ac\\ud83d\\ude00\"}", v) && v.str("n") == "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80", "a byte order mark, and \\u escapes with a pair");
        for (const char* bad : {"", "{", "{\"a\":}", "{\"a\":1,}", "[1,]", "{\"a\":1} x", "{'a':1}", "{\"a\":\"\\q\"}", "{\"a\":\"\\ud83d\"}", "{\"a\":\"\\ude00\"}", "{\"a\":\"\\u0000\"}",
                                "{\"a\":01e}", "{\"a\":-}", "{\"a\":\"x\ny\"}", "nul", "{\"a\":1 \"b\":2}", "[\"a\" \"b\"]", "{\"a\":1.}", "{\"a\":\"unfinished"})
            check(!json::parse(bad, v), std::string("not JSON, so not read: ") + bad);
        std::string deep;
        for (int k = 0; k < 40; ++k) deep += "[";
        for (int k = 0; k < 40; ++k) deep += "]";
        check(!json::parse(deep, v), "forty levels deep is not read");
        std::string wide = "[";
        for (int k = 0; k < 200001; ++k) wide += k ? ",1" : "1";
        wide += "]";
        check(!json::parse(wide, v), "more values than any record holds are not read");
        // Every cut of a real record is refused without reading past its end (the sanitizers watch).
        const std::string whole = epicItem("Meadow Keep", "D:\\\\Epic\\\\MeadowKeep", "MeadowKeep.exe");
        int read = 0;
        for (size_t n = 0; n < whole.size(); ++n) read += json::parse(whole.substr(0, n), v) ? 1 : 0;
        check(read == 0 && json::parse(whole, v), "a record cut off anywhere is not read; the whole one is");
    }

    // ---- Paths as the records hold them
    {
        check(driveFolder("C:\\Games\\X") && driveFolder("d:/games/x") && !driveFolder("\\\\server\\share\\x") && !driveFolder("C:") && !driveFolder("C:\\") &&
                  !driveFolder("\\\\?\\C:\\x") && !driveFolder("C:\\a\"b") && !driveFolder("C:\\a:b") && !driveFolder("relative\\x") && !driveFolder("C:\\a\nb"),
              "a folder on a drive of this PC, never a network or device path");
        check(tidy("C:/Games//X/") == "C:\\Games\\X" && tidy("C:\\") == "C:\\" && tidy("C:\\a\\\\b\\\\") == "C:\\a\\b", "slashes become backslashes, none doubled, none at the end");
        check(programInside("game.exe") && programInside("bin\\x64\\Game.EXE") && programInside("bin/game.exe"), "a program below the folder");
        check(!programInside("..\\game.exe") && !programInside("bin\\..\\..\\game.exe") && !programInside("C:\\x\\game.exe") && !programInside("\\game.exe") &&
                  !programInside("game.bat") && !programInside("game.exe ") && !programInside(".exe") && !programInside("a\\\\b.exe") && !programInside("a\\.\\b.exe"),
              "nothing that leaves the folder, nothing that is not a program");
        check(below("C:\\Games\\X\\bin\\g.exe", "C:\\Games\\X") && below("c:\\games\\x\\g.exe", "C:\\Games\\X\\") && !below("C:\\Games\\XY\\g.exe", "C:\\Games\\X") &&
                  !below("C:\\Games\\X", "C:\\Games\\X") && !below("D:\\Games\\X\\g.exe", "C:\\Games\\X"),
              "below a folder is below it, not beside a folder whose name starts the same");
        check(cleanName("  Meadow\tKeep\r\n ") == "Meadow Keep" && cleanName("\x01\x02").empty(), "a name is one line");
        std::string longName;
        for (int k = 0; k < 100; ++k) longName += "\xC3\xA9";
        const std::string cut = cleanName(longName);
        check(cut.size() == 120 && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0x80 && static_cast<unsigned char>(cut[118]) == 0xC3, "a long name is cut between characters");
    }

    // ---- Steam's word for what an app is
    check(steamKindIsGame("Game") && steamKindIsGame("game") && steamKindIsGame("Demo") && steamKindIsGame("beta"), "a game, its demo and its test version are games");
    check(!steamKindIsGame("Tool") && !steamKindIsGame("Application") && !steamKindIsGame("Video") && !steamKindIsGame("Music") && !steamKindIsGame("Config") &&
              !steamKindIsGame("DLC") && !steamKindIsGame(""),
          "a tool, an application, a film, music, an add-on are not");

    // ---- The Epic Games Launcher
    {
        const Found g = epicGame(epicItem("Meadow Keep", "D:\\\\Epic Games\\\\MeadowKeep", "MeadowKeep/Binaries/Win64/MeadowKeep.exe"));
        check(g.ok && g.store == "epic" && g.name == "Meadow Keep" && g.folder == "D:\\Epic Games\\MeadowKeep" &&
                  g.program == "D:\\Epic Games\\MeadowKeep\\MeadowKeep\\Binaries\\Win64\\MeadowKeep.exe" && g.id == "Meadow",
              "a game the launcher installed, with the program it starts");
        check(!epicGame(epicItem("Unreal Engine", "C:\\\\Program Files\\\\Epic Games\\\\UE_5.4", "Engine/Binaries/Win64/UnrealEditor.exe", "\"public\", \"engines\", \"applications\"")).ok,
              "Unreal Engine itself is not a game: the launcher does not call it one");
        check(!epicGame(epicItem("A Tool", "C:\\\\Tools\\\\T", "t.exe", "\"public\", \"applications\"")).ok && !epicGame(epicItem("A Tool", "C:\\\\Tools\\\\T", "t.exe", "")).ok,
              "an application without the launcher's word that it is a game is not one");
        std::string item = epicItem("Meadow Keep", "D:\\\\Epic\\\\MeadowKeep", "MeadowKeep.exe");
        const std::string was = "\"bIsIncompleteInstall\": false";
        item.replace(item.find(was), was.size(), "\"bIsIncompleteInstall\": true");
        check(!epicGame(item).ok, "a game that is still being installed is not listed");
        item = epicItem("Meadow Keep: The Cellar", "D:\\\\Epic\\\\MeadowKeep", "");
        item.replace(item.find("\"AppName\": \"Meadow\""), 19, "\"AppName\": \"Cellar\"");
        check(!epicGame(item).ok, "an add-on, which names the game it belongs to, is not listed");
        check(!epicGame(epicItem("Net Game", "\\\\\\\\server\\\\share\\\\Game", "g.exe")).ok && !epicGame(epicItem("", "D:\\\\Epic\\\\X", "g.exe")).ok,
              "no game without a folder on this PC, none without a name");
        const Found noProgram = epicGame(epicItem("Meadow Keep", "D:\\\\Epic\\\\MeadowKeep", "..\\\\..\\\\Windows\\\\System32\\\\cmd.exe"));
        check(noProgram.ok && noProgram.program.empty(), "a record whose program leaves the game's folder: the game is listed, the program is not taken from it");
        check(!epicGame("").ok && !epicGame("[]").ok && !epicGame("{\"AppCategories\": \"games\"}").ok && !epicGame("not json at all").ok, "anything that is not a record gives nothing");
    }

    // ---- GOG
    {
        const Found g = gogGame("1207658924", "Harbor Lights", "D:\\GOG Games\\Harbor Lights", "D:\\GOG Games\\Harbor Lights\\bin\\HarborLights.exe", "");
        check(g.ok && g.store == "gog" && g.name == "Harbor Lights" && g.folder == "D:\\GOG Games\\Harbor Lights" && g.program == "D:\\GOG Games\\Harbor Lights\\bin\\HarborLights.exe",
              "a GOG game with its program");
        check(!gogGame("1", "Harbor Lights - Soundtrack", "D:\\GOG Games\\Harbor Lights", "", "1207658924").ok, "something that depends on another game is an add-on");
        const Found away = gogGame("2", "Harbor Lights", "D:\\GOG Games\\Harbor Lights", "C:\\Windows\\System32\\cmd.exe", "");
        check(away.ok && away.program.empty(), "a program outside the game's folder is not taken from the record");
        check(!gogGame("3", "", "D:\\GOG Games\\X", "", "").ok && !gogGame("4", "X", "", "", "").ok && !gogGame("5", "X", "\\\\nas\\games\\X", "", "").ok, "no name or no local folder: nothing");
    }

    // ---- Ubisoft Connect
    {
        const Found g = ubisoftGame("635", "C:/Program Files (x86)/Ubisoft/Ubisoft Game Launcher/games/Old Quarry/", "Old Quarry");
        check(g.ok && g.store == "ubisoft" && g.name == "Old Quarry" && g.folder == "C:\\Program Files (x86)\\Ubisoft\\Ubisoft Game Launcher\\games\\Old Quarry" && g.program.empty(),
              "a Ubisoft game: its folder and name; the record names no program");
        check(ubisoftGame("636", "D:\\Ubisoft\\Tin Rocket", "").name == "Tin Rocket", "without a name in Windows' list, the folder's own");
        check(!ubisoftGame("637", "", "X").ok && !ubisoftGame("638", "\\\\server\\x", "X").ok, "no local folder: nothing");
    }

    // ---- The EA app
    {
        const std::string xml =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<DiPManifest version=\"4.0\">\n  <gameTitles>\n    <gameTitle locale=\"de_DE\">Zinnrakete</gameTitle>\n"
            "    <gameTitle locale=\"en_US\">Tin Rocket &amp; Friends</gameTitle>\n  </gameTitles>\n  <runtime>\n    <launcher uid=\"1\">\n"
            "      <name locale=\"en_US\">Tin Rocket</name>\n      <filePath>[HKEY_LOCAL_MACHINE\\SOFTWARE\\Maker\\Tin Rocket\\Install Dir]Bin\\TinRocket.exe</filePath>\n"
            "      <trial>0</trial>\n    </launcher>\n  </runtime>\n</DiPManifest>\n";
        const EaFacts f = eaInstallerData(xml);
        check(f.title == "Tin Rocket & Friends" && f.program == "Bin\\TinRocket.exe", "the EA app's record: the English title and the program after the bracket");
        const Found g = eaGame("E:\\EA Games\\Tin Rocket\\", "Tin Rocket (Windows' name)", f);
        check(g.ok && g.store == "ea" && g.name == "Tin Rocket & Friends" && g.folder == "E:\\EA Games\\Tin Rocket" && g.program == "E:\\EA Games\\Tin Rocket\\Bin\\TinRocket.exe",
              "an EA game with its program");
        const EaFacts none = eaInstallerData("<DiPManifest><runtime><launcher><filePath>[HKEY_LOCAL_MACHINE\\x]..\\..\\cmd.exe</filePath></launcher></runtime></DiPManifest>");
        check(none.program.empty() && none.title.empty(), "a program that leaves the folder is not taken; no title is no title");
        const Found byName = eaGame("E:\\EA Games\\Tin Rocket", "Tin Rocket", none);
        check(byName.ok && byName.name == "Tin Rocket" && byName.program.empty(), "then Windows' name for it, and no program");
        check(eaInstallerData("").title.empty() && eaInstallerData("<gameTitle>").title.empty() && eaInstallerData("<gameTitle locale=\"en_US\">A<b>c</b></gameTitle>").title.empty() &&
                  eaInstallerData("<gameTitles/><filePath/>").program.empty(),
              "broken records give nothing");
        std::string cutXml;
        for (size_t n = 0; n < xml.size(); n += 7) cutXml = eaInstallerData(xml.substr(0, n)).title;      // the sanitizers watch every cut
        check(!eaGame("", "X", f).ok, "no folder: nothing");
    }

    // ---- A folder laid out the way an engine lays a game out
    {
        FolderView unity;
        unity.files = {"Meadow Keep.exe", "UnityPlayer.dll", "UnityCrashHandler64.exe"};
        unity.folders = {"Meadow Keep_Data", "MonoBleedingEdge"};
        check(engineGame(unity).engine == "Unity" && engineGame(unity).program == "Meadow Keep.exe", "a Unity game: its program beside its _Data folder");
        FolderView unreal;
        unreal.files = {"HarborLights.exe", "Manifest_NonUFSFiles_Win64.txt"};
        unreal.folders = {"Engine", "HarborLights"};
        check(engineGame(unreal).engine == "Unreal Engine" && engineGame(unreal).program == "HarborLights.exe", "an Unreal Engine game: the starter beside Engine and the game's own folder");
        FolderView godot;
        godot.files = {"TinRocket.exe", "TinRocket.pck"};
        check(engineGame(godot).engine == "Godot" && engineGame(godot).program == "TinRocket.exe", "a Godot game: its program beside its .pck");
        FolderView maker;
        maker.files = {"OldQuarry.exe", "data.win", "options.ini"};
        check(engineGame(maker).engine == "GameMaker" && engineGame(maker).program == "OldQuarry.exe", "a GameMaker game: data.win beside its one program");

        // Programs that are not games.
        FolderView editor;
        editor.files = {"photoedit.exe", "photoedit.dll", "uninstall.exe", "readme.txt"};
        editor.folders = {"plugins", "locale"};
        check(engineGame(editor).engine.empty(), "a program in an ordinary folder is not a game");
        FolderView browser;
        browser.files = {"browser.exe", "browser_proxy.exe", "d3dcompiler_47.dll", "libEGL.dll", "vulkan-1.dll"};
        browser.folders = {"Locales", "Extensions"};
        check(engineGame(browser).engine.empty(), "a program that draws with Direct3D or Vulkan is still not a game by that alone");
        FolderView engineOnly;
        engineOnly.files = {"UnrealEditor.exe"};
        engineOnly.folders = {"Engine"};
        check(engineGame(engineOnly).engine.empty(), "an editor beside Engine and nothing else is not a game");
        FolderView twoUnity;
        twoUnity.files = {"A.exe", "B.exe"};
        twoUnity.folders = {"A_Data", "B_Data"};
        check(engineGame(twoUnity).engine.empty(), "two games in one folder: nobody guesses which");
        FolderView helpers;
        helpers.files = {"UnityCrashHandler64.exe", "launcher.exe", "data.win"};
        check(engineGame(helpers).engine.empty(), "only helper programs: no game");
        FolderView dataOnly;
        dataOnly.files = {"tool.exe", "other.exe", "data.win"};
        check(engineGame(dataOnly).engine.empty(), "data.win beside two programs: not told");
        FolderView empty;
        check(engineGame(empty).engine.empty(), "an empty folder is nothing");

        check(ownFolder("D:\\Games\\Meadow Keep") && ownFolder("C:\\Program Files\\Meadow Keep"), "a program's own folder");
        check(!ownFolder("C:\\") && !ownFolder("C:\\Windows") && !ownFolder("C:\\Windows\\System32") && !ownFolder("C:\\Program Files") && !ownFolder("C:\\Program Files (x86)\\") &&
                  !ownFolder("D:\\Games") && !ownFolder("C:\\Users") && !ownFolder("C:\\ProgramData") && !ownFolder("\\\\nas\\games\\x") && !ownFolder(""),
              "never a drive, Windows, or a folder all programs share");
        for (const char* name : {"UnityCrashHandler64.exe", "CrashReportClient.exe", "launcher.exe", "unins000.exe", "vc_redist.x64.exe", "Game.exe", "MeadowKeep-Win64-Shipping.exe"})
            check(helperProgram(name) == pfn::finder::helperName(name), std::string("one rule for what a helper program is: ") + name);
    }

    // ---- One list out of many
    {
        std::vector<Found> list;
        Found steam;
        steam.ok = true;
        steam.store = "steam";
        steam.name = "Meadow Keep";
        steam.folder = "D:\\SteamLibrary\\steamapps\\common\\MeadowKeep";
        steam.program = "D:\\SteamLibrary\\steamapps\\common\\MeadowKeep\\MeadowKeep.exe";
        Found installed = steam;
        installed.store = "installed";
        installed.program = "d:\\steamlibrary\\steamapps\\common\\meadowkeep\\MEADOWKEEP.EXE";
        addOnce(list, installed);
        addOnce(list, steam);
        check(list.size() == 1 && list[0].store == "steam", "the same game from Steam and from Windows' list is one game, and Steam's record stays");
        addOnce(list, installed);
        check(list.size() == 1 && list[0].store == "steam", "whatever the order");
        Found folderOnly = steam;
        folderOnly.store = "ubisoft";
        folderOnly.program.clear();
        folderOnly.folder = "E:\\Ubisoft\\Old Quarry";
        Found withProgram = folderOnly;
        withProgram.program = "E:\\Ubisoft\\Old Quarry\\OldQuarry.exe";
        addOnce(list, folderOnly);
        addOnce(list, withProgram);
        check(list.size() == 2 && list[1].program == withProgram.program, "a record that names the program replaces one of the same folder that does not");
        Found bad = steam;
        bad.ok = false;
        bad.folder = "X:\\Other";
        bad.program.clear();
        addOnce(list, bad);
        check(list.size() == 2, "what was refused is never listed");
        Found other = steam;
        other.program = "D:\\SteamLibrary\\steamapps\\common\\MeadowKeep\\MeadowKeepVulkan.exe";
        addOnce(list, other);
        check(list.size() == 3, "two programs of one folder are two entries");
        Found shown = steam;
        shown.store = "installed";
        shown.program = "D:\\SteamLibrary\\steamapps\\common\\MeadowKeep\\MeadowKeep\\Binaries\\Win64\\MeadowKeep-Win64-Shipping.exe";
        Found deeper = shown;
        deeper.folder = "D:\\SteamLibrary\\steamapps\\common\\MeadowKeep\\Game";
        Found elsewhere = shown;
        elsewhere.folder = "D:\\SteamLibrary\\steamapps\\common\\MeadowKeepTwo";
        check(coveredBy(shown, steam) && coveredBy(deeper, steam) && !coveredBy(elsewhere, steam) && !coveredBy(shown, shown),
              "a program Windows lists that is a store's game anyway is that game, not a second one; a folder whose name only starts the same is another game");
        check(std::string(storeName("steam")) == "Steam" && std::string(storeName("ea")) == "EA app" && std::string(storeName("nothing")).empty(), "the stores' names for people");
    }

    std::printf("%d checks\n", checks);
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
