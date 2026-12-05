// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The menu's input. The game's window procedure is wrapped: while the menu is open its mouse and
// keyboard messages stop there (the game sees nothing), the wheel and typed characters are kept
// for the menu. Buttons, keys and the pointer are read directly (GetAsyncKeyState, GetCursorPos),
// which works however the game reads its own input.
#pragma once
#include <windows.h>

#include <vector>

namespace pfn::input {

bool attach(HWND hwnd);
void detach(HWND hwnd);
// Wheel steps (120 = one notch) and characters gathered since the last call.
void take(float& wheel, std::vector<unsigned>& chars);

}  // namespace pfn::input
