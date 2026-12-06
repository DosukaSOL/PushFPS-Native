// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The PushFPS Native app: the games PushFPS Native is installed in, their settings, and the safety
// notice. It never runs a game and never reads a game's memory; its only connection is its own signed
// update (Update.h), and its links open in the browser. From a command line (for scripts and tests):
//   "PushFPS Native.exe" --check <game.exe>      what it finds (exit 0 fine, 3 blocked, 4 not an x64 or
//                                                 x86 program, 7 a program of the other architecture beside
//                                                 it that loads the same library, 8 online play too)
//   "PushFPS Native.exe" --install <game.exe> [--keep-other] [--offline] [--as <library>]
//       --offline: the player will play this game offline (needed where Steam lists online play too)
//       --as: dxgi.dll, d3d9.dll, d3d8.dll, opengl32.dll or vulkan-1.dll instead of the one read from the game
//   "PushFPS Native.exe" --check <game.exe> --json  the same, as one line of JSON (for PushFPS's Native mode)
//   "PushFPS Native.exe" --remove <game.exe>
//   "PushFPS Native.exe" --install-app [--no-start]   installs the app for this Windows account
//   "PushFPS Native.exe" --uninstall-app [--quiet]    removes it (Windows' list of apps runs this)
//   "PushFPS Native.exe" --verify-signature <file> <file.sig>   checks a release's signature with the app's key
#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/core/Redact.h"
#include "../src/core/Paths.h"
#include "../src/core/Settings.h"
#include "Discover.h"
#include "Install.h"
#include "Update.h"

#define PFN_WIDE2(x) L##x
#define PFN_WIDE(x) PFN_WIDE2(x)
#define PFN_VERSION_STRING_W PFN_WIDE(PFN_VERSION_STRING)

using Microsoft::WRL::ComPtr;
using namespace pfn;
using namespace pfn::launcher;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

const ImVec4 kGreen(0.553f, 0.949f, 0.216f, 1.0f);
const ImVec4 kMuted(0.62f, 0.65f, 0.68f, 1.0f);
const ImVec4 kWarn(1.0f, 0.74f, 0.33f, 1.0f);
const ImVec4 kBad(1.0f, 0.45f, 0.42f, 1.0f);
const wchar_t* kWebsite = L"https://dosukasol.github.io/PushFPS-Native/";
const wchar_t* kRepository = L"https://github.com/DosukaSOL/PushFPS-Native";


// The two builds of the DLL the app copies beside games (the 64-bit one keeps its old file name).
std::wstring dll64() { return appFolder() + L"\\pushfps-native-dxgi.dll"; }
std::wstring dll86() { return appFolder() + L"\\pushfps-native-x86.dll"; }

void out(const std::wstring& line) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) h = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    if (!h || h == INVALID_HANDLE_VALUE) return;
    const std::string s = paths::narrow(line) + "\r\n";
    DWORD w = 0;
    WriteFile(h, s.data(), DWORD(s.size()), &w, nullptr);
}

std::string jsonText(const std::string& v) {
    std::string o = "\"";
    for (unsigned char c : v) {
        if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += char(c);
    }
    return o + "\"";
}

// What --check finds, for a program to read: every field the app's own window shows.
// The game's own settings file, and the app's log of what it changed (both defined further down).
Settings loadSettings(const std::wstring& exe);
bool saveSettings(const std::wstring& exe, const Settings& s);
bool setEnabled(const std::wstring& exe, bool on, std::wstring& message);
void appLog(const wchar_t* action, const std::wstring& exe, int code, const std::wstring& message);

std::string checkJson(const Scan& s, int code, bool keepOther, bool enabled, const paths::GameFiles& files, const std::wstring& starterFor) {
    const char* dxgi = s.dxgi == Scan::Dxgi::None ? "none" : s.dxgi == Scan::Dxgi::Ours ? "ours" : "other";
    std::string j = "{\"schema\":1";
    j += ",\"code\":" + std::to_string(code);
    j += std::string(",\"readable\":") + (s.readable ? "true" : "false");
    j += std::string(",\"x64\":") + (s.x64 ? "true" : "false");
    j += std::string(",\"arch\":\"") + (s.x64 ? "x64" : s.x86 ? "x86" : "other") + "\"";
    j += ",\"installAs\":" + jsonText(s.installAs);
    j += ",\"oursElsewhere\":" + jsonText(paths::narrow(s.oursElsewhere));
    j += ",\"graphics\":" + jsonText(s.apiSummary());
    j += std::string(",\"likelySupported\":") + (s.likelySupported() ? "true" : "false");
    j += ",\"antiCheat\":" + jsonText(s.antiCheat);
    j += ",\"antiCheatWhere\":" + jsonText(paths::narrow(s.antiCheatWhere == L"Steam's record of the game" ? s.antiCheatWhere : fileOf(s.antiCheatWhere)));
    j += std::string(",\"bySteam\":") + (s.antiCheatWhere == L"Steam's record of the game" ? "true" : "false");
    j += std::string(",\"dxgi\":\"") + dxgi + "\"";
    j += ",\"version\":" + jsonText(s.oursVersion);
    j += std::string(",\"chain\":") + (s.chain ? "true" : "false");
    j += ",\"blocker32\":" + jsonText(paths::narrow(s.blocker32));
    j += std::string(",\"steamGame\":") + (s.steamGame ? "true" : "false");
    j += ",\"steamAppId\":" + std::to_string(s.steamAppId);
    j += std::string(",\"steamInfoRead\":") + (s.steamInfoRead ? "true" : "false");
    j += ",\"steamName\":" + jsonText(s.steamName);
    j += std::string(",\"onlineToo\":") + (s.onlineToo ? "true" : "false");
    j += ",\"onlineReason\":" + jsonText(s.onlineReason);
    // Added with 1.2 (revision 2). Older fields keep their names and meanings; a reader that does not know
    // these ignores them.
    j += ",\"revision\":3";
    const char* record = s.record == Scan::Record::Ok ? "ok" : s.record == Scan::Record::Missing ? "missing" : s.record == Scan::Record::Stale ? "stale" : "none";
    j += std::string(",\"record\":\"") + record + "\"";
    j += ",\"target\":" + jsonText(s.oursTarget);
    j += std::string(",\"interrupted\":") + (s.interrupted ? "true" : "false");
    j += std::string(",\"needsRepair\":") + (s.needsRepair() ? "true" : "false");
    j += ",\"folderProblem\":" + jsonText(paths::narrow(s.folderProblem));
    // How PushFPS Native may be used in this game, and the word the player still has to give for it.
    j += ",\"class\":" + jsonText(s.gameClass);
    j += ",\"classReason\":" + jsonText(s.classReason);
    j += ",\"needs\":" + jsonText(s.needs());
    j += std::string(",\"playsOffline\":") + (s.playsOffline ? "true" : "false");
    j += std::string(",\"singlePlayer\":") + (s.singlePlayer ? "true" : "false");
    j += ",\"store\":" + jsonText(s.store);
    // Added with revision 3: whether PushFPS Native is switched on for this game (--disable, --enable, the
    // app's switch). Off: it stays beside the game and does nothing in it.
    j += std::string(",\"enabled\":") + (enabled ? "true" : "false");
    // This game's own files in %LOCALAPPDATA%\PushFPS Native (games\ and logs\): a second game whose program
    // has the same file name gets names of its own. gameId: sixteen hex digits made from the program's path.
    j += ",\"gameId\":" + jsonText(files.id);
    j += ",\"settingsFile\":" + jsonText(paths::narrow(fileOf(files.settings)));
    j += ",\"logFile\":" + jsonText(paths::narrow(fileOf(files.log)));
    // The game's own program when this one only starts it (a starter in the game's top folder): PushFPS
    // Native has to be installed for that one, beside this one it is never loaded. Empty: this is the game.
    j += ",\"starterFor\":" + jsonText(paths::narrow(starterFor));
    j += ",\"plan\":[";
    bool first = true;
    for (const std::string& line : s.plan(keepOther)) {
        j += (first ? "" : ",") + jsonText(line);
        first = false;
    }
    j += "]";
    return j + "}";
}

// What --check answers with, and --install would refuse with, before anything is tried.
int checkCode(const Scan& s) {
    if (!s.antiCheat.empty()) return 3;
    if (!s.folderProblem.empty()) return 10;
    if (s.readable && !s.x64 && !s.x86) return 4;
    if (!s.blocker32.empty()) return 7;
    if (s.onlineToo) return 8;
    if (s.gameClass == "unknown") return 13;        // nobody could check it: --install needs --confirm-single-player
    return 0;
}

int resultCode(Result r) {
    switch (r) {
    case Result::Ok: return 0;
    case Result::Blocked: return 3;
    case Result::NotX64: return 4;
    case Result::AccessDenied: return 5;
    case Result::OtherMod: return 6;
    case Result::Folder32: return 7;
    case Result::OfflineOnly: return 8;
    case Result::Running: return 9;
    case Result::UnsafeFolder: return 10;
    case Result::Interrupted: return 11;
    case Result::Busy: return 12;
    case Result::NeedsWord: return 13;
    default: return 1;
    }
}

Result resultOf(int code) {
    switch (code) {
    case 0: return Result::Ok;
    case 3: return Result::Blocked;
    case 4: return Result::NotX64;
    case 5: return Result::AccessDenied;
    case 6: return Result::OtherMod;
    case 7: return Result::Folder32;
    case 8: return Result::OfflineOnly;
    case 9: return Result::Running;
    case 10: return Result::UnsafeFolder;
    case 11: return Result::Interrupted;
    case 12: return Result::Busy;
    case 13: return Result::NeedsWord;
    default: return Result::Failed;
    }
}

std::vector<std::wstring> loadGames();

int commandLine(int argc, wchar_t** argv) {
    const std::wstring cmd = argv[1];
    bool quiet = false, noStart = false;
    for (int i = 2; i < argc; ++i) {
        quiet = quiet || std::wstring(argv[i]) == L"--quiet";
        noStart = noStart || std::wstring(argv[i]) == L"--no-start";
    }
    if (cmd == L"--install-app") {
        std::wstring why;
        const bool ok = installApp(why, !noStart);
        out(ok ? L"installed in " + installFolder() : L"not installed: " + why);
        return ok ? 0 : 1;
    }
    if (cmd == L"--verify-signature" && argc >= 4) {
        const bool ok = signatureMatches(argv[2], argv[3]);
        out(ok ? L"signature matches the key in the app" : L"signature does NOT match");
        return ok ? 0 : 1;
    }
    if (cmd == L"--uninstall-app") {
        const wchar_t* ask = pushFpsKeepsNative()
                                 ? L"Remove PushFPS Native from this PC?\n\nPushFPS's Native mode still uses it, so your games keep it; remove it from a game there. "
                                   L"Your settings and logs in %LOCALAPPDATA%\\PushFPS Native are kept."
                                 : L"Remove PushFPS Native from this PC, and from every game it is in?\n\nYour settings and logs in "
                                   L"%LOCALAPPDATA%\\PushFPS Native are kept.";
        if (!quiet && MessageBoxW(nullptr, ask, L"PushFPS Native", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return 1;
        std::wstring why;
        uninstallApp(loadGames(), why);
        out(why.empty() ? L"removed" : why);
        return 0;
    }
    if (cmd == L"--steam-games") {
        // The Steam games installed on this PC, from Steam's own files: one line each (app ID, name, folder),
        // or JSON. Nothing is sent anywhere.
        bool json = false;
        for (int i = 2; i < argc; ++i) json = json || std::wstring(argv[i]) == L"--json";
        const std::vector<SteamGame> games = steamGames();
        if (json) {
            std::string j = "{\"schema\":1,\"games\":[";
            for (size_t k = 0; k < games.size(); ++k)
                j += std::string(k ? "," : "") + "{\"appid\":" + std::to_string(games[k].appid) + ",\"name\":" + jsonText(paths::narrow(games[k].name)) + ",\"folder\":" +
                     jsonText(paths::narrow(games[k].folder)) + "}";
            out(paths::widen(j + "]}"));
        } else {
            for (const SteamGame& g : games) out(std::to_wstring(g.appid) + L"\t" + g.name + L"\t" + g.folder);
        }
        return 0;
    }
    if (cmd == L"--find-program" && argc >= 3) {
        // The programs in a game's folder that can be the game, the likeliest first (what Steam starts for it,
        // and the game's own program where that is only a starter). Exit code 1 when nothing can be told.
        bool json = false;
        for (int i = 3; i < argc; ++i) json = json || std::wstring(argv[i]) == L"--json";
        std::wstring folder = argv[2];
        while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
        const std::vector<std::wstring> programs = programsOf(folder);
        if (json) {
            std::string j = "{\"schema\":1,\"programs\":[";
            for (size_t k = 0; k < programs.size(); ++k) j += std::string(k ? "," : "") + jsonText(paths::narrow(programs[k]));
            out(paths::widen(j + "]}"));
        } else {
            for (const std::wstring& p : programs) out(p);
        }
        return programs.empty() ? 1 : 0;
    }
    if (argc < 3) {
        out(L"usage: --check|--install|--remove|--repair|--disable|--enable <game.exe> [--keep-other] [--offline] [--confirm-single-player] [--as <library>] [--json]");
        out(L"       --steam-games [--json]     --find-program <game folder> [--json]");
        return 2;
    }
    const std::wstring exe = argv[2];
    bool keep = false, offline = false, single = false;
    std::string as;
    for (int i = 3; i < argc; ++i) {
        keep = keep || std::wstring(argv[i]) == L"--keep-other";
        offline = offline || std::wstring(argv[i]) == L"--offline";
        // The player's own word, for a game nobody could check: a single-player game without anti-cheat,
        // played offline. Never for a game that is blocked: nothing lifts that.
        single = single || std::wstring(argv[i]) == L"--confirm-single-player";
        if (std::wstring(argv[i]) == L"--as" && i + 1 < argc) as = paths::narrow(argv[++i]);
    }
    bool json = false;
    for (int i = 3; i < argc; ++i) json = json || std::wstring(argv[i]) == L"--json";
    if (cmd == L"--check" && json) {
        const Scan s = scan(exe, as);
        const int code = checkCode(s);
        const paths::GameFiles files = paths::gameFiles(exe);
        out(paths::widen(checkJson(s, code, keep, paths::loadGameSettings(files).enabled, files, realProgram(exe))));
        return code;
    }
    if (cmd == L"--check") {
        const Scan s = scan(exe, as);
        out(L"program: " + std::wstring(s.readable ? (s.x64 ? L"64-bit" : s.x86 ? L"32-bit" : L"not for x64 or x86") : L"not readable"));
        out(L"graphics: " + paths::widen(s.apiSummary()) + L", installed as " + paths::widen(s.installAs));
        out(L"anti-cheat: " + (s.antiCheat.empty() ? std::wstring(L"none found") : paths::widen(s.antiCheat) + L" (" + s.antiCheatWhere + L")"));
        out(paths::widen(s.installAs) + L": " + std::wstring(s.dxgi == Scan::Dxgi::None ? L"none" : s.dxgi == Scan::Dxgi::Ours ? L"PushFPS Native " + paths::widen(s.oursVersion) : L"another mod's"));
        if (!s.oursElsewhere.empty()) out(L"PushFPS Native is already beside it as " + s.oursElsewhere);
        if (!s.blocker32.empty()) out(L"a program of the other architecture in the folder loads it too: " + s.blocker32);
        if (s.steamGame)
            out(L"Steam: app " + std::to_wstring(s.steamAppId) + (s.steamInfoRead ? L", \"" + paths::widen(s.steamName) + L"\"" : std::wstring(L", no record of it found")) +
                (s.onlineToo ? L", " + paths::widen(s.onlineReason) : std::wstring()));
        out(L"this game: " + paths::widen(s.gameClass) + L" (" + paths::widen(s.classReason) + L")" +
            (s.needs() == "offline" ? L"; needs --offline (your word that you play it offline)"
             : s.needs() == "single-player" ? L"; needs --confirm-single-player (your word that it is a single-player game without anti-cheat, played offline)" : L""));
        if (!s.folderProblem.empty()) out(L"PushFPS Native does not write into this folder: " + s.folderProblem);
        const std::wstring real = realProgram(exe);
        if (!real.empty()) out(L"this program only starts the game: the game itself is " + real + L" (install for that one)");
        if (s.interrupted) out(L"a change to this folder was interrupted: --repair finishes or undoes it");
        if (s.dxgi == Scan::Dxgi::Ours || !s.oursElsewhere.empty())
            out(std::wstring(L"the app's record of the installation: ") +
                (s.record == Scan::Record::Ok ? L"fits" : s.record == Scan::Record::Missing ? L"missing (--repair writes it)" : L"does not fit what is there (--repair puts it right)"));
        for (const std::string& line : s.plan(keep)) out(L"install would: " + paths::widen(line));
        return checkCode(s);
    }
    std::wstring message;
    Result r = Result::Failed;
    if (cmd == L"--disable" || cmd == L"--enable") {
        // Switched off, PushFPS Native stays beside the game and does nothing in it: the way out when a game
        // does not start, without starting it and without touching its folder.
        const bool ok = setEnabled(exe, cmd == L"--enable", message);
        appLog(cmd == L"--enable" ? L"switch on" : L"switch off", exe, ok ? 0 : 1, message);
        out(message);
        return ok ? 0 : 1;
    }
    if (cmd == L"--install") {
        out(L"PushFPS Native is only for single-player games without anti-cheat: anti-cheat software cannot tell it from a cheat.");
        r = install(exe, dll64(), dll86(), keep, offline, single, as, message);
        // The game's settings file carries its name from now on (a second game with the same file name
        // then gets a file of its own, and the first keeps this one).
        if (r == Result::Ok) saveSettings(exe, loadSettings(exe));
    } else if (cmd == L"--remove") {
        r = remove(exe, message);
    } else if (cmd == L"--repair") {
        r = repair(exe, dll64(), dll86(), PFN_VERSION_STRING, message);
    } else {
        out(L"unknown command");
        return 2;
    }
    appLog(cmd.c_str() + 2, exe, resultCode(r), message);
    out(message);
    return resultCode(r);
}

// ---------------------------------------------------------------------------------------------
// The app's own list of games and whether the notice was read.

struct AppData {
    bool accepted = false;
    std::vector<std::wstring> games;
};


std::wstring dataFile() { return paths::dataFolder() + L"\\app.ini"; }

AppData loadData() {
    AppData d;
    std::string text;
    if (!paths::readFile(dataFile(), text, 1024 * 1024)) return d;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line == "AcceptedSafetyNotice=1") d.accepted = true;
        else if (line.rfind("Game=", 0) == 0 && line.size() > 5 && d.games.size() < 500) d.games.push_back(paths::widen(line.substr(5)));
    }
    return d;
}

std::vector<std::wstring> loadGames() { return loadData().games; }

void saveData(const AppData& d) {
    std::string text = "; PushFPS Native app: the games you added.\n";
    if (d.accepted) text += "AcceptedSafetyNotice=1\n";
    for (const auto& g : d.games) text += "Game=" + paths::narrow(g) + "\n";
    paths::writeFileAtomically(dataFile(), text);
}

// A game's settings: its own file (two games whose programs have the same file name do not share one; the
// rules are GameProfile.h's), written under the lock the game takes too.
Settings loadSettings(const std::wstring& exe) { return paths::loadGameSettings(paths::gameFiles(exe)); }

bool saveSettings(const std::wstring& exe, const Settings& s) { return !paths::saveGameSettings(exe, s, 2000).empty(); }

// The plain settings file "<exe>.ini" is the game's that claims it first. The games in the app's list
// claim theirs in the list's order (once: a file that names its game is left alone), so a game that was
// here before keeps the settings it had when a second game with the same file name is added.
void claimSettings(const std::vector<std::wstring>& games) {
    for (const std::wstring& exe : games) {
        const paths::GameFiles f = paths::gameFiles(exe);
        if (f.own || !f.claim || !f.keepFor.empty()) continue;
        if (GetFileAttributesW(f.settings.c_str()) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        saveSettings(exe, paths::loadGameSettings(f));
    }
}

// PushFPS Native switched off or on for one game, in the game's settings file (which the DLL reads before it
// does anything). Works whatever state that file is in: one that cannot be made sense of is read as the
// defaults and written anew, with a copy of the old one kept beside it. Read back afterwards: the answer is
// what the file says, not what was meant to be written.
bool setEnabled(const std::wstring& exe, bool on, std::wstring& message) {
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        message = L"There is no such program: " + exe;
        return false;
    }
    const paths::GameFiles f = paths::gameFiles(exe);
    const std::wstring file = f.settings;
    std::string before;
    const bool had = paths::readFile(file, before, 64 * 1024);
    Settings s = settings_file::parse(before);
    // Not a settings file as PushFPS Native writes one (damaged, cut off, something else's, or too large to
    // be one): a copy is kept beside it, and a clean file takes its place.
    const bool there = GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool damaged = there && (!had || (!before.empty() && !settings_file::looksWritten(before)));
    const bool kept = damaged && CopyFileW(file.c_str(), (file + L".damaged").c_str(), FALSE) != 0;
    s.enabled = on;
    const std::wstring written = paths::saveGameSettings(exe, s, 2000);
    std::string after;
    const bool reads = !written.empty() && paths::readFile(written, after, 64 * 1024) && settings_file::looksWritten(after) && settings_file::parse(after).enabled == on;
    if (!reads) {
        if (kept) DeleteFileW((file + L".damaged").c_str());          // nothing changed: nothing to keep a copy of
        message = L"The settings of this game could not be written (" + file +
                  L"): nothing was switched. To take PushFPS Native out of the game without them, use Remove.";
        return false;
    }
    message = on ? L"Switched on for this game."
                 : L"Switched off for this game: PushFPS Native stays beside it and does nothing in it, and Windows shows the game by itself, until you switch it on again.";
    message += L" It holds from the game's next start; a game that is running now takes it within a few seconds.";
    if (damaged)
        message += kept ? L" The game's settings file could not be made sense of: it was kept as " + fileOf(file) + L".damaged, and a new one with the standard settings was written."
                        : L" The game's settings file could not be made sense of: a new one with the standard settings was written.";
    return true;
}

// What the app changed, when, and how it ended: %LOCALAPPDATA%\PushFPS Native\logs\app.log. It stays on this
// PC. The newest half is kept when it grows past half a megabyte.
void appLog(const wchar_t* action, const std::wstring& exe, int code, const std::wstring& message) {
    const std::wstring file = paths::dataFolder() + L"\\logs\\app.log";
    std::string text;
    paths::readFile(file, text, 4 * 1024 * 1024);
    if (text.size() > 512 * 1024) {
        const size_t cut = text.find('\n', text.size() - 256 * 1024);
        text = cut == std::string::npos ? std::string() : text.substr(cut + 1);
    }
    SYSTEMTIME t{};
    GetLocalTime(&t);
    char when[40];
    std::snprintf(when, sizeof when, "%04u-%02u-%02u %02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::string line = std::string(when) + "  " + PFN_VERSION_STRING + "  " + paths::narrow(action) + "  " + paths::narrow(exe) + "  -> " + std::to_string(code) + "  " +
                       paths::narrow(message);
    for (char& c : line)
        if (c == '\n' || c == '\r') c = ' ';
    // The user's own folder is named %USERPROFILE%: its name is the user's name, and logs get sent to others.
    wchar_t profile[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    if (n > 0 && n < MAX_PATH) line = redact::withoutUserFolder(line, paths::narrow(profile));
    paths::writeFileAtomically(file, text + line + "\n");
}

// Runs this app again as administrator for one install or removal; returns its exit code.
int elevated(const std::wstring& args) {
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), DWORD(self.size())));
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = L"runas";
    info.lpFile = self.c_str();
    info.lpParameters = args.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) return -1;
    WaitForSingleObject(info.hProcess, 60000);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return int(code);
}

std::wstring pickExe(HWND owner, const std::wstring& startIn = {}) {
    wchar_t file[32768] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Games (*.exe)\0*.exe\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = 32768;
    ofn.lpstrTitle = L"Choose the game's program (the .exe that starts it)";
    if (!startIn.empty()) ofn.lpstrInitialDir = startIn.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&ofn) ? std::wstring(file) : std::wstring();
}

void openUrl(const wchar_t* url) { ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL); }

// Where recordings go: the folder chosen, or Videos\PushFPS Native (as the DLL decides it).
std::wstring recordingsFolder(const Settings& s) {
    if (!s.recordFolder.empty()) return paths::widen(s.recordFolder);
    PWSTR videos = nullptr;
    std::wstring f;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, KF_FLAG_CREATE, nullptr, &videos)) && videos) f = std::wstring(videos) + L"\\PushFPS Native";
    if (videos) CoTaskMemFree(videos);
    return f;
}

// A folder picker (Windows' own dialog); empty when cancelled.
std::wstring pickFolder(HWND owner) {
    std::wstring out;
    IFileOpenDialog* d = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d))) && d) {
        DWORD o = 0;
        d->GetOptions(&o);
        d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        d->SetTitle(L"Where PushFPS Native saves recordings");
        IShellItem* item = nullptr;
        if (SUCCEEDED(d->Show(owner)) && SUCCEEDED(d->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) out = path;
            if (path) CoTaskMemFree(path);
            item->Release();
        }
        d->Release();
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Window and Direct3D 11 for Dear ImGui

ComPtr<ID3D11Device> g_device;
ComPtr<ID3D11DeviceContext> g_ctx;
ComPtr<IDXGISwapChain> g_swap;
ComPtr<ID3D11RenderTargetView> g_rtv;
UINT g_resizeW = 0, g_resizeH = 0;

void makeRtv() {
    ComPtr<ID3D11Texture2D> back;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
    g_device->CreateRenderTargetView(back.Get(), nullptr, &g_rtv);
}

LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return 1;
    switch (m) {
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) { g_resizeW = LOWORD(l); g_resizeH = HIWORD(l); }
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(l);
        mm->ptMinTrackSize = {760, 520};
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(h, m, w, l);
    }
}

void style(float scale) {
    ImGuiStyle& st = ImGui::GetStyle();
    ImGui::StyleColorsDark(&st);
    st.WindowRounding = 0;
    st.FrameRounding = 6;
    st.ChildRounding = 8;
    st.GrabRounding = 6;
    st.FramePadding = ImVec2(10, 7);
    st.ItemSpacing = ImVec2(10, 9);
    st.WindowPadding = ImVec2(18, 16);
    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.075f, 0.082f, 0.094f, 1);
    c[ImGuiCol_ChildBg] = ImVec4(0.106f, 0.114f, 0.125f, 1);
    c[ImGuiCol_FrameBg] = ImVec4(0.16f, 0.17f, 0.18f, 1);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.21f, 0.23f, 0.24f, 1);
    c[ImGuiCol_FrameBgActive] = c[ImGuiCol_FrameBgHovered];
    c[ImGuiCol_Button] = c[ImGuiCol_FrameBg];
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_FrameBgHovered];
    c[ImGuiCol_ButtonActive] = ImVec4(0.30f, 0.45f, 0.17f, 1);
    c[ImGuiCol_Header] = ImVec4(0.20f, 0.30f, 0.12f, 1);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.24f, 0.36f, 0.14f, 1);
    c[ImGuiCol_HeaderActive] = c[ImGuiCol_HeaderHovered];
    c[ImGuiCol_CheckMark] = kGreen;
    c[ImGuiCol_SliderGrab] = kGreen;
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.68f, 1, 0.42f, 1);
    c[ImGuiCol_Separator] = ImVec4(0.24f, 0.26f, 0.28f, 1);
    c[ImGuiCol_Text] = ImVec4(0.93f, 0.94f, 0.94f, 1);
    c[ImGuiCol_PopupBg] = ImVec4(0.106f, 0.114f, 0.125f, 1);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.6f);
    st.ScaleAllSizes(scale);
    st.FontScaleDpi = scale;
}

bool primary(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.42f, 0.70f, 0.16f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.50f, 0.80f, 0.20f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.36f, 0.60f, 0.13f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.04f, 0.05f, 0.03f, 1));
    const bool r = ImGui::Button(label);
    ImGui::PopStyleColor(4);
    return r;
}

void wrapped(const ImVec4& col, const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

const char* kSafety =
    "PushFPS Native runs inside the game's own process and changes what the game draws, so it can make "
    "frames, show HDR and sharpen the picture. Anti-cheat software is built to find exactly that kind of "
    "program, and it cannot tell a frame rate tool from a cheat. Using PushFPS Native in a game with "
    "anti-cheat, or in any online game, can get your account banned, and some bans are permanent.\n\n"
    "So: use PushFPS Native only in single-player games without anti-cheat. It refuses to install where it "
    "finds an anti-cheat and switches itself off in such games, but it cannot know every game, and it "
    "cannot keep a game offline for you. A game nobody could check (one that is not on Steam, or whose "
    "Steam record cannot be read) stays off until you say it is a single-player game without anti-cheat: "
    "that is your word, and your account.\n\n"
    "Switched off, its file is still loaded by the game, and an anti-cheat can notice a file it does not "
    "know. Before you play a game online, remove PushFPS Native from it. When in doubt, leave it out.";

struct Ui {
    AppData data;
    int selected = -1;
    Scan scan;
    Settings settings;
    std::wstring message;
    bool messageBad = false;
    bool keepOther = false;
    bool playsOffline = false;
    bool singlePlayer = false;    // the box for a game nobody could check
    int installAs = 0;            // 0: the library read from the game; 1..5: libraryNames()[n - 1]
    bool safetyAck = false;
    bool aboutOpen = false;
    bool installDismissed = false;
    bool updateAsked = false;     // the user pressed Check now: a failure is shown
    Updater updater;
    HWND hwnd = nullptr;
    std::wstring starterFor;      // the selected program only starts the game: this is the game itself
    std::vector<SteamGame> steam; // Steam's games on this PC (read when the list is opened)
    bool steamOpen = false;

    // A program is added to the list and selected: the game's own program, when the one chosen only starts it.
    void add(std::wstring exe) {
        std::wstring note;
        const std::wstring real = launcher::realProgram(exe);
        if (!real.empty()) {
            note = L"You chose " + fileOf(exe) + L" in the game's top folder, which only starts the game. The game itself is " + real.substr(folderOf(exe).size() + 1) +
                   L": that is the one added here, because PushFPS Native has to sit beside the program that draws the game.";
            exe = real;
        }
        size_t at = 0;
        for (; at < data.games.size(); ++at)
            if (CompareStringOrdinal(data.games[at].c_str(), -1, exe.c_str(), -1, TRUE) == CSTR_EQUAL) break;
        if (at == data.games.size()) {
            data.games.push_back(exe);
            saveData(data);
            claimSettings(data.games);
        }
        select(int(at));
        message = note;
        messageBad = false;
    }
    // The entry that only starts the game is replaced by the game itself (PushFPS Native is taken out from
    // beside the starter first, where it is).
    void switchToGame() {
        if (starterFor.empty()) return;
        const std::wstring real = starterFor;
        if (scan.dxgi == Scan::Dxgi::Ours || !scan.oursElsewhere.empty()) {
            act(Action::Remove);
            if (messageBad) return;
        }
        data.games.erase(data.games.begin() + selected);
        saveData(data);
        add(real);
        message = L"This entry is the game itself now (" + fileOf(real) + L" in " + folderOf(real) + L"). Press Install.";
    }

    // The selected game's settings file as it was when it was last read or written here, and when that was
    // last looked at: the game's own menu writes the same file while the game runs.
    std::wstring settingsFile;
    unsigned long long settingsStamp = 0, settingsLooked = 0;

    static unsigned long long stampOf(const std::wstring& file) {
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (file.empty() || !GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &a)) return 0;
        return ((static_cast<unsigned long long>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime) ^ (static_cast<unsigned long long>(a.nFileSizeLow) << 40);
    }
    void readSettings() {
        const paths::GameFiles f = paths::gameFiles(data.games[size_t(selected)]);
        settings = paths::loadGameSettings(f);
        settingsFile = f.settings;
        settingsStamp = stampOf(settingsFile);
    }
    void writeSettings() {
        const std::wstring written = paths::saveGameSettings(data.games[size_t(selected)], settings, 2000);
        if (written.empty()) return;
        settingsFile = written;
        settingsStamp = stampOf(settingsFile);
    }
    // Once a second: what the game's menu changed since is shown here too, and is not written over by the
    // next change made here.
    void followSettings() {
        const unsigned long long now = GetTickCount64();
        if (selected < 0 || selected >= int(data.games.size()) || now - settingsLooked < 1000) return;
        settingsLooked = now;
        if (stampOf(settingsFile) != settingsStamp) readSettings();
    }

    void select(int i) {
        selected = i;
        message.clear();
        keepOther = false;
        playsOffline = false;
        singlePlayer = false;
        installAs = 0;
        if (i >= 0 && i < int(data.games.size())) {
            scan = launcher::scan(data.games[size_t(i)]);
            starterFor = launcher::realProgram(data.games[size_t(i)]);
            readSettings();
        }
    }

    std::string as() const { return installAs > 0 ? libraryNames()[size_t(installAs - 1)] : std::string(); }

    void rescan() { scan = launcher::scan(data.games[size_t(selected)], as()); }

    enum class Action { Install, Remove, Repair };

    // What a copy of the app started as administrator answered, in words (its own text cannot be read here).
    static std::wstring elevatedMessage(int code, Action a) {
        switch (code) {
        case -1: return L"Administrator rights were not given; nothing was changed.";
        case 0: return a == Action::Install ? L"Installed (with administrator rights)." : a == Action::Remove ? L"Removed (with administrator rights)." : L"Repaired (with administrator rights).";
        case 3: return L"Not installed: an anti-cheat or online protection was found.";
        case 5: return L"Windows refused to write into the game's folder, even with administrator rights. Nothing was changed.";
        case 6: return L"Another mod's file is beside this game. Choose to keep it, or remove it first.";
        case 7: return L"Not installed: a program of the other architecture in the same folder loads the same library.";
        case 8: return L"Not installed yet: the game also plays online. Install it only if you play this game offline.";
        case 9: return L"The game seems to be running: close it and try again. Nothing was changed.";
        case 10: return L"PushFPS Native does not write into this folder.";
        case 11: return L"A change to this game's folder was interrupted and could not be finished or undone yet. Close the game if it is running, then use Repair.";
        case 12: return L"Another copy of the app is changing this game's folder right now: try again in a moment.";
        case 13: return L"Not installed yet: nobody could check this game, and the box that says it is a single-player game without anti-cheat is not ticked.";
        default: return L"It did not work, even with administrator rights.";
        }
    }

    void act(Action a) {
        const std::wstring exe = data.games[size_t(selected)];
        const bool installing = a == Action::Install;
        // A word given at an earlier install is kept by install() itself (it is in the record).
        const bool offline = playsOffline;
        Result r = a == Action::Install  ? install(exe, dll64(), dll86(), keepOther, offline, singlePlayer, as(), message)
                   : a == Action::Remove ? remove(exe, message)
                                         : repair(exe, dll64(), dll86(), PFN_VERSION_STRING, message);
        if (r == Result::AccessDenied) {
            // The same request, word for word, to a copy of the app with administrator rights; it checks
            // everything again itself, and what the folder shows afterwards is what counts here.
            const wchar_t* verb = a == Action::Install ? L"--install \"" : a == Action::Remove ? L"--remove \"" : L"--repair \"";
            const int code = elevated(verb + exe + L"\"" + (installing && keepOther ? L" --keep-other" : L"") + (installing && offline ? L" --offline" : L"") +
                                      (installing && singlePlayer ? L" --confirm-single-player" : L"") + (installing && installAs > 0 ? L" --as " + paths::widen(as()) : L""));
            r = resultOf(code);
            message = elevatedMessage(code, a);
            rescan();
            if (r == Result::Ok) {
                const bool ours = scan.dxgi == Scan::Dxgi::Ours || !scan.oursElsewhere.empty();
                const bool shows = a == Action::Install ? (scan.dxgi == Scan::Dxgi::Ours && scan.record == Scan::Record::Ok)
                                   : a == Action::Remove ? (!ours && !scan.interrupted)
                                                         : !scan.needsRepair();
                if (!shows) {
                    r = Result::Failed;
                    message = L"The copy of the app with administrator rights reported success, but the game's folder does not show it. Use Repair.";
                }
            }
        } else {
            rescan();
        }
        messageBad = r != Result::Ok;
        // The game's settings file carries its name from an installation on.
        if (installing && r == Result::Ok) {
            readSettings();
            writeSettings();
        }
        appLog(a == Action::Install ? L"install" : a == Action::Remove ? L"remove" : L"repair", exe, resultCode(r), message);
    }

    // Switched off, PushFPS Native stays beside the game and does nothing in it.
    void switchOn(bool on) {
        const std::wstring exe = data.games[size_t(selected)];
        const bool ok = setEnabled(exe, on, message);
        messageBad = !ok;
        readSettings();
        appLog(on ? L"switch on" : L"switch off", exe, ok ? 0 : 1, message);
    }
};

void drawSettings(Ui& ui) {
    Settings& s = ui.settings;
    bool changed = false;
    ImGui::SeparatorText("Frame generation");
    const char* modes[] = {"Off", "2X", "3X", "4X", "Adaptive"};
    int m = s.fgMultiplier <= 1 ? 0 : (s.fgMode == 1 ? 4 : s.fgMultiplier - 1);
    ImGui::SetNextItemWidth(180);
    if (ImGui::Combo("Frame generation", &m, modes, 5)) {
        if (m == 4) { s.fgMode = 1; s.fgMultiplier = 4; }
        else if (m == 0) s.fgMultiplier = 1;
        else { s.fgMode = 0; s.fgMultiplier = m + 1; }
        changed = true;
    }
    if (s.fgMultiplier > 1 && s.fgMode == 1) {
        int target = s.fgTarget;
        ImGui::SetNextItemWidth(260);
        if (ImGui::SliderInt("Adaptive target", &target, 0, 360, target < 30 ? "The screen's refresh" : "%d FPS")) { s.fgTarget = target < 30 ? 0 : target; changed = true; }
    }
    changed |= ImGui::Checkbox("Use the game's depth (Direct3D 11)", &s.useDepth);
    const char* fast[] = {"Make frames anyway", "Repeat the nearest real frame", "Blend the two frames"};
    ImGui::SetNextItemWidth(260);
    if (ImGui::Combo("Motion too fast to follow", &s.fastMotion, fast, 3)) changed = true;
    changed |= ImGui::Checkbox("Lower delay", &s.lowLatency);
    const char* pacing[] = {"V-Sync, no tearing", "VRR or tearing (G-SYNC, FreeSync)"};
    ImGui::SetNextItemWidth(300);
    if (ImGui::Combo("Pacing", &s.pacing, pacing, 2)) changed = true;
    changed |= ImGui::Checkbox("Keep pixels that stand still real (HUD)", &s.holdStill);
    int fps = s.fpsLimit;
    ImGui::SetNextItemWidth(260);
    if (ImGui::SliderInt("Frame rate limit", &fps, 0, 240, fps == 0 ? "Off" : "%d FPS")) { s.fpsLimit = fps > 0 && fps < 20 ? 20 : fps; changed = true; }
    ImGui::SeparatorText("Recording");
    {
        const std::wstring folder = recordingsFolder(s);
        wrapped(kMuted, ("Saved in " + paths::narrow(folder)).c_str());
        if (ImGui::Button("Choose folder...")) {
            const std::wstring f = pickFolder(ui.hwnd);
            if (!f.empty()) { s.recordFolder = paths::narrow(f); changed = true; }
        }
        ImGui::SameLine();
        if (!s.recordFolder.empty() && ImGui::Button("Videos folder")) { s.recordFolder.clear(); changed = true; }
        if (!s.recordFolder.empty()) ImGui::SameLine();
        if (ImGui::Button("Open folder##rec")) {
            SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
            ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        const char* sizes[] = {"The game's own", "2160p (4K)", "1440p", "1080p", "720p"};
        const int sizeValues[] = {0, 2160, 1440, 1080, 720};
        int si = 0;
        for (int k = 0; k < 5; ++k)
            if (s.recordSize == sizeValues[k]) si = k;
        ImGui::SetNextItemWidth(220);
        if (ImGui::Combo("Size", &si, sizes, 5)) { s.recordSize = sizeValues[si]; changed = true; }
        int shape = s.recordTall ? 1 : 0;
        const char* shapes[] = {"Wide, as the game", "Tall 9:16 (TikTok, Shorts, Reels)"};
        ImGui::SetNextItemWidth(260);
        if (ImGui::Combo("Shape", &shape, shapes, 2)) { s.recordTall = shape == 1; changed = true; }
        if (s.recordTall) changed |= ImGui::Checkbox("Fill the tall picture (cut at the sides)", &s.recordFill);
        const char* qualities[] = {"Best", "High", "Smaller files"};
        ImGui::SetNextItemWidth(180);
        if (ImGui::Combo("Quality##rec", &s.recordQuality, qualities, 3)) changed = true;
        const char* rates[] = {"30 FPS", "60 FPS", "120 FPS", "Every frame shown"};
        const int rateValues[] = {30, 60, 120, 0};
        int ri = 1;
        for (int k = 0; k < 4; ++k)
            if (s.recordFps == rateValues[k]) ri = k;
        ImGui::SetNextItemWidth(180);
        if (ImGui::Combo("Frame rate", &ri, rates, 4)) { s.recordFps = rateValues[ri]; changed = true; }
        changed |= ImGui::Checkbox("HEVC (where the graphics card encodes it)", &s.recordHevc);
        changed |= ImGui::Checkbox("The game's sound", &s.recordGameSound);
        changed |= ImGui::Checkbox("Microphone (a second track)", &s.recordMic);
        changed |= ImGui::Checkbox("Instant replay", &s.replay);
        if (s.replay) {
            ImGui::SetNextItemWidth(260);
            changed |= ImGui::SliderInt("Replay length", &s.replaySeconds, 10, 600, "%d s");
        }
        const char* layouts[] = {"Split", "Side by side", "Vertical 9:16", "Reveal"};
        ImGui::SetNextItemWidth(180);
        if (ImGui::Combo("Comparison layout", &s.compareLayout, layouts, 4)) changed = true;
        int len = s.compareSeconds;
        ImGui::SetNextItemWidth(260);
        if (ImGui::SliderInt("Comparison length", &len, 0, 120, len < 10 ? "Until stopped" : "%d s")) { s.compareSeconds = len < 10 ? 0 : len; changed = true; }
        const char* pictures[] = {"Standard", "High", "Near lossless"};
        ImGui::SetNextItemWidth(180);
        if (ImGui::Combo("Comparison quality", &s.comparePicture, pictures, 3)) changed = true;
        wrapped(kMuted, "In the game: Ctrl+Shift+R records, Ctrl+Shift+S saves the replay, Ctrl+Shift+C makes a comparison clip, Ctrl+Shift+M sets a marker "
                        "(with the menu's own modifiers if you changed them).");
    }
    ImGui::SeparatorText("Native HDR");
    changed |= ImGui::Checkbox("Show this SDR game in HDR (Windows HDR must be on)", &s.hdr);
    ImGui::SetNextItemWidth(260);
    changed |= ImGui::SliderFloat("Paper white", &s.paperNits, 80, 500, "%.0f nits");
    float peak = s.peakNits;
    ImGui::SetNextItemWidth(260);
    if (ImGui::SliderFloat("Peak brightness", &peak, 0, 4000, peak <= 0 ? "The screen's" : "%.0f nits")) { s.peakNits = peak < 200 ? 0 : peak; changed = true; }
    ImGui::SetNextItemWidth(260);
    changed |= ImGui::SliderFloat("Highlights", &s.highlights, 0, 1, "%.2f");
    ImGui::SeparatorText("AI picture enhancement");
    changed |= ImGui::Checkbox("Re-light the game's picture with a neural model (64-bit games, NVIDIA RTX cards)", &s.enhance);
    if (s.enhance) {
        const int look = enhance::lookOf(s.look.tone, s.look.detail);
        ImGui::TextUnformatted("Look");
        for (int k = 0; k < enhance::kLookCount; ++k) {
            ImGui::SameLine();
            if (ImGui::RadioButton(enhance::kLooks[k].label, look == k)) {
                s.look.tone = enhance::kLooks[k].tone;
                s.look.detail = enhance::kLooks[k].detail;
                changed = true;
            }
        }
        const char* sizes[] = {"Up to 1080p (fastest)", "Up to 1440p", "The game's own size"};
        ImGui::SetNextItemWidth(260);
        if (ImGui::Combo("The model works at", &s.enhanceSize, sizes, 3)) changed = true;
    }
    wrapped(kMuted, "The model is NVIDIA's. PushFPS Native brings no copy of it and downloads none: it uses the one an installed PushFPS has "
                    "(on RTX 20, 30 and 40 that is one of PushFPS's optional extras). Tone, detail and the fine-tuning are in the in-game menu, "
                    "which also says whether it runs and what it costs.");
    ImGui::SeparatorText("Picture");
    ImGui::SetNextItemWidth(260);
    changed |= ImGui::SliderFloat("Sharpening", &s.sharpen, 0, 1, s.sharpen <= 0 ? "Off" : "%.2f");
    ImGui::SetNextItemWidth(260);
    changed |= ImGui::SliderFloat("Saturation", &s.saturation, 0, 2, "%.2f");
    ImGui::SeparatorText("Overlay");
    changed |= ImGui::Checkbox("Show frame rates on screen", &s.perfOverlay);
    changed |= ImGui::Checkbox("Say how to open the menu when the game starts", &s.startupNotice);
    ImGui::Spacing();
    changed |= ImGui::Checkbox("PushFPS Native is on for this game", &s.enabled);
    if (runningInstalled() && !managedByPushFps()) {
        ImGui::SeparatorText("Updates (for the app)");
        bool on = autoCheck();
        if (ImGui::Checkbox("Check for updates once a day", &on)) setAutoCheck(on);
        ImGui::SameLine();
        if (ImGui::Button("Check now")) { ui.updateAsked = true; ui.updater.check(); }
        const auto st = ui.updater.state();
        if (st == Updater::State::UpToDate) ImGui::TextColored(kMuted, "Up to date.");
        else if (st == Updater::State::Checking) ImGui::TextColored(kMuted, "Checking...");
        wrapped(kMuted, "Updates come only from PushFPS Native's own releases on GitHub, and are installed only when their signature matches the key in the app.");
    }
    if (changed) ui.writeSettings();
    else ui.followSettings();
    wrapped(kMuted, "Saved at once, and a game that is running takes them within a second or two. The in-game menu (Ctrl+Shift+N) has all of these and more.");
}

void drawGame(Ui& ui) {
    const std::wstring& exe = ui.data.games[size_t(ui.selected)];
    const Scan& s = ui.scan;
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.45f);
    ImGui::TextUnformatted(paths::narrow(fileOf(exe)).c_str());
    ImGui::PopFont();
    ImGui::TextColored(kMuted, "%s", paths::narrow(folderOf(exe)).c_str());
    ImGui::Spacing();
    if (!ui.starterFor.empty()) {
        wrapped(kBad, ("This program only starts the game. The game itself is " + paths::narrow(ui.starterFor.substr(folderOf(exe).size() + 1)) +
                       ". Beside this one, PushFPS Native is never loaded and nothing happens in the game.")
                          .c_str());
        if (primary("Switch to the game itself")) {
            ui.switchToGame();
            return;
        }
        ImGui::Spacing();
    }
    ImGui::Text("Graphics: %s, %s", s.apiSummary().c_str(), s.x86 ? "32-bit" : s.x64 ? "64-bit" : "unknown architecture");
    {
        // Which library PushFPS Native goes in as: read from the game, or chosen (a game that picks one
        // at run time, or loads it without listing it).
        std::string automatic = "Automatic (" + libraryFor(s.graphics, s.agilitySdk) + ")";
        const char* items[] = {automatic.c_str(), "dxgi.dll (Direct3D 10, 11, 12)", "d3d9.dll (Direct3D 9)", "d3d8.dll (Direct3D 8)",
                               "opengl32.dll (OpenGL)", "vulkan-1.dll (Vulkan)"};
        ImGui::SetNextItemWidth(300);
        if (s.dxgi == Scan::Dxgi::Ours) ImGui::BeginDisabled();
        if (ImGui::Combo("Installed as", &ui.installAs, items, 6)) ui.rescan();
        if (s.dxgi == Scan::Dxgi::Ours) ImGui::EndDisabled();
    }
    if (s.steamGame) {
        if (s.steamInfoRead) ImGui::TextColored(kMuted, "Steam: %s (app %u), checked against Steam's record on this PC", s.steamName.c_str(), s.steamAppId);
        else ImGui::TextColored(kMuted, "Steam game%s: Steam's record of it was not found on this PC", s.steamAppId ? (" " + std::to_string(s.steamAppId)).c_str() : "");
    }
    const std::string keptName = s.installAs.substr(0, s.installAs.size() - 4) + ".chain.dll";
    if (!s.folderProblem.empty()) {
        ImGui::TextColored(kBad, "PushFPS Native does not write into this folder");
        wrapped(kMuted, (paths::narrow(s.folderProblem) + ".").c_str());
    } else if (!s.antiCheat.empty()) {
        const bool bySteam = s.antiCheatWhere == L"Steam's record of the game";
        if (bySteam) ImGui::TextColored(kBad, "Blocked: %s", s.antiCheat.c_str());
        else ImGui::TextColored(kBad, "Blocked: %s found", s.antiCheat.c_str());
        wrapped(kMuted, bySteam ? "PushFPS Native will not install here. Valve Anti-Cheat bans an account from a game's secured servers when it finds a changed game, and anti-cheat software cannot tell PushFPS Native from a cheat."
                                : ("PushFPS Native will not install here (" + paths::narrow(fileOf(s.antiCheatWhere)) + "). Anti-cheat software cannot tell it from a cheat, and an account can be banned for it.").c_str());
    } else if (s.readable && !s.x64 && !s.x86) {
        ImGui::TextColored(kBad, "Not a program for an x64 or x86 processor: PushFPS Native cannot run in it.");
    } else if (!s.blocker32.empty()) {
        ImGui::TextColored(kBad, "%s in the same folder is a %s program that loads %s too", paths::narrow(s.blocker32).c_str(), s.x64 ? "32-bit" : "64-bit",
                           s.installAs.c_str());
        wrapped(kMuted, "With a DLL of the other architecture beside it, it would no longer start. If the game's own program is in a subfolder of its own (Binaries\\Win64, for example), choose that one.");
    } else if (!s.oursElsewhere.empty()) {
        ImGui::TextColored(kWarn, "PushFPS Native is already beside this game as %s", paths::narrow(s.oursElsewhere).c_str());
        wrapped(kMuted, "Remove it (choose that name above) before installing it under another one.");
    } else if (s.dxgi == Scan::Dxgi::Ours) {
        ImGui::TextColored(kGreen, "Installed as %s (PushFPS Native %s)", s.installAs.c_str(), s.oursVersion.c_str());
    } else if (s.dxgi == Scan::Dxgi::Other) {
        ImGui::TextColored(kWarn, "Another mod's %s is here (ReShade, for example).", s.installAs.c_str());
        if (s.chain) wrapped(kWarn, ("A mod kept before (" + keptName + ") is here as well. PushFPS Native keeps one mod, not two: take one of them away first.").c_str());
        else ImGui::Checkbox(("Keep it: PushFPS Native loads it after itself (" + keptName + ")").c_str(), &ui.keepOther);
    } else if (s.chain) {
        ImGui::TextColored(kWarn, "Not installed. A mod kept before (%s) is here.", keptName.c_str());
        ImGui::Checkbox("Keep it: PushFPS Native loads it after itself", &ui.keepOther);
    } else {
        ImGui::TextColored(kMuted, "Not installed");
    }
    if (s.interrupted) wrapped(kWarn, "A change to this game's folder was interrupted (the app was closed, or the PC went off, in the middle of it). Repair finishes it or undoes it; nothing of another mod's is deleted.");
    else if (s.needsRepair())
        wrapped(kWarn, s.record == Scan::Record::Missing ? "The app's record of this installation is missing (a version before 1.2 installed it, or the record was deleted). Repair writes it."
                                                         : "The app's record of this installation does not fit the file that is there. Repair puts PushFPS Native's own file and its notes back.");
    if (!s.likelySupported()) wrapped(kWarn, "This program is not one PushFPS Native can run in.");
    if (s.installAs == "d3d8.dll") wrapped(kMuted, "Direct3D 8 goes through Direct3D 9 (d3d8to9). Games with shaders need D3DX 9 (the DirectX End-User Runtime many games install) or Windows' own D3DCompiler; without them PushFPS Native leaves the game alone.");
    const bool blocked = !s.folderProblem.empty() || !s.antiCheat.empty() || (s.readable && !s.x64 && !s.x86) || !s.blocker32.empty() || !s.oursElsewhere.empty();
    const std::string needs = s.needs();
    if (!blocked && s.onlineToo) {
        wrapped(kWarn, (s.onlineReason + ". Online, the game's servers can ban a changed game: play it offline while PushFPS Native is installed, and remove it before you go online. PushFPS Native cannot keep a game offline for you.").c_str());
        if (needs == "offline") ImGui::Checkbox("I play this game offline", &ui.playsOffline);
    } else if (!blocked && s.gameClass == "unknown") {
        const char* from = s.store == "epic" ? "An Epic Games Store game: " : s.store == "gog" ? "A GOG game: " : "";
        wrapped(kWarn, (std::string(from) + "nobody could check this game (" + s.classReason + "). PushFPS Native only goes into single-player games without anti-cheat, and what could not be checked is not taken for one.").c_str());
        if (needs == "single-player") {
            ImGui::Checkbox("This is a single-player game without anti-cheat, and I play it offline", &ui.singlePlayer);
            wrapped(kMuted, "Your word, and your account: anti-cheat software cannot tell PushFPS Native from a cheat. If you are not sure, leave it out.");
        }
    }
    const bool oursAnywhere = s.dxgi == Scan::Dxgi::Ours || !s.oursElsewhere.empty();
    if (!blocked && oursAnywhere && !needs.empty())
        wrapped(kBad, "PushFPS Native is beside this game but does nothing in it until you have given your word above. Tick the box and press Update.");
    ImGui::Spacing();
    const bool oursHere = s.dxgi == Scan::Dxgi::Ours || !s.oursElsewhere.empty();
    if (s.dxgi != Scan::Dxgi::Ours) {
        const bool twoMods = s.dxgi == Scan::Dxgi::Other && s.chain;
        const bool wordMissing = (needs == "offline" && !ui.playsOffline) || (needs == "single-player" && !ui.singlePlayer);
        const bool waiting = blocked || twoMods || wordMissing || ((s.dxgi == Scan::Dxgi::Other || s.chain) && !ui.keepOther);
        if (waiting) ImGui::BeginDisabled();
        if (primary("Install")) ui.act(Ui::Action::Install);
        if (waiting) ImGui::EndDisabled();
        if (!s.oursElsewhere.empty()) {
            ImGui::SameLine();
            if (ImGui::Button("Remove")) ui.act(Ui::Action::Remove);
        }
    } else {
        const bool wordMissing = (needs == "offline" && !ui.playsOffline) || (needs == "single-player" && !ui.singlePlayer);
        if (blocked || wordMissing) ImGui::BeginDisabled();
        if (primary("Update")) ui.act(Ui::Action::Install);
        if (blocked || wordMissing) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Remove")) ui.act(Ui::Action::Remove);
    }
    // Always there while PushFPS Native is beside the game, not only when the app sees something wrong: a
    // game that does not start is reason enough to put its own file and notes back.
    if (s.interrupted || oursHere) {
        ImGui::SameLine();
        if (ImGui::Button("Repair")) ui.act(Ui::Action::Repair);
    }
    if (oursHere) {
        ImGui::SameLine();
        if (ImGui::Button(ui.settings.enabled ? "Switch off for this game" : "Switch on again")) ui.switchOn(!ui.settings.enabled);
    }
    ImGui::SameLine();
    if (ImGui::Button("Open folder")) ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + exe + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    ImGui::SameLine();
    if (ImGui::Button("Forget this game")) {
        ui.data.games.erase(ui.data.games.begin() + ui.selected);
        saveData(ui.data);
        ui.select(ui.data.games.empty() ? -1 : 0);
        return;
    }
    if (!ui.message.empty()) wrapped(ui.messageBad ? kBad : kGreen, paths::narrow(ui.message).c_str());
    if (oursHere) {
        if (!ui.settings.enabled) wrapped(kWarn, "Switched off for this game: PushFPS Native is beside it and does nothing in it.");
        if (ImGui::TreeNode("If the game does not start, or does not look right")) {
            wrapped(kMuted, "None of these starts the game.");
            ImGui::Bullet();
            wrapped(kMuted, "Switch off for this game: PushFPS Native stays beside the game and does nothing in it; Windows shows the game by itself. The quickest way to find out whether PushFPS Native is the reason.");
            ImGui::Bullet();
            wrapped(kMuted, "Repair: puts PushFPS Native's own file and its notes back as the app wrote them, and finishes or undoes a change that was cut off.");
            ImGui::Bullet();
            wrapped(kMuted, "Remove: takes PushFPS Native out of the game's folder and gives a mod it kept its name back. The folder is then as it was before.");
            ImGui::Bullet();
            wrapped(kMuted, ("By hand, if the app itself does not start: delete " + s.installAs + ", pushfps-native-target.txt and pushfps-native-install.ini in the game's folder; if " +
                             keptName + " is there, rename it to " + s.installAs + ".")
                                .c_str());
            wrapped(kMuted, "What the app changed, and how each change ended, is in logs\\app.log in PushFPS Native's data folder; what happened inside the game is in the game's own log there.");
            if (ImGui::SmallButton("Open this game's log")) ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + paths::gameFiles(exe).log + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            ImGui::SameLine();
            if (ImGui::SmallButton("Open the logs folder")) ShellExecuteW(nullptr, L"open", (paths::dataFolder() + L"\\logs").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ImGui::TreePop();
        }
    }
    // Before anything is changed: what Install would do in the game's folder.
    const std::vector<std::string> plan = s.dxgi != Scan::Dxgi::Ours ? s.plan(ui.keepOther) : std::vector<std::string>();
    if (!plan.empty() && ImGui::TreeNode("What Install changes in the game's folder")) {
        for (const std::string& line : plan) {
            ImGui::Bullet();
            wrapped(kMuted, line.c_str());
        }
        ImGui::TreePop();
    }
    ImGui::Spacing();
    if (!blocked) drawSettings(ui);
}

// Installing on this PC, and updates (an installed copy only; a copy PushFPS brought is PushFPS's to update).
void drawUpdates(Ui& ui) {
    if (managedByPushFps()) return;
    if (!runningInstalled()) {
        if (ui.installDismissed) return;
        ImGui::TextColored(kGreen, "Install PushFPS Native on this PC?");
        ImGui::SameLine();
        wrapped(kMuted, "A Start menu entry, removal in Windows' settings, and updates with one click.");
        if (primary("Install")) {
            std::wstring why;
            if (installApp(why, true)) PostQuitMessage(0);
            else { ui.message = L"Not installed: " + why; ui.messageBad = true; }
        }
        ImGui::SameLine();
        if (ImGui::Button("Keep using it from here")) ui.installDismissed = true;
        ImGui::Separator();
        return;
    }
    using S = Updater::State;
    const S st = ui.updater.state();
    if (st == S::Available) {
        ImGui::TextColored(kGreen, "PushFPS Native %s is available.", ui.updater.version().c_str());
        ImGui::SameLine();
        if (primary("Install update")) ui.updater.install();
        ImGui::SameLine();
        if (ImGui::Button("What's new")) openUrl(L"https://github.com/DosukaSOL/PushFPS-Native/releases/latest");
        ImGui::Separator();
    } else if (st == S::Installing) {
        ImGui::TextColored(kMuted, "Updating to %s: downloading and checking its signature...", ui.updater.version().c_str());
        ImGui::Separator();
    } else if (st == S::Failed && ui.updateAsked) {
        ImGui::TextColored(kWarn, "Update: %s", ui.updater.message().c_str());
        ImGui::Separator();
    } else if (st == S::NotSigned) {
        ImGui::TextColored(kWarn, "PushFPS Native %s is out but not signed, so it is not installed here. Download it from GitHub if you trust it.",
                           ui.updater.version().c_str());
        ImGui::Separator();
    }
}

void frame(Ui& ui) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("##app", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.6f);
    ImGui::TextUnformatted("Push");
    ImGui::SameLine(0, 0);
    ImGui::TextColored(kGreen, "FPS");
    ImGui::SameLine();
    ImGui::TextUnformatted("Native");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextColored(kMuted, PFN_VERSION_STRING);
    ImGui::SameLine(right - 450 * ImGui::GetStyle().FontScaleDpi);
    if (primary("Add a game")) {
        const std::wstring exe = pickExe(ui.hwnd);
        if (!exe.empty()) ui.add(exe);
    }
    ImGui::SameLine();
    if (ImGui::Button("Steam games")) {
        ui.steam = steamGames();
        ui.steamOpen = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Website")) openUrl(kWebsite);
    ImGui::SameLine();
    if (ImGui::Button("About")) ui.aboutOpen = true;
    ImGui::Separator();
    drawUpdates(ui);

    const float listW = 300 * ImGui::GetStyle().FontScaleDpi;
    ImGui::BeginChild("games", ImVec2(listW, 0), ImGuiChildFlags_Borders);
    if (ui.data.games.empty()) wrapped(kMuted, "No games yet. Pick one from \"Steam games\", or \"Add a game\" and choose the game's program yourself.");
    for (int i = 0; i < int(ui.data.games.size()); ++i) {
        ImGui::PushID(i);
        // By the program's file name; two of the same name are told apart by the folder they are in.
        const std::wstring& entry = ui.data.games[size_t(i)];
        std::wstring label = fileOf(entry);
        for (int o = 0; o < int(ui.data.games.size()); ++o) {
            if (o == i || CompareStringOrdinal(fileOf(ui.data.games[size_t(o)]).c_str(), -1, fileOf(entry).c_str(), -1, TRUE) != CSTR_EQUAL) continue;
            label += L"  (" + fileOf(folderOf(entry)) + L")";
            break;
        }
        if (ImGui::Selectable(paths::narrow(label).c_str(), ui.selected == i)) ui.select(i);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", paths::narrow(entry).c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("game", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (ui.selected >= 0 && ui.selected < int(ui.data.games.size())) drawGame(ui);
    else wrapped(kMuted, "Choose a game on the left, or add one.");
    ImGui::EndChild();
    ImGui::End();

    if (!ui.data.accepted) ImGui::OpenPopup("Before you start");
    ImGui::SetNextWindowSize(ImVec2(620 * ImGui::GetStyle().FontScaleDpi, 0));
    if (ImGui::BeginPopupModal("Before you start", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::TextColored(kWarn, "Single-player games without anti-cheat only");
        ImGui::Spacing();
        ImGui::TextWrapped("%s", kSafety);
        ImGui::Spacing();
        ImGui::Checkbox("I understand, and I will use it only in single-player games without anti-cheat", &ui.safetyAck);
        if (!ui.safetyAck) ImGui::BeginDisabled();
        if (primary("Continue")) { ui.data.accepted = true; saveData(ui.data); ImGui::CloseCurrentPopup(); }
        if (!ui.safetyAck) ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    if (ui.steamOpen) { ImGui::OpenPopup("Steam games on this PC"); ui.steamOpen = false; }
    ImGui::SetNextWindowSize(ImVec2(520 * ImGui::GetStyle().FontScaleDpi, 560 * ImGui::GetStyle().FontScaleDpi), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Steam games on this PC", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        wrapped(kMuted, "Read from Steam's own files on this PC. Choose a game: its own program is added to your list (for a game that is started by a small starter, the program it starts).");
        wrapped(kMuted, "Only single-player games without anti-cheat: PushFPS Native checks each one before it installs.");
        ImGui::Separator();
        ImGui::BeginChild("steamlist", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() - 6));
        if (ui.steam.empty()) wrapped(kMuted, "No Steam games were found. Use \"Add a game\" and choose the game's program yourself.");
        std::wstring chosen;
        for (size_t k = 0; k < ui.steam.size(); ++k) {
            ImGui::PushID(int(k));
            if (ImGui::Selectable(paths::narrow(ui.steam[k].name).c_str())) chosen = ui.steam[k].folder;
            ImGui::PopID();
        }
        ImGui::EndChild();
        if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
        if (!chosen.empty()) {
            // The game's program: what Steam starts for it, or the person's choice in the game's folder.
            const std::vector<std::wstring> programs = programsOf(chosen);
            const std::wstring exe = programs.empty() ? pickExe(ui.hwnd, chosen) : programs[0];
            if (!exe.empty()) {
                ui.add(exe);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    if (ui.aboutOpen) { ImGui::OpenPopup("About PushFPS Native"); ui.aboutOpen = false; }
    ImGui::SetNextWindowSize(ImVec2(620 * ImGui::GetStyle().FontScaleDpi, 0));
    if (ImGui::BeginPopupModal("About PushFPS Native", nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::Text("PushFPS Native %s by DosukaSOL", PFN_VERSION_STRING);
        wrapped(kMuted, "Frame generation, Native HDR, sharpening, recording and a live in-game menu for single-player PC games on "
                        "Direct3D 8 to 12, OpenGL and Vulkan. Part of the PushFPS family.");
        ImGui::Spacing();
        ImGui::TextWrapped("%s", kSafety);
        ImGui::Spacing();
        wrapped(kMuted, "Free software under the GNU General Public License 3.0. Uses Dear ImGui (MIT), MinHook (BSD 2-clause), d3d8to9 (BSD 2-clause) and "
                        "the Vulkan headers (Apache 2.0). No account, no analytics: the only thing the app ever asks the internet is GitHub, for its own "
                        "update (once a day, which you can turn off); games never go online through PushFPS Native.");
        if (ImGui::Button("Source code")) openUrl(kRepository);
        ImGui::SameLine();
        if (ImGui::Button("Website")) openUrl(kWebsite);
        ImGui::SameLine();
        if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

}  // namespace

// A copy of the app that PushFPS installed (in PushFPS's own folder) notes where PushFPS is: AI picture
// enhancement uses the model PushFPS has, and so finds a PushFPS that was installed somewhere else than the
// usual place. One line in PushFPS Native's own data folder; never anything in PushFPS's.
void rememberPushFpsFolder() {
    const std::wstring here = appFolder();
    const size_t slash = here.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return;
    const std::wstring parent = here.substr(0, slash);
    if (GetFileAttributesW((parent + L"\\PushFPS.exe").c_str()) == INVALID_FILE_ATTRIBUTES) return;
    const std::wstring note = paths::dataFolder() + L"\\pushfps-folder.txt";
    const std::string wanted = paths::narrow(parent) + "\n";
    std::string have;
    if (paths::readFile(note, have, 4096) && have == wanted) return;
    paths::writeFileAtomically(note, wanted);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    rememberPushFpsFolder();
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2 && argv[1][0] == L'-') {
        const int code = commandLine(argc, argv);
        LocalFree(argv);
        return code;
    }
    if (argv) LocalFree(argv);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);    // Windows' folder picker
    ImGui_ImplWin32_EnableDpiAwareness();
    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"PushFPSNativeApp";
    RegisterClassExW(&wc);
    const float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"PushFPS Native", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, int(1040 * scale), int(700 * scale), nullptr,
                              nullptr, instance, nullptr);
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    D3D_FEATURE_LEVEL level;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &level, &g_ctx);
    if (FAILED(hr)) hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &level, &g_ctx);
    if (FAILED(hr)) { MessageBoxW(nullptr, L"Direct3D 11 is needed.", L"PushFPS Native", MB_ICONERROR); return 1; }
    makeRtv();
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    wchar_t windows[MAX_PATH] = {};
    GetWindowsDirectoryW(windows, MAX_PATH);
    const std::string font = paths::narrow(std::wstring(windows) + L"\\Fonts\\segoeui.ttf");
    if (GetFileAttributesA(font.c_str()) != INVALID_FILE_ATTRIBUTES) io.Fonts->AddFontFromFileTTF(font.c_str(), 17.0f);
    style(scale);
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device.Get(), g_ctx.Get());

    Ui ui;
    ui.hwnd = hwnd;
    ui.data = loadData();
    claimSettings(ui.data.games);
    // An installed app: what the update before left is removed, the games get this version's DLL (only
    // ever newer), and it looks for an update once a day.
    if (runningInstalled() && !managedByPushFps()) {
        cleanUpAfterUpdate();
        int refreshed = 0;
        for (const auto& g : ui.data.games) refreshed += refresh(g, dll64(), dll86(), PFN_VERSION_STRING) ? 1 : 0;
        if (refreshed > 0) ui.message = L"PushFPS Native " PFN_VERSION_STRING_W L" is now in " + std::to_wstring(refreshed) + (refreshed == 1 ? L" game." : L" games.");
        int waiting = 0;
        for (const auto& g : ui.data.games) {
            const Scan s = scan(g);
            if ((s.dxgi == Scan::Dxgi::Ours || !s.oursElsewhere.empty()) && s.antiCheat.empty() && !s.needs().empty()) ++waiting;
        }
        if (waiting > 0)
            ui.message += (ui.message.empty() ? L"" : L" ") + std::to_wstring(waiting) + (waiting == 1 ? L" game needs" : L" games need") +
                          L" your word before PushFPS Native works there (again): select the game, tick the box and press Update.";
        if (checkDue()) ui.updater.check();
    } else {
        // A copy that leaves the games' files to another (PushFPS's own, or one that is not installed) still
        // finishes or undoes a change to a game's folder that was interrupted.
        for (const auto& g : ui.data.games) settleInterrupted(g);
    }
    if (!ui.data.games.empty()) ui.select(0);
    bool running = true;
    while (running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;
        if (g_resizeW && g_resizeH) {
            g_rtv.Reset();
            g_swap->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
            g_resizeW = g_resizeH = 0;
            makeRtv();
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        frame(ui);
        ImGui::Render();
        const float clear[4] = {0.075f, 0.082f, 0.094f, 1};
        ID3D11RenderTargetView* rtv = g_rtv.Get();
        g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
        g_ctx->ClearRenderTargetView(rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
        if (ui.updater.restartWanted()) {
            // The update is in place: the new app starts, this one closes.
            const std::wstring exe = appFolder() + L"\\PushFPS Native.exe";
            STARTUPINFOW si{sizeof si};
            PROCESS_INFORMATION pi{};
            std::wstring cmd = L"\"" + exe + L"\"";
            if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, appFolder().c_str(), &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            running = false;
        }
    }
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
