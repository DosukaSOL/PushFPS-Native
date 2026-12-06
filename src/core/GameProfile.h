// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Which settings file and which log are one game's, without Windows (tested on its own:
// tests/unit/ProfileTests.cpp). Until 1.1 both were named after the program's file name alone, so two
// different games called game.exe shared one file of settings and one log.
//
// A game is the full, true path of its program. The plain file "<exe>.ini" (the name every version has
// used, and the name PushFPS's Native mode writes) says inside which game it belongs to ("GamePath=").
// A second game with the same file name gets a file of its own, "<exe>.<8 hex digits>.ini"; the digits are
// made from its path. The log goes by the same name as the settings.
//
//   - A plain file that names no game (written by an older version) becomes the first game's that saves.
//   - A plain file whose game is no longer where the file says (the game was moved, or installed again
//     somewhere else) is taken over by the game that asks. Its settings are first kept under the former
//     game's own name, so a game that comes back (a drive plugged in again) finds them.
//   - A plain file whose game is still there stays that game's: the one asking gets its own file, with
//     the standard settings. Nothing is copied from one game to another.
//   - A game that has a file of its own keeps using it.
//   - A game that gets a file of its own for the first time starts from the settings of the one game of
//     the same file name that is gone from its place, if there is exactly one (the game was moved). With
//     none, or more than one, it starts from the standard settings: nothing is taken on a guess.
#pragma once
#include <string>
#include <vector>

#include "Sha256.h"

namespace pfn::profile {

// What two spellings of one path have in common: ASCII letters in lower case, backslashes. (Windows hands
// out the true path with the case the folders really have; this only evens out what a person typed.)
inline std::string keyOf(const std::string& path) {
    std::string k = path;
    for (char& c : k) {
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
        else if (c == '/') c = '\\';
    }
    while (k.size() > 3 && k.back() == '\\') k.pop_back();
    return k;
}

inline bool same(const std::string& a, const std::string& b) { return keyOf(a) == keyOf(b); }

// Sixteen hex digits made from the path: the same for the same game on every start, different for another
// folder. Not a secret and not for security: a name.
inline std::string idOf(const std::string& path) {
    const std::string k = keyOf(path);
    Sha256 sha;
    sha.add(k.data(), k.size());
    return sha.hex().substr(0, 16);
}

// A program's file name made safe as part of a file name of ours.
inline std::string safeExe(const std::string& exeName) {
    std::string n = exeName;
    for (char& c : n) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 32 || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
    }
    if (n.empty() || n == "." || n == "..") n = "game";
    return n;
}

// The name, without ".ini" or ".log", of a game's files: the plain one, or the game's own.
inline std::string plainStem(const std::string& exeName) { return safeExe(exeName); }
inline std::string ownStem(const std::string& exeName, const std::string& path) { return safeExe(exeName) + "." + idOf(path).substr(0, 8); }

// What is in the games folder for a program of this file name.
struct Found {
    bool plainThere = false;         // "<exe>.ini" exists
    std::string plainGame;           // the game it names (GamePath=); empty: none (an older version wrote it)
    bool plainGameThere = false;     // whether that game's program is still where the file says (or cannot be told: then true)
    bool ownThere = false;           // this game's own "<exe>.<digits>.ini" exists
};

struct Choice {
    bool own = false;                // the game's own file; else the plain one
    bool claim = false;              // the plain file is to carry this game's name from the next save on
    std::string keepFor;             // the plain file's former game (gone): its settings are kept under its own name first
};

inline Choice choose(const std::string& path, const Found& f) {
    Choice c;
    if (f.ownThere) { c.own = true; return c; }
    if (!f.plainThere || f.plainGame.empty()) { c.claim = true; return c; }
    if (same(f.plainGame, path)) return c;
    if (!f.plainGameThere) {
        c.claim = true;
        c.keepFor = f.plainGame;
        return c;
    }
    c.own = true;
    return c;
}

// Another game's own settings file of the same program name.
struct Other {
    std::string file;                // its file name
    std::string game;                // the game it names
    bool gameThere = true;           // whether that game's program is still there (or cannot be told: then true)
};

// The file a game that has none of its own yet takes its first settings from: the only one whose game is
// gone. Empty: start from the standard settings.
inline std::string startFrom(const std::string& path, const std::vector<Other>& others) {
    std::string from;
    for (const Other& o : others) {
        if (o.game.empty() || o.gameThere || same(o.game, path)) continue;
        if (!from.empty()) return {};
        from = o.file;
    }
    return from;
}

}  // namespace pfn::profile
