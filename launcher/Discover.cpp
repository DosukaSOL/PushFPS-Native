// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Discover.h"

#include <windows.h>

#include <algorithm>

#include "../src/core/GameFinder.h"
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

void addOnce(std::vector<std::wstring>& list, const std::wstring& p) {
    for (const std::wstring& have : list)
        if (sameText(have, p)) return;
    list.push_back(p);
}

// Steam's folders: the ones the registry names and, in a test, a pretend library (it only adds to what is
// listed: nothing is loaded or changed because of it).
std::vector<std::wstring> steamRoots() {
    std::vector<std::wstring> roots = steam::installFolders();
    wchar_t test[1024] = {};
    const DWORD n = GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_STEAM", test, 1024);
    if (n > 0 && n < 1024) addOnce(roots, test);
    return roots;
}

}  // namespace

std::vector<SteamGame> steamGames() {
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
                // A library on this PC's own drives only: a path on a network is not opened for a list.
                if (lib.size() < 3 || lib[1] != L':' || lib[2] != L'\\') continue;
                const wchar_t drive[4] = {lib[0], L':', L'\\', 0};
                const UINT kind = GetDriveTypeW(drive);
                if (kind != DRIVE_FIXED && kind != DRIVE_REMOVABLE && kind != DRIVE_RAMDISK) continue;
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
            if (!have) games.push_back(g);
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

std::vector<std::wstring> programsOf(const std::wstring& gameFolder) {
    std::vector<std::wstring> out;
    auto take = [&](const std::wstring& exe) {
        if (!isFile(exe)) return;
        const std::wstring real = realProgram(exe);
        addOnce(out, real.empty() ? exe : real);
    };
    // What Steam starts for it, in Steam's order.
    const steam::Lookup record = steam::lookUp(gameFolder + L"\\game.exe");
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

}  // namespace pfn::launcher
