// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A plain text log a game, %LOCALAPPDATA%\PushFPS Native\logs\<exe name>.log; the previous run's is
// kept as .old.log. It stays on this PC: nothing in PushFPS Native sends anything anywhere.
#pragma once
#include <string>

namespace pfn::log {

void open(const std::wstring& path);
void write(const char* fmt, ...);
void flush();

}  // namespace pfn::log

#define PFN_LOG(...) ::pfn::log::write(__VA_ARGS__)
