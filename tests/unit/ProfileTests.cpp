// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Which settings file and log are one game's (src/core/GameProfile.h): the names, every case of the
// choice, and a pretend games folder in which several games with the same file name are installed, moved,
// taken away and brought back, where no game may ever read or write another game's settings.
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../../src/core/GameProfile.h"
#include "../../src/core/Settings.h"

using namespace pfn;
using namespace pfn::profile;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

namespace {

// The games folder and the disks, in memory; the steps are those of Paths.cpp's gameFiles() and
// saveGameSettings(), over this instead of Windows.
struct World {
    std::map<std::string, std::string> files;      // the games folder: file name -> text
    std::set<std::string> programs;                // the programs that exist (by key)
    std::set<char> unplugged;                      // drives that are not there: nothing on them can be asked about

    bool there(const std::string& path) const {
        const std::string k = keyOf(path);
        if (k.size() > 1 && unplugged.count(k[0])) return true;         // cannot be told: counts as still there
        return programs.count(k) != 0;
    }
    struct Files {
        std::string settings, readFrom;
        Choice choice;
        std::string keepAs;
    };
    Files of(const std::string& path) const {
        const std::string exe = path.substr(path.find_last_of('\\') + 1);
        Found f;
        const std::string plain = plainStem(exe) + ".ini", own = ownStem(exe, path) + ".ini";
        f.ownThere = files.count(own) != 0;
        f.plainThere = files.count(plain) != 0;
        if (f.plainThere && !f.ownThere) {
            f.plainGame = settings_file::parse(files.at(plain)).gamePath;
            f.plainGameThere = f.plainGame.empty() || there(f.plainGame);
        }
        Files r;
        r.choice = choose(path, f);
        r.settings = r.choice.own ? own : plain;
        if (!r.choice.keepFor.empty()) r.keepAs = ownStem(exe, r.choice.keepFor) + ".ini";
        r.readFrom = r.settings;
        if (r.choice.own && !f.ownThere) {
            std::vector<Other> others;
            for (auto& e : files) {
                if (e.first.size() != plain.size() + 9 || e.first.compare(0, plainStem(exe).size() + 1, plainStem(exe) + ".") != 0) continue;
                Other o;
                o.file = e.first;
                o.game = settings_file::parse(e.second).gamePath;
                o.gameThere = o.game.empty() || there(o.game);
                others.push_back(o);
            }
            const std::string from = startFrom(path, others);
            if (!from.empty()) r.readFrom = from;
        }
        return r;
    }
    Settings load(const std::string& path) const {
        const Files f = of(path);
        return files.count(f.readFrom) ? settings_file::parse(files.at(f.readFrom)) : Settings{};
    }
    void save(const std::string& path, Settings s) {
        const Files f = of(path);
        if (!f.keepAs.empty() && !files.count(f.keepAs)) files[f.keepAs] = files[f.settings];
        s.gamePath = path;
        files[f.settings] = settings_file::write(s);
    }
    void install(const std::string& path) {
        programs.insert(keyOf(path));
        save(path, load(path));          // an installation writes the game's name into its settings file
    }
};

// A setting that tells games apart: each game sets its own value and must always read it back.
int mark(const Settings& s) { return s.fpsLimit; }
Settings marked(Settings s, int m) {
    s.fpsLimit = m;
    return s;
}

}  // namespace

int main() {
    // ---- Names
    check(keyOf("C:\\Games\\Foo\\Game.EXE") == "c:\\games\\foo\\game.exe", "the key is the path in lower case");
    check(keyOf("C:/Games/Foo/game.exe") == keyOf("c:\\games\\foo\\GAME.exe"), "slashes and the case of ASCII letters do not make another game");
    check(keyOf("C:\\Games\\Foo\\") == keyOf("C:\\Games\\Foo"), "a backslash at the end does not either");
    check(keyOf("C:\\Spiele\\\xc3\x84pfel\\game.exe") != keyOf("C:\\Spiele\\\xc3\xa4pfel\\game.exe"), "letters outside ASCII are compared as they are (Windows hands out the true spelling)");
    check(same("D:\\A\\game.exe", "d:/a/GAME.exe") && !same("D:\\A\\game.exe", "D:\\B\\game.exe"), "same and not the same");
    check(idOf("C:\\Games\\Foo\\game.exe").size() == 16 && idOf("C:\\Games\\Foo\\game.exe") == idOf("c:/games/foo/GAME.EXE"), "one game, one id, sixteen digits");
    check(idOf("C:\\Games\\Foo\\game.exe") != idOf("C:\\Games\\Bar\\game.exe"), "another folder, another id");
    check(idOf("C:\\Games\\Foo\\game.exe").find_first_not_of("0123456789abcdef") == std::string::npos, "the id is hex digits");
    check(plainStem("game.exe") == "game.exe" && ownStem("game.exe", "C:\\A\\game.exe") == "game.exe." + idOf("C:\\A\\game.exe").substr(0, 8), "the plain name and a game's own");
    check(safeExe("a:b*c?.exe") == "a_b_c_.exe" && safeExe("..") == "game" && safeExe("") == "game" && safeExe("x\\y/z.exe") == "x_y_z.exe", "a file name is made safe");
    {
        // Long and Unicode paths: nothing is cut, and the settings file carries them through.
        std::string deep = "C:";
        for (int k = 0; k < 60; ++k) deep += "\\\xe6\xb8\xb8\xe6\x88\x8f folder " + std::to_string(k);
        deep += "\\game.exe";
        check(deep.size() > 1000 && idOf(deep) != idOf(deep + "x") && keyOf(deep).size() == deep.size(), "a long path with other alphabets is a game like any other");
        Settings s;
        s.gamePath = deep;
        check(settings_file::parse(settings_file::write(s)).gamePath == deep, "the settings file carries a long path with other alphabets");
        Settings none;
        check(settings_file::write(none).find("GamePath=") == std::string::npos, "a settings file with no game names none (as every older version wrote it)");
        Settings bad;
        bad.gamePath = std::string(5000, 'x');
        bad.clamp();
        check(bad.gamePath.empty(), "a path longer than any path is not kept");
    }

    // ---- The choice, case by case
    const std::string A = "C:\\Games\\One\\game.exe", B = "D:\\Other\\game.exe";
    {
        Found f;
        Choice c = choose(A, f);
        check(!c.own && c.claim && c.keepFor.empty(), "no file at all: the plain one, claimed");
        f.plainThere = true;
        c = choose(A, f);
        check(!c.own && c.claim && c.keepFor.empty(), "a plain file that names no game (an older version's): this game's, claimed");
        f.plainGame = "c:/games/one/GAME.exe";
        f.plainGameThere = true;
        c = choose(A, f);
        check(!c.own && !c.claim && c.keepFor.empty(), "the plain file names this game: used as it is");
        c = choose(B, f);
        check(c.own && !c.claim && c.keepFor.empty(), "the plain file names another game that is still there: a file of its own");
        f.plainGameThere = false;
        c = choose(B, f);
        check(!c.own && c.claim && c.keepFor == f.plainGame, "the plain file's game is gone: taken over, and the former game's settings kept first");
        f.ownThere = true;
        c = choose(B, f);
        check(c.own && !c.claim && c.keepFor.empty(), "a game with a file of its own keeps using it, whatever the plain file says");
    }

    // ---- A games folder over time
    {
        // An older version's file, then two games of the same name.
        World w;
        w.files["game.exe.ini"] = settings_file::write(marked(Settings{}, 144));       // written by 1.1: names no game
        w.install(A);
        check(mark(w.load(A)) == 144 && w.of(A).settings == "game.exe.ini", "the first game keeps the settings an older version wrote, in the plain file");
        w.install(B);
        check(mark(w.load(B)) == 0 && w.of(B).settings != "game.exe.ini", "a second game of the same name starts with the standard settings, in a file of its own");
        w.save(B, marked(w.load(B), 60));
        w.save(A, marked(w.load(A), 120));
        check(mark(w.load(A)) == 120 && mark(w.load(B)) == 60, "each reads back what it saved");
        check(w.files.size() == 2, "two games, two files");
        // PushFPS's Native mode writes the plain file by the program's name, and keeps the lines it does not show.
        std::string text = w.files["game.exe.ini"];
        const size_t at = text.find("FPSLimit=120");
        check(at != std::string::npos, "the fixture's line is where it is expected");
        if (at != std::string::npos) text.replace(at, 12, "FPSLimit=90");
        w.files["game.exe.ini"] = text;
        check(mark(w.load(A)) == 90 && mark(w.load(B)) == 60 && w.of(A).settings == "game.exe.ini", "a change PushFPS writes into the plain file reaches the first game, and only it");
    }
    {
        // A game is moved: it finds its settings again; the place it left gets nothing mixed up.
        World w;
        w.install(A);
        w.save(A, marked(w.load(A), 75));
        const std::string moved = "E:\\SteamLibrary\\One\\game.exe";
        w.programs.erase(keyOf(A));
        w.install(moved);
        check(mark(w.load(moved)) == 75 && w.of(moved).settings == "game.exe.ini", "a moved game takes its settings with it");
        check(w.files.count(ownStem("game.exe", A) + ".ini") == 1, "what the old place had is kept under the old place's own name");
        w.save(moved, marked(w.load(moved), 100));
        // The game comes back to its old place as well (a copy): each has its own.
        w.install(A);
        check(mark(w.load(A)) == 75 && mark(w.load(moved)) == 100, "a game back in its old place finds what it had there; the moved one keeps its own");
    }
    {
        // The second game of a name is moved (its settings were in a file of its own): it starts from them.
        World w;
        w.install(A);
        w.install(B);
        w.save(B, marked(w.load(B), 85));
        const std::string movedB = "G:\\Moved\\game.exe";
        w.programs.erase(keyOf(B));
        check(mark(w.load(movedB)) == 85, "a moved game whose settings were in a file of its own starts from them");
        w.install(movedB);
        check(mark(w.load(movedB)) == 85 && w.of(movedB).settings == ownStem("game.exe", movedB) + ".ini", "and has them in its own file from its installation on");
        check(mark(w.load(A)) == 0, "the first game is not touched by it");
        // Two games of the name are gone: whose settings would a third take? Nobody's.
        World v;
        v.install(A);
        v.install(B);
        v.save(B, marked(v.load(B), 85));
        const std::string C = "H:\\Third\\game.exe";
        v.install(C);
        v.save(C, marked(v.load(C), 30));
        v.programs.erase(keyOf(B));
        v.programs.erase(keyOf(C));
        check(mark(v.load("I:\\New\\game.exe")) == 0, "with two games of the name gone, a new one takes neither's settings");
        auto one = [](const std::string& game, bool there) {
            Other o;
            o.file = "x.ini";
            o.game = game;
            o.gameThere = there;
            return std::vector<Other>(1, o);
        };
        check(startFrom(A, std::vector<Other>()).empty() && startFrom(A, one("", false)).empty() && startFrom(A, one(A, false)).empty() && startFrom(A, one(B, true)).empty() &&
                  startFrom(A, one(B, false)) == "x.ini",
              "the start: only from a file that names another game that is gone");
    }
    {
        // A drive that is unplugged: nobody takes its game's settings.
        World w;
        const std::string ext = "F:\\Games\\game.exe";
        w.install(ext);
        w.save(ext, marked(w.load(ext), 48));
        w.programs.erase(keyOf(ext));
        w.unplugged.insert('f');
        w.install(B);
        check(mark(w.load(B)) == 0 && w.of(B).settings != "game.exe.ini", "a game on a drive that is not plugged in keeps the plain file: another game does not take it");
        w.unplugged.clear();
        w.programs.insert(keyOf(ext));
        check(mark(w.load(ext)) == 48, "and finds its settings when the drive is back");
    }
    {
        // Many games, every order of saving: nobody ever reads another's mark.
        std::vector<std::string> games;
        for (int k = 0; k < 6; ++k) games.push_back(std::string(1, char('C' + k)) + ":\\G" + std::to_string(k) + "\\game.exe");
        unsigned seed = 20261206;
        auto next = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
        int crossed = 0, rounds = 0;
        for (int run = 0; run < 400; ++run) {
            World w;
            std::map<std::string, int> wrote;
            for (int step = 0; step < 40; ++step) {
                const std::string& g = games[next() % games.size()];
                const unsigned what = next() % 4;
                if (what == 0 || !w.programs.count(keyOf(g))) {
                    w.install(g);
                    if (!wrote.count(g)) wrote[g] = mark(w.load(g));
                } else if (what == 1) {
                    const int m = int(next() % 400) + 20;
                    w.save(g, marked(w.load(g), m));
                    wrote[g] = m;
                }
                for (auto& e : wrote)
                    if (w.programs.count(keyOf(e.first)) && mark(w.load(e.first)) != e.second) ++crossed;
                ++rounds;
            }
        }
        check(crossed == 0, "six games of one name, installed and saved in every order: none ever reads another's settings (" + std::to_string(crossed) + " of " + std::to_string(rounds) + ")");
    }

    std::printf("%d checks\n", checks);
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
