// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Whether PushFPS Native may work in a game, decided the same way by the app (before it installs) and by
// the DLL (every time the game starts). The answer is one of four classes, and the rule behind them is:
// what nobody could check is not taken for safe.
//
//   Verified     Steam's own record of the game lists single-player and no online play, no Valve Anti-Cheat
//                and no anti-cheat by name, and no anti-cheat was found beside the game or in it.
//   OfflineOnly  Steam lists online play beside single-player. Needs the player's word that they play it
//                offline, given in the app and written into the record of the installation; without that
//                word in the record the DLL does nothing.
//   Unknown      Nobody could check: not a Steam game, or Steam's record of it is missing, unreadable or
//                says nothing about how it is played. Blocked unless the player has said, in the app, that
//                it is a single-player game without anti-cheat that they play offline.
//   Blocked      An anti-cheat or online protection was found, or Steam lists Valve Anti-Cheat, an MMO or
//                multiplayer without single-player. There is no way round this one, in the app or anywhere.
//
// None of this makes a game safe to play online, and PushFPS Native cannot keep a game offline: the word is
// the player's. A DLL that is loaded and does nothing can still be noticed by an anti-cheat.
#pragma once
#include <cstdint>
#include <string>

#include "SteamInfo.h"
#include "TrustedGames.h"

namespace pfn::eligibility {

enum class Class { Verified, OfflineOnly, Unknown, Blocked };

inline const char* name(Class c) {
    switch (c) {
    case Class::Verified: return "verified";
    case Class::OfflineOnly: return "offline-only";
    case Class::Unknown: return "unknown";
    default: return "blocked";
    }
}

struct Inputs {
    std::string antiCheat;      // an anti-cheat found by a file, a loaded module or the program's own name; empty: none
    bool steamGame = false;     // the program is in a Steam library
    uint32_t appid = 0;         // its Steam app, when that could be told
    bool recordRead = false;    // Steam's record of the game was found and read
    steam::Facts facts;         // what the record says
};

struct Verdict {
    Class cls = Class::Unknown;
    std::string reason;         // for people
};

// The word the player has given for this game, as the record of the installation holds it.
struct Words {
    bool playsOffline = false;      // "I play this game offline"
    bool singlePlayer = false;      // "This is a single-player game without anti-cheat, and I play it offline"
};

// `trusted`: the reviewed list (TrustedGames.h); a parameter so the tests can hand in their own.
inline Verdict classify(const Inputs& in, const trusted::Game* list = trusted::kGames, size_t count = trusted::kCount) {
    Verdict v;
    if (!in.antiCheat.empty()) {
        v.cls = Class::Blocked;
        v.reason = in.antiCheat + " was found";
        return v;
    }
    if (in.recordRead && in.facts.found) {
        const steam::Judgement j = steam::judge(in.facts);
        if (j.verdict == steam::Verdict::Blocked) {
            v.cls = Class::Blocked;
            v.reason = j.reason;
            return v;
        }
        if (j.verdict == steam::Verdict::OfflineOnly) {
            v.cls = Class::OfflineOnly;
            v.reason = j.reason;
            return v;
        }
        if (in.facts.has(steam::kSinglePlayer)) {
            v.cls = Class::Verified;
            v.reason = "Steam lists this game as single-player, with no online play and no anti-cheat";
            return v;
        }
    }
    // Nothing above could be told. A game on the reviewed list is single-player by somebody's own look at it.
    if (in.steamGame && in.appid && trusted::find(in.appid, list, count)) {
        v.cls = Class::Verified;
        v.reason = "on PushFPS Native's reviewed list of single-player games";
        return v;
    }
    v.cls = Class::Unknown;
    if (in.recordRead && in.facts.found) v.reason = "Steam's record of this game does not say how it is played";
    else if (in.steamGame) v.reason = "Steam's record of this game could not be read on this PC";
    else v.reason = "not a Steam game, so nobody could check it for anti-cheat or online play";
    return v;
}

// The word a class needs before PushFPS Native works in the game: "", "offline" or "single-player".
inline const char* needs(Class c) { return c == Class::OfflineOnly ? "offline" : c == Class::Unknown ? "single-player" : ""; }

// The stronger word covers the weaker: a player who said "single-player, no anti-cheat, and I play it
// offline" has said they play it offline.
inline bool satisfied(Class c, const Words& w) {
    switch (c) {
    case Class::Verified: return true;
    case Class::OfflineOnly: return w.playsOffline || w.singlePlayer;
    case Class::Unknown: return w.singlePlayer;
    default: return false;
    }
}

}  // namespace pfn::eligibility
