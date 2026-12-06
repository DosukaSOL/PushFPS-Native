// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A game's folder on the disk, for the transaction in src/core/InstallTransaction.h: which folder it really
// is and whether PushFPS Native writes there at all, one app at a time per folder, and the file operations
// themselves (each finished on the disk when it returns).
#pragma once
#include <string>

#include "../src/core/InstallTransaction.h"

namespace pfn::launcher {

// The folder a game's program is in, by its true path (every link on the way to it followed).
struct GameFolder {
    std::wstring path;      // \\?\C:\..., no backslash at the end: what the file operations use
    std::wstring shown;     // C:\...: for people
    std::wstring exeName;   // the program's file name in it
};

// False, with the reason in words, for a place PushFPS Native does not write to: a network share, a disc,
// one of Windows' own folders, the app's own folder, a program that is itself a link.
bool openGameFolder(const std::wstring& exe, GameFolder& out, std::wstring& why);

// One of the files PushFPS Native would touch for `library` that is a link or a folder; empty: none is.
std::wstring unsafeFile(const GameFolder& folder, const std::string& library);

// SHA-256 of a file, 64 hex digits. False: not there, or it cannot be read right now.
bool hashFile(const std::wstring& path, std::string& sha256);

// A file a running program has loaded (a game that is running has its graphics DLLs loaded).
bool inUse(const std::wstring& path);

// One copy of the app at a time changes a game's folder (the window, a copy started as administrator, and
// PushFPS's Native mode can all be asked at once).
class FolderLock {
public:
    FolderLock(const GameFolder& folder, unsigned waitMs);
    ~FolderLock();
    FolderLock(const FolderLock&) = delete;
    FolderLock& operator=(const FolderLock&) = delete;
    bool held() const { return held_; }

private:
    void* mutex_ = nullptr;
    bool held_ = false;
};

class FolderFs : public install::Fs {
public:
    // `sourceDll`: the app's own DLL for this game's architecture (empty when nothing is to be copied).
    FolderFs(const GameFolder& folder, std::wstring sourceDll);
    bool exists(const std::string& name) override;
    bool hash(const std::string& name, std::string& sha256) override;
    bool sourceHash(std::string& sha256) override;
    bool copySource(const std::string& name) override;
    bool move(const std::string& from, const std::string& to) override;
    bool remove(const std::string& name) override;
    bool write(const std::string& name, const std::string& text) override;
    bool read(const std::string& name, std::string& text) override;

    // Windows' error code of the first operation that failed (0: none did).
    unsigned long firstError() const { return firstError_; }
    bool accessDenied() const;      // the folder needs administrator rights
    bool sharing() const;           // another program has a file open (a game that is running, a virus scanner)
    std::wstring at(const std::string& name) const;

private:
    bool step();
    void done();
    bool failed();
    std::wstring folder_, source_;
    unsigned long firstError_ = 0;
};

}  // namespace pfn::launcher
