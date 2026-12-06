// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What the app knows about a game before it puts anything beside it, and the putting itself.
// A game folder gets PushFPS Native's DLL under the name of the graphics library the game loads (dxgi.dll
// for Direct3D 10, 11 and 12, d3d9.dll, d3d8.dll, opengl32.dll or vulkan-1.dll), the 64-bit or the 32-bit
// build as the game is, and two small notes beside it: which program it is for
// (pushfps-native-target.txt) and what exactly was installed (pushfps-native-install.ini). Another mod's
// file of that name is kept, renamed to <name>.chain.dll, only when the user asks for that; removing
// undoes all of it. Every change is a transaction (src/core/InstallTransaction.h): a step that fails is
// undone, and one that was interrupted is finished or undone the next time.
#pragma once
#include <string>
#include <vector>

namespace pfn::steam {
struct Cache;
}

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
    // The app's own record of what it installed (pushfps-native-install.ini) against what is there.
    // None: nothing of PushFPS Native's is beside the game. Ok: its file and both notes agree.
    // Missing: its file without the record (installed by a version before 1.2, or the record was deleted).
    // Stale: the record or the note of the program does not fit the file that is there.
    enum class Record { None, Ok, Missing, Stale } record = Record::None;
    std::string oursTarget;          // the program PushFPS Native beside this game is for, as its note says
    bool interrupted = false;        // a change to this folder did not finish: Repair finishes or undoes it
    std::wstring folderProblem;      // why PushFPS Native does not write into this folder; empty: it does
    bool needsRepair() const { return interrupted || ((dxgi == Dxgi::Ours || !oursElsewhere.empty()) && record != Record::Ok); }
    // What Install would change in the game's folder, in words, before anything is changed.
    std::vector<std::string> plan(bool keepOther) const;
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
    // Whether PushFPS Native may work in this game at all (src/core/Eligibility.h): verified, offline-only
    // (needs the player's word that they play it offline), unknown (nobody could check it: needs the
    // player's word that it is a single-player game without anti-cheat) or blocked. And the word already
    // given for it, from the app's record when PushFPS Native is installed.
    std::string gameClass = "unknown";
    std::string classReason;
    bool playsOffline = false, singlePlayer = false;
    std::string needs() const;       // the word still missing: "", "offline" or "single-player"
    std::string store;               // where the game is from, when its folder shows it: steam, epic, gog; else empty
    std::string apiSummary() const;  // for people: "Direct3D 12", "probably Vulkan or OpenGL", ...
    bool likelySupported() const;
};

// The five names, and the one a game's graphics libraries point to.
const std::vector<std::string>& libraryNames();
std::string libraryFor(const std::vector<std::string>& graphics, bool agilitySdk);
// `as`: one of libraryNames() to install as instead of the one read from the program; empty: read.
// `cache`: for a run over many games (the app looking at its whole list), so that Steam's files are read once.
Scan scan(const std::wstring& exe, const std::string& as = {}, steam::Cache* cache = nullptr);

// Running: the game (or another program) has the file loaded. UnsafeFolder: a place PushFPS Native does not
// write to. Interrupted: an earlier change to the folder could not be finished or undone yet. Busy: another
// copy of the app is changing this folder right now. NeedsWord: nobody could check the game, and the player
// has not said that it is a single-player game without anti-cheat.
enum class Result { Ok, Blocked, NotX64, AccessDenied, OtherMod, Failed, Folder32, OfflineOnly, Running, UnsafeFolder, Interrupted, Busy, NeedsWord };
// `dll64` and `dll86` are the DLLs that ship with the app (pushfps-native-dxgi.dll, the 64-bit one,
// and pushfps-native-x86.dll); NotX64 now means neither a 64-bit nor a 32-bit x86 program (ARM).
// `playsOffline`: the player has said they will play this game offline (needed when Steam lists
// online play for it as well as single-player). `singlePlayer`: the player has said that this is a
// single-player game without anti-cheat that they play offline (needed for a game nobody could check).
// A word given at an earlier install is kept.
Result install(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, bool keepOther, bool playsOffline, bool singlePlayer,
               const std::string& as, std::wstring& message);
Result remove(const std::wstring& exe, std::wstring& message);
// Finishes or undoes a change to the game's folder that was interrupted, deletes temporary files of
// PushFPS Native's own, and puts its record right when its file is there without one that fits. Never
// installs where nothing was installed, and never starts the game.
Result repair(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, const std::string& version, std::wstring& message);
// When the app starts: an interrupted change to the folder is finished or undone, and PushFPS Native's file
// beside the game, when it is an older version than `version`, is replaced by the app's own (the same name
// and architecture, its record with it). A game that is running keeps its file until the next start of the
// app. True when the file was replaced.
// `backFrom`: after the app went back to the version before, the version it gave up: a game that got that
// version's file gets this one's again (otherwise a file is only ever replaced by a newer one).
bool refresh(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, const std::string& version, const std::string& backFrom = {});
// Only the first half of that: an interrupted change is finished or undone, temporary files go. For a copy
// of the app that does not update games itself (one that is not installed, or PushFPS's own).
void settleInterrupted(const std::wstring& exe);

// A program's headers alone: whether it can be read, its architecture and the graphics libraries it links.
// Nothing else of Scan is filled in.
Scan peek(const std::wstring& exe);

std::wstring folderOf(const std::wstring& path);
std::wstring fileOf(const std::wstring& path);
std::string versionOf(const std::wstring& dll, std::string* product);

}  // namespace pfn::launcher
