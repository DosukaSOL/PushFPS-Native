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
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../src/core/Redact.h"
#include "../src/ui/Kit.h"
#include "../src/ui/Rows.h"
#include "../src/core/GameSources.h"
#include "../src/core/AppList.h"
#include "../src/core/Optimizer.h"
#include "../src/core/Preset.h"
#include "../src/core/Report.h"
#include "../src/ui/UiErrors.h"
#include "../src/core/Paths.h"
#include "../src/core/SessionReport.h"
#include "../src/core/Settings.h"
#include "../src/core/SteamLookup.h"
#include "Discover.h"
#include "Hardware.h"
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

// The family's colours (src/ui/Kit.h), under the names this file has always used.
const ImVec4& kGreen = kit::kGreen;
const ImVec4& kMuted = kit::kMuted;
const ImVec4& kWarn = kit::kAmber;
const ImVec4& kBad = kit::kRed;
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

// The end of a text file: its last `most` bytes, from the first whole line on (a log may be large, and
// what a report wants is its end).
std::string endOfFile(const std::wstring& path, size_t most) {
    std::string out;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0) {
        const LONGLONG from = size.QuadPart > LONGLONG(most) ? size.QuadPart - LONGLONG(most) : 0;
        LARGE_INTEGER at{};
        at.QuadPart = from;
        if (SetFilePointerEx(f, at, nullptr, FILE_BEGIN)) {
            out.resize(size_t(size.QuadPart - from));
            DWORD got = 0;
            if (!ReadFile(f, out.data(), DWORD(out.size()), &got, nullptr)) got = 0;
            out.resize(got);
            if (from > 0) {
                const size_t nl = out.find('\n');
                out = nl == std::string::npos ? std::string() : out.substr(nl + 1);
            }
        }
    }
    CloseHandle(f);
    return out;
}

// A mistake in the app's own drawing, as ImGui tells it (src/ui/UiErrors.h): into the app's log, each once;
// in a test run also into ui-errors.txt in the test's folder.
void uiMistake(ImGuiContext*, void*, const char* msg) {
    if (!kit::newError(msg)) return;
    std::string line = msg;
    for (char& c : line)
        if (c == '\n' || c == '\r') c = ' ';
    appLog(L"interface", L"", 1, paths::widen("a mistake in the app's own drawing: " + line));
    wchar_t dir[1024] = {};
    const DWORD n = GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_DIR", dir, 1024);
    if (n == 0 || n >= 1024) return;
    CreateDirectoryW(dir, nullptr);
    const std::wstring file = std::wstring(dir) + L"\\ui-errors.txt";
    std::string had;
    paths::readFile(file, had, 64 * 1024);
    paths::writeFileAtomically(file, had + line + "\r\n");
}

// A report about one game (src/core/Report.h): written to a text file in PushFPS Native's data folder, for the
// person to read and send themselves. The file's path, or empty with why. Nothing is sent anywhere.
std::wstring writeReport(const std::wstring& exe, std::wstring& why) {
    report::Parts p;
    p.version = PFN_VERSION_STRING;
    SYSTEMTIME t{};
    GetLocalTime(&t);
    char when[40];
    std::snprintf(when, sizeof when, "%04u-%02u-%02u %02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    p.when = when;
    wchar_t text[512] = {};
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", text, 512);
    if (n > 0 && n < 512) p.profile = paths::narrow(text);
    n = 512;
    if (GetUserNameW(text, &n) && n > 1) p.user = paths::narrow(text);
    n = 512;
    if (GetComputerNameW(text, &n) && n > 0) p.computer = paths::narrow(text);
    const optimize::Pc pc = readPc();
    p.pc = "Graphics card: " + (pc.card.empty() ? std::string("not known") : pc.card) + " (" + std::to_string(pc.memoryMb) + " MB)\nProcessor: " +
           (pc.processor.empty() ? std::string("not known") : pc.processor) + " (" + std::to_string(pc.threads) + " threads), " + std::to_string(pc.ramMb) + " MB of memory\nMain screen: " +
           std::to_string(pc.screenWidth) + " x " + std::to_string(pc.screenHeight) + " at " + std::to_string(int(pc.refreshHz + 0.5f)) + " Hz, " + (pc.hdrOn ? "in HDR" : "SDR");
    const size_t slash = exe.find_last_of(L"\\/");
    p.game = paths::narrow(slash == std::wstring::npos ? exe : exe.substr(slash + 1));
    // What the app finds about the game: the check's fields, one a line.
    const Scan s = scan(exe);
    const paths::GameFiles files = paths::gameFiles(exe);
    std::string found = checkJson(s, checkCode(s), false, paths::loadGameSettings(files).enabled, files, realProgram(exe));
    if (found.size() >= 2 && found.front() == '{' && found.back() == '}') found = found.substr(1, found.size() - 2);
    std::string lines;
    for (size_t i = 0; i < found.size(); ++i) {
        if (found[i] == '\\' && i + 1 < found.size()) { lines += found[++i]; continue; }       // the JSON's own escapes
        if (found[i] == ',' && i + 1 < found.size() && found[i + 1] == '"') { lines += '\n'; continue; }
        lines += found[i];
    }
    // "name":"value" as a person reads it: name: value.
    std::string plain;
    size_t at = 0;
    while (at < lines.size()) {
        size_t end = lines.find('\n', at);
        if (end == std::string::npos) end = lines.size();
        std::string line = lines.substr(at, end - at);
        at = end + 1;
        const size_t colon = line.find("\":");
        if (!line.empty() && line[0] == '"' && colon != std::string::npos) {
            std::string value = line.substr(colon + 2);
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
            line = line.substr(1, colon - 1) + ": " + (value.empty() ? std::string("(none)") : value);
        }
        plain += line + "\n";
    }
    p.found = plain;
    paths::readFile(files.readFrom.empty() ? files.settings : files.readFrom, p.settings, 256 * 1024);
    paths::readFile(files.session, p.session, 64 * 1024);
    p.gameLog = endOfFile(files.log, 256 * 1024);
    p.appLog = endOfFile(paths::dataFolder() + L"\\logs\\app.log", 64 * 1024);
    const std::wstring folder = paths::dataFolder() + L"\\reports";
    CreateDirectoryW(folder.c_str(), nullptr);
    wchar_t stamp[40];
    swprintf(stamp, 40, L"%04u-%02u-%02u %02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::wstring name = paths::widen(p.game);
    for (wchar_t& c : name)
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' || c == L'"' || c == L'<' || c == L'>' || c == L'|') c = L'_';
    const std::wstring file = folder + L"\\PushFPS Native report " + name + L" " + stamp + L".txt";
    if (!paths::writeFileAtomically(file, "\xef\xbb\xbf" + report::compose(p))) {
        why = L"the report could not be written to " + folder;
        return {};
    }
    return file;
}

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
    if (cmd == L"--update-state") {
        // Where the app's own update stands: the journal, and the version kept to go back to.
        out(paths::widen(updateStateJson()));
        return 0;
    }
    if (cmd == L"--settle-update") {
        // What a start of the app does about its own update, without opening the window: an update that
        // was cut off, or a new version that began twice without running well, is taken back to the
        // version before. Exit code 0: nothing to do, or put right; 1: it could not be put right.
        const UpdateStart u = updateAtStart(false);
        if (!u.say.empty() || u.restarting) appLog(L"update", appFolder() + L"\\PushFPS Native.exe", u.sayBad ? 1 : 0, u.say);
        out(u.say.empty() ? (u.watched ? L"This version was just installed and has not run yet." : L"Nothing to put right.") : u.say);
        return u.sayBad ? 1 : 0;
    }
    if (cmd == L"--go-back") {
        const std::string to = canGoBackTo();
        if (to.empty()) {
            out(L"No version before this one is kept on this PC.");
            return 1;
        }
        std::wstring why;
        const bool ok = goBack("you went back to it", why, !noStart);
        appLog(L"update", appFolder() + L"\\PushFPS Native.exe", ok ? 0 : 1, ok ? L"gone back to the version before, by hand" : L"going back failed: " + why);
        out(ok ? L"Version " + paths::widen(to) + L" is in place again." : L"Going back failed: " + why);
        return ok ? 0 : 1;
    }
    if (cmd == L"--finish-update") {
        // What the app does right after putting a new version in place: starts it, waits for its word that
        // it runs well, and goes back to the version before when it ends without. 0: it runs; 1: gone back;
        // 2: going back failed.
        std::wstring why;
        const int result = finishUpdate(why, !noStart);
        appLog(L"update", appFolder() + L"\\PushFPS Native.exe", result, result == 0 ? L"the new version runs" : L"gone back to the version before: " + why);
        out(result == 0 ? L"The new version runs." : result == 1 ? L"Gone back to the version before: " + why : L"Not put right: " + why);
        return result;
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
    if (cmd == L"--games") {
        // Every game found on this PC, as the app's list shows them: from the stores' own records (Steam,
        // Epic, GOG, Ubisoft, EA) and from Windows' list of installed programs where a folder is laid out as
        // a game engine lays a game out. One line each (store, name, program, folder), or JSON. Read-only.
        bool json = false;
        for (int i = 2; i < argc; ++i) json = json || std::wstring(argv[i]) == L"--json";
        const std::vector<FoundGame> games = foundGames();
        if (json) {
            std::string j = "{\"schema\":1,\"games\":[";
            for (size_t k = 0; k < games.size(); ++k)
                j += std::string(k ? "," : "") + "{\"store\":" + jsonText(games[k].store) + ",\"name\":" + jsonText(paths::narrow(games[k].name)) + ",\"program\":" +
                     jsonText(paths::narrow(games[k].program)) + ",\"folder\":" + jsonText(paths::narrow(games[k].folder)) + ",\"engine\":" + jsonText(games[k].engine) + "}";
            out(paths::widen(j + "]}"));
        } else {
            for (const FoundGame& g : games) out(paths::widen(g.store) + L"\t" + g.name + L"\t" + g.program + L"\t" + g.folder);
        }
        return 0;
    }
    if (cmd == L"--export-preset" && argc >= 3) {
        // This game's settings as a preset (src/core/Preset.h): a few lines of names and numbers to give to someone.
        const std::wstring exe = argv[2];
        const size_t slash = exe.find_last_of(L"\\/");
        out(paths::widen(preset::exportText(paths::loadGameSettings(paths::gameFiles(exe)), paths::narrow(slash == std::wstring::npos ? exe : exe.substr(slash + 1)))));
        return 0;
    }
    if (cmd == L"--import-preset" && argc >= 4) {
        // What the preset in a text file would change for a game, a line a change; --apply writes it. Exit
        // code 1 when the file is no preset (nothing changes then).
        const std::wstring exe = argv[2];
        bool apply = false;
        for (int i = 4; i < argc; ++i) apply = apply || std::wstring(argv[i]) == L"--apply";
        std::string text;
        if (!paths::readFile(argv[3], text, 64 * 1024)) {
            out(L"The file could not be read (or is far too large to be a preset): " + std::wstring(argv[3]));
            return 1;
        }
        const Settings now = paths::loadGameSettings(paths::gameFiles(exe));
        const preset::Import r = preset::read(text, now);
        if (!r.ok) {
            out(L"No preset was read: " + paths::widen(r.why) + L".");
            return 1;
        }
        for (const preset::Change& c : r.changes) out(paths::widen(c.key + ": " + c.before + " -> " + c.after));
        for (const std::string& line : r.ignored) out(paths::widen("ignored: " + line));
        if (r.changes.empty()) {
            out(L"This preset changes nothing here.");
        } else if (apply) {
            const bool written = saveSettings(exe, r.next);
            appLog(L"preset", exe, written ? 0 : 1, written ? L"A preset was taken from the command line." : L"The preset's settings could not be written.");
            out(written ? L"Taken: " + std::to_wstring(r.changes.size()) + L" settings changed." : L"The settings could not be written.");
            return written ? 0 : 1;
        } else {
            out(std::to_wstring(r.changes.size()) + L" settings would change (--apply writes them).");
        }
        return 0;
    }
    if (cmd == L"--report" && argc >= 3) {
        // A report about one game, for the person to read and send themselves: the file it was written to.
        std::wstring why;
        const std::wstring file = writeReport(argv[2], why);
        out(file.empty() ? L"No report: " + why : file);
        return file.empty() ? 1 : 0;
    }
    if (cmd == L"--pc") {
        // This PC as "Optimise this game" reads it: the card, the processor, the memory, the main screen.
        bool json = false;
        for (int i = 2; i < argc; ++i) json = json || std::wstring(argv[i]) == L"--json";
        const optimize::Pc pc = readPc();
        if (json) {
            out(paths::widen("{\"schema\":1,\"card\":" + jsonText(pc.card) + ",\"vendor\":" + std::to_string(pc.vendor) + ",\"memoryMb\":" + std::to_string(pc.memoryMb) +
                             ",\"rtxGeneration\":" + std::to_string(pc.rtxGeneration) + ",\"processor\":" + jsonText(pc.processor) + ",\"threads\":" + std::to_string(pc.threads) +
                             ",\"ramMb\":" + std::to_string(pc.ramMb) + ",\"screenWidth\":" + std::to_string(pc.screenWidth) + ",\"screenHeight\":" + std::to_string(pc.screenHeight) +
                             ",\"refreshHz\":" + std::to_string(int(pc.refreshHz + 0.5f)) + ",\"hdrOn\":" + (pc.hdrOn ? "true" : "false") + ",\"peakNits\":" +
                             std::to_string(int(pc.peakNits + 0.5f)) + "}"));
        } else {
            out(paths::widen("Card: " + (pc.card.empty() ? std::string("not known") : pc.card) + " (" + std::to_string(pc.memoryMb) + " MB)"));
            out(paths::widen("Processor: " + (pc.processor.empty() ? std::string("not known") : pc.processor) + " (" + std::to_string(pc.threads) + " threads), " + std::to_string(pc.ramMb) + " MB of memory"));
            out(paths::widen("Screen: " + std::to_string(pc.screenWidth) + " x " + std::to_string(pc.screenHeight) + " at " + std::to_string(int(pc.refreshHz + 0.5f)) + " Hz, " +
                             (pc.hdrOn ? "in HDR" : "SDR")));
        }
        return 0;
    }
    if ((cmd == L"--session" || cmd == L"--optimise" || cmd == L"--optimize") && argc >= 3) {
        // --session: what the game ran at in its last session, as PushFPS Native measured it inside the game.
        // --optimise: the settings "Optimise this game" proposes (--goal lower-delay|balanced|quality), each
        // change with the value now, the one proposed and why; --apply writes them. Exit code 1 for --session
        // when there is no session yet.
        bool json = false, apply = false;
        int goal = 1;
        for (int i = 3; i < argc; ++i) {
            const std::wstring a = argv[i];
            json = json || a == L"--json";
            apply = apply || a == L"--apply";
            if (a == L"--goal" && i + 1 < argc) {
                const std::wstring g = argv[++i];
                goal = g == L"lower-delay" ? 0 : g == L"quality" ? 2 : 1;
            }
        }
        const std::wstring exe = argv[2];
        const paths::GameFiles files = paths::gameFiles(exe);
        session_report::Report r;
        std::string text;
        if (paths::readFile(files.session, text, 64 * 1024)) r = session_report::parse(text);
        if (cmd == L"--session") {
            if (json) {
                char b[1400];
                std::snprintf(b, sizeof b,
                              "{\"schema\":1,\"have\":%s,\"seconds\":%u,\"written\":%llu,\"api\":%s,\"width\":%u,\"height\":%u,\"gameHdr\":%s,\"fullscreen\":%s,\"gameFps\":%.1f,"
                              "\"gameFpsLow\":%.1f,\"refreshHz\":%.2f,\"displayHdr\":%s,\"displayPeak\":%.0f,\"card\":%s,\"memoryMb\":%u,\"multiplier\":%d,\"adaptive\":%s,"
                              "\"fgMs\":%.2f,\"shownFps\":%.1f,\"enhanceRan\":%s,\"enhanceMs\":%.1f,\"modelWidth\":%u,\"modelHeight\":%u,\"nativeHdr\":%s,\"ownDlss\":%s,"
                              "\"ownFsr\":%s,\"ownXess\":%s,\"ownFrameGen\":%s}",
                              r.have() ? "true" : "false", r.seconds, r.when, jsonText(r.api).c_str(), r.width, r.height, r.gameHdr ? "true" : "false", r.fullscreen ? "true" : "false",
                              double(r.gameFps), double(r.gameFpsLow), double(r.refreshHz), r.displayHdr ? "true" : "false", double(r.displayPeak), jsonText(r.card).c_str(), r.memoryMb,
                              r.multiplier, r.adaptive ? "true" : "false", double(r.fgMs), double(r.shownFps), r.enhanceRan ? "true" : "false", double(r.enhanceMs), r.modelWidth,
                              r.modelHeight, r.hdrOn ? "true" : "false", r.ownDlss ? "true" : "false", r.ownFsr ? "true" : "false", r.ownXess ? "true" : "false",
                              r.ownFrameGen ? "true" : "false");
                out(paths::widen(b));
            } else if (!r.have()) {
                out(L"This game has not been played with PushFPS Native yet (or only for a moment).");
            } else {
                char b[400];
                std::snprintf(b, sizeof b, "%s, %u x %u, %s: the game itself at %.0f FPS (slow moments %.0f) over %s; frame generation %s; AI picture enhancement %s.", r.api.c_str(),
                              r.width, r.height, r.gameHdr ? "HDR" : "SDR", double(r.gameFps), double(r.gameFpsLow), session_report::lasted(r.seconds).c_str(),
                              r.multiplier > 1 ? (std::to_string(r.multiplier) + "X").c_str() : "off", r.enhanceRan ? "ran" : "did not run");
                out(paths::widen(b));
            }
            return r.have() ? 0 : 1;
        }
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
            out(L"There is no such program: " + exe);
            return 1;
        }
        const Scan scanned = scan(exe);
        optimize::Game game;
        game.x64 = scanned.x64 || !scanned.x86;
        game.api = r.have() && !r.api.empty() ? r.api : scanned.apiSummary();
        game.direct3d11 = game.api == "Direct3D 11";
        const Settings now = paths::loadGameSettings(files);
        const optimize::Plan plan = optimize::optimise(readPc(), game, r, now, optimize::Goal(goal));
        bool applied = false;
        if (apply && !plan.changes.empty()) {
            applied = saveSettings(exe, plan.after);
            appLog(L"optimise", exe, applied ? 0 : 1, applied ? L"Optimised from the command line." : L"The optimised settings could not be written.");
        }
        if (json) {
            std::string j = std::string("{\"schema\":1,\"measured\":") + (plan.measured ? "true" : "false") + ",\"goal\":" + jsonText(goal == 0 ? "lower-delay" : goal == 2 ? "quality" : "balanced") +
                            ",\"basis\":" + jsonText(plan.basis) + ",\"changes\":[";
            for (size_t k = 0; k < plan.changes.size(); ++k) {
                const optimize::Change& c = plan.changes[k];
                j += std::string(k ? "," : "") + "{\"key\":" + jsonText(c.key) + ",\"label\":" + jsonText(c.label) + ",\"from\":" + jsonText(c.from) + ",\"to\":" + jsonText(c.to) +
                     ",\"why\":" + jsonText(c.why) + "}";
            }
            j += "],\"advice\":[";
            for (size_t k = 0; k < plan.advice.size(); ++k) j += std::string(k ? "," : "") + jsonText(plan.advice[k]);
            j += std::string("],\"applied\":") + (applied ? "true" : "false") + "}";
            out(paths::widen(j));
        } else {
            out(paths::widen(plan.basis));
            if (plan.changes.empty()) out(L"Nothing to change: PushFPS Native's settings for this game already fit.");
            for (const optimize::Change& c : plan.changes) out(paths::widen(c.label + ": " + c.from + " -> " + c.to + ". " + c.why));
            for (const std::string& a : plan.advice) out(paths::widen("Advice: " + a));
            if (apply) out(applied ? L"Applied." : plan.changes.empty() ? L"Nothing was changed." : L"The settings could not be written: nothing was changed.");
        }
        return apply && !plan.changes.empty() && !applied ? 1 : 0;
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
    int folded = 0x7FC;           // which of a game's cards are folded, a bit each (AppCard): the first two open
    bool findGames = true;        // the list also shows the games found on this PC (the stores' records)
    int goal = 1;                 // "Optimise this game": 0 lower delay, 1 balanced, 2 quality
    std::vector<std::wstring> hidden;   // found games the person does not want in the list: a program, or a game's folder
};


std::wstring dataFile() { return paths::dataFolder() + L"\\app.ini"; }

// The list of games and the safety notice are in app.ini, which PushFPS's Native mode reads and writes too
// and keeps only those two things of; everything that is this app's alone is in app-view.ini
// (src/core/AppList.h).
std::wstring viewFile() { return paths::dataFolder() + L"\\app-view.ini"; }

AppData loadData() {
    AppData d;
    std::string text, view;
    paths::readFile(dataFile(), text, 1024 * 1024);
    const applist::Shared shared = applist::parseShared(text);
    applist::View v;
    v.folded = d.folded;
    applist::readView(text, v);          // builds before app-view.ini kept these lines in app.ini
    if (paths::readFile(viewFile(), view, 1024 * 1024)) applist::readView(view, v);
    d.accepted = shared.accepted;
    for (const std::string& g : shared.games) d.games.push_back(paths::widen(g));
    d.folded = v.folded;
    d.findGames = v.findGames;
    d.goal = v.goal;
    for (const std::string& g : v.hidden) d.hidden.push_back(paths::widen(g));
    return d;
}

std::vector<std::wstring> loadGames() { return loadData().games; }

void saveData(const AppData& d) {
    applist::Shared shared;
    shared.accepted = d.accepted;
    for (const auto& g : d.games) shared.games.push_back(paths::narrow(g));
    applist::View v;
    v.folded = d.folded;
    v.findGames = d.findGames;
    v.goal = d.goal;
    for (const auto& g : d.hidden) v.hidden.push_back(paths::narrow(g));
    paths::writeFileAtomically(dataFile(), applist::writeShared(shared));
    paths::writeFileAtomically(viewFile(), applist::writeView(v));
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
    kit::applyStyle();
    ImGuiStyle& st = ImGui::GetStyle();
    st.ScaleAllSizes(scale);
    st.FontScaleDpi = scale;
}

bool primary(const char* label) { return kit::button(label, kit::Button::Primary); }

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

// What the list says of a game.
struct GameState {
    bool installed = false;      // PushFPS Native is beside the game
    bool on = false;             // and works in it
    bool blocked = false;        // it cannot go into this game (an anti-cheat, a folder it does not write to, ...)
    bool attention = false;      // something waits for the person: Repair, their word, a program that only starts the game
    std::string text, name;
};

// A game's name for people: Steam's name for it where Steam knows it, else its program's file name.
std::string gameName(const std::wstring& exe, const Scan& s) {
    if (s.steamGame && !s.steamName.empty()) return s.steamName;
    std::string name = paths::narrow(fileOf(exe));
    if (name.size() > 4 && (name.compare(name.size() - 4, 4, ".exe") == 0 || name.compare(name.size() - 4, 4, ".EXE") == 0)) name.resize(name.size() - 4);
    return name;
}

bool blockedHere(const Scan& s) {
    return !s.folderProblem.empty() || !s.antiCheat.empty() || (s.readable && !s.x64 && !s.x86) || !s.blocker32.empty() || !s.oursElsewhere.empty();
}

GameState stateOf(const std::wstring& exe, const Scan& s, bool enabled, bool starter) {
    GameState g;
    g.name = gameName(exe, s);
    g.installed = s.dxgi == Scan::Dxgi::Ours || !s.oursElsewhere.empty();
    if (!s.antiCheat.empty()) { g.blocked = true; g.text = "Not possible: anti-cheat"; }
    else if (!s.folderProblem.empty() || (s.readable && !s.x64 && !s.x86) || !s.blocker32.empty()) { g.blocked = true; g.text = "Not possible here"; }
    else if (s.interrupted || (g.installed && s.needsRepair())) { g.attention = true; g.text = "Needs Repair"; }
    else if (g.installed && !s.needs().empty()) { g.attention = true; g.text = "Waits for your word"; }
    else if (g.installed && !enabled) { g.text = "Installed  \xc2\xb7  switched off"; }
    else if (g.installed) { g.on = true; g.text = "Installed  \xc2\xb7  " + s.apiSummary(); }
    else if (starter) { g.attention = true; g.text = "Only starts the game"; }
    else { g.text = s.onlineToo ? "Not installed  \xc2\xb7  has online play" : "Not installed"; }
    return g;
}

// A path as the window shows it: the Windows user's own folder is written as %USERPROFILE%, as in the logs
// (a picture of the app then names nobody).
std::string shownPath(const std::wstring& path) {
    static const std::string profile = [] {
        wchar_t p[MAX_PATH] = {};
        const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", p, MAX_PATH);
        return n > 0 && n < MAX_PATH ? paths::narrow(p) : std::string();
    }();
    return redact::withoutUserFolder(paths::narrow(path), profile);
}

bool samePath(const std::wstring& a, const std::wstring& b) { return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) == CSTR_EQUAL; }

// Whether `path` is `folder` or lies below it.
bool inFolder(const std::wstring& path, const std::wstring& folder) {
    if (folder.empty() || path.size() < folder.size()) return false;
    if (CompareStringOrdinal(path.c_str(), int(folder.size()), folder.c_str(), int(folder.size()), TRUE) != CSTR_EQUAL) return false;
    return path.size() == folder.size() || path[folder.size()] == L'\\' || folder.back() == L'\\';
}

// The games of this PC, looked at by a thread of their own so that the window never waits for a disk:
// first the person's own list, then (when finding is on) every game the stores' records show, each with
// its state and its icon. Read-only. What it learns is handed over in order; the window takes it once a frame.
class Library {
public:
    struct News {
        enum class Kind { Found, Looked, Done } kind = Kind::Done;
        FoundGame game;                 // Found
        std::wstring exe;               // Looked
        GameState state;
        std::vector<uint8_t> icon;      // kIcon x kIcon pixels, or none
    };
    static constexpr int kIcon = 48;

    // Held while a game's folder is looked at or changed: the thread's look never falls into the middle of
    // an installation, and an installation never finds the program's file held by the look.
    static std::mutex& folders() {
        static std::mutex m;
        return m;
    }

    void start(const std::vector<std::wstring>& own, bool find) {
        stop();
        shared_ = std::make_shared<Shared>();
        shared_->own = own;
        shared_->find = find;
        std::shared_ptr<Shared> s = shared_;
        thread_ = std::thread([s] { run(*s); });
    }
    // A program to look at (again), soon.
    void look(const std::wstring& exe) {
        if (!shared_ || exe.empty()) return;
        {
            std::lock_guard<std::mutex> hold(shared_->m);
            shared_->asked.push_back(exe);
            ++shared_->pending;
        }
        shared_->wake.notify_one();
    }
    // What was learnt since the last call.
    void take(std::vector<News>& out) {
        out.clear();
        if (!shared_) return;
        std::lock_guard<std::mutex> hold(shared_->m);
        out.swap(shared_->news);
    }
    // Nothing left to look at and nothing left to hand over.
    bool settled() const {
        if (!shared_) return true;
        std::lock_guard<std::mutex> hold(shared_->m);
        return shared_->firstPassDone && shared_->pending == 0 && shared_->news.empty();
    }
    bool finding() const {
        if (!shared_) return false;
        std::lock_guard<std::mutex> hold(shared_->m);
        return !shared_->firstPassDone;
    }
    void stop() {
        if (!shared_) return;
        shared_->stop.store(true);
        shared_->wake.notify_all();
        // A look at one game is short; a disk that never answers is not waited for when the app closes.
        if (thread_.joinable()) {
            const HANDLE h = static_cast<HANDLE>(thread_.native_handle());
            if (WaitForSingleObject(h, 3000) == WAIT_OBJECT_0) thread_.join();
            else thread_.detach();
        }
        shared_.reset();
    }
    ~Library() { stop(); }

private:
    struct Shared {
        std::mutex m;
        std::condition_variable wake;
        std::atomic<bool> stop{false};
        std::vector<std::wstring> own;
        bool find = false;
        std::deque<std::wstring> asked;
        std::vector<News> news;
        int pending = 0;                // looks asked for and not handed over yet
        bool firstPassDone = false;
    };
    std::shared_ptr<Shared> shared_;
    std::thread thread_;

    static void lookAt(Shared& s, const std::wstring& exe, steam::Cache* cache) {
        News n;
        n.kind = News::Kind::Looked;
        n.exe = exe;
        {
            std::lock_guard<std::mutex> hold(folders());
            const Scan scan = launcher::scan(exe, {}, cache);
            n.state = stateOf(exe, scan, loadSettings(exe).enabled, !launcher::realProgram(exe).empty());
        }
        iconPixels(exe, kIcon, n.icon);
        std::lock_guard<std::mutex> hold(s.m);
        s.news.push_back(std::move(n));
    }
    static void run(Shared& s) {
        {
            // Steam's files are read once for the whole first pass, then let go of.
            steam::Cache cache;
            for (const std::wstring& exe : s.own) {
                if (s.stop.load()) return;
                lookAt(s, exe, &cache);
            }
            if (s.find) {
                const std::vector<FoundGame> games = foundGames(&s.stop, &cache);
                {
                    std::lock_guard<std::mutex> hold(s.m);
                    for (const FoundGame& g : games) {
                        News n;
                        n.kind = News::Kind::Found;
                        n.game = g;
                        s.news.push_back(std::move(n));
                    }
                }
                for (const FoundGame& g : games) {
                    if (s.stop.load()) return;
                    bool have = g.program.empty();
                    for (const std::wstring& exe : s.own) have = have || samePath(exe, g.program);
                    if (!have) lookAt(s, g.program, &cache);
                }
            }
            std::lock_guard<std::mutex> hold(s.m);
            News done;
            done.kind = News::Kind::Done;
            s.news.push_back(std::move(done));
            s.firstPassDone = true;
        }
        for (;;) {
            std::wstring exe;
            {
                std::unique_lock<std::mutex> lock(s.m);
                s.wake.wait(lock, [&] { return s.stop.load() || !s.asked.empty(); });
                if (s.stop.load()) return;
                exe = s.asked.front();
                s.asked.pop_front();
            }
            lookAt(s, exe, nullptr);
            std::lock_guard<std::mutex> hold(s.m);
            --s.pending;
        }
    }
};

// One line of the list at the left: a game the person added, or one that was found on this PC.
struct Entry {
    std::wstring exe;         // the game's own program; empty: found, but its records do not say which program it is
    std::wstring folder;      // a found game's folder
    std::string title;        // the store's name for it; empty: none (then the scan's name, or the file's)
    std::string store;        // steam, epic, gog, ubisoft, ea, installed; empty: added by hand
    bool added = false;       // in the person's own list (app.ini)
    bool looked = false;      // its state is known
    GameState state;
    ComPtr<ID3D11ShaderResourceView> icon;
    std::string label;        // its name as the list shows it (two games of one name carry their folder's)

    std::string name() const {
        if (!title.empty()) return title;
        if (!state.name.empty()) return state.name;
        std::string n = paths::narrow(fileOf(exe.empty() ? folder : exe));
        if (n.size() > 4 && sources::endsWith(n, ".exe")) n.resize(n.size() - 4);
        return n;
    }
    // 0: PushFPS Native is in it; 1: it is not; 2: it cannot be.
    int group() const { return state.blocked ? 2 : state.installed ? 0 : 1; }
};

// A game's cards, a bit each in AppData::folded.
enum AppCard { cGame = 0, cFg, cAi, cHdr, cPicture, cRecording, cMenu, cHelp, cUpdates, cSession, cShare };

struct Ui {
    AppData data;                 // what is kept: the person's own games, what they hid, what is folded
    std::vector<Entry> list;      // what the left side shows: their games and the found ones, in the order shown
    int selected = -1;            // into `list`
    Library library;
    bool appOpen = false;         // the app's own settings sheet
    char search[96] = {};

    bool has(int i) const { return i >= 0 && i < int(list.size()); }
    bool chosen() const { return has(selected) && !list[size_t(selected)].exe.empty(); }
    const std::wstring& exe() const { return list[size_t(selected)].exe; }
    int find(const std::wstring& program) const {
        for (int i = 0; i < int(list.size()); ++i)
            if (!list[size_t(i)].exe.empty() && samePath(list[size_t(i)].exe, program)) return i;
        return -1;
    }
    bool hidden(const Entry& e) const {
        for (const std::wstring& h : data.hidden)
            if ((!e.exe.empty() && samePath(h, e.exe)) || (e.exe.empty() && samePath(h, e.folder))) return true;
        return false;
    }
    // The list in the order shown: the games PushFPS Native is in, then the ones it is not in, then the
    // ones it cannot go into; by name in each. The selection stays on its game.
    void sortList() {
        const std::wstring keepExe = has(selected) ? list[size_t(selected)].exe : std::wstring();
        const std::wstring keepFolder = has(selected) ? list[size_t(selected)].folder : std::wstring();
        std::stable_sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
            if (a.group() != b.group()) return a.group() < b.group();
            const std::wstring an = paths::widen(a.name()), bn = paths::widen(b.name());
            return CompareStringOrdinal(an.c_str(), int(an.size()), bn.c_str(), int(bn.size()), TRUE) == CSTR_LESS_THAN;
        });
        // Two games of the same name are told apart by the folder they are in.
        std::vector<std::string> names;
        names.reserve(list.size());
        for (const Entry& e : list) names.push_back(e.name());
        std::vector<std::string> sorted = names;
        std::sort(sorted.begin(), sorted.end());
        for (size_t i = 0; i < list.size(); ++i) {
            Entry& e = list[i];
            e.label = names[i];
            const auto range = std::equal_range(sorted.begin(), sorted.end(), names[i]);
            if (range.second - range.first > 1) e.label += "  (" + paths::narrow(fileOf(e.exe.empty() ? e.folder : folderOf(e.exe))) + ")";
        }
        if (keepExe.empty() && keepFolder.empty()) return;
        for (int i = 0; i < int(list.size()); ++i) {
            const Entry& e = list[size_t(i)];
            if (keepExe.empty() ? (e.exe.empty() && samePath(e.folder, keepFolder)) : samePath(e.exe, keepExe)) { selected = i; return; }
        }
        selected = -1;
    }
    // The list as the kept data says, before anything is found: the person's own games.
    void startList() {
        list.clear();
        for (const std::wstring& g : data.games) {
            Entry e;
            e.exe = g;
            e.added = true;
            list.push_back(e);
        }
        selected = -1;
        sortList();
        library.start(data.games, data.findGames);
    }
    static ComPtr<ID3D11ShaderResourceView> texture(const std::vector<uint8_t>& rgba, int size);
    // Once a frame: what the library's thread learnt goes into the list.
    void takeNews() {
        std::vector<Library::News> news;
        library.take(news);
        if (news.empty()) return;
        for (Library::News& n : news) {
            if (n.kind == Library::News::Kind::Found) {
                const FoundGame& g = n.game;
                const int at = g.program.empty() ? -1 : find(g.program);
                if (at >= 0) {
                    // One of the person's own games: it gets the store's name for it.
                    list[size_t(at)].title = paths::narrow(g.name);
                    list[size_t(at)].store = g.store;
                    list[size_t(at)].folder = g.folder;
                    continue;
                }
                Entry e;
                e.exe = g.program;
                e.folder = g.folder;
                e.title = paths::narrow(g.name);
                e.store = g.store;
                if (hidden(e)) continue;
                if (e.exe.empty()) {
                    // The records do not say which program is the game. When the person chose one in that
                    // folder before, that entry is this game.
                    bool have = false;
                    for (Entry& o : list) {
                        if (o.exe.empty() || !inFolder(o.exe, g.folder)) continue;
                        if (o.title.empty()) { o.title = e.title; o.store = e.store; o.folder = g.folder; }
                        have = true;
                    }
                    if (have) continue;
                    e.looked = true;
                    e.state.attention = true;
                    e.state.text = "Choose its program";
                }
                list.push_back(e);
            } else if (n.kind == Library::News::Kind::Looked) {
                const int at = find(n.exe);
                if (at < 0) continue;
                Entry& e = list[size_t(at)];
                // The selected game is looked at by the window itself, and may have changed since the thread looked.
                if (at != selected || !e.looked) e.state = n.state;
                e.looked = true;
                if (!e.icon && !n.icon.empty()) e.icon = texture(n.icon, Library::kIcon);
            }
        }
        sortList();
    }
    // The selected game's line in the list, from what the window itself knows of it.
    void lookAtSelected() {
        if (!chosen()) return;
        Entry& e = list[size_t(selected)];
        e.state = stateOf(e.exe, scan, settings.enabled, !starterFor.empty());
        e.looked = true;
        sortList();
    }
    // A game the person acted on is theirs: kept in the app's own list, so an update of the app finds it.
    void keep(const std::wstring& program) {
        for (const std::wstring& g : data.games)
            if (samePath(g, program)) return;
        data.games.push_back(program);
        saveData(data);
        claimSettings(data.games);
        const int at = find(program);
        if (at >= 0) list[size_t(at)].added = true;
    }
    // A card of the selected game's panel; which are folded is the app's to remember.
    bool card(int which, const char* title, const char* summary, bool* on = nullptr, bool* pressed = nullptr, bool canSwitch = true, const ImVec4& summaryColour = kit::kMuted) {
        bool open = (data.folded & (1 << which)) == 0;
        const bool was = open;
        const bool draw = kit::beginCard(title, title, summary, &open, on, pressed, canSwitch, summaryColour);
        if (open != was) {
            data.folded ^= 1 << which;
            saveData(data);
        }
        return draw;
    }
    Scan scan;
    Settings settings;
    std::wstring message;
    bool messageBad = false;

    // "Optimise this game": this PC (asked of Windows once), the selected game's last session as PushFPS
    // Native measured it inside the game, and the proposal on show.
    optimize::Pc pc;
    bool pcRead = false;
    session_report::Report session;
    std::wstring sessionFile;
    unsigned long long sessionStamp = 0;
    bool optimiseOpen = false;
    optimize::Plan plan;
    bool fineTune = false;        // the fine-tuning rows of AI picture enhancement are shown
    bool recordAdvanced = false;  // the recording's files-and-encoder rows are shown
    // What "Optimise" last changed, to put back: the settings as they were, for that one game.
    std::wstring undoFor;
    Settings undoSettings;

    const optimize::Pc& thePc() {
        if (!pcRead) {
            pc = readPc();
            pcRead = true;
        }
        return pc;
    }
    optimize::Game gameFacts() const {
        optimize::Game g;
        g.x64 = scan.x64 || !scan.x86;
        g.api = session.have() && !session.api.empty() ? session.api : scan.apiSummary();
        g.direct3d11 = g.api == "Direct3D 11";
        return g;
    }
    void makePlan() { plan = optimize::optimise(thePc(), gameFacts(), session, settings, optimize::Goal(data.goal)); }
    bool canUndo() const { return chosen() && !undoFor.empty() && samePath(undoFor, exe()); }
    void applyPlan();
    void undoPlan();
    // A preset read from the clipboard (src/core/Preset.h): shown with every change it would make, and
    // taken only when the person says so.
    bool presetOpen = false;
    preset::Import presetRead;
    std::string presetText;
    void copyPreset();
    void readPreset(const std::string& text);
    void applyPreset();
    bool keepOther = false;
    bool playsOffline = false;
    bool singlePlayer = false;    // the player's word for a game nobody could check
    int installAs = 0;            // 0: the library read from the game; 1..5: libraryNames()[n - 1]
    bool safetyAck = false;
    bool aboutOpen = false;
    bool installDismissed = false;
    bool updateAsked = false;     // the user pressed Check now: a failure is shown
    bool goBackAsked = false;     // "Go back to the version before" was pressed: done after the frame
    std::string wentBackFrom;     // the version this app went back from, if it did
    std::string backTo;           // the version that can be gone back to (read once, when the settings sheet first shows)
    bool backToRead = false;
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
        int at = find(exe);
        if (at < 0) {
            Entry e;
            e.exe = exe;
            // A found game whose program the records did not name: this is that game.
            for (size_t k = 0; k < list.size(); ++k) {
                if (!list[k].exe.empty() || !inFolder(exe, list[k].folder)) continue;
                e.title = list[k].title;
                e.store = list[k].store;
                e.folder = list[k].folder;
                list.erase(list.begin() + int(k));
                break;
            }
            list.push_back(e);
            at = int(list.size()) - 1;
            sortList();
            at = find(exe);
        }
        // Chosen by hand: no longer hidden, and the person's own from now on.
        for (size_t k = data.hidden.size(); k-- > 0;)
            if (samePath(data.hidden[k], exe)) data.hidden.erase(data.hidden.begin() + int(k));
        keep(exe);
        select(at);
        library.look(exe);      // its icon
        message = note;
        messageBad = false;
    }
    // The selected game leaves the list: one the person added is forgotten; a found one is hidden (the
    // app's settings bring hidden games back).
    void drop() {
        if (!has(selected)) return;
        const Entry e = list[size_t(selected)];
        for (size_t k = data.games.size(); k-- > 0;)
            if (!e.exe.empty() && samePath(data.games[k], e.exe)) data.games.erase(data.games.begin() + int(k));
        if (!e.store.empty()) data.hidden.push_back(e.exe.empty() ? e.folder : e.exe);
        saveData(data);
        list.erase(list.begin() + selected);
        select(-1);
        sortList();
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
        const std::wstring starter = exe();
        for (size_t k = data.games.size(); k-- > 0;)
            if (samePath(data.games[k], starter)) data.games.erase(data.games.begin() + int(k));
        saveData(data);
        list.erase(list.begin() + selected);
        selected = -1;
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
        const paths::GameFiles f = paths::gameFiles(exe());
        settings = paths::loadGameSettings(f);
        settingsFile = f.settings;
        settingsStamp = stampOf(settingsFile);
        sessionFile = f.session;
        readSession();
    }
    // What the game ran at in its last session, as PushFPS Native inside it wrote it down.
    void readSession() {
        session = session_report::Report{};
        sessionStamp = stampOf(sessionFile);
        std::string text;
        if (!sessionFile.empty() && paths::readFile(sessionFile, text, 64 * 1024)) session = session_report::parse(text);
    }
    void writeSettings() {
        const std::wstring written = paths::saveGameSettings(exe(), settings, 2000);
        if (written.empty()) return;
        keep(exe());
        settingsFile = written;
        settingsStamp = stampOf(settingsFile);
    }
    // Once a second: what the game's menu changed since is shown here too, and is not written over by the
    // next change made here.
    void followSettings() {
        const unsigned long long now = GetTickCount64();
        if (!chosen() || now - settingsLooked < 1000) return;
        settingsLooked = now;
        if (stampOf(settingsFile) != settingsStamp) readSettings();
        else if (stampOf(sessionFile) != sessionStamp) readSession();      // a game that is running writes it every half minute
    }

    void select(int i) {
        selected = i;
        message.clear();
        keepOther = false;
        playsOffline = false;
        singlePlayer = false;
        installAs = 0;
        scan = Scan{};
        starterFor.clear();
        if (chosen()) {
            {
                std::lock_guard<std::mutex> hold(Library::folders());
                scan = launcher::scan(exe());
            }
            starterFor = launcher::realProgram(exe());
            readSettings();
            lookAtSelected();
        }
    }

    std::string as() const { return installAs > 0 ? libraryNames()[size_t(installAs - 1)] : std::string(); }

    void rescan() {
        std::lock_guard<std::mutex> hold(Library::folders());
        scan = launcher::scan(exe(), as());
    }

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
        case 13: return L"Not installed yet: nobody could check this game, and you have not said that it is a single-player game without anti-cheat.";
        default: return L"It did not work, even with administrator rights.";
        }
    }

    void act(Action a) {
        if (!chosen()) return;
        const std::wstring exe = list[size_t(selected)].exe;
        const bool installing = a == Action::Install;
        // A word given at an earlier install is kept by install() itself (it is in the record).
        const bool offline = playsOffline;
        Result r;
        {
            // The library's thread does not look at a folder while it is being changed.
            std::lock_guard<std::mutex> hold(Library::folders());
            r = a == Action::Install  ? install(exe, dll64(), dll86(), keepOther, offline, singlePlayer, as(), message)
                : a == Action::Remove ? remove(exe, message)
                                      : repair(exe, dll64(), dll86(), PFN_VERSION_STRING, message);
        }
        if (r == Result::AccessDenied) {
            // The same request, word for word, to a copy of the app with administrator rights; it checks
            // everything again itself, and what the folder shows afterwards is what counts here.
            const wchar_t* verb = a == Action::Install ? L"--install \"" : a == Action::Remove ? L"--remove \"" : L"--repair \"";
            int code;
            {
                std::lock_guard<std::mutex> hold(Library::folders());
                code = elevated(verb + exe + L"\"" + (installing && keepOther ? L" --keep-other" : L"") + (installing && offline ? L" --offline" : L"") +
                                (installing && singlePlayer ? L" --confirm-single-player" : L"") + (installing && installAs > 0 ? L" --as " + paths::widen(as()) : L""));
            }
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
        // A game the person installed to is theirs from now on.
        if (installing && r == Result::Ok) keep(exe);
        lookAtSelected();
    }

    // Switched off, PushFPS Native stays beside the game and does nothing in it.
    void switchOn(bool on) {
        if (!chosen()) return;
        const std::wstring exe = list[size_t(selected)].exe;
        const bool ok = setEnabled(exe, on, message);
        messageBad = !ok;
        readSettings();
        appLog(on ? L"switch on" : L"switch off", exe, ok ? 0 : 1, message);
        lookAtSelected();
    }
};

// The selected game's settings, as cards (the same rows as the menu inside the game, without what only a
// running game knows).
void drawSettings(Ui& ui) {
    using namespace kit;
    Settings& s = ui.settings;
    bool changed = false;
    char summary[200];

    // ---- Frame generation
    {
        const char* modes[] = {"Off", "2X", "3X", "4X", "Adaptive"};
        int m = s.fgMultiplier <= 1 ? 0 : (s.fgMode == 1 ? 4 : s.fgMultiplier - 1);
        if (m == 0) std::snprintf(summary, sizeof summary, "Off");
        else std::snprintf(summary, sizeof summary, "%s  \xc2\xb7  %s", modes[m], s.pacing == 1 ? "VRR or tearing" : "V-Sync");
        bool on = m != 0, pressed = false;
        const bool draw = ui.card(cFg, "Frame generation", summary, &on, &pressed);
        if (pressed) {
            s.fgMultiplier = on ? 2 : 1;
            if (on) s.fgMode = 0;
            changed = true;
        }
        if (draw) {
            if (segRow("Frames shown for each of the game's", &m, modes, 5,
                       "PushFPS Native works out how everything on screen moves between two of the game's frames and draws the frames in "
                       "between. The game feels a little later than without it (about one of its own frames), so it suits games that "
                       "already run at 40 FPS or more. Adaptive makes every shown frame for the moment it is shown, for a steady frame rate.")) {
                if (m == 4) { s.fgMode = 1; s.fgMultiplier = 4; }
                else if (m == 0) s.fgMultiplier = 1;
                else { s.fgMode = 0; s.fgMultiplier = m + 1; }
                changed = true;
            }
            if (s.fgMultiplier > 1 && s.fgMode == 1) {
                int target = s.fgTarget;
                if (sliderRow("Aim for", &target, 0, 360, target < 30 ? "The screen's refresh rate" : "%d FPS")) { s.fgTarget = target < 30 ? 0 : target; changed = true; }
            }
            const char* fast[] = {"Make frames anyway", "Repeat", "Blend"};
            changed |= segRow("When motion is too fast to follow", &s.fastMotion, fast, 3,
                              "A turn so fast that nothing matches between two frames (or a cut to another scene). \"Make frames anyway\" shows the "
                              "newer frame in between; repeating the nearest real frame keeps every frame sharp; blending looks softer but steadier.");
            changed |= toggleRow("Keep the HUD and still pixels real", &s.holdStill,
                                 "A HUD, a crosshair or a map that has not changed for a few frames is shown exactly as the game drew it in the made frames.");
            changed |= toggleRow("Use the game's depth", &s.useDepth, "Where two motions explain a place equally well, what is nearer stays in front.", "Direct3D 11 games");
            changed |= toggleRow("Lower delay", &s.lowLatency,
                                 "The game starts its next frame only once the graphics card has finished the one before. Less delay between your input "
                                 "and the picture; the game's own frame rate can drop a little.");
            const char* pacing[] = {"V-Sync", "VRR or tearing"};
            changed |= segRow("Pacing", &s.pacing, pacing, 2,
                              "V-Sync: every frame waits for the screen's refresh; smooth on every screen. VRR or tearing (G-SYNC, FreeSync): frames are "
                              "shown as soon as they are ready; without a variable refresh rate screen, tearing lines can show.");
            changed |= toggleRow("Even frame timing", &s.evenTiming,
                                 "The frames made between two of the game's frames are spread from the moment each of the game's frames arrives, plus a short "
                                 "wait that almost every frame is ready within (learned while you play), instead of from the moment each one is ready. "
                                 "The gaps between frames vary less when the processor or the graphics card is uneven; the picture comes a few "
                                 "milliseconds later, never more than a quarter of one of the game's frames. Only where frames wait for their moment: "
                                 "VRR or tearing pacing, and Adaptive.",
                                 s.evenTiming && s.pacing != 1 && s.fgMode != 1 ? "Only with VRR or tearing, or Adaptive" : nullptr, kWarn);
            int fps = s.fpsLimit;
            if (sliderRow("Frame rate limit for the game", &fps, 0, 240, fps == 0 ? "Off" : "%d FPS",
                          "Holds the game's own frame rate. With frame generation, a limit at the screen's refresh rate divided by the multiplier gives "
                          "the steadiest picture.")) {
                s.fpsLimit = fps > 0 && fps < 20 ? 20 : fps;
                changed = true;
            }
        }
        endCard();
    }

    // ---- AI picture enhancement
    {
        const int look = enhance::lookOf(s.look.tone, s.look.detail);
        const char* sizes[] = {"Up to 1080p", "Up to 1440p", "The game's size"};
        if (!s.enhance) std::snprintf(summary, sizeof summary, "Off");
        else std::snprintf(summary, sizeof summary, "%s  \xc2\xb7  %s", look >= 0 ? enhance::kLooks[look].label : "Your own look", sizes[s.enhanceSize]);
        bool pressed = false;
        const bool draw = ui.card(cAi, "AI picture enhancement", summary, &s.enhance, &pressed);
        changed |= pressed;
        if (draw) {
            const char* looks[enhance::kLookCount];
            for (int k = 0; k < enhance::kLookCount; ++k) looks[k] = enhance::kLooks[k].label;
            int chosen = look;
            if (segRow("Look", &chosen, looks, enhance::kLookCount) && chosen >= 0) {
                s.look.tone = enhance::kLooks[chosen].tone;
                s.look.detail = enhance::kLooks[chosen].detail;
                changed = true;
            }
            changed |= sliderRow("Tone", &s.look.tone, 0, 100, "%d %%", "How far the model may change light and contrast from place to place.");
            changed |= sliderRow("Detail", &s.look.detail, 0, 100, "%d %%", "How far the model may change fine structure: surfaces, skin, edges.");
            changed |= segRow("The model works at", &s.enhanceSize, sizes, 3,
                              "The size the model sees the picture at. Its change is then laid over the full-size picture along the picture's own edges, "
                              "so the game stays as sharp as it was. The model's work grows with the size: at a 4K game's own size it is four times that "
                              "of \"Up to 1080p\".",
                              s.enhanceSize > 0 ? "Larger costs more" : nullptr, kAmber);
            const char* models[] = {"Faster", "Fuller"};
            changed |= segRow("Model", &s.enhanceModel, models, 2, "On RTX 20, 30 and 40 the model's file holds two: a faster one and a fuller one. On RTX 50 there is one.");
            {
                // The fine-tuning folds on its own: ten controls most people never touch.
                const Row r = beginRow(ui.fineTune ? "Fine-tune  \xe2\x80\x93" : "Fine-tune  +");
                ImGui::SetCursorScreenPos(r.min);
                if (ImGui::InvisibleButton("##fine", ImVec2(r.right - r.min.x, r.h))) ui.fineTune = !ui.fineTune;
                rowNote(r, 0, rows::fineTuned(s) ? "Changed from the model's own" : "Strength, brightening, darkening, colour, shadows, midtones, highlights, hue, limits",
                        rows::fineTuned(s) ? kText : kMuted);
                endRow(r);
            }
            if (ui.fineTune) rows::fineTuneRows(s, changed);
            noteRow(kMuted, "For 64-bit games on NVIDIA RTX cards. The model is NVIDIA's. PushFPS Native brings no copy of it and downloads none: it uses the one an "
                            "installed PushFPS has (on RTX 20, 30 and 40 that is one of PushFPS's optional extras). The menu inside the game says whether it runs "
                            "and what it costs, and has a split view for comparing while you tune.");
        }
        endCard();
    }

    // ---- Native HDR
    {
        if (s.hdr) std::snprintf(summary, sizeof summary, "On  \xc2\xb7  paper white %.0f nits", s.paperNits);
        else std::snprintf(summary, sizeof summary, "Off");
        bool pressed = false;
        const bool draw = ui.card(cHdr, "Native HDR", summary, &s.hdr, &pressed);
        changed |= pressed;
        if (draw) {
            noteRow(kMuted, "Shows an SDR game in HDR: mid tones stay where the game put them, highlights get brighter, up to your screen's peak. \"Use HDR\" must be "
                            "on in Windows' display settings for the screen.");
            changed |= sliderRow("Paper white", &s.paperNits, 80.0f, 500.0f, "%.0f nits", "How bright the game's normal white parts are. 200 is like a bright SDR screen.");
            float peak = s.peakNits;
            if (sliderRow("Peak brightness", &peak, 0.0f, 4000.0f, peak <= 0 ? "The screen's own" : "%.0f nits")) { s.peakNits = peak < 200 ? 0 : peak; changed = true; }
            changed |= sliderRow("Highlights", &s.highlights, 0.0f, 1.0f, "%.2f", "How much of the picture's top end gets brighter.");
            changed |= sliderRow("Colour", &s.hdrSaturation, 0.5f, 1.5f, "%.2f");
            const char* gammas[] = {"sRGB", "2.2"};
            changed |= segRow("The game's gamma", &s.gamma, gammas, 2, "2.2 suits most games and keeps dark scenes dark; sRGB lifts the darkest shades a little.");
        }
        endCard();
    }

    // ---- Picture
    {
        const bool colour = s.brightness != 1.0f || s.contrast != 1.0f || s.saturation != 1.0f;
        if (s.sharpen > 0.0f) std::snprintf(summary, sizeof summary, "Sharpening %.0f %%%s", s.sharpen * 100.0f, colour ? "  \xc2\xb7  colour changed" : "");
        else std::snprintf(summary, sizeof summary, colour ? "Colour changed" : "As the game made it");
        if (ui.card(cPicture, "Picture", summary)) {
            changed |= sliderRow("Sharpening", &s.sharpen, 0.0f, 1.0f, s.sharpen <= 0 ? "Off" : "%.2f",
                                 "Brings back detail that the game's anti-aliasing softened; it never adds halos around edges.");
            changed |= sliderRow("Brightness", &s.brightness, 0.5f, 2.0f, "%.2f");
            changed |= sliderRow("Contrast", &s.contrast, 0.5f, 1.5f, "%.2f");
            changed |= sliderRow("Saturation", &s.saturation, 0.0f, 2.0f, "%.2f");
        }
        endCard();
    }

    // ---- Recording and comparison clips
    {
        if (s.replay) std::snprintf(summary, sizeof summary, "%s  \xc2\xb7  %s  \xc2\xb7  instant replay keeps %d s", rows::sizeName(s.recordSize), rows::qualityText(s).c_str(), s.replaySeconds);
        else std::snprintf(summary, sizeof summary, "%s  \xc2\xb7  %s", rows::sizeName(s.recordSize), rows::qualityText(s).c_str());
        if (ui.card(cRecording, "Recording and comparison clips", summary)) {
            {
                const std::wstring folder = recordingsFolder(s);
                const std::string shown = shownPath(folder);
                float w = buttonWidth("Choose\xe2\x80\xa6") + px(8) + buttonWidth("Open");
                if (!s.recordFolder.empty()) w += px(8) + buttonWidth("Videos folder");
                const Row r = beginRow("Saved in");
                rowNote(r, w, shown.c_str());
                place(r, w, ImGui::GetFrameHeight());
                if (button("Choose\xe2\x80\xa6")) {
                    const std::wstring f = pickFolder(ui.hwnd);
                    if (!f.empty()) { s.recordFolder = paths::narrow(f); changed = true; }
                }
                if (!s.recordFolder.empty()) {
                    ImGui::SameLine(0, px(8));
                    if (button("Videos folder")) { s.recordFolder.clear(); changed = true; }
                }
                ImGui::SameLine(0, px(8));
                if (button("Open")) {
                    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
                    ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                endRow(r);
            }
            rows::recordingRows(s, changed);
            rows::recordingAdvancedRows(s, changed, ui.recordAdvanced);
            changed |= toggleRow("Instant replay", &s.replay,
                                 "The game is recorded all the time into pieces on your drive (in PushFPS Native's own folder); saving joins the newest into "
                                 "one video. Turning it off deletes the pieces.");
            if (s.replay) changed |= sliderRow("Keep the last", &s.replaySeconds, 10, 600, "%d s");
            changed |= toggleRow("Show a recording's settings before it starts", &s.recordAsk,
                                 "In the game's menu, the Record button shows the recording's settings first. The key always starts at once.");
            noteRow(kTextSoft, "A comparison clip: the game's own frames beside what PushFPS Native shows, with labels and the game's sound.");
            rows::compareRows(s, changed);
            changed |= toggleRow("Show a clip's settings before it starts", &s.compareAsk,
                                 "In the game, the comparison key shows these settings first. With this off it starts a clip at once with what is chosen here.");
            noteRow(kMuted, "In the game: Ctrl+Shift+R records, Ctrl+Shift+S saves the replay, Ctrl+Shift+C makes a comparison clip, Ctrl+Shift+M sets a marker (with the "
                            "menu key's own Ctrl, Shift and Alt if you changed them).");
        }
        endCard();
    }

    // ---- The menu and the readout
    {
        std::snprintf(summary, sizeof summary, "Readout %s  \xc2\xb7  the menu opens with %s", s.perfOverlay ? "on" : "off", rows::menuKeyText(s).c_str());
        if (ui.card(cMenu, "Menu, readout and keys", summary)) {
            changed |= toggleRow("Show frame rates on screen", &s.perfOverlay);
            const char* corners[] = {"Top left", "Top right", "Bottom left", "Bottom right"};
            changed |= segRow("Corner", &s.perfCorner, corners, 4);
            changed |= toggleRow("Say how to open the menu when the game starts", &s.startupNotice);
            changed |= sliderRow("Menu size", &s.menuScale, 0.75f, 2.0f, "%.2f", "The menu already grows with the game's resolution; this is on top of that.");
            rows::menuKeyRows(s, changed);
        }
        endCard();
    }

    // ---- A preset: this game's settings as a few lines of text, to give to someone or take from someone
    {
        if (ui.card(cShare, "Share these settings", "Copy this game's settings as a preset, or read one someone gave you")) {
            buttonsRow("This game's settings, as a preset", buttonWidth("Copy to the clipboard"), [&] {
                if (button("Copy to the clipboard")) ui.copyPreset();
            });
            buttonsRow("A preset someone gave you (copy all of it first)", buttonWidth("Read a preset"), [&] {
                if (button("Read a preset")) {
                    const char* text = ImGui::GetClipboardText();
                    ui.readPreset(text ? text : "");
                }
            });
            if (ui.presetOpen) {
                const preset::Import& r = ui.presetRead;
                if (!r.madeFor.empty()) noteRow(kMuted, "This preset says it was made for %s.", r.madeFor.c_str());
                if (r.changes.empty()) {
                    noteRow(kText, "This preset changes nothing here: the game is already set this way.");
                } else {
                    noteRow(kText, "It would change %d setting%s. Nothing has changed yet:", int(r.changes.size()), r.changes.size() == 1 ? "" : "s");
                    for (const preset::Change& c : r.changes) noteRow(kText, "%s:  %s  \xe2\x86\x92  %s", c.label.c_str(), c.before.c_str(), c.after.c_str());
                }
                if (!r.ignored.empty()) {
                    noteRow(kAmber, "%d line%s of it change nothing, because a preset has no business with them:", int(r.ignored.size()), r.ignored.size() == 1 ? "" : "s");
                    for (size_t k = 0; k < r.ignored.size() && k < 6; ++k) noteRow(kMuted, "%s", r.ignored[k].c_str());
                    if (r.ignored.size() > 6) noteRow(kMuted, "and %d more.", int(r.ignored.size() - 6));
                }
                const bool any = !r.changes.empty();
                buttonsRow(any ? "Take it?" : "", (any ? buttonWidth("Take these settings") + px(8) : 0) + buttonWidth(any ? "Leave it" : "Close"), [&] {
                    if (any) {
                        if (button("Take these settings", Button::Primary)) ui.applyPreset();
                        ImGui::SameLine(0, px(8));
                    }
                    if (button(any ? "Leave it" : "Close")) ui.presetOpen = false;
                });
            }
            noteRow(kMuted, "A preset holds how the game is set to look and run: frame generation, Native HDR's look, the picture and AI picture enhancement's look, as names "
                            "and numbers. It holds nothing about your PC, your screen, your keys, your recordings or any folder, and taking one switches neither PushFPS "
                            "Native nor AI picture enhancement on or off.");
        }
        endCard();
    }

    if (changed) {
        ui.presetOpen = false;      // what a read preset would change was worked out for the settings before this
        ui.writeSettings();
        ui.lookAtSelected();
    } else {
        ui.followSettings();
    }
}

ComPtr<ID3D11ShaderResourceView> Ui::texture(const std::vector<uint8_t>& rgba, int size) {
    ComPtr<ID3D11ShaderResourceView> view;
    if (!g_device || size <= 0 || rgba.size() != size_t(size) * size_t(size) * 4) return view;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = d.Height = UINT(size);
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgba.data();
    init.SysMemPitch = UINT(size) * 4;
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(g_device->CreateTexture2D(&d, &init, &tex))) return view;
    g_device->CreateShaderResourceView(tex.Get(), nullptr, &view);
    return view;
}

// The colour of a game in the list, as the person asked for it: green when PushFPS Native is in the game,
// red when it is not; grey when it cannot go into it, and plain until the game has been looked at.
const ImVec4& stateColour(const Entry& e) {
    if (!e.looked) return kit::kTextSoft;
    if (e.state.blocked) return kit::kMuted;
    return e.state.installed ? kit::kGreen : kit::kRed;
}

// A game's icon with a ring in its state's colour; a tile with its first letter where it has none.
void drawIcon(ImDrawList* dl, const Entry& e, const ImVec2& p, float size) {
    using namespace kit;
    const ImVec2 q(p.x + size, p.y + size);
    const float round = size * 0.22f;
    const ImVec4& ring = stateColour(e);
    if (e.icon) {
        dl->AddImageRounded(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(e.icon.Get()))), p, q, ImVec2(0, 0), ImVec2(1, 1),
                            col(ImVec4(1, 1, 1, 1), e.state.blocked ? 0.4f : 1.0f), round);
    } else {
        dl->AddRectFilled(p, q, col(kPanelHover), round);
        // The first character of its name (a whole one), upper case when it is a plain letter.
        const std::string name = e.name();
        size_t n = name.empty() ? 0 : 1;
        while (n < name.size() && (static_cast<unsigned char>(name[n]) & 0xC0) == 0x80) ++n;
        std::string letter = name.substr(0, n);
        if (letter.size() == 1 && letter[0] >= 'a' && letter[0] <= 'z') letter[0] = char(letter[0] - 32);
        TitleFont heavy(size * 0.5f / unit());
        const ImVec2 ts = ImGui::CalcTextSize(letter.c_str());
        dl->AddText(ImVec2(p.x + (size - ts.x) * 0.5f, p.y + (size - ts.y) * 0.5f), col(ring), letter.c_str());
    }
    const float t = std::max(1.0f, px(1.5f));
    dl->AddRect(ImVec2(p.x - t, p.y - t), ImVec2(q.x + t, q.y + t), col(ring, e.looked ? 0.95f : 0.35f), round + t, t);
}

void Ui::applyPlan() {
    if (!chosen()) return;
    // From the settings as they are this moment (the game's own menu may have changed them since the
    // proposal was shown): what is written is that proposal for these settings.
    makePlan();
    if (plan.changes.empty()) return;
    undoFor = exe();
    undoSettings = settings;
    const size_t count = plan.changes.size();
    settings = plan.after;
    writeSettings();
    lookAtSelected();
    message = L"Optimised: " + std::to_wstring(count) + (count == 1 ? L" setting changed." : L" settings changed.") + L" \"Undo\" puts them back as they were.";
    messageBad = false;
    appLog(L"optimise", exe(), 0, message);
    makePlan();
}
void Ui::undoPlan() {
    if (!canUndo()) return;
    settings = undoSettings;
    undoFor.clear();
    writeSettings();
    lookAtSelected();
    message = L"The settings are as they were.";
    messageBad = false;
    appLog(L"undone", exe(), 0, message);
    presetOpen = false;
}
void Ui::copyPreset() {
    if (!chosen()) return;
    const std::wstring e = exe();
    const size_t slash = e.find_last_of(L"\\/");
    const std::string text = preset::exportText(settings, paths::narrow(slash == std::wstring::npos ? e : e.substr(slash + 1)));
    std::string lines;      // Windows' line ends: it is pasted into Notepad and chat programs
    for (char c : text) lines += c == '\n' ? std::string("\r\n") : std::string(1, c);
    ImGui::SetClipboardText(lines.c_str());
    message = L"This game's settings are on the clipboard as a preset: paste them wherever you like.";
    messageBad = false;
}
void Ui::readPreset(const std::string& text) {
    presetOpen = false;
    if (!chosen()) return;
    presetRead = preset::read(text, settings);
    if (!presetRead.ok) {
        message = L"No preset was read from the clipboard: " + paths::widen(presetRead.why) + L".";
        messageBad = true;
        return;
    }
    presetText = text;
    presetOpen = true;
    message.clear();
}
void Ui::applyPreset() {
    if (!chosen() || !presetOpen) return;
    // Against the settings as they are this moment (the game's own menu may have changed them since).
    presetRead = preset::read(presetText, settings);
    presetOpen = false;
    if (!presetRead.ok || presetRead.changes.empty()) return;
    undoFor = exe();
    undoSettings = settings;
    const size_t count = presetRead.changes.size();
    settings = presetRead.next;
    writeSettings();
    lookAtSelected();
    message = L"Preset taken: " + std::to_wstring(count) + (count == 1 ? L" setting changed." : L" settings changed.") + L" \"Undo\" beside \"Optimise this game\" puts them back as they were.";
    messageBad = false;
    appLog(L"preset", exe(), 0, message);
}

// A filled band with rounded corners behind what `draw` puts down (it is measured first, then laid behind).
template <typename Draw>
void panel(const ImVec4& edge, Draw&& draw) {
    using namespace kit;
    const float w = ImGui::GetContentRegionAvail().x, padX = px(16), padY = px(12);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImDrawListSplitter split;
    split.Split(dl, 2);
    split.SetCurrentChannel(dl, 1);
    ImGui::SetCursorScreenPos(ImVec2(p.x + padX, p.y + padY));
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - padX * 2);
    draw(w - padX * 2);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    const float bottom = ImGui::GetItemRectMax().y + padY;
    split.SetCurrentChannel(dl, 0);
    dl->AddRectFilled(p, ImVec2(p.x + w, bottom), col(kPanel), px(10));
    dl->AddRect(p, ImVec2(p.x + w, bottom), col(edge), px(10));
    split.Merge(dl);
    ImGui::SetCursorScreenPos(ImVec2(p.x, bottom));
    ImGui::Dummy(ImVec2(w, px(10)));
}

// "Optimise this game": what it goes by, the goal, the button; and the way back after it was used.
void drawOptimise(Ui& ui) {
    using namespace kit;
    panel(kLineStrong, [&](float w) {
        const float buttons = buttonWidth("Optimise this game") + (ui.canUndo() ? px(8) + buttonWidth("Undo") : 0);
        const ImVec2 start = ImGui::GetCursorScreenPos();
        {
            TitleFont heavy(19.0f);
            ImGui::TextUnformatted("Optimise this game");
        }
        ImGui::PushStyleColor(ImGuiCol_Text, kit::kMuted);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(w - buttons - px(16), px(160)));
        if (ui.session.have() && ui.session.seconds >= optimize::kSessionEnough)
            ImGui::TextWrapped("Reads this PC and what this game ran at in its last session (%.0f FPS at %u x %u), and proposes PushFPS Native's settings for it. Nothing changes until you say so.",
                               double(ui.session.gameFps), ui.session.width, ui.session.height);
        else
            ImGui::TextWrapped("Reads this PC's card and screen and proposes PushFPS Native's settings for this game. After the game has been played once it also goes by "
                               "the frame rate the game really reaches here. Nothing changes until you say so.");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(start.x + w - buttons, start.y + px(2)));
        if (ui.canUndo()) {
            if (button("Undo")) ui.undoPlan();
            ImGui::SameLine(0, px(8));
        }
        if (button("Optimise this game", Button::Primary)) {
            ui.makePlan();
            ui.optimiseOpen = true;
        }
        // Back under the words. An item is put down there: a cursor moved past what was drawn and left
        // there is a mistake to ImGui (it showed its red box over every page of the app).
        ImGui::SetCursorScreenPos(ImVec2(after.x, after.y - ImGui::GetStyle().ItemSpacing.y));
        ImGui::Dummy(ImVec2(0, 0));
    });
}

// What the game ran at in its last session, as PushFPS Native measured it inside the game.
void drawSession(Ui& ui) {
    using namespace kit;
    const session_report::Report& r = ui.session;
    char summary[200];
    if (r.have()) {
        FILETIME ft{};
        GetSystemTimeAsFileTime(&ft);
        const unsigned long long ticks = (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        const unsigned long long now = ticks > 116444736000000000ull ? (ticks - 116444736000000000ull) / 10000000ull : 0;
        std::snprintf(summary, sizeof summary, "%.0f FPS at %u x %u  \xc2\xb7  %s, %s", double(r.gameFps), r.width, r.height, session_report::lasted(r.seconds).c_str(),
                      session_report::ago(r.when, now).c_str());
    } else {
        std::snprintf(summary, sizeof summary, "Not played with PushFPS Native yet");
    }
    if (ui.card(cSession, "In the game: the last session", summary)) {
        if (!r.have()) {
            noteRow(kit::kMuted, "PushFPS Native measures from inside the game: the game's own frame rate, its size, the screen, and what each feature costs on this card. "
                                 "After a session of half a minute or more it shows here, and \"Optimise this game\" goes by it. Nothing of it leaves this PC.");
        } else {
            char b[200];
            std::snprintf(b, sizeof b, "%s, %u x %u, %s%s", r.api.empty() ? "Graphics not known" : r.api.c_str(), r.width, r.height, r.gameHdr ? "HDR" : "SDR", r.fullscreen ? ", full screen" : "");
            textRow("The game", b);
            if (r.gameFpsLow > 0 && r.gameFpsLow < r.gameFps * 0.9f) std::snprintf(b, sizeof b, "%.0f FPS  (slow moments: %.0f)", double(r.gameFps), double(r.gameFpsLow));
            else std::snprintf(b, sizeof b, "%.0f FPS", double(r.gameFps));
            textRow("Its own frame rate", b, "The frames the game itself makes each second, without the ones PushFPS Native shows in between: the middle second of the session, and a slow one (nine in ten were faster).");
            if (r.multiplier > 1) {
                if (r.fgMs > 0) std::snprintf(b, sizeof b, "%s%dX, %.0f FPS shown, %.1f ms to make a pair's frames", r.adaptive ? "Adaptive, mostly " : "", r.multiplier, double(r.shownFps), double(r.fgMs));
                else std::snprintf(b, sizeof b, "%s%dX, %.0f FPS shown", r.adaptive ? "Adaptive, mostly " : "", r.multiplier, double(r.shownFps));
            } else {
                std::snprintf(b, sizeof b, "Off");
            }
            textRow("Frame generation", b);
            if (r.enhanceRan) std::snprintf(b, sizeof b, "Ran at %u x %u, %.1f ms a frame", r.modelWidth, r.modelHeight, double(r.enhanceMs));
            else std::snprintf(b, sizeof b, "Did not run");
            textRow("AI picture enhancement", b);
            textRow("Native HDR", r.hdrOn ? "Shown" : "Not shown");
            if (r.refreshHz > 0) {
                if (r.displayHdr && r.displayPeak > 0) std::snprintf(b, sizeof b, "%.0f Hz, in HDR, peak %.0f nits", double(r.refreshHz), double(r.displayPeak));
                else std::snprintf(b, sizeof b, "%.0f Hz, %s", double(r.refreshHz), r.displayHdr ? "in HDR" : "SDR");
                textRow("The screen", b);
            }
            if (!r.card.empty()) {
                if (r.memoryMb >= 1024) std::snprintf(b, sizeof b, "%s, %.0f GB", r.card.c_str(), double(r.memoryMb) / 1024.0);
                else std::snprintf(b, sizeof b, "%s", r.card.c_str());
                textRow("The card", b);
            }
            if (r.ownDlss || r.ownFsr || r.ownXess || r.ownFrameGen) {
                std::string own;
                const auto add = [&](bool has, const char* name) {
                    if (has) own += (own.empty() ? "" : ", ") + std::string(name);
                };
                add(r.ownDlss, "DLSS");
                add(r.ownFsr, "FSR");
                add(r.ownXess, "XeSS");
                add(r.ownFrameGen, "frame generation");
                textRow("The game's own", own.c_str(), "Libraries of the game's own that were loaded: the game has these. Whether they are switched on is in the game's options.");
            }
            noteRow(kit::kMuted, "Measured inside the game by PushFPS Native, and kept on this PC only.");
        }
    }
    endCard();
}

// A small label that says a game's state: filled green when PushFPS Native works in it, an outline in the
// state's colour otherwise.
void statePill(const GameState& g) {
    using namespace kit;
    const char* label = g.blocked || g.attention ? g.text.c_str() : g.on ? "Installed" : g.installed ? "Installed  \xc2\xb7  switched off" : "Not installed";
    SmallFont lesser;
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const ImVec2 p = ImGui::GetCursorScreenPos(), size(ts.x + px(20), ts.y + px(8));
    ImGui::Dummy(size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec4& c = g.blocked ? kit::kMuted : g.attention ? kAmber : g.installed ? kGreen : kRed;
    if (g.on) dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), col(kGreen), px(6));
    else dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), col(c), px(6));
    dl->AddText(ImVec2(p.x + px(10), p.y + px(4)), col(g.on ? kGreenInk : c), label);
}

float pillWidth(const GameState& g) {
    const char* label = g.blocked || g.attention ? g.text.c_str() : g.on ? "Installed" : g.installed ? "Installed  \xc2\xb7  switched off" : "Not installed";
    kit::SmallFont lesser;
    return ImGui::CalcTextSize(label).x + kit::px(20);
}

// The head of a game's page: its icon, its name, where it is (and where it is from), its state.
void drawGameHead(const Entry& entry) {
    using namespace kit;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float icon = px(52), gap = px(16);
    const float right = p0.x + ImGui::GetContentRegionAvail().x;
    drawIcon(ImGui::GetWindowDrawList(), entry, ImVec2(p0.x + px(2), p0.y + px(2)), icon);
    const float pill = pillWidth(entry.state);
    const float textX = p0.x + icon + gap, textW = std::max(right - pill - px(14) - textX, px(120));
    ImGui::SetCursorScreenPos(ImVec2(textX, p0.y));
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + textW);
    {
        TitleFont heavy(26.0f);
        ImGui::TextUnformatted(entry.name().c_str());
    }
    {
        SmallFont lesser;
        ImGui::PushStyleColor(ImGuiCol_Text, kit::kMuted);
        const std::string where = shownPath(entry.exe.empty() ? entry.folder : entry.exe);
        const char* store = sources::storeName(entry.store);
        if (*store) ImGui::TextWrapped("%s  \xc2\xb7  %s", store, where.c_str());
        else ImGui::TextWrapped("%s", where.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    const float bottom = std::max(ImGui::GetItemRectMax().y, p0.y + icon + px(4));
    ImGui::SetCursorScreenPos(ImVec2(right - pill, p0.y + px(6)));
    statePill(entry.state);
    ImGui::SetCursorScreenPos(ImVec2(p0.x, bottom));
    ImGui::Dummy(ImVec2(0, px(6)));
}

void drawGame(Ui& ui) {
    using namespace kit;
    // Copies: an action sorts the list again.
    const Entry entry = ui.list[size_t(ui.selected)];
    const std::wstring exe = entry.exe;
    const Scan& s = ui.scan;
    const GameState state = entry.state;
    const bool blocked = blockedHere(s);
    const std::string needs = s.needs();
    const bool oursHere = s.dxgi == Scan::Dxgi::Ours || !s.oursElsewhere.empty();
    const std::string keptName = s.installAs.substr(0, s.installAs.size() - 4) + ".chain.dll";

    drawGameHead(entry);

    // ---- What can be done, in one line (it wraps when the window is narrow).
    {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        bool first = true;
        const auto next = [&](const char* label) {
            if (!first) {
                ImGui::SameLine(0, px(8));
                if (ImGui::GetCursorPosX() + buttonWidth(label) > right) ImGui::NewLine();
            }
            first = false;
        };
        const bool wordMissing = (needs == "offline" && !ui.playsOffline) || (needs == "single-player" && !ui.singlePlayer);
        if (s.dxgi != Scan::Dxgi::Ours) {
            const bool twoMods = s.dxgi == Scan::Dxgi::Other && s.chain;
            const bool waiting = blocked || twoMods || wordMissing || ((s.dxgi == Scan::Dxgi::Other || s.chain) && !ui.keepOther);
            next("Install");
            if (waiting) ImGui::BeginDisabled();
            if (primary("Install")) ui.act(Ui::Action::Install);
            if (waiting) ImGui::EndDisabled();
            if (!s.oursElsewhere.empty()) {
                next("Remove");
                if (button("Remove")) ui.act(Ui::Action::Remove);
            }
        } else {
            // The lime button where there is something to do: a newer PushFPS Native than the one in the game, or a word to give.
            const bool current = s.oursVersion == PFN_VERSION_STRING && needs.empty();
            const char* again = current ? "Install again" : "Update";
            next(again);
            if (blocked || wordMissing) ImGui::BeginDisabled();
            if (button(again, current ? Button::Plain : Button::Primary)) ui.act(Ui::Action::Install);
            if (blocked || wordMissing) ImGui::EndDisabled();
            next("Remove");
            if (button("Remove")) ui.act(Ui::Action::Remove);
        }
        if (oursHere) {
            const char* label = ui.settings.enabled ? "Switch off for this game" : "Switch on again";
            next(label);
            if (button(label)) ui.switchOn(!ui.settings.enabled);
        }
        // Always there while PushFPS Native is beside the game, not only when the app sees something wrong: a
        // game that does not start is reason enough to put its own file and notes back.
        if (s.interrupted || oursHere) {
            next("Repair");
            if (button("Repair")) ui.act(Ui::Action::Repair);
        }
        next("Open folder");
        if (button("Open folder", Button::Quiet)) ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + exe + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        // One the person added is forgotten; one that was found would only be found again, so it is hidden.
        const char* leave = entry.store.empty() ? "Forget this game" : "Hide this game";
        next(leave);
        if (button(leave, Button::Quiet)) {
            ui.drop();
            return;
        }
    }
    if (!ui.message.empty()) wrapped(ui.messageBad ? kBad : kGreen, paths::narrow(ui.message).c_str());
    if (oursHere && !ui.settings.enabled) wrapped(kWarn, "Switched off for this game: PushFPS Native is beside it and does nothing in it.");
    ImGui::Dummy(ImVec2(0, px(6)));
    if (!blocked && ui.starterFor.empty()) drawOptimise(ui);

    // ---- This game: what it is, what stands in the way, and the word that is the player's to give.
    {
        char summary[200];
        std::snprintf(summary, sizeof summary, "%s, %s%s%s", s.apiSummary().c_str(), s.x86 ? "32-bit" : s.x64 ? "64-bit" : "unknown architecture",
                      s.dxgi == Scan::Dxgi::Ours ? "  \xc2\xb7  as " : "", s.dxgi == Scan::Dxgi::Ours ? s.installAs.c_str() : "");
        if (ui.card(cGame, "This game", summary)) {
            if (!ui.starterFor.empty()) {
                noteRow(kBad, "This program only starts the game. The game itself is %s. Beside this one, PushFPS Native is never loaded and nothing happens in the game.",
                        paths::narrow(ui.starterFor.substr(folderOf(exe).size() + 1)).c_str());
                bool switched = false;
                buttonsRow("The game's own program", buttonWidth("Switch to the game itself"), [&] {
                    if (primary("Switch to the game itself")) switched = true;
                });
                if (switched) {
                    endCard();
                    ui.switchToGame();
                    return;
                }
            }
            {
                // Which library PushFPS Native goes in as: read from the game, or chosen (a game that picks one
                // at run time, or loads it without listing it).
                const std::string automatic = "Automatic (" + libraryFor(s.graphics, s.agilitySdk) + ")";
                const char* items[] = {automatic.c_str(), "dxgi.dll (Direct3D 10, 11, 12)", "d3d9.dll (Direct3D 9)", "d3d8.dll (Direct3D 8)",
                                       "opengl32.dll (OpenGL)", "vulkan-1.dll (Vulkan)"};
                if (s.dxgi == Scan::Dxgi::Ours) ImGui::BeginDisabled();
                if (comboRow("Installed as", &ui.installAs, items, 6,
                             "The library PushFPS Native stands in for in this game. Automatic reads it from the game's program; choose it yourself for a "
                             "game that picks its graphics at run time.",
                             300.0f))
                    ui.rescan();
                if (s.dxgi == Scan::Dxgi::Ours) ImGui::EndDisabled();
            }
            if (s.steamGame) {
                char steam[200];
                if (s.steamInfoRead) std::snprintf(steam, sizeof steam, "%s (app %u), checked against Steam's record on this PC", s.steamName.c_str(), s.steamAppId);
                else std::snprintf(steam, sizeof steam, "Steam's record of it was not found on this PC");
                textRow("Steam", steam);
            }
            if (!s.folderProblem.empty()) {
                noteRow(kBad, "PushFPS Native does not write into this folder: %s.", paths::narrow(s.folderProblem).c_str());
            } else if (!s.antiCheat.empty()) {
                const bool bySteam = s.antiCheatWhere == L"Steam's record of the game";
                if (bySteam)
                    noteRow(kBad, "Blocked: %s. PushFPS Native will not install here. Valve Anti-Cheat bans an account from a game's secured servers when it finds a "
                                  "changed game, and anti-cheat software cannot tell PushFPS Native from a cheat.",
                            s.antiCheat.c_str());
                else
                    noteRow(kBad, "Blocked: %s found (%s). PushFPS Native will not install here. Anti-cheat software cannot tell it from a cheat, and an account can be "
                                  "banned for it.",
                            s.antiCheat.c_str(), paths::narrow(fileOf(s.antiCheatWhere)).c_str());
            } else if (s.readable && !s.x64 && !s.x86) {
                noteRow(kBad, "Not a program for an x64 or x86 processor: PushFPS Native cannot run in it.");
            } else if (!s.blocker32.empty()) {
                noteRow(kBad, "%s in the same folder is a %s program that loads %s too. With a DLL of the other architecture beside it, it would no longer start. If the "
                              "game's own program is in a subfolder of its own (Binaries\\Win64, for example), choose that one.",
                        paths::narrow(s.blocker32).c_str(), s.x64 ? "32-bit" : "64-bit", s.installAs.c_str());
            } else if (!s.oursElsewhere.empty()) {
                noteRow(kWarn, "PushFPS Native is already beside this game as %s. Remove it (choose that name above) before installing it under another one.",
                        paths::narrow(s.oursElsewhere).c_str());
            } else if (s.dxgi == Scan::Dxgi::Ours) {
                noteRow(kGreen, "Installed as %s (PushFPS Native %s).", s.installAs.c_str(), s.oursVersion.c_str());
            } else if (s.dxgi == Scan::Dxgi::Other) {
                noteRow(kWarn, "Another mod's %s is here (ReShade, for example).", s.installAs.c_str());
                if (s.chain) noteRow(kWarn, "A mod kept before (%s) is here as well. PushFPS Native keeps one mod, not two: take one of them away first.", keptName.c_str());
                else toggleRow(("Keep it: PushFPS Native loads it after itself (" + keptName + ")").c_str(), &ui.keepOther);
            } else if (s.chain) {
                noteRow(kWarn, "Not installed. A mod kept before (%s) is here.", keptName.c_str());
                toggleRow("Keep it: PushFPS Native loads it after itself", &ui.keepOther);
            }
            if (s.interrupted)
                noteRow(kWarn, "A change to this game's folder was interrupted (the app was closed, or the PC went off, in the middle of it). Repair finishes it or undoes "
                               "it; nothing of another mod's is deleted.");
            else if (s.needsRepair())
                noteRow(kWarn, "%s", s.record == Scan::Record::Missing
                                         ? "The app's record of this installation is missing (a version before 1.2 installed it, or the record was deleted). Repair writes it."
                                         : "The app's record of this installation does not fit the file that is there. Repair puts PushFPS Native's own file and its notes back.");
            if (!s.likelySupported()) noteRow(kWarn, "This program is not one PushFPS Native can run in.");
            if (s.installAs == "d3d8.dll")
                noteRow(kMuted, "Direct3D 8 goes through Direct3D 9 (d3d8to9). Games with shaders need D3DX 9 (the DirectX End-User Runtime many games install) or Windows' own "
                                "D3DCompiler; without them PushFPS Native leaves the game alone.");
            if (!blocked && s.onlineToo) {
                noteRow(kWarn, "%s. Online, the game's servers can ban a changed game: play it offline while PushFPS Native is installed, and remove it before you go online. "
                               "PushFPS Native cannot keep a game offline for you.",
                        s.onlineReason.c_str());
                if (needs == "offline") toggleRow("I play this game offline", &ui.playsOffline);
            } else if (!blocked && s.gameClass == "unknown") {
                const char* from = s.store == "epic" ? "An Epic Games Store game: nobody" : s.store == "gog" ? "A GOG game: nobody" : "Nobody";
                noteRow(kWarn, "%s could check this game (%s). PushFPS Native only goes into single-player games without anti-cheat, and what could not be checked is "
                               "not taken for one.",
                        from, s.classReason.c_str());
                if (needs == "single-player") {
                    toggleRow("This is a single-player game without anti-cheat, and I play it offline", &ui.singlePlayer);
                    noteRow(kMuted, "Your word, and your account: anti-cheat software cannot tell PushFPS Native from a cheat. If you are not sure, leave it out.");
                }
            }
            if (!blocked && oursHere && !needs.empty())
                noteRow(kBad, "PushFPS Native is beside this game but does nothing in it until you have given your word above. Switch it on and press Update.");
            // Before anything is changed: what Install would do in the game's folder.
            const std::vector<std::string> plan = s.dxgi != Scan::Dxgi::Ours ? s.plan(ui.keepOther) : std::vector<std::string>();
            if (!plan.empty()) {
                noteRow(kTextSoft, "What Install changes in the game's folder:");
                for (const std::string& line : plan) noteRow(kMuted, "\xe2\x80\xa2  %s", line.c_str());
            }
        }
        endCard();
    }

    if (!blocked) {
        drawSession(ui);
        drawSettings(ui);
    }

    // ---- When the game does not start, or does not look right.
    if (oursHere) {
        if (ui.card(cHelp, "If the game does not start, or does not look right", "Switch off, Repair, Remove, the logs. None of them starts the game")) {
            noteRow(kMuted, "Switch off for this game: PushFPS Native stays beside the game and does nothing in it; Windows shows the game by itself. The quickest way to "
                            "find out whether PushFPS Native is the reason.");
            noteRow(kMuted, "Repair: puts PushFPS Native's own file and its notes back as the app wrote them, and finishes or undoes a change that was cut off.");
            noteRow(kMuted, "Remove: takes PushFPS Native out of the game's folder and gives a mod it kept its name back. The folder is then as it was before.");
            noteRow(kMuted, "By hand, if the app itself does not start: delete %s, pushfps-native-target.txt and pushfps-native-install.ini in the game's folder; if %s is "
                            "there, rename it to %s.",
                    s.installAs.c_str(), keptName.c_str(), s.installAs.c_str());
            noteRow(kMuted, "What the app changed, and how each change ended, is in logs\\app.log in PushFPS Native's data folder; what happened inside the game is in the "
                            "game's own log there. A log never holds your Windows user name.");
            buttonsRow("The logs", buttonWidth("Open this game's log") + px(8) + buttonWidth("Open the logs folder"), [&] {
                if (button("Open this game's log")) ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + paths::gameFiles(exe).log + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
                ImGui::SameLine(0, px(8));
                if (button("Open the logs folder")) ShellExecuteW(nullptr, L"open", (paths::dataFolder() + L"\\logs").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            });
            // Everything someone who helps would ask for, in one text file, for the person to read first.
            buttonsRow("A report to send to whoever helps you", buttonWidth("Write a report"), [&] {
                if (button("Write a report")) {
                    std::wstring why;
                    const std::wstring file = writeReport(exe, why);
                    if (file.empty()) {
                        ui.message = L"No report: " + why + L".";
                        ui.messageBad = true;
                    } else {
                        ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + file + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
                        ui.message = L"The report is open in Notepad. Nothing was sent: read it, and send it yourself.";
                        ui.messageBad = false;
                    }
                }
            });
            noteRow(kMuted, "The report holds this PC in a few words, what the app finds about the game, the game's PushFPS Native settings, what it last ran at, and the "
                            "end of both logs. It holds no user name and no PC name, and a folder is written as its last part only. The app sends nothing anywhere.");
        }
        endCard();
    }
}

// A band across the game's pane: one line of words, and what can be done about it at its right.
template <typename Draw>
void banner(const ImVec4& colour, const char* text, float buttonsWidth, Draw&& buttons) {
    using namespace kit;
    const float w = ImGui::GetContentRegionAvail().x, padX = px(14), padY = px(10);
    const float textW = std::max(w - padX * 2 - (buttonsWidth > 0 ? buttonsWidth + px(14) : 0), px(120));
    const float textH = ImGui::CalcTextSize(text, nullptr, false, textW).y;
    const float h = std::max(textH, buttonsWidth > 0 ? ImGui::GetFrameHeight() : 0.0f) + padY * 2;
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + w, p.y + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, q, col(kPanel), px(8));
    dl->AddRect(p, q, col(colour, 0.55f), px(8));
    ImGui::SetCursorScreenPos(ImVec2(p.x + padX, p.y + (h - textH) * 0.5f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + textW);
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    if (buttonsWidth > 0) {
        ImGui::SetCursorScreenPos(ImVec2(q.x - padX - buttonsWidth, p.y + (h - ImGui::GetFrameHeight()) * 0.5f));
        buttons();
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, q.y));
    ImGui::Dummy(ImVec2(w, px(12)));
}

// Installing on this PC, and updates (an installed copy only; a copy PushFPS brought is PushFPS's to update).
void drawUpdates(Ui& ui) {
    using namespace kit;
    if (managedByPushFps()) return;
    if (!runningInstalled()) {
        if (ui.installDismissed) return;
        banner(kText, "Install PushFPS Native on this PC? A Start menu entry, removal in Windows' settings, and updates with one click.",
               buttonWidth("Install") + px(8) + buttonWidth("Keep using it from here"), [&] {
                   if (primary("Install")) {
                       std::wstring why;
                       if (installApp(why, true)) PostQuitMessage(0);
                       else { ui.message = L"Not installed: " + why; ui.messageBad = true; }
                   }
                   ImGui::SameLine(0, px(8));
                   if (button("Keep using it from here", Button::Quiet)) ui.installDismissed = true;
               });
        return;
    }
    using S = Updater::State;
    const S st = ui.updater.state();
    char text[320];
    if (st == S::Available) {
        // (The version this PC went back from is offered like any other, and said to be that one.)
        if (!ui.wentBackFrom.empty() && ui.wentBackFrom == ui.updater.version())
            std::snprintf(text, sizeof text, "PushFPS Native %s is available. This PC went back from it before; a newer version will be offered when there is one.", ui.updater.version().c_str());
        else
            std::snprintf(text, sizeof text, "PushFPS Native %s is available.", ui.updater.version().c_str());
        banner(kGreen, text, buttonWidth("Install update") + px(8) + buttonWidth("What's new"), [&] {
            if (primary("Install update")) ui.updater.install();
            ImGui::SameLine(0, px(8));
            if (button("What's new", Button::Quiet)) openUrl(L"https://github.com/DosukaSOL/PushFPS-Native/releases/latest");
        });
    } else if (st == S::Installing) {
        std::snprintf(text, sizeof text, "Updating to %s: downloading and checking its signature\xe2\x80\xa6", ui.updater.version().c_str());
        banner(kit::kMuted, text, 0.0f, [] {});
    } else if (st == S::Failed && ui.updateAsked) {
        std::snprintf(text, sizeof text, "Update: %s", ui.updater.message().c_str());
        banner(kWarn, text, 0.0f, [] {});
    } else if (st == S::NotSigned) {
        std::snprintf(text, sizeof text, "PushFPS Native %s is out but not signed, so it is not installed here. Download it from GitHub if you trust it.",
                      ui.updater.version().c_str());
        banner(kWarn, text, 0.0f, [] {});
    }
}

// A found game whose records do not say which program is the game: the person chooses it, once.
void drawChoose(Ui& ui) {
    using namespace kit;
    const Entry entry = ui.list[size_t(ui.selected)];
    drawGameHead(entry);
    kit::wrapped(kTextSoft, "%s lists this game as installed, but its records do not say which program in its folder is the game itself. Choose it once; PushFPS Native "
                       "remembers it. It is the program that draws the game, not a launcher.",
            *sources::storeName(entry.store) ? sources::storeName(entry.store) : "This PC");
    ImGui::Dummy(ImVec2(0, px(6)));
    if (primary("Choose the game's program\xe2\x80\xa6")) {
        const std::wstring exe = pickExe(ui.hwnd, entry.folder);
        if (!exe.empty()) {
            ui.add(exe);
            return;
        }
    }
    ImGui::SameLine(0, px(8));
    if (button("Open folder", Button::Quiet)) ShellExecuteW(nullptr, L"open", entry.folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    ImGui::SameLine(0, px(8));
    if (button("Hide this game", Button::Quiet)) ui.drop();
}

void frame(Ui& ui) {
    using namespace kit;
    ui.takeNews();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##app", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                                      ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(3);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 w0 = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    const float headH = px(52), footH = px(34), pad = px(16);

    // ---- The head: the mark, the name, the version; the app's own settings and the two links at the right.
    {
        mark(ImVec2(w0.x + pad, w0.y + (headH - px(22)) * 0.5f), px(22));
        float x = w0.x + pad + px(30);
        {
            TitleFont heavy(20.0f);
            const ImVec2 ts = ImGui::CalcTextSize("PushFPS Native");
            dl->AddText(ImVec2(x, w0.y + (headH - ts.y) * 0.5f), col(kText), "PushFPS Native");
            x += ts.x + px(12);
        }
        {
            SmallFont lesser;
            const ImVec2 ts = ImGui::CalcTextSize(PFN_VERSION_STRING);
            dl->AddText(ImVec2(x, w0.y + (headH - ts.y) * 0.5f + px(2)), col(kit::kMuted), PFN_VERSION_STRING);
        }
        const float bw = buttonWidth("Settings") + px(8) + buttonWidth("Website") + px(8) + buttonWidth("About");
        ImGui::SetCursorScreenPos(ImVec2(w0.x + ws.x - pad - bw, w0.y + (headH - ImGui::GetFrameHeight() - px(2)) * 0.5f));
        if (button("Settings", Button::Quiet)) ui.appOpen = true;
        ImGui::SameLine(0, px(8));
        if (button("Website", Button::Quiet)) openUrl(kWebsite);
        ImGui::SameLine(0, px(8));
        if (button("About", Button::Quiet)) ui.aboutOpen = true;
        dl->AddLine(ImVec2(w0.x, w0.y + headH), ImVec2(w0.x + ws.x, w0.y + headH), col(kLine), 1.0f);
    }
    const float bodyH = std::max(ws.y - headH - footH, px(80));
    const float listW = std::min(px(320), ws.x * 0.38f);

    // ---- The games, at the left: the person's own and the ones found on this PC.
    ImGui::SetCursorScreenPos(ImVec2(w0.x, w0.y + headH + 1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::BeginChild("##games", ImVec2(listW, bodyH - 1))) {
        const ImVec2 c0 = ImGui::GetWindowPos();
        const float inner = listW - px(28);
        ImGui::SetCursorScreenPos(ImVec2(c0.x + px(14), c0.y + px(14)));
        {
            SmallFont lesser;
            ImGui::TextColored(kit::kMuted, "Games");
            if (ui.library.finding()) {
                const char* busy = ui.data.findGames ? "looking for games\xe2\x80\xa6" : "looking\xe2\x80\xa6";
                ImGui::SameLine(px(14) + inner - ImGui::CalcTextSize(busy).x);
                ImGui::TextColored(kit::kMuted, "%s", busy);
            }
        }
        ImGui::SetCursorPosX(px(14));
        ImGui::SetNextItemWidth(inner);
        ImGui::InputTextWithHint("##search", "Search", ui.search, sizeof ui.search);
        ImGui::SetCursorPosX(px(14));
        if (ui.data.findGames) {
            if (button("Add a game\xe2\x80\xa6", Button::Plain, inner)) {
                const std::wstring exe = pickExe(ui.hwnd);
                if (!exe.empty()) ui.add(exe);
            }
        } else {
            const float half = (inner - px(8)) * 0.5f;
            if (button("Steam games", Button::Primary, half)) {
                ui.steam = steamGames();
                ui.steamOpen = true;
            }
            ImGui::SameLine(0, px(8));
            if (button("Add a game\xe2\x80\xa6", Button::Plain, half)) {
                const std::wstring exe = pickExe(ui.hwnd);
                if (!exe.empty()) ui.add(exe);
            }
        }
        ImGui::Dummy(ImVec2(0, px(6)));
        // The safety line stays at the list's foot whatever the list holds.
        float noteH;
        {
            SmallFont lesser(13.5f);
            noteH = ImGui::CalcTextSize("Only for single-player games without anti-cheat. Anti-cheat cannot tell it from a cheat, and accounts get banned.", nullptr, false, inner).y + px(24);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        if (ImGui::BeginChild("##list", ImVec2(listW, std::max(ImGui::GetContentRegionAvail().y - noteH, px(40))))) {
            if (ui.list.empty() && !ui.library.finding()) {
                ImGui::SetCursorPosX(px(14));
                ImGui::PushTextWrapPos(listW - px(14));
                wrapped(kit::kMuted, ui.data.findGames ? "No games were found on this PC. \"Add a game\" lets you choose a game's program yourself."
                                                       : "No games yet. Pick one from \"Steam games\", or \"Add a game\" and choose the game's program yourself.");
                ImGui::PopTextWrapPos();
            }
            std::string wanted = ui.search;
            for (char& ch : wanted) ch = redact::lowered(ch);
            int counts[3] = {0, 0, 0};
            for (const Entry& e : ui.list) ++counts[e.group()];
            static const char* const kGroups[3] = {"Installed", "Not installed", "Not possible"};
            int shownGroup = -1;
            int clicked = -1;
            for (int i = 0; i < int(ui.list.size()); ++i) {
                const Entry& e = ui.list[size_t(i)];
                const std::string& label = e.label.empty() ? e.name() : e.label;
                if (!wanted.empty()) {
                    std::string low = label;
                    for (char& ch : low) ch = redact::lowered(ch);
                    if (low.find(wanted) == std::string::npos) continue;
                }
                if (e.group() != shownGroup) {
                    // A line over each part of the list: what the colour below it means, and how many.
                    shownGroup = e.group();
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    ImGui::Dummy(ImVec2(listW, px(30)));
                    SmallFont lesser(13.5f);
                    char head[48];
                    std::snprintf(head, sizeof head, "%s  \xc2\xb7  %d", kGroups[shownGroup], counts[shownGroup]);
                    const ImVec4& hc = shownGroup == 0 ? kGreen : shownGroup == 1 ? kRed : kit::kMuted;
                    ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + px(14), p.y + px(10)), col(hc, 0.85f), head);
                }
                ImGui::PushID(i);
                const float h = px(56), icon = px(36);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                if (ImGui::InvisibleButton("##game", ImVec2(listW, h))) clicked = i;
                const bool hovered = ImGui::IsItemHovered(), chosen = ui.selected == i;
                if (hovered) ImGui::SetTooltip("%s", shownPath(e.exe.empty() ? e.folder : e.exe).c_str());
                ImDrawList* gl = ImGui::GetWindowDrawList();
                const ImVec2 q(p.x + listW, p.y + h);
                if (chosen) {
                    gl->AddRectFilled(p, q, col(kPanel));
                    gl->AddRectFilled(p, ImVec2(p.x + px(3), q.y), col(stateColour(e)));
                } else if (hovered) {
                    gl->AddRectFilled(p, q, col(kPanel, 0.6f));
                }
                focusRing(p, q, 0);
                drawIcon(gl, e, ImVec2(p.x + px(14), p.y + (h - icon) * 0.5f), icon);
                gl->PushClipRect(p, ImVec2(q.x - px(10), q.y), true);
                gl->AddText(ImVec2(p.x + px(62), p.y + px(9)), col(stateColour(e)), label.c_str());
                {
                    SmallFont lesser(13.5f);
                    std::string sub = e.looked ? e.state.text : std::string("\xe2\x80\xa6");
                    if (const char* store = sources::storeName(e.store); *store && e.store != "installed") sub += std::string("  \xc2\xb7  ") + store;
                    gl->AddText(ImVec2(p.x + px(62), p.y + px(31)), col(e.state.attention ? kAmber : kit::kMuted), sub.c_str());
                }
                gl->PopClipRect();
                ImGui::PopID();
            }
            if (clicked >= 0) ui.select(clicked);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(c0.x, p.y), ImVec2(c0.x + listW, p.y), col(kLine), 1.0f);
            SmallFont lesser(13.5f);
            ImGui::SetCursorScreenPos(ImVec2(c0.x + px(14), p.y + px(10)));
            ImGui::PushTextWrapPos(listW - px(14));
            wrapped(kit::kMuted, "Only for single-player games without anti-cheat. Anti-cheat cannot tell it from a cheat, and accounts get banned.");
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    dl->AddLine(ImVec2(w0.x + listW, w0.y + headH), ImVec2(w0.x + listW, w0.y + headH + bodyH), col(kLine), 1.0f);

    // ---- The chosen game, at the right.
    ImGui::SetCursorScreenPos(ImVec2(w0.x + listW + 1, w0.y + headH + 1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(20), px(18)));
    if (ImGui::BeginChild("##game", ImVec2(ws.x - listW - 1, bodyH - 1), ImGuiChildFlags_AlwaysUseWindowPadding)) {
        drawUpdates(ui);
        if (ui.chosen()) {
            drawGame(ui);
        } else if (ui.has(ui.selected)) {
            drawChoose(ui);
        } else {
            {
                TitleFont heavy(24.0f);
                ImGui::TextUnformatted(ui.list.empty() ? "Add a game to start" : "Choose a game");
            }
            if (ui.data.findGames)
                wrapped(kit::kMuted, "The list at the left fills by itself with the games that are installed on this PC: what Steam, Epic Games, GOG, Ubisoft Connect and the "
                                     "EA app say they installed, and games Windows lists as installed. Red: PushFPS Native is not in the game. Green: it is. \"Add a game\" "
                                     "is for one the list does not show: choose the program that draws the game.");
            else
                wrapped(kit::kMuted, "\"Steam games\" lists what Steam has installed on this PC. \"Add a game\" lets you choose a game's program yourself: the one that draws the "
                                     "game, which for many games is a few folders below the one in the game's top folder. PushFPS Native finds it when you pick the starter.");
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    // ---- The strip at the foot.
    {
        const float y = w0.y + ws.y - footH;
        dl->AddLine(ImVec2(w0.x, y), ImVec2(w0.x + ws.x, y), col(kLine), 1.0f);
        SmallFont lesser;
        const float ty = y + (footH - ImGui::GetTextLineHeight()) * 0.5f;
        dl->AddText(ImVec2(w0.x + pad, ty), col(kit::kMuted), "Settings are saved at once; a game that is running takes them within a second or two.");
        const char* right = "Ctrl+Shift+N opens the menu in a game";
        const float rw = ImGui::CalcTextSize(right).x;
        if (ws.x > px(900)) dl->AddText(ImVec2(w0.x + ws.x - pad - rw, ty), col(kit::kMuted), right);
    }
    ImGui::End();

    // ---- The three sheets: the safety notice, Steam's games, about.
    const float u = kit::unit();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(22), px(20)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(8), px(10)));
    if (!ui.data.accepted) ImGui::OpenPopup("Before you start");
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(640 * u, 0));
    if (ImGui::BeginPopupModal("Before you start", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar)) {
        {
            TitleFont heavy(22.0f);
            ImGui::TextColored(kWarn, "Single-player games without anti-cheat only");
        }
        ImGui::PushStyleColor(ImGuiCol_Text, kTextSoft);
        ImGui::TextWrapped("%s", kSafety);
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, px(2)));
        toggle("##ack", &ui.safetyAck);
        ImGui::SameLine(0, px(12));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted("I understand, and I will use it only in single-player games without anti-cheat");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, px(2)));
        if (!ui.safetyAck) ImGui::BeginDisabled();
        if (primary("Continue")) { ui.data.accepted = true; saveData(ui.data); ImGui::CloseCurrentPopup(); }
        if (!ui.safetyAck) ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    if (ui.steamOpen) { ImGui::OpenPopup("Steam games on this PC"); ui.steamOpen = false; }
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(560 * u, 600 * u), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Steam games on this PC", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar)) {
        {
            TitleFont heavy(22.0f);
            ImGui::TextUnformatted("Steam games on this PC");
        }
        wrapped(kit::kMuted, "Read from Steam's own files on this PC. Choose a game: its own program is added to your list (for a game that is started by a small "
                             "starter, the program it starts). PushFPS Native checks each one before it installs: single-player games without anti-cheat only.");
        std::wstring chosen;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        if (ImGui::BeginChild("steamlist", ImVec2(0, -ImGui::GetFrameHeight() - px(14)), ImGuiChildFlags_Borders)) {
            if (ui.steam.empty()) {
                ImGui::SetCursorPos(ImVec2(px(14), px(12)));
                wrapped(kit::kMuted, "No Steam games were found. Use \"Add a game\" and choose the game's program yourself.");
            }
            const float rowW = ImGui::GetContentRegionAvail().x, rowH = px(38);
            for (size_t k = 0; k < ui.steam.size(); ++k) {
                ImGui::PushID(int(k));
                const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + rowW, p.y + rowH);
                if (ImGui::InvisibleButton("##steam", ImVec2(rowW, rowH))) chosen = ui.steam[k].folder;
                const bool hovered = ImGui::IsItemHovered();
                ImDrawList* gl = ImGui::GetWindowDrawList();
                if (hovered) gl->AddRectFilled(p, q, col(kPanelHover));
                focusRing(p, q, 0);
                const std::string name = paths::narrow(ui.steam[k].name);
                gl->PushClipRect(p, ImVec2(q.x - px(10), q.y), true);
                gl->AddText(ImVec2(p.x + px(14), p.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f), col(hovered ? kText : kTextSoft), name.c_str());
                gl->PopClipRect();
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        if (button("Close")) ImGui::CloseCurrentPopup();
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
    if (ui.optimiseOpen) { ImGui::OpenPopup("Optimise this game"); ui.optimiseOpen = false; }
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(780 * u, 0), ImVec2(780 * u, vp->WorkSize.y * 0.92f));
    if (ImGui::BeginPopupModal("Optimise this game", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!ui.chosen()) {
            ImGui::CloseCurrentPopup();
        } else {
            const Entry& entry = ui.list[size_t(ui.selected)];
            {
                TitleFont heavy(22.0f);
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextWrapped("Optimise %s", entry.name().c_str());
                ImGui::PopTextWrapPos();
            }
            wrapped(kit::kMuted, ui.plan.basis.c_str());
            {
                const char* goals[] = {"Lower delay", "Balanced", "Quality"};
                int goal = ui.data.goal;
                if (segRow("What matters most", &goal, goals, 3,
                           "Lower delay: the game answers your hands as fast as it can; at most two frames for each of the game's, no AI picture enhancement. Balanced: as many "
                           "frames as the screen can show from a game that holds 40 FPS or more. Quality: frame generation from 30 FPS on, Native HDR on an HDR screen.")) {
                    ui.data.goal = goal;
                    saveData(ui.data);
                    ui.makePlan();
                }
            }
            if (ui.plan.changes.empty()) {
                noteRow(kText, "Nothing to change: PushFPS Native's settings for this game already fit this PC%s.", ui.plan.measured ? " and what the game ran at" : "");
            } else {
                for (const optimize::Change& c : ui.plan.changes) {
                    const Row r = beginRow(c.label.c_str());
                    const char* arrow = "   \xe2\x86\x92   ";
                    const float fw = ImGui::CalcTextSize(c.from.c_str()).x, aw = ImGui::CalcTextSize(arrow).x, tw = ImGui::CalcTextSize(c.to.c_str()).x;
                    place(r, fw + aw + tw, ImGui::GetTextLineHeight());
                    ImGui::TextColored(kit::kMuted, "%s", c.from.c_str());
                    ImGui::SameLine(0, 0);
                    ImGui::TextColored(kit::kMuted, "%s", arrow);
                    ImGui::SameLine(0, 0);
                    ImGui::TextColored(kGreen, "%s", c.to.c_str());
                    endRow(r);
                    noteRow(kit::kMuted, "%s", c.why.c_str());
                }
            }
            if (!ui.plan.advice.empty()) {
                noteRow(kTextSoft, "Not PushFPS Native's to change: the game's own options, or Windows");
                for (const std::string& a : ui.plan.advice) noteRow(kit::kMuted, "\xe2\x80\xa2  %s", a.c_str());
            }
            {
                // What it read of this PC, so that a wrong reading shows.
                const optimize::Pc& pc = ui.thePc();
                char b[400];
                std::snprintf(b, sizeof b, "This PC: %s%s%s, %u x %u at %.0f Hz, %s.", pc.card.empty() ? "a card Windows does not name" : pc.card.c_str(), pc.processor.empty() ? "" : ", ",
                              pc.processor.c_str(), pc.screenWidth, pc.screenHeight, double(pc.refreshHz), pc.hdrOn ? "in HDR" : "SDR");
                noteRow(kit::kMuted, "%s", b);
            }
            ImGui::Dummy(ImVec2(0, px(4)));
            const bool nothing = ui.plan.changes.empty();
            if (nothing) ImGui::BeginDisabled();
            if (button(nothing ? "Apply" : ui.plan.changes.size() == 1 ? "Apply this change" : "Apply these changes", Button::Primary)) {
                ui.applyPlan();
                ImGui::CloseCurrentPopup();
            }
            if (nothing) ImGui::EndDisabled();
            ImGui::SameLine(0, px(8));
            if (button("Close", Button::Quiet)) ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ui.appOpen) { ImGui::OpenPopup("The app's settings"); ui.appOpen = false; }
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(660 * u, 0));
    if (ImGui::BeginPopupModal("The app's settings", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        {
            TitleFont heavy(22.0f);
            ImGui::TextUnformatted("The app's settings");
        }
        bool find = ui.data.findGames;
        if (toggleRow("Find the games on this PC by itself", &find,
                      "The list shows the games that Steam, Epic Games, GOG, Ubisoft Connect and the EA app say they installed, and games Windows lists as installed "
                      "whose folder is a game engine's. Read from files and settings that are already on this PC: nothing is sent anywhere, nothing is changed, and "
                      "a program that is not a game is never listed. Off: only the games you add yourself.")) {
            ui.data.findGames = find;
            saveData(ui.data);
            ui.startList();
        }
        {
            char hidden[64];
            std::snprintf(hidden, sizeof hidden, "%d hidden", int(ui.data.hidden.size()));
            const Row r = beginRow("Found games you hid");
            const float w = buttonWidth("Show them again");
            rowNote(r, w, hidden);
            place(r, w, ImGui::GetFrameHeight());
            if (ui.data.hidden.empty()) ImGui::BeginDisabled();
            if (button("Show them again")) {
                ui.data.hidden.clear();
                saveData(ui.data);
                ui.startList();
            }
            if (ui.data.hidden.empty()) ImGui::EndDisabled();
            endRow(r);
        }
        buttonsRow("The list of games", buttonWidth("Look again"), [&] {
            if (button("Look again")) ui.startList();
        });
        if (runningInstalled() && !managedByPushFps()) {
            bool daily = autoCheck();
            if (toggleRow("Look for an update of the app once a day", &daily,
                          "Updates come only from PushFPS Native's own releases on GitHub, and are installed only when their signature matches the key in the app."))
                setAutoCheck(daily);
            const auto st = ui.updater.state();
            buttonsRow(st == Updater::State::UpToDate ? "Up to date" : st == Updater::State::Checking ? "Looking for an update\xe2\x80\xa6" : "Updates", buttonWidth("Check now"), [&] {
                if (button("Check now")) { ui.updateAsked = true; ui.updater.check(); }
            });
            // The version before the last update is kept, to go back to.
            if (ui.backTo.empty() && !ui.backToRead) {
                ui.backTo = canGoBackTo();
                ui.backToRead = true;
            }
            if (!ui.backTo.empty()) {
                const std::string label = "Version " + ui.backTo + " is kept on this PC", go = "Go back to " + ui.backTo;
                buttonsRow(label.c_str(), buttonWidth(go.c_str()), [&] {
                    if (button(go.c_str())) { ui.goBackAsked = true; ImGui::CloseCurrentPopup(); }
                });
                noteRow(kit::kMuted, "Going back puts the app and its two libraries of that version in place again, and the games that got this version's file get that "
                                     "one's. This version is then no longer installed; a newer one will be offered when there is one.");
            }
        } else if (!managedByPushFps()) {
            noteRow(kit::kMuted, "This copy of the app is not installed on this PC, so it does not update itself. The band at the top of a game's page installs it.");
        }
        ImGui::Dummy(ImVec2(0, px(4)));
        if (button("Close", Button::Primary)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (ui.aboutOpen) { ImGui::OpenPopup("About PushFPS Native"); ui.aboutOpen = false; }
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(640 * u, 0));
    if (ImGui::BeginPopupModal("About PushFPS Native", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        {
            TitleFont heavy(22.0f);
            ImGui::Text("PushFPS Native %s", PFN_VERSION_STRING);
        }
        wrapped(kit::kMuted, "By DosukaSOL. Frame generation, AI picture enhancement, Native HDR, sharpening, recording and a live in-game menu for single-player PC "
                             "games on Direct3D 8 to 12, OpenGL and Vulkan. Part of the PushFPS family.");
        ImGui::PushStyleColor(ImGuiCol_Text, kTextSoft);
        ImGui::TextWrapped("%s", kSafety);
        ImGui::PopStyleColor();
        wrapped(kit::kMuted, "Free software under the GNU General Public License 3.0. Uses Dear ImGui (MIT), MinHook (BSD 2-clause), d3d8to9 (BSD 2-clause) and "
                             "the Vulkan headers (Apache 2.0). No account, no analytics: the only thing the app ever asks the internet is GitHub, for its own "
                             "update (once a day, which you can turn off); games never go online through PushFPS Native.");
        if (button("Source code")) openUrl(kRepository);
        ImGui::SameLine(0, px(8));
        if (button("Website")) openUrl(kWebsite);
        ImGui::SameLine(0, px(8));
        if (button("Close", Button::Quiet)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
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

// The build photographs the app's window (test mode only: PUSHFPS_NATIVE_TEST_DIR names the folder the
// picture goes to): --shot [--size WxH] [--fold <bits>] [--select <n>] [--sheet safety|steam|about] [--banner]
// <game's program> ... The games given are the list; nothing is read from or written to the app's own list.
struct Shot {
    bool on = false, banner = false;
    int w = 1280, h = 800, fold = -1, selected = 0;
    std::wstring folder, sheet;
    std::wstring preset;   // a text file read as a preset once a game is selected
    std::vector<std::wstring> games;
};

Shot shotFrom(int argc, wchar_t** argv) {
    Shot t;
    if (!argv || argc < 2 || std::wstring(argv[1]) != L"--shot") return t;
    wchar_t dir[1024] = {};
    const DWORD n = GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_DIR", dir, 1024);
    if (n == 0 || n >= 1024) return t;
    t.on = true;
    t.folder = dir;
    for (int i = 2; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--size" && i + 1 < argc) {
            const std::wstring v = argv[++i];
            const size_t x = v.find(L'x');
            if (x != std::wstring::npos) {
                t.w = std::clamp(_wtoi(v.substr(0, x).c_str()), 640, 3840);
                t.h = std::clamp(_wtoi(v.substr(x + 1).c_str()), 480, 2160);
            }
        } else if (a == L"--fold" && i + 1 < argc) {
            t.fold = _wtoi(argv[++i]) & 0x7FF;
        } else if (a == L"--select" && i + 1 < argc) {
            t.selected = _wtoi(argv[++i]);
        } else if (a == L"--sheet" && i + 1 < argc) {
            t.sheet = argv[++i];
        } else if (a == L"--preset" && i + 1 < argc) {
            t.preset = argv[++i];        // a text file read as a preset, as "Read a preset" reads the clipboard
        } else if (a == L"--banner") {
            t.banner = true;
        } else if (!a.empty() && a[0] != L'-') {
            t.games.push_back(a);
        }
    }
    return t;
}

// The window's picture as the test mode's other pictures are written: screen_1_<w>x<h>_fmt28.raw.
bool writeShot(const Shot& t) {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> back, copy;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    D3D11_TEXTURE2D_DESC d{};
    back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    if (FAILED(g_device->CreateTexture2D(&d, nullptr, &copy))) return false;
    g_ctx->CopyResource(copy.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(g_ctx->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    std::string bytes(size_t(d.Width) * d.Height * 4, '\0');
    for (UINT y = 0; y < d.Height; ++y) std::memcpy(&bytes[size_t(y) * d.Width * 4], static_cast<const char*>(m.pData) + size_t(y) * m.RowPitch, size_t(d.Width) * 4);
    g_ctx->Unmap(copy.Get(), 0);
    SHCreateDirectoryExW(nullptr, t.folder.c_str(), nullptr);
    const std::wstring name = t.folder + L"\\screen_1_" + std::to_wstring(d.Width) + L"x" + std::to_wstring(d.Height) + L"_fmt28.raw";
    HANDLE f = CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD done = 0;
    const bool ok = WriteFile(f, bytes.data(), DWORD(bytes.size()), &done, nullptr) && done == bytes.size();
    CloseHandle(f);
    return ok;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    rememberPushFpsFolder();
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const Shot shot = shotFrom(argc, argv);
    // --after-update <process>: started by the app that has just put this version in place and waits for
    // its word that it runs well (the window opens as always).
    unsigned long supervisor = 0;
    const bool afterUpdate = !shot.on && argv && argc >= 3 && std::wstring(argv[1]) == L"--after-update";
    if (afterUpdate) supervisor = wcstoul(argv[2], nullptr, 10);
    if (!shot.on && !afterUpdate && argv && argc >= 2 && argv[1][0] == L'-') {
        const int code = commandLine(argc, argv);
        LocalFree(argv);
        return code;
    }
    if (argv) LocalFree(argv);
    // First of all, where the app's own update stands: one that was cut off is taken back to the version
    // before, and that version is started in this one's place.
    const UpdateStart update = shot.on ? UpdateStart{} : updateAtStart();
    if (!update.say.empty() || update.restarting) appLog(L"update", appFolder() + L"\\PushFPS Native.exe", update.sayBad ? 1 : 0, update.say);
    if (update.restarting) return 0;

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
    const float scale = shot.on ? 1.0f : ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    HWND hwnd = shot.on ? CreateWindowW(wc.lpszClassName, L"PushFPS Native", WS_POPUP, 0, 0, shot.w, shot.h, nullptr, nullptr, instance, nullptr)
                        : CreateWindowW(wc.lpszClassName, L"PushFPS Native", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, int(1180 * scale), int(780 * scale),
                                        nullptr, nullptr, instance, nullptr);
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (shot.on) {
        // The picture has the size asked for, whatever Windows made of a window larger than the screen.
        sd.BufferDesc.Width = UINT(shot.w);
        sd.BufferDesc.Height = UINT(shot.h);
    }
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
    ShowWindow(hwnd, shot.on ? SW_SHOWNOACTIVATE : show);
    UpdateWindow(hwnd);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    // A mistake in the app's own drawing goes to the log, never as ImGui's red box to a person; a test run
    // keeps the box for its pictures and writes the note the build fails on (src/ui/UiErrors.h).
    kit::ownErrors(uiMistake, shot.on);
    wchar_t windows[MAX_PATH] = {};
    GetWindowsDirectoryW(windows, MAX_PATH);
    const std::string font = paths::narrow(std::wstring(windows) + L"\\Fonts\\segoeui.ttf");
    if (GetFileAttributesA(font.c_str()) != INVALID_FILE_ATTRIBUTES) {
        io.Fonts->AddFontFromFileTTF(font.c_str(), 17.0f);
        // The titles' heavier face, when Windows has it (the second font: src/ui/Kit.h).
        const std::string heavy = paths::narrow(std::wstring(windows) + L"\\Fonts\\seguisb.ttf");
        if (GetFileAttributesA(heavy.c_str()) != INVALID_FILE_ATTRIBUTES) io.Fonts->AddFontFromFileTTF(heavy.c_str(), 17.0f);
    }
    style(scale);
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device.Get(), g_ctx.Get());

    Ui ui;
    ui.hwnd = hwnd;
    if (shot.on) {
        ui.data.accepted = shot.sheet != L"safety";
        ui.data.games = shot.games;
        if (shot.fold >= 0) ui.data.folded = shot.fold;
        ui.installDismissed = !shot.banner;
        if (shot.sheet == L"steam") { ui.steam = steamGames(); ui.steamOpen = true; }
        ui.aboutOpen = shot.sheet == L"about";
        ui.appOpen = shot.sheet == L"app";
        ui.optimiseOpen = shot.sheet == L"optimise";
    } else {
        ui.data = loadData();
    }
    claimSettings(ui.data.games);
    // An installed app: what the update before left is removed, the games get this version's DLL (only
    // ever newer), and it looks for an update once a day.
    if (shot.on) {
        // The photograph changes nothing on the PC and asks the internet nothing.
    } else if (runningInstalled() && !managedByPushFps()) {
        // (At the first start after going back, the games that got the version given up get this one's file
        // again. Only then: later on, another copy of the app may have put that version there on purpose.)
        int refreshed = 0;
        for (const auto& g : ui.data.games) refreshed += refresh(g, dll64(), dll86(), PFN_VERSION_STRING, update.justWentBack ? update.wentBackFrom : std::string()) ? 1 : 0;
        ui.wentBackFrom = update.wentBackFrom;
        if (!update.say.empty()) {
            ui.message = update.say;
            ui.messageBad = update.sayBad;
        }
        if (refreshed > 0)
            ui.message += (ui.message.empty() ? L"" : L" ") + (L"PushFPS Native " PFN_VERSION_STRING_W L" is now in " + std::to_wstring(refreshed) + (refreshed == 1 ? L" game." : L" games."));
        int waiting = 0;
        for (const auto& g : ui.data.games) {
            const Scan s = scan(g);
            if ((s.dxgi == Scan::Dxgi::Ours || !s.oursElsewhere.empty()) && s.antiCheat.empty() && !s.needs().empty()) ++waiting;
        }
        if (waiting > 0)
            ui.message += (ui.message.empty() ? L"" : L" ") + std::to_wstring(waiting) + (waiting == 1 ? L" game needs" : L" games need") +
                          L" your word before PushFPS Native works there (again): select the game, give your word under \"This game\" and press Update.";
        if (checkDue()) ui.updater.check();
    } else {
        // A copy that leaves the games' files to another (PushFPS's own, or one that is not installed) still
        // finishes or undoes a change to a game's folder that was interrupted.
        for (const auto& g : ui.data.games) settleInterrupted(g);
    }
    // The list: the person's own games at once; what is found on this PC comes in from the library's thread.
    ui.startList();
    const std::wstring startMessage = ui.message;
    if (!ui.data.games.empty()) ui.select(ui.find(ui.data.games[size_t(shot.on ? std::clamp(shot.selected, 0, int(ui.data.games.size()) - 1) : 0)]));
    if (shot.on && !shot.preset.empty()) {
        std::string text;
        if (paths::readFile(shot.preset, text, 64 * 1024)) ui.readPreset(text);
    }
    ui.message = startMessage;      // what the start had to say (this version is now in N games) is not cleared by that
    if (ui.optimiseOpen) ui.makePlan();
    bool running = true, healthDecided = false;
    int frames = 0, shown = 0;
    const unsigned long long shotStarted = GetTickCount64();
    while (running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;
        if (shot.on) g_resizeW = g_resizeH = 0;
        if (g_resizeW && g_resizeH) {
            g_rtv.Reset();
            g_swap->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
            g_resizeW = g_resizeH = 0;
            makeRtv();
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        if (shot.on) {
            io.DisplaySize = ImVec2(float(shot.w), float(shot.h));
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);    // the build machine's pointer is not part of the picture
        }
        ImGui::NewFrame();
        frame(ui);
        ImGui::Render();
        const float clear[4] = {0.075f, 0.082f, 0.094f, 1};
        ID3D11RenderTargetView* rtv = g_rtv.Get();
        g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
        g_ctx->ClearRenderTargetView(rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        // The picture waits until every game has been looked at (their states and icons), half a minute at most.
        if (shot.on && !ui.library.settled() && GetTickCount64() - shotStarted < 30000) frames = 0;
        if (shot.on && ++frames == 8) {
            // A few frames in, so that every sheet has its size and its place.
            const bool ok = writeShot(shot);
            ui.library.stop();
            ui.list.clear();
            ImGui_ImplDX11_Shutdown();
            ImGui_ImplWin32_Shutdown();
            ImGui::DestroyContext();
            return ok ? 0 : 1;
        }
        g_swap->Present(1, 0);
        // A version that was just installed and now runs: its files are checked, and it stays. One whose
        // files are not right ends (the app that installed it goes back), or goes back itself.
        if (shown < 1000) ++shown;
        if (update.watched && !healthDecided && shown >= 30) {
            healthDecided = true;
            std::wstring why;
            if (!confirmHealthy(supervisor, why)) {
                appLog(L"update", appFolder() + L"\\PushFPS Native.exe", 1, L"this version's files are not right: " + why);
                ui.library.stop();
                if (supervisor) return kNotHealthy;
                std::wstring back;
                if (goBack(paths::narrow(L"its files were not right (" + why + L")"), back)) return 0;
                ui.message = L"This version's files are not right (" + why + L"), and going back to the version before failed: " + back + L". Download PushFPS Native again from its page.";
                ui.messageBad = true;
            }
        }
        if (ui.updater.restartWanted()) {
            // The update is in place: the new version is started, and this one waits (its window away) for
            // the new one's word that it runs well. Without it the version before is put back.
            ui.library.stop();
            ShowWindow(hwnd, SW_HIDE);
            std::wstring why;
            const int result = finishUpdate(why);
            appLog(L"update", appFolder() + L"\\PushFPS Native.exe", result, result == 0 ? L"the new version runs" : L"gone back to the version before: " + why);
            running = false;
        }
        if (ui.goBackAsked) {
            ui.goBackAsked = false;
            std::wstring why;
            ui.library.stop();
            if (goBack("you went back to it", why)) {
                appLog(L"update", appFolder() + L"\\PushFPS Native.exe", 0, L"gone back to the version before, by hand");
                running = false;
            } else {
                ui.message = L"Going back failed: " + why + L".";
                ui.messageBad = true;
                ui.startList();
            }
        }
    }
    // Closed before it was decided whether a new version runs well: decided now (a person who closes the
    // window at once has still seen it start).
    if (update.watched && !healthDecided) {
        std::wstring why;
        if (!confirmHealthy(supervisor, why) && supervisor) {
            ui.library.stop();
            return kNotHealthy;
        }
    }
    ui.library.stop();
    ui.list.clear();      // the icons, before the device they belong to
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
