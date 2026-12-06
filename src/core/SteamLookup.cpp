// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "SteamLookup.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <vector>

#include "Paths.h"

namespace pfn::steam {
namespace {

std::string lowerAscii(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

// Reads a whole file of at most `cap` bytes; Steam may be writing it, so every sharing mode is allowed.
bool readAll(const std::wstring& path, std::vector<uint8_t>& out, uint64_t cap) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart > 0 && uint64_t(size.QuadPart) <= cap;
    if (ok) {
        out.resize(size_t(size.QuadPart));
        size_t done = 0;
        while (ok && done < out.size()) {
            const DWORD want = DWORD(std::min<size_t>(out.size() - done, 64u << 20));
            DWORD got = 0;
            ok = ReadFile(f, out.data() + done, want, &got, nullptr) && got > 0;
            done += got;
        }
        out.resize(done);
    }
    CloseHandle(f);
    return ok;
}

uint32_t parseId(const std::string& text) {
    uint32_t v = 0;
    size_t k = 0;
    while (k < text.size() && (text[k] == ' ' || text[k] == '\t' || text[k] == '\r' || text[k] == '\n')) ++k;
    const size_t start = k;
    for (; k < text.size() && text[k] >= '0' && text[k] <= '9' && k - start < 10; ++k) v = v * 10 + uint32_t(text[k] - '0');
    return k > start ? v : 0;
}

// Every game of a library by its folder's name, read once for a run of many look-ups.
const std::map<std::string, uint32_t>& idsOf(const std::wstring& steamapps, Cache& cache) {
    const auto have = cache.ids.find(steamapps);
    if (have != cache.ids.end()) return have->second;
    std::map<std::string, uint32_t>& ids = cache.ids[steamapps];
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW((steamapps + L"\\appmanifest_*.acf").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return ids;
    int count = 0;
    do {
        std::string text;
        if (!paths::readFile(steamapps + L"\\" + fd.cFileName, text, 512 * 1024)) continue;
        const std::string dir = lowerAscii(acfValue(text, "installdir"));
        const uint32_t id = parseId(acfValue(text, "appid"));
        // The first manifest that names a folder decides, as the look-up without a cache finds it.
        if (id && !dir.empty() && ids.find(dir) == ids.end()) ids[dir] = id;
    } while (++count < 20000 && FindNextFileW(h, &fd));
    FindClose(h);
    return ids;
}

// A record file's bytes: from the cache when it has them, else from the disk (and into the cache while
// there is room). Null when the file is not there or could not be read.
const std::vector<uint8_t>* recordFile(const std::wstring& path, uint64_t cap, Cache* cache, std::vector<uint8_t>& own) {
    if (cache) {
        const auto have = cache->files.find(path);
        if (have != cache->files.end()) return have->second.empty() ? nullptr : &have->second;
    }
    if (!readAll(path, own, cap)) {
        own.clear();
        if (cache) cache->files[path];      // remembered as unreadable for this run
        return nullptr;
    }
    if (cache && cache->held + own.size() <= Cache::kCacheBytes) {
        cache->held += own.size();
        std::vector<uint8_t>& kept = cache->files[path];
        kept.swap(own);
        return &kept;
    }
    return &own;
}

// The app ID of the game in steamapps\common\<installdir>, from the library's app manifests.
uint32_t appIdFromManifests(const GamePath& g, Cache* cache = nullptr) {
    const std::string want = lowerAscii(paths::narrow(g.installdir));
    if (cache) {
        const auto& ids = idsOf(g.steamapps, *cache);
        const auto it = ids.find(want);
        return it == ids.end() ? 0 : it->second;
    }
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW((g.steamapps + L"\\appmanifest_*.acf").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    uint32_t found = 0;
    int count = 0;
    do {
        std::string text;
        if (!paths::readFile(g.steamapps + L"\\" + fd.cFileName, text, 512 * 1024)) continue;
        if (lowerAscii(acfValue(text, "installdir")) == want) {
            found = parseId(acfValue(text, "appid"));
            if (found) break;
        }
    } while (++count < 20000 && FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

// steam_appid.txt beside the game or in a folder above it, up to the install folder.
uint32_t appIdFromFile(const std::wstring& exe, const GamePath& g) {
    std::wstring dir = exe.substr(0, exe.find_last_of(L"\\/"));
    const std::wstring root = g.steamapps + L"\\common\\" + g.installdir;
    for (int up = 0; up < 6 && dir.size() >= root.size(); ++up) {
        std::string text;
        if (paths::readFile(dir + L"\\steam_appid.txt", text, 64)) {
            const uint32_t id = parseId(text);
            if (id) return id;
        }
        const size_t cut = dir.find_last_of(L"\\/");
        if (cut == std::wstring::npos) break;
        dir = dir.substr(0, cut);
    }
    return 0;
}

std::wstring registryString(HKEY root, const wchar_t* key, const wchar_t* value) {
    wchar_t buf[1024] = {};
    DWORD size = sizeof buf;
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    std::wstring s(buf);
    for (wchar_t& c : s)
        if (c == L'/') c = L'\\';
    while (!s.empty() && (s.back() == L'\\' || s.back() == L' ')) s.pop_back();
    return s;
}

bool fileExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

}  // namespace

std::vector<std::wstring> installFolders() {
    std::vector<std::wstring> roots;
    for (const std::wstring& r : {registryString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
                                  registryString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath"),
                                  registryString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath")}) {
        if (r.empty()) continue;
        bool have = false;
        for (const std::wstring& o : roots) have = have || lowerAscii(paths::narrow(o)) == lowerAscii(paths::narrow(r));
        if (!have) roots.push_back(r);
    }
    return roots;
}

Lookup lookUp(const std::wstring& exe, Cache* cache) {
    Lookup l;
    const GamePath g = gamePathOf(exe);
    if (!g.steam) return l;
    l.steamGame = true;
    l.appid = appIdFromManifests(g, cache);
    if (!l.appid) l.appid = appIdFromFile(exe, g);
    if (!l.appid) return l;
    // Steam's own folder: from the registry, else the library's (the first library is Steam's folder).
    std::vector<std::wstring> roots;
    for (const std::wstring& r : {registryString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
                                  registryString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath"),
                                  registryString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath"),
                                  g.steamapps.substr(0, g.steamapps.find_last_of(L"\\/"))})
        if (!r.empty()) roots.push_back(r);
    wchar_t shardName[32];
    std::swprintf(shardName, 32, L"appinfo_%02x.vdf", unsigned(shardOf(l.appid)));
    std::vector<uint8_t> own;
    for (const std::wstring& root : roots) {
        const std::wstring shard = root + L"\\appcache\\appinfo\\" + shardName;
        const std::wstring single = root + L"\\appcache\\appinfo.vdf";
        const std::vector<uint8_t>* bytes = nullptr;
        if (fileExists(shard) && (bytes = recordFile(shard, 512ull << 20, cache, own)) != nullptr) {
            l.facts = fromShard(bytes->data(), bytes->size(), l.appid);
        } else if (fileExists(single) && (bytes = recordFile(single, 1536ull << 20, cache, own)) != nullptr) {
            l.facts = fromAppinfo(bytes->data(), bytes->size(), l.appid);
        } else {
            continue;
        }
        if (l.facts.found) break;
    }
    l.infoRead = l.facts.found;
    l.judgement = judge(l.facts);
    return l;
}

}  // namespace pfn::steam
