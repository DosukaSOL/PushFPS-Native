// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// Facts about this game found when PushFPS Native started, for the menu and the start-up notice.
#pragma once
#include <atomic>

namespace pfn::session {

// Steam lists online play for this game as well as single-player: the start-up notice says to play
// offline, every time the game starts.
inline std::atomic<bool> onlineToo{false};

// Nobody could check this game (it is not Steam's, or Steam's record of it could not be read): it runs on
// the player's own word, and the start-up notice says so every time.
inline std::atomic<bool> unchecked{false};

// An anti-cheat was loaded into the game after PushFPS Native had started: from that moment the game is
// shown untouched, the menu and the recorder are closed, and nothing brings them back in this session.
inline std::atomic<bool> shutOff{false};

}  // namespace pfn::session
