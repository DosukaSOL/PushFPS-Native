// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What the app knows about a game before it puts anything beside it, and the putting itself.
// A game folder only ever gets one file from PushFPS Native (dxgi.dll); another mod's dxgi.dll is
// kept, renamed to dxgi.chain.dll, only when the user asks for that; removing undoes both.
#pragma once
#include <string>
#include <vector>

namespace pfn::launcher {

struct Scan {
    bool readable = false;           // a Windows program the app could read
    bool x64 = false;
    std::vector<std::string> graphics;   // graphics DLLs it imports (d3d11.dll, vulkan-1.dll, ...)
    bool agilitySdk = false;         // a D3D12 folder beside it (Direct3D 12 Agility SDK)
    std::string antiCheat;           // the anti-cheat or online protection found; empty: none
    std::wstring antiCheatWhere;     // the file or folder that showed it
    enum class Dxgi { None, Ours, Other } dxgi = Dxgi::None;
    std::string oursVersion;         // when it is PushFPS Native's
    bool chain = false;              // a dxgi.chain.dll beside it
    std::wstring blocker32;          // a 32-bit program in the same folder: a 64-bit dxgi.dll would stop it starting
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

Scan scan(const std::wstring& exe);

enum class Result { Ok, Blocked, NotX64, AccessDenied, OtherMod, Failed, Folder32, OfflineOnly };
// `ourDll` is the dxgi.dll that ships with the app (its file name there is pushfps-native-dxgi.dll).
// `playsOffline`: the player has said they will play this game offline (needed when Steam lists
// online play for it as well as single-player).
Result install(const std::wstring& exe, const std::wstring& ourDll, bool keepOther, bool playsOffline, std::wstring& message);
Result remove(const std::wstring& exe, std::wstring& message);

std::wstring folderOf(const std::wstring& path);
std::wstring fileOf(const std::wstring& path);
std::string versionOf(const std::wstring& dll, std::string* product);

}  // namespace pfn::launcher
