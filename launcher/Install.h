// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What the app knows about a game before it puts anything beside it, and the putting itself.
// A game folder only ever gets one file from PushFPS Native: its DLL under the name of the graphics
// library the game loads (dxgi.dll for Direct3D 10, 11 and 12, d3d9.dll, d3d8.dll, opengl32.dll or
// vulkan-1.dll), the 64-bit or the 32-bit build as the game is. Another mod's file of that name is
// kept, renamed to <name>.chain.dll, only when the user asks for that; removing undoes both.
#pragma once
#include <string>
#include <vector>

namespace pfn::launcher {

struct Scan {
    bool readable = false;           // a Windows program the app could read
    bool x64 = false;                // a 64-bit program
    bool x86 = false;                // a 32-bit program (PushFPS Native's 32-bit build goes beside it)
    std::vector<std::string> graphics;   // graphics DLLs it imports (d3d11.dll, vulkan-1.dll, ...)
    bool agilitySdk = false;         // a D3D12 folder beside it (Direct3D 12 Agility SDK)
    std::string antiCheat;           // the anti-cheat or online protection found; empty: none
    std::wstring antiCheatWhere;     // the file or folder that showed it
    std::string installAs = "dxgi.dll";  // the library PushFPS Native stands in for in this game
    bool installAsChosen = false;    // chosen by the user rather than read from the program
    // What is beside the game under that name now (the field keeps its old name, "dxgi", in the JSON).
    enum class Dxgi { None, Ours, Other } dxgi = Dxgi::None;
    std::string oursVersion;         // when it is PushFPS Native's
    bool chain = false;              // a <name>.chain.dll beside it
    std::wstring oursElsewhere;      // PushFPS Native beside it under another of the five names
    // A program of the other architecture in the same folder that loads the same library: a DLL of
    // the wrong architecture beside it would stop it starting (the field keeps its old name).
    std::wstring blocker32;
    // What Steam's own record of the game says (Steam games only; read from Steam's files on this PC).
    bool steamGame = false;
    unsigned steamAppId = 0;
    bool steamInfoRead = false;
    std::string steamName;
    bool onlineToo = false;          // Steam lists online play as well as single-player: install only to play offline
    std::string onlineReason;
    std::string apiSummary() const;  // for people: "Direct3D 12", "probably Vulkan or OpenGL", ...
    bool likelySupported() const;
};

// The five names, and the one a game's graphics libraries point to.
const std::vector<std::string>& libraryNames();
std::string libraryFor(const std::vector<std::string>& graphics, bool agilitySdk);
// `as`: one of libraryNames() to install as instead of the one read from the program; empty: read.
Scan scan(const std::wstring& exe, const std::string& as = {});

enum class Result { Ok, Blocked, NotX64, AccessDenied, OtherMod, Failed, Folder32, OfflineOnly };
// `dll64` and `dll86` are the DLLs that ship with the app (pushfps-native-dxgi.dll, the 64-bit one,
// and pushfps-native-x86.dll); NotX64 now means neither a 64-bit nor a 32-bit x86 program (ARM).
// `playsOffline`: the player has said they will play this game offline (needed when Steam lists
// online play for it as well as single-player).
Result install(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, bool keepOther, bool playsOffline,
               const std::string& as, std::wstring& message);
Result remove(const std::wstring& exe, std::wstring& message);
// After the app was updated: PushFPS Native's file beside a game, when it is an older version than
// `version`, is replaced by the app's own (the same name and architecture; nothing else changes). A game
// that is running keeps its file until the next start of the app. True when it was replaced.
bool refresh(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, const std::string& version);

std::wstring folderOf(const std::wstring& path);
std::wstring fileOf(const std::wstring& path);
std::string versionOf(const std::wstring& dll, std::string* product);

}  // namespace pfn::launcher
