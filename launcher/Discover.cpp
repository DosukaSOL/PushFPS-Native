// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Discover.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>

#include "../src/core/GameFinder.h"
#include "../src/core/GameSources.h"
#include "../src/core/Paths.h"
#include "../src/core/SteamLookup.h"
#include "Install.h"

namespace pfn::launcher {
namespace {

bool isFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
bool isFolder(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
unsigned long long sizeOf(const WIN32_FIND_DATAW& d) { return (static_cast<unsigned long long>(d.nFileSizeHigh) << 32) | d.nFileSizeLow; }

bool sameText(const std::wstring& a, const std::wstring& b) { return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) == CSTR_EQUAL; }

// A path on one of this PC's own drives: a path on a network is never opened for a list.
bool localDrive(const std::wstring& path) {
    if (path.size() < 3 || path[1] != L':' || path[2] != L'\\') return false;
    const wchar_t drive[4] = {path[0], L':', L'\\', 0};
    const UINT kind = GetDriveTypeW(drive);
    return kind == DRIVE_FIXED || kind == DRIVE_REMOVABLE || kind == DRIVE_RAMDISK;
}

void addOnce(std::vector<std::wstring>& list, const std::wstring& p) {
    for (const std::wstring& have : list)
        if (sameText(have, p)) return;
    list.push_back(p);
}

// Whether this run is one of the build's tests: PUSHFPS_NATIVE_TEST_DIR is set, as for everything else the
// tests switch. Pretend store records are read only then; on a player's PC the list holds what that PC's
// own stores and Windows say, and nothing else.
bool testRun() {
    wchar_t dir[8] = {};
    return GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_DIR", dir, 8) != 0 || GetLastError() == ERROR_INSUFFICIENT_BUFFER;
}

// Steam's folders: the ones the registry names and, in a test, a pretend library (it only adds to what is
// listed: nothing is loaded or changed because of it).
std::vector<std::wstring> steamRoots() {
    std::vector<std::wstring> roots = steam::installFolders();
    wchar_t test[1024] = {};
    const DWORD n = testRun() ? GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_STEAM", test, 1024) : 0;
    if (n > 0 && n < 1024) addOnce(roots, test);
    return roots;
}

}  // namespace

std::vector<SteamGame> steamGames(steam::Cache* cache) {
    steam::Cache own;
    if (!cache) cache = &own;
    // Every library: Steam's own folder, and the ones its list names.
    std::vector<std::wstring> libraries;
    for (const std::wstring& root : steamRoots()) {
        if (!isFolder(root + L"\\steamapps")) continue;
        addOnce(libraries, root);
        for (const wchar_t* list : {L"\\steamapps\\libraryfolders.vdf", L"\\config\\libraryfolders.vdf"}) {
            std::string text;
            if (!paths::readFile(root + list, text, 4 * 1024 * 1024)) continue;
            for (const std::string& p : finder::libraryPaths(text)) {
                std::wstring lib = paths::widen(p);
                while (!lib.empty() && (lib.back() == L'\\' || lib.back() == L'/')) lib.pop_back();
                // A library on this PC's own drives only.
                if (!localDrive(lib)) continue;
                if (isFolder(lib + L"\\steamapps")) addOnce(libraries, lib);
            }
        }
    }
    std::vector<SteamGame> games;
    for (const std::wstring& lib : libraries) {
        WIN32_FIND_DATAW d{};
        HANDLE h = FindFirstFileW((lib + L"\\steamapps\\appmanifest_*.acf").c_str(), &d);
        if (h == INVALID_HANDLE_VALUE) continue;
        int count = 0;
        do {
            std::string text;
            if (!paths::readFile(lib + L"\\steamapps\\" + d.cFileName, text, 512 * 1024)) continue;
            const finder::Manifest m = finder::manifestOf(text);
            if (m.appid == 0 || !m.installed || finder::notAGame(m)) continue;
            SteamGame g;
            g.appid = m.appid;
            g.name = paths::widen(m.name.empty() ? m.installdir : m.name);
            g.folder = lib + L"\\steamapps\\common\\" + paths::widen(m.installdir);
            if (!isFolder(g.folder)) continue;
            bool have = false;
            for (const SteamGame& o : games) have = have || o.appid == g.appid;
            if (have) continue;
            // Steam's own word for what it is: only games are listed.
            const steam::Lookup record = steam::lookUp(g.folder + L"\\game.exe", cache);
            if (record.infoRead && !record.facts.type.empty() && !sources::steamKindIsGame(record.facts.type)) continue;
            games.push_back(g);
        } while (++count < 20000 && FindNextFileW(h, &d));
        FindClose(h);
    }
    std::sort(games.begin(), games.end(), [](const SteamGame& a, const SteamGame& b) { return CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, TRUE) == CSTR_LESS_THAN; });
    return games;
}

std::wstring realProgram(const std::wstring& exe) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    const unsigned long long size = (static_cast<unsigned long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
    if (size > finder::kStarterAtMost) return {};
    const Scan chosen = peek(exe);
    if (!chosen.readable || !chosen.graphics.empty()) return {};
    const std::wstring folder = folderOf(exe);
    // <folder>\<project>\Binaries\<platform>\*.exe: looked at, never opened for more than its headers.
    std::vector<finder::Candidate> below;
    WIN32_FIND_DATAW d{};
    HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return {};
    int projects = 0;
    do {
        const std::wstring project = d.cFileName;
        if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || project == L"." || project == L"..") continue;
        if (++projects > 64) break;
        for (const wchar_t* platform : {L"Win64", L"Win32", L"WinGDK"}) {
            const std::wstring dir = folder + L"\\" + project + L"\\Binaries\\" + platform;
            WIN32_FIND_DATAW e{};
            HANDLE g = FindFirstFileW((dir + L"\\*.exe").c_str(), &e);
            if (g == INVALID_HANDLE_VALUE) continue;
            int files = 0;
            do {
                if ((e.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || ++files > 64) continue;
                finder::Candidate c;
                c.rel = paths::narrow(project + L"\\Binaries\\" + platform + L"\\" + e.cFileName);
                c.size = sizeOf(e);
                c.graphics = !peek(dir + L"\\" + e.cFileName).graphics.empty();
                below.push_back(c);
            } while (FindNextFileW(g, &e));
            FindClose(g);
        }
    } while (FindNextFileW(h, &d));
    FindClose(h);
    const std::string rel = finder::realProgram(paths::narrow(fileOf(exe)), size, false, below);
    if (rel.empty()) return {};
    const std::wstring real = folder + L"\\" + paths::widen(rel);
    return isFile(real) ? real : std::wstring();
}

std::vector<std::wstring> programsOf(const std::wstring& gameFolder, steam::Cache* cache) {
    std::vector<std::wstring> out;
    auto take = [&](const std::wstring& exe) {
        if (!isFile(exe)) return;
        const std::wstring real = realProgram(exe);
        addOnce(out, real.empty() ? exe : real);
    };
    // What Steam starts for it, in Steam's order.
    const steam::Lookup record = steam::lookUp(gameFolder + L"\\game.exe", cache);
    if (record.infoRead)
        for (const std::string& rel : steam::windowsPrograms(record.facts)) take(gameFolder + L"\\" + paths::widen(rel));
    if (!out.empty()) return out;
    // No record: the programs in the folder itself that are a starter of something below, or draw themselves.
    WIN32_FIND_DATAW d{};
    HANDLE h = FindFirstFileW((gameFolder + L"\\*.exe").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return out;
    int files = 0;
    do {
        if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || ++files > 64 || finder::helperName(paths::narrow(d.cFileName))) continue;
        const std::wstring exe = gameFolder + L"\\" + d.cFileName;
        const std::wstring real = realProgram(exe);
        if (!real.empty()) addOnce(out, real);
        else if (!peek(exe).graphics.empty()) addOnce(out, exe);
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return out;
}


// ---- Every game on this PC: the stores' own records, and Windows' list of installed programs ----------

namespace {

// One registry key, opened for reading and closed again.
struct Key {
    HKEY h = nullptr;
    Key(HKEY root, const std::wstring& path, REGSAM view) {
        if (RegOpenKeyExW(root, path.c_str(), 0, KEY_READ | view, &h) != ERROR_SUCCESS) h = nullptr;
    }
    ~Key() {
        if (h) RegCloseKey(h);
    }
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
    explicit operator bool() const { return h != nullptr; }
    // A text value of at most 1023 characters; empty when it is missing, longer, or not text.
    std::wstring text(const wchar_t* name) const {
        wchar_t buf[1024] = {};
        DWORD size = sizeof buf - sizeof(wchar_t), type = 0;
        if (!h || RegQueryValueExW(h, name, nullptr, &type, reinterpret_cast<BYTE*>(buf), &size) != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return {};
        buf[1023] = 0;
        return buf;
    }
    DWORD number(const wchar_t* name) const {
        DWORD v = 0, size = sizeof v, type = 0;
        if (!h || RegQueryValueExW(h, name, nullptr, &type, reinterpret_cast<BYTE*>(&v), &size) != ERROR_SUCCESS || type != REG_DWORD) return 0;
        return v;
    }
    std::vector<std::wstring> children() const {
        std::vector<std::wstring> out;
        for (DWORD i = 0; h && i < 5000; ++i) {
            wchar_t name[256] = {};
            DWORD size = 256;
            const LSTATUS r = RegEnumKeyExW(h, i, name, &size, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r == ERROR_SUCCESS) out.push_back(name);      // a longer name is no store's
        }
        return out;
    }
};

struct Place {
    HKEY root;
    std::wstring path;
    REGSAM view;
};

// In a test (PUSHFPS_NATIVE_TEST_SOURCES names a folder) pretend records are read as well: the folder's
// "epic" subfolder as the Epic Games Launcher's, and a key of the current user as the registry places.
// It only adds to what is listed: nothing is loaded, started or changed because of it.
std::wstring testSources() {
    wchar_t dir[1024] = {};
    const DWORD n = testRun() ? GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_SOURCES", dir, 1024) : 0;
    return n > 0 && n < 1024 ? std::wstring(dir) : std::wstring();
}
const wchar_t* kTestKey = L"Software\\PushFPS Native Test Sources";

// A registry place of the stores, in both of Windows' views (most stores are 32-bit programs), and its
// pretend twin in a test.
std::vector<Place> places(const std::wstring& underSoftware, const std::wstring& inTest) {
    std::vector<Place> p = {{HKEY_LOCAL_MACHINE, L"SOFTWARE\\" + underSoftware, KEY_WOW64_32KEY}, {HKEY_LOCAL_MACHINE, L"SOFTWARE\\" + underSoftware, KEY_WOW64_64KEY}};
    if (!testSources().empty()) p.push_back({HKEY_CURRENT_USER, std::wstring(kTestKey) + L"\\" + inTest, 0});
    return p;
}

// What stands in a folder itself; false when it cannot be listed or holds more than any game's top folder.
bool viewOf(const std::wstring& folder, sources::FolderView& view) {
    WIN32_FIND_DATAW d{};
    HANDLE h = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    int count = 0;
    bool ok = true;
    do {
        const std::wstring name = d.cFileName;
        if (name == L"." || name == L"..") continue;
        if (++count > 4000) { ok = false; break; }
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) view.folders.push_back(paths::narrow(name));
        } else {
            view.files.push_back(paths::narrow(name));
        }
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return ok;
}

// A program that Windows can start on this PC's processor.
bool isProgram(const std::wstring& exe) {
    if (!isFile(exe)) return false;
    const Scan s = peek(exe);
    return s.readable && (s.x64 || s.x86);
}

// A record made ready for the list: its folder is here, on a drive of this PC; its program is the game's
// own (not a starter) and can be started, or the records do not say which program it is.
bool settle(sources::Found& f, steam::Cache* cache) {
    if (!f.ok || f.name.empty()) return false;
    const std::wstring folder = paths::widen(f.folder);
    if (!localDrive(folder) || !isFolder(folder)) return false;
    std::wstring program = paths::widen(f.program);
    if (!program.empty() && !isFile(program)) program.clear();
    if (program.empty()) {
        // Exactly one program in the folder can be the game: that one. Two or more: the person chooses.
        const std::vector<std::wstring> programs = programsOf(folder, cache);
        if (programs.size() == 1) program = programs[0];
    } else {
        const std::wstring real = realProgram(program);
        if (!real.empty()) program = real;
    }
    if (!program.empty() && (finder::helperName(paths::narrow(fileOf(program))) || !isProgram(program))) program.clear();
    f.program = paths::narrow(program);
    return true;
}

}  // namespace

std::vector<FoundGame> foundGames(const std::atomic<bool>* stop, steam::Cache* cache) {
    steam::Cache own;
    if (!cache) cache = &own;
    const auto stopped = [&] { return stop && stop->load(); };
    std::vector<sources::Found> list;
    const auto add = [&](sources::Found f) {
        if (list.size() < 3000 && settle(f, cache)) sources::addOnce(list, f);
    };

    // ---- Steam: its libraries' manifests (a tool, an application or a film is not among them).
    for (const SteamGame& g : steamGames(cache)) {
        if (stopped()) break;
        sources::Found f;
        f.ok = true;
        f.store = "steam";
        f.id = std::to_string(g.appid);
        f.name = sources::cleanName(paths::narrow(g.name));
        f.folder = sources::tidy(paths::narrow(g.folder));
        // What Steam starts for it (each already taken through its starter): the first that is not a
        // launcher or another helper, which PushFPS Native beside it would do nothing for.
        for (const std::wstring& p : programsOf(g.folder, cache)) {
            if (finder::helperName(paths::narrow(fileOf(p)))) continue;
            f.program = paths::narrow(p);
            break;
        }
        add(f);
    }

    // ---- The Epic Games Launcher: one .item file for each thing it installed.
    {
        std::vector<std::wstring> folders;
        wchar_t data[512] = {};
        const DWORD n = GetEnvironmentVariableW(L"ProgramData", data, 512);
        if (n > 0 && n < 512) folders.push_back(std::wstring(data) + L"\\Epic\\EpicGamesLauncher\\Data\\Manifests");
        if (!testSources().empty()) folders.push_back(testSources() + L"\\epic");
        for (const std::wstring& folder : folders) {
            WIN32_FIND_DATAW d{};
            HANDLE h = FindFirstFileW((folder + L"\\*.item").c_str(), &d);
            if (h == INVALID_HANDLE_VALUE) continue;
            int count = 0;
            do {
                if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::string text;
                if (paths::readFile(folder + L"\\" + d.cFileName, text, 1024 * 1024)) add(sources::epicGame(text));
            } while (!stopped() && ++count < 5000 && FindNextFileW(h, &d));
            FindClose(h);
        }
    }

    // ---- GOG: a key for each thing installed.
    for (const Place& p : places(L"GOG.com\\Games", L"GOG.com\\Games")) {
        const Key games(p.root, p.path, p.view);
        for (const std::wstring& id : games.children()) {
            if (stopped()) break;
            const Key k(p.root, p.path + L"\\" + id, p.view);
            if (!k) continue;
            add(sources::gogGame(paths::narrow(id), paths::narrow(k.text(L"gameName")), paths::narrow(k.text(L"path")), paths::narrow(k.text(L"exe")),
                                 paths::narrow(k.text(L"dependsOn"))));
        }
    }

    // ---- Ubisoft Connect: a key for each game, and its name in Windows' list of installed programs.
    {
        const std::vector<Place> lists = places(L"Microsoft\\Windows\\CurrentVersion\\Uninstall", L"Uninstall");
        for (const Place& p : places(L"Ubisoft\\Launcher\\Installs", L"Ubisoft\\Launcher\\Installs")) {
            const Key installs(p.root, p.path, p.view);
            for (const std::wstring& id : installs.children()) {
                if (stopped()) break;
                const Key k(p.root, p.path + L"\\" + id, p.view);
                if (!k) continue;
                std::wstring name;
                for (const Place& u : lists) {
                    const Key entry(u.root, u.path + L"\\Uplay Install " + id, u.view);
                    if (entry && name.empty()) name = entry.text(L"DisplayName");
                }
                add(sources::ubisoftGame(paths::narrow(id), paths::narrow(k.text(L"InstallDir")), paths::narrow(name)));
            }
        }
    }

    // ---- Windows' list of installed programs: the EA app's games (they carry the EA app's own record),
    // and programs whose folder is laid out the way a game engine lays a game out. Nothing else of that list.
    {
        std::vector<Place> lists = places(L"Microsoft\\Windows\\CurrentVersion\\Uninstall", L"Uninstall");
        lists.push_back({HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0});
        for (const Place& p : lists) {
            const Key programs(p.root, p.path, p.view);
            for (const std::wstring& id : programs.children()) {
                if (stopped()) break;
                const Key k(p.root, p.path + L"\\" + id, p.view);
                if (!k || k.number(L"SystemComponent") == 1) continue;
                const std::string location = paths::narrow(k.text(L"InstallLocation"));
                if (!sources::ownFolder(location)) continue;
                const std::wstring folder = paths::widen(sources::tidy(location));
                if (!localDrive(folder) || !isFolder(folder)) continue;
                const std::string shown = paths::narrow(k.text(L"DisplayName"));
                std::string xml;
                if (paths::readFile(folder + L"\\__Installer\\installerdata.xml", xml, 1024 * 1024)) {
                    add(sources::eaGame(location, shown, sources::eaInstallerData(xml)));
                    continue;
                }
                sources::FolderView view;
                if (!viewOf(folder, view)) continue;
                const sources::EngineGame engine = sources::engineGame(view);
                if (engine.engine.empty()) continue;
                sources::Found f;
                f.ok = true;
                f.store = "installed";
                f.engine = engine.engine;
                f.folder = sources::tidy(location);
                f.name = sources::cleanName(shown);
                if (f.name.empty()) f.name = sources::cleanName(paths::narrow(fileOf(folder)));
                const std::wstring program = folder + L"\\" + paths::widen(engine.program);
                if (engine.engine == "Unreal Engine") {
                    // The starter has to lead to the game itself, in an Unreal Engine folder that is one.
                    const std::wstring real = isFolder(folder + L"\\Engine\\Binaries") ? realProgram(program) : std::wstring();
                    if (real.empty()) continue;
                    f.program = paths::narrow(real);
                } else {
                    if (!isProgram(program)) continue;
                    f.program = paths::narrow(program);
                }
                // One of a store's games is that store's, not a second entry.
                bool covered = false;
                for (const sources::Found& have : list) covered = covered || sources::coveredBy(f, have);
                if (!covered) add(f);
            }
        }
    }

    std::vector<FoundGame> out;
    for (const sources::Found& f : list) {
        // A store's record that came after Windows' list named the same folder: the store's stays.
        bool covered = false;
        if (f.store == "installed")
            for (const sources::Found& have : list) covered = covered || sources::coveredBy(f, have);
        if (covered) continue;
        FoundGame g;
        g.store = f.store;
        g.engine = f.engine;
        g.name = paths::widen(f.name);
        g.folder = paths::widen(f.folder);
        g.program = paths::widen(f.program);
        out.push_back(g);
    }
    std::sort(out.begin(), out.end(), [](const FoundGame& a, const FoundGame& b) { return CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, TRUE) == CSTR_LESS_THAN; });
    return out;
}

bool iconPixels(const std::wstring& exe, int size, std::vector<uint8_t>& rgba) {
    rgba.clear();
    if (size < 16 || size > 256) return false;
    HICON icon = nullptr;
    if (SHDefExtractIconW(exe.c_str(), 0, 0, &icon, nullptr, UINT(size)) != S_OK || !icon) return false;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;      // the first row is the top one
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = CreateCompatibleDC(nullptr);
    void* colourBits = nullptr;
    void* maskBits = nullptr;
    HBITMAP colour = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &colourBits, nullptr, 0) : nullptr;
    HBITMAP mask = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &maskBits, nullptr, 0) : nullptr;
    bool ok = false;
    if (colour && mask && colourBits && maskBits) {
        const size_t n = size_t(size) * size_t(size);
        std::memset(colourBits, 0, n * 4);
        std::memset(maskBits, 0, n * 4);
        const HGDIOBJ before = SelectObject(dc, colour);
        const BOOL drawn = DrawIconEx(dc, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
        SelectObject(dc, mask);
        const BOOL masked = DrawIconEx(dc, 0, 0, icon, size, size, 0, nullptr, DI_MASK);
        SelectObject(dc, before);
        GdiFlush();
        if (drawn) {
            const uint8_t* c = static_cast<const uint8_t*>(colourBits);
            const uint8_t* m = static_cast<const uint8_t*>(maskBits);
            // An icon with its own transparency arrives multiplied by it; an older one has a mask instead
            // (white where nothing is drawn), and Windows leaves the fourth byte at zero.
            bool ownAlpha = false;
            for (size_t i = 0; i < n && !ownAlpha; ++i) ownAlpha = c[i * 4 + 3] != 0;
            rgba.resize(n * 4);
            for (size_t i = 0; i < n; ++i) {
                unsigned b = c[i * 4], g = c[i * 4 + 1], r = c[i * 4 + 2], a = c[i * 4 + 3];
                if (ownAlpha) {
                    if (a == 0) r = g = b = 0;
                    else if (a < 255) { r = std::min(255u, r * 255u / a); g = std::min(255u, g * 255u / a); b = std::min(255u, b * 255u / a); }
                } else {
                    a = masked && (m[i * 4] | m[i * 4 + 1] | m[i * 4 + 2]) != 0 ? 0u : 255u;
                }
                rgba[i * 4] = uint8_t(r);
                rgba[i * 4 + 1] = uint8_t(g);
                rgba[i * 4 + 2] = uint8_t(b);
                rgba[i * 4 + 3] = uint8_t(a);
                ok = ok || a != 0;
            }
        }
    }
    if (colour) DeleteObject(colour);
    if (mask) DeleteObject(mask);
    if (dc) DeleteDC(dc);
    DestroyIcon(icon);
    if (!ok) rgba.clear();
    return ok;
}

}  // namespace pfn::launcher
