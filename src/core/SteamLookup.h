// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Finds what Steam says about a game from Steam's own files on this PC (SteamInfo.h has the reading
// and the rules). Nothing is sent anywhere: the app manifests and the app info cache are read from
// disk, and a game that is not a Steam game, or whose record is not there, gives "not found".
#pragma once
#include <cstdint>
#include <string>

#include "SteamInfo.h"

namespace pfn::steam {

struct Lookup {
    bool steamGame = false;   // lives under steamapps\common
    uint32_t appid = 0;
    bool infoRead = false;    // Steam's record of it was found and read
    Facts facts;
    Judgement judgement;
};

Lookup lookUp(const std::wstring& exe);

// Steam's own folders as the registry names them (none when Steam is not installed).
std::vector<std::wstring> installFolders();

}  // namespace pfn::steam
