// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Finding games and their own programs on this PC (the rules are src/core/GameFinder.h). Everything is
// read from files that are already here: Steam's list of libraries, its app manifests and its record of
// what it starts for a game, and the game's folder. Nothing is sent anywhere, nothing is changed.
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace pfn::steam {
struct Cache;
}

namespace pfn::launcher {

struct SteamGame {
    unsigned appid = 0;
    std::wstring name;
    std::wstring folder;       // <library>\steamapps\common\<its folder>
};

// The Steam games installed on this PC, by name. What Steam's own record calls a tool, an application, a
// film or music is left out (where the record cannot be read, Steam's runtimes are left out by their names).
std::vector<SteamGame> steamGames(steam::Cache* cache = nullptr);

// The game's own program when `exe` only starts it (a small starter in the game's top folder, as every
// Unreal Engine game has): PushFPS Native beside the starter is never loaded. Empty when `exe` is the
// game as far as can be told, or when there is doubt.
std::wstring realProgram(const std::wstring& exe);

// The programs of a game's folder that can be the game, the likeliest first: what Steam starts for it
// (Steam's own record), each taken through realProgram; without such a record, the programs in the
// folder itself that draw. Files that exist only. Empty when nothing can be told: then the person chooses.
std::vector<std::wstring> programsOf(const std::wstring& gameFolder, steam::Cache* cache = nullptr);

// A game found on this PC (the rules are src/core/GameSources.h): what a games store's own record says is
// installed, or a program Windows lists as installed whose folder is laid out as a game engine lays a
// game out. Never a program that is not a game.
struct FoundGame {
    std::string store;         // steam, epic, gog, ubisoft, ea, installed
    std::wstring name;         // for people
    std::wstring folder;       // the game's folder
    std::wstring program;      // the game's own program; empty: the records do not say which (the person chooses in `folder`)
    std::string engine;        // for "installed": the engine whose layout showed that it is a game
};

// Every game found, by name. Read-only and local: files and registry values that are already here.
// `stop` ends it early (what was found so far is returned).
std::vector<FoundGame> foundGames(const std::atomic<bool>* stop = nullptr, steam::Cache* cache = nullptr);

// A program's own icon as size x size pixels, four bytes each (red, green, blue, alpha, not multiplied).
// False when the program has none.
bool iconPixels(const std::wstring& exe, int size, std::vector<uint8_t>& rgba);

}  // namespace pfn::launcher
