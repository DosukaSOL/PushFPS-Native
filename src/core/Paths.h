// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#pragma once
#include <string>

namespace pfn::paths {

std::wstring dataFolder();                 // %LOCALAPPDATA%\PushFPS Native (created)
std::wstring gameExePath();                // the running program
std::wstring gameExeName();                // its file name, e.g. "game.exe"
std::wstring gameFolder();                 // its folder, no trailing backslash
std::wstring settingsFile(const std::wstring& exeName);   // ...\games\<exe>.ini
std::wstring logFile();                    // ...\logs\<exe>.log
std::string narrow(const std::wstring& w); // UTF-8
std::wstring widen(const std::string& s);
bool readFile(const std::wstring& path, std::string& out, size_t maxBytes);
bool writeFileAtomically(const std::wstring& path, const std::string& data);

}  // namespace pfn::paths
