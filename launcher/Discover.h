// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Finding games and their own programs on this PC (the rules are src/core/GameFinder.h). Everything is
// read from files that are already here: Steam's list of libraries, its app manifests and its record of
// what it starts for a game, and the game's folder. Nothing is sent anywhere, nothing is changed.
#pragma once
#include <string>
#include <vector>

namespace pfn::launcher {

struct SteamGame {
    unsigned appid = 0;
    std::wstring name;
    std::wstring folder;       // <library>\steamapps\common\<its folder>
};

// The Steam games installed on this PC, by name.
std::vector<SteamGame> steamGames();

// The game's own program when `exe` only starts it (a small starter in the game's top folder, as every
// Unreal Engine game has): PushFPS Native beside the starter is never loaded. Empty when `exe` is the
// game as far as can be told, or when there is doubt.
std::wstring realProgram(const std::wstring& exe);

// The programs of a game's folder that can be the game, the likeliest first: what Steam starts for it
// (Steam's own record), each taken through realProgram; without such a record, the programs in the
// folder itself that draw. Files that exist only. Empty when nothing can be told: then the person chooses.
std::vector<std::wstring> programsOf(const std::wstring& gameFolder);

}  // namespace pfn::launcher
