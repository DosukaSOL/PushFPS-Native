// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Anti-cheat and online-only games. PushFPS Native changes what a game draws from inside the game's
// own process, which is exactly what anti-cheat software is built to find: an account can be banned
// for it whatever the intent. So the launcher refuses to install where it finds an anti-cheat, and
// the DLL itself does nothing (shows the game untouched) when one is loaded or lies next to the game.
//
// Pure: the caller lists the names (files and folders beside the game, loaded modules) and these
// functions say whether one belongs to an anti-cheat or an online game, and which. Names are matched
// case-insensitively as whole names or as distinctive parts of names.
#pragma once
#include <cctype>
#include <string>

namespace pfn::anticheat {

inline std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct Match { bool found = false; const char* product = ""; };

// A file, folder or module name (no path). Returns the anti-cheat it belongs to, if any.
inline Match fromName(const std::string& name) {
    const std::string n = lower(name);
    struct Part { const char* part; const char* product; };
    static const Part kParts[] = {
        {"easyanticheat", "Easy Anti-Cheat"},
        {"start_protected_game", "Easy Anti-Cheat"},
        {"eac_launcher", "Easy Anti-Cheat"},
        {"battleye", "BattlEye"},
        {"beclient", "BattlEye"},
        {"beservice", "BattlEye"},
        {"bedaisy", "BattlEye"},
        {"vanguard", "Riot Vanguard"},
        {"vgc.exe", "Riot Vanguard"},
        {"vgk.sys", "Riot Vanguard"},
        {"punkbuster", "PunkBuster"},
        {"pbsvc", "PunkBuster"},
        {"gameguard", "nProtect GameGuard"},
        {"gamemon", "nProtect GameGuard"},
        {"npgg", "nProtect GameGuard"},
        {"xigncode", "XIGNCODE3"},
        {"anticheatexpert", "Anti-Cheat Expert"},
        {"ace-base", "Anti-Cheat Expert"},
        {"sguard", "Anti-Cheat Expert"},
        {"mhyprot", "miHoYo anti-cheat"},
        {"equ8", "EQU8"},
        {"faceit", "FACEIT"},
        {"ricochet", "Ricochet"},
        {"randgrid", "Ricochet"},
        {"atvi-", "Ricochet"},
        {"wellbia", "XIGNCODE3"},
        {"nexon", "Nexon Game Security"},
        {"hackshield", "AhnLab HackShield"},
        {"anti-cheat", "an anti-cheat"},
        {"anticheat", "an anti-cheat"},
        {"anti_cheat", "an anti-cheat"},
    };
    for (const Part& p : kParts)
        if (n.find(p.part) != std::string::npos) return {true, p.product};
    // PunkBuster's folder is called "pb" and BattlEye's launcher "<game>_BE.exe".
    if (n == "pb") return {true, "PunkBuster"};
    if (n == "esea" || n == "eseaclient.exe") return {true, "ESEA"};
    if (n.size() > 7 && n.compare(n.size() - 7, 7, "_be.exe") == 0) return {true, "BattlEye"};
    return {};
}

// The game's own executable (no path): online games whose protection does not always leave a file
// beside the game (VAC, Warden-like checks, kernel drivers installed elsewhere).
inline Match fromExe(const std::string& exe) {
    const std::string n = lower(exe);
    struct Name { const char* exe; const char* product; };
    static const Name kNames[] = {
        {"cs2.exe", "Valve Anti-Cheat"},
        {"csgo.exe", "Valve Anti-Cheat"},
        {"dota2.exe", "Valve Anti-Cheat"},
        {"tf_win64.exe", "Valve Anti-Cheat"},
        {"hl2.exe", "Valve Anti-Cheat"},
        {"deadlock.exe", "Valve Anti-Cheat"},
        {"valorant.exe", "Riot Vanguard"},
        {"valorant-win64-shipping.exe", "Riot Vanguard"},
        {"leagueclient.exe", "Riot Vanguard"},
        {"league of legends.exe", "Riot Vanguard"},
        {"overwatch.exe", "Blizzard's anti-cheat"},
        {"wow.exe", "Blizzard's anti-cheat"},
        {"diablo iv.exe", "Blizzard's anti-cheat"},
        {"cod.exe", "Ricochet"},
        {"cod24-cod.exe", "Ricochet"},
        {"modernwarfare.exe", "Ricochet"},
        {"blackops6.exe", "Ricochet"},
        {"r5apex.exe", "Easy Anti-Cheat"},
        {"r5apex_dx12.exe", "Easy Anti-Cheat"},
        {"fortniteclient-win64-shipping.exe", "Easy Anti-Cheat"},
        {"rainbowsix.exe", "BattlEye"},
        {"rainbowsix_be.exe", "BattlEye"},
        {"tslgame.exe", "BattlEye"},
        {"destiny2.exe", "BattlEye"},
        {"escapefromtarkov.exe", "BattlEye"},
        {"rustclient.exe", "Easy Anti-Cheat"},
        {"dayz_x64.exe", "BattlEye"},
        {"pubg.exe", "BattlEye"},
        {"genshinimpact.exe", "miHoYo anti-cheat"},
        {"starrail.exe", "miHoYo anti-cheat"},
        {"zenlesszonezero.exe", "miHoYo anti-cheat"},
        {"thefinals.exe", "Easy Anti-Cheat"},
        {"marvel-win64-shipping.exe", "NetEase anti-cheat"},
        {"warframe.x64.exe", "Warframe's anti-cheat"},
        {"eldenring.exe", "Easy Anti-Cheat"},
        {"nightreign.exe", "Easy Anti-Cheat"},
        {"helldivers2.exe", "nProtect GameGuard"},
        {"bf2042.exe", "EA Javelin"},
        {"bf6.exe", "EA Javelin"},
    };
    for (const Name& k : kNames)
        if (n == k.exe) return {true, k.product};
    return fromName(n);
}

}  // namespace pfn::anticheat
