// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#pragma once
#include <string>

namespace pfn {
struct Settings;
}

namespace pfn::paths {

std::wstring dataFolder();                 // %LOCALAPPDATA%\PushFPS Native (created)
std::wstring gameExePath();                // the running program
std::wstring gameExeName();                // its file name, e.g. "game.exe"
std::wstring gameFolder();                 // its folder, no trailing backslash
std::wstring settingsFile(const std::wstring& exeName);   // ...\games\<exe>.ini: the plain name (see GameFiles)
std::wstring logFile();                    // the running program's log (ownGameFiles().log)

// The files of one game: its settings and its log (the rules are GameProfile.h's). Two games whose
// programs have the same file name do not share them: the second gets names of its own.
struct GameFiles {
    std::string path;        // the game: its program's true path, UTF-8 (as given, where Windows cannot tell)
    std::string id;          // sixteen hex digits made from it
    std::wstring settings;   // ...\games\<name>.ini
    std::wstring log;        // ...\logs\<name>.log
    std::wstring session;    // ...\sessions\<the game's own name>.ini: what it ran at, measured inside it (SessionReport.h)
    bool own = false;        // names of its own: another game has the plain ones
    bool claim = false;      // the plain settings file gets this game's name at the next save
    std::string keepFor;     // the plain file's former game, gone from its place: its settings are kept first
    std::wstring keepAs;     // ... in this file (that game's own name)
    std::wstring readFrom;   // where its settings are read: `settings`, or (before its first save under a name
                             // of its own) the file of the one game of the same name that is gone: it was moved
};
// For any program. Reads the plain settings file to see which game it names; changes nothing.
GameFiles gameFiles(const std::wstring& exePath);
// The running program's, found once at its first use.
const GameFiles& ownGameFiles();
// A game's settings as its file has them (the standard ones when it has none, or it cannot be read).
Settings loadGameSettings(const GameFiles& f);
// Writes a game's settings, with the game's name in the file, under one lock for the game and the app
// (waited for at most `waitMs`). The file is chosen again at this moment: another game may have taken the
// plain one since. Returns the file written; empty when nothing was written (the lock was not free in
// time, the file could not be replaced, or a former game's settings could not be kept first).
std::wstring saveGameSettings(const std::wstring& exePath, const Settings& s, unsigned waitMs);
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
