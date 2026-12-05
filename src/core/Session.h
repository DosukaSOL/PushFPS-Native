// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// Facts about this game found when PushFPS Native started, for the menu and the start-up notice.
#pragma once
#include <atomic>

namespace pfn::session {

// Steam lists online play for this game as well as single-player: the start-up notice says to play
// offline, every time the game starts.
inline std::atomic<bool> onlineToo{false};

}  // namespace pfn::session
