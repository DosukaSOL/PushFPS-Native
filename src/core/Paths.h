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
// SHA-256 of a file, 64 hex digits. False: not there, or it cannot be read right now.
bool sha256File(const std::wstring& path, std::string& sha256);
// The true path of a folder, every link on the way to it followed: \\?\C:\... (or \\?\UNC\...), no
// backslash at the end. False when the folder cannot be opened.
bool truePath(const std::wstring& folder, std::wstring& out);
// The same without the \\?\ in front, for people and for the record of an installation; empty for a
// folder that cannot be opened or is not on a drive with a letter.
std::wstring shownPath(const std::wstring& folder);

}  // namespace pfn::paths
