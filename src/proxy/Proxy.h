// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Which library this DLL stands in for, and the real libraries behind it (see Proxy.cpp).
#pragma once
#include <windows.h>

namespace pfn::proxy {

HMODULE self();
// The group (ExportList.h: kDxgi, kD3d9, kD3d8, kOpenGL, kVulkan) of the file name this DLL was
// loaded under; -1 when it is none of them (the app reading its version, a test).
int group();
const wchar_t* groupFile();
// Another mod kept beside the game as <name>.chain.dll takes this group's calls.
bool chained();
// The file this group's calls go to: System32's own or the chained mod; null when it is none of the five.
HMODULE realModule();
// The real function behind an export (index from ExportList.h's index namespace), and whether the
// real library has it at all.
void* realProc(int index);
bool realProcPresent(int index);
// System32's own copy of a group's library, loaded on first use (never a chained mod, never this DLL).
HMODULE systemModule(int group);
HMODULE systemDxgi();

}  // namespace pfn::proxy
