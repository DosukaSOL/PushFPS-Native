// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The reviewed list: Steam games somebody has looked at and found to be single-player, with no online play
// and no anti-cheat, for the case that Steam's own record of the game cannot be read on a PC. It only ever
// lifts a game from "nobody could check" to "verified"; it never lifts a block, and it is not consulted
// when Steam's record can be read (the record then decides).
//
// THE LIST IS EMPTY, on purpose. An entry is added only by a reviewed change to this file that says, in its
// commit message: the game and its Steam app number, who looked, on which date, and what was looked at (the
// store page's categories, the absence of an anti-cheat in the game's folder and in its EULA, that the game
// has no online mode). docs/ELIGIBILITY.md has the checklist. When in doubt, the game stays off the list:
// the player can still give their own word in the app.
#pragma once
#include <cstddef>
#include <cstdint>

namespace pfn::trusted {

struct Game {
    uint32_t appid;
    const char* name;
    const char* reviewed;       // who and when, as in the commit that added it
};

// (A first entry replaces the placeholder; kCount counts real entries only.)
inline constexpr Game kGames[] = {{0, "", ""}};
inline constexpr size_t kCount = 0;

inline const Game* find(uint32_t appid, const Game* list = kGames, size_t count = kCount) {
    for (size_t i = 0; i < count; ++i)
        if (list[i].appid == appid && appid != 0) return &list[i];
    return nullptr;
}

}  // namespace pfn::trusted
