// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Direct3D 9 (and Direct3D 8, which d3d8to9 turns into Direct3D 9). When PushFPS Native works in the
// game, its Direct3D 9 runs on Windows' own D3D9On12: the finished back buffer is lent out as a
// Direct3D 12 resource and copied into PushFPS Native's shared texture, and the game's Present goes to
// PushFPS Native's own swapchain on the game's window. Anything it cannot handle (an unusual back
// buffer format, an older Windows without D3D9On12's resource interop, presenting to another window)
// gets Windows' own Direct3D 9, untouched.
#pragma once
#include <d3d9.h>

namespace pfn::d3d9 {

// For the game's Direct3DCreate9 and for d3d8to9.
IDirect3D9* create(UINT sdkVersion);
HRESULT createEx(UINT sdkVersion, IDirect3D9Ex** out);

}  // namespace pfn::d3d9
