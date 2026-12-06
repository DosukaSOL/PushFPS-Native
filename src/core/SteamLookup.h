// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Finds what Steam says about a game from Steam's own files on this PC (SteamInfo.h has the reading
// and the rules). Nothing is sent anywhere: the app manifests and the app info cache are read from
// disk, and a game that is not a Steam game, or whose record is not there, gives "not found".
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "SteamInfo.h"

namespace pfn::steam {

struct Lookup {
    bool steamGame = false;   // lives under steamapps\common
    uint32_t appid = 0;
    bool infoRead = false;    // Steam's record of it was found and read
    Facts facts;
    Judgement judgement;
};

// What a run of many look-ups reads only once (the app looking at every game of a library): each
// library's games by their folder's name, and the bytes of Steam's record files, up to kCacheBytes of
// them. One thread's own. Without one, every look-up reads what it needs from the disk again, as the
// game does at its start.
struct Cache {
    static constexpr size_t kCacheBytes = 384u << 20;
    std::map<std::wstring, std::map<std::string, uint32_t>> ids;     // a steamapps folder -> a game's folder name (lower case) -> its app ID
    std::map<std::wstring, std::vector<uint8_t>> files;              // a record file's path -> its bytes (empty: it could not be read)
    size_t held = 0;
};

Lookup lookUp(const std::wstring& exe, Cache* cache = nullptr);

// Steam's own folders as the registry names them (none when Steam is not installed).
std::vector<std::wstring> installFolders();

}  // namespace pfn::steam
