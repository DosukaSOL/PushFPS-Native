// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What this PC is, for "Optimise this game" (the rules are src/core/Optimizer.h): the graphics card, the
// processor, the memory and the main screen, asked of Windows. Read-only; nothing is sent anywhere and
// nothing is written. What Windows does not say stays at nothing.
#pragma once
#include "../src/core/Optimizer.h"

namespace pfn::launcher {

optimize::Pc readPc();

}  // namespace pfn::launcher
