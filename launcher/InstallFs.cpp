// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "InstallFs.h"

#include <windows.h>

#include <cstdlib>
#include <cwctype>
#include <vector>

#include "../src/core/Paths.h"
#include "../src/core/Sha256.h"

namespace pfn::launcher {
namespace {

std::wstring lower(std::wstring s) {
    for (wchar_t& c : s) c = wchar_t(std::towlower(c));
    return s;
}

// A link that stands for another file or folder (a symbolic link, a junction), as opposed to the other
// things Windows marks the same way (a file kept in the cloud, a compressed file).
bool isLink(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(path.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;         // marked, and what kind cannot be read: treated as a link
    FindClose(h);
    return (fd.dwReserved0 & 0x20000000u) != 0;         // IsReparseTagNameSurrogate
}

// The true path of a folder: \\?\C:\... (or \\?\UNC\...), every link on the way followed.
bool truePath(const std::wstring& folder, std::wstring& out) {
    HANDLE h = CreateFileW(folder.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::wstring buf(32768, L'\0');
    const DWORD n = GetFinalPathNameByHandleW(h, buf.data(), DWORD(buf.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(h);
    if (n == 0 || n >= buf.size()) return false;
    buf.resize(n);
    while (buf.size() > 7 && buf.back() == L'\\') buf.pop_back();
    out = buf;
    return true;
}

bool inside(const std::wstring& path, const std::wstring& folder) {
    const std::wstring p = lower(path) + L"\\", f = lower(folder) + L"\\";
    return f.size() > 1 && p.compare(0, f.size(), f) == 0;
}

// Test mode only (PUSHFPS_NATIVE_TEST_DIR set): the file operations listed in
// PUSHFPS_NATIVE_TEST_INSTALL_FAIL (numbers, separated by commas, counted from 0 in this run of the app)
// fail without doing anything, and after operation PUSHFPS_NATIVE_TEST_INSTALL_DIE the app is gone at once,
// as if it had crashed. The build's tests use this to break an installation at every single step on a real
// disk, and then look at what the next run of the app makes of the folder.
struct Faults {
    std::vector<int> fail;
    int die = -1;
    int count = 0;
};
Faults& faults() {
    static Faults f = [] {
        Faults t;
        wchar_t dir[4] = {};
        if (!GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_DIR", dir, 4) && GetLastError() == ERROR_ENVVAR_NOT_FOUND) return t;
        char text[256] = {};
        DWORD n = GetEnvironmentVariableA("PUSHFPS_NATIVE_TEST_INSTALL_FAIL", text, sizeof text);
        if (n > 0 && n < sizeof text) {
            int value = -1;
            for (const char* p = text;; ++p) {
                if (*p >= '0' && *p <= '9') value = (value < 0 ? 0 : value * 10) + (*p - '0');
                else {
                    if (value >= 0) t.fail.push_back(value);
                    value = -1;
                    if (!*p) break;
                }
            }
        }
        n = GetEnvironmentVariableA("PUSHFPS_NATIVE_TEST_INSTALL_DIE", text, sizeof text);
        if (n > 0 && n < sizeof text) t.die = std::atoi(text);
        return t;
    }();
    return f;
}

}  // namespace

bool openGameFolder(const std::wstring& exeGiven, GameFolder& out, std::wstring& why) {
    std::wstring exe(32768, L'\0');
    const DWORD full = GetFullPathNameW(exeGiven.c_str(), DWORD(exe.size()), exe.data(), nullptr);
    if (full == 0 || full >= exe.size()) { why = L"the program's path cannot be read"; return false; }
    exe.resize(full);
    const DWORD attr = GetFileAttributesW(exe.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) { why = L"the program was not found"; return false; }
    if (isLink(exe)) { why = L"the program chosen is a link to another file: choose the program itself"; return false; }
    const size_t slash = exe.find_last_of(L"\\/");
    if (slash == std::wstring::npos || slash + 1 >= exe.size()) { why = L"the program's path has no folder"; return false; }
    std::wstring path;
    if (!truePath(exe.substr(0, slash), path)) { why = L"the game's folder could not be opened"; return false; }
    if (path.compare(0, 8, L"\\\\?\\UNC\\") == 0) {
        why = L"the game is on a network share: PushFPS Native only installs on this PC's own drives";
        return false;
    }
    if (path.compare(0, 4, L"\\\\?\\") != 0 || path.size() < 7 || path[5] != L':') { why = L"the game's folder has no drive letter"; return false; }
    const std::wstring shown = path.substr(4);
    const UINT type = GetDriveTypeW((shown.substr(0, 2) + L"\\").c_str());
    if (type == DRIVE_REMOTE) {
        why = L"the game is on a network drive: PushFPS Native only installs on this PC's own drives";
        return false;
    }
    if (type == DRIVE_CDROM) { why = L"the game is on a disc that cannot be written to"; return false; }
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_RAMDISK) { why = L"Windows does not say what kind of drive the game is on"; return false; }
    wchar_t windows[MAX_PATH] = {};
    const UINT w = GetWindowsDirectoryW(windows, MAX_PATH);
    if (w > 0 && w < MAX_PATH && inside(shown, windows)) {
        why = L"that is one of Windows' own folders: PushFPS Native never writes there";
        return false;
    }
    std::wstring self(32768, L'\0'), selfFolder;
    self.resize(GetModuleFileNameW(nullptr, self.data(), DWORD(self.size())));
    const size_t selfSlash = self.find_last_of(L"\\/");
    if (selfSlash != std::wstring::npos && truePath(self.substr(0, selfSlash), selfFolder) && lower(selfFolder) == lower(path)) {
        why = L"that is PushFPS Native's own folder, not a game's";
        return false;
    }
    out.path = path;
    out.shown = shown;
    out.exeName = exe.substr(slash + 1);
    return true;
}

std::wstring unsafeFile(const GameFolder& folder, const std::string& library) {
    const install::Names n(library);
    std::vector<std::string> names = {n.library, n.chain, n.staged, n.old, n.removed, n.legacyNew, install::kTarget, install::kManifest, install::kJournal};
    for (const char* note : {install::kTarget, install::kManifest, install::kJournal}) names.push_back(std::string(note) + ".tmp");
    for (const std::string& name : names) {
        const std::wstring path = folder.path + L"\\" + paths::widen(name);
        const DWORD attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) continue;
        if (attr & FILE_ATTRIBUTE_DIRECTORY) return paths::widen(name) + L" in the game's folder is a folder, not a file";
        if (isLink(path)) return paths::widen(name) + L" in the game's folder is a link to another file";
    }
    return {};
}

bool hashFile(const std::wstring& path, std::string& sha256) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart >= 0 && size.QuadPart <= (LONGLONG(1) << 30);
    Sha256 sha;
    std::vector<unsigned char> block(256 * 1024);
    LONGLONG total = 0;
    while (ok) {
        DWORD got = 0;
        ok = ReadFile(f, block.data(), DWORD(block.size()), &got, nullptr) != 0;
        if (!ok || got == 0) break;
        sha.add(block.data(), got);
        total += got;
    }
    const DWORD error = GetLastError();
    CloseHandle(f);
    if (!ok || total != size.QuadPart) { SetLastError(ok ? ERROR_READ_FAULT : error); return false; }
    sha256 = sha.hex();
    return true;
}

// Windows refuses to open a file for writing while a program has it loaded: that refusal is the sign. (No
// byte is written, and the game's own process is never touched or even looked at.)
bool inUse(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) { CloseHandle(f); return false; }
    const DWORD e = GetLastError();
    return e == ERROR_SHARING_VIOLATION || e == ERROR_USER_MAPPED_FILE || e == ERROR_LOCK_VIOLATION;
}

FolderLock::FolderLock(const GameFolder& folder, unsigned waitMs) {
    const std::wstring name = L"Local\\PushFPSNative-folder-" + paths::widen(Sha256::of(paths::narrow(lower(folder.path))).substr(0, 32));
    HANDLE m = CreateMutexW(nullptr, FALSE, name.c_str());
    if (!m) return;         // another copy made it with rights this one does not have: it is at work
    const DWORD got = WaitForSingleObject(m, waitMs);
    // Abandoned: the copy that held it is gone in the middle of its work. The journal in the folder says
    // how far it got; this copy now owns the lock.
    held_ = got == WAIT_OBJECT_0 || got == WAIT_ABANDONED;
    if (!held_) { CloseHandle(m); return; }
    mutex_ = m;
}

FolderLock::~FolderLock() {
    if (!mutex_) return;
    if (held_) ReleaseMutex(HANDLE(mutex_));
    CloseHandle(HANDLE(mutex_));
}

FolderFs::FolderFs(const GameFolder& folder, std::wstring sourceDll) : folder_(folder.path), source_(std::move(sourceDll)) {}

std::wstring FolderFs::at(const std::string& name) const {
    // Only ever a plain file name in the game's folder.
    if (name.empty() || name.find_first_of("\\/:*?\"<>|") != std::string::npos || name == "." || name == "..") return {};
    return folder_ + L"\\" + paths::widen(name);
}

bool FolderFs::step() {
    Faults& f = faults();
    const int me = f.count++;
    for (int n : f.fail)
        if (n == me) { SetLastError(ERROR_GEN_FAILURE); return failed(); }
    return true;
}

void FolderFs::done() {
    Faults& f = faults();
    if (f.die >= 0 && f.count - 1 == f.die) TerminateProcess(GetCurrentProcess(), 99);
}

bool FolderFs::failed() {
    if (!firstError_) {
        firstError_ = GetLastError();
        if (!firstError_) firstError_ = ERROR_GEN_FAILURE;
    }
    return false;
}

bool FolderFs::accessDenied() const { return firstError_ == ERROR_ACCESS_DENIED || firstError_ == ERROR_ELEVATION_REQUIRED || firstError_ == ERROR_WRITE_PROTECT; }

bool FolderFs::sharing() const { return firstError_ == ERROR_SHARING_VIOLATION || firstError_ == ERROR_LOCK_VIOLATION || firstError_ == ERROR_USER_MAPPED_FILE; }

bool FolderFs::exists(const std::string& name) {
    const std::wstring p = at(name);
    return !p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool FolderFs::hash(const std::string& name, std::string& sha256) {
    if (!step()) return false;
    const std::wstring p = at(name);
    if (p.empty() || !hashFile(p, sha256)) return failed();
    done();
    return true;
}

bool FolderFs::sourceHash(std::string& sha256) {
    if (!step()) return false;
    if (source_.empty() || !hashFile(source_, sha256)) return failed();
    done();
    return true;
}

bool FolderFs::copySource(const std::string& name) {
    if (!step()) return false;
    const std::wstring to = at(name);
    if (to.empty() || source_.empty()) { SetLastError(ERROR_INVALID_NAME); return failed(); }
    // Never over a file that is there: the transaction has deleted its own old temporary file first.
    if (!CopyFileW(source_.c_str(), to.c_str(), TRUE)) return failed();
    // A copy takes the original's "read-only" along; the app has to be able to delete its own file again.
    SetFileAttributesW(to.c_str(), FILE_ATTRIBUTE_NORMAL);
    HANDLE f = CreateFileW(to.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const bool flushed = f != INVALID_HANDLE_VALUE && FlushFileBuffers(f);
    const DWORD error = GetLastError();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!flushed) {
        DeleteFileW(to.c_str());
        SetLastError(error);
        return failed();
    }
    done();
    return true;
}

bool FolderFs::move(const std::string& from, const std::string& to) {
    if (!step()) return false;
    const std::wstring a = at(from), b = at(to);
    if (a.empty() || b.empty()) { SetLastError(ERROR_INVALID_NAME); return failed(); }
    // One rename inside the folder, never over a file that is there, on the disk before it returns.
    if (!MoveFileExW(a.c_str(), b.c_str(), MOVEFILE_WRITE_THROUGH)) return failed();
    done();
    return true;
}

bool FolderFs::remove(const std::string& name) {
    const std::wstring p = at(name);
    if (p.empty()) { SetLastError(ERROR_INVALID_NAME); return failed(); }
    const DWORD attr = GetFileAttributesW(p.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return true;        // gone already
        return failed();
    }
    if (!step()) return false;
    if (attr & FILE_ATTRIBUTE_DIRECTORY) { SetLastError(ERROR_DIRECTORY); return failed(); }
    if (attr & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), attr & ~DWORD(FILE_ATTRIBUTE_READONLY));
    if (!DeleteFileW(p.c_str())) return failed();
    done();
    return true;
}

bool FolderFs::write(const std::string& name, const std::string& text) {
    if (!step()) return false;
    const std::wstring to = at(name);
    if (to.empty()) { SetLastError(ERROR_INVALID_NAME); return failed(); }
    // Written beside it and flushed first, then given the name in one step: the file is whole or the old one.
    const std::wstring temp = to + L".tmp";
    SetFileAttributesW(temp.c_str(), FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(temp.c_str());
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return failed();
    DWORD written = 0;
    const bool ok = WriteFile(f, text.data(), DWORD(text.size()), &written, nullptr) && written == text.size() && FlushFileBuffers(f);
    DWORD error = GetLastError();
    CloseHandle(f);
    if (ok) {
        const DWORD attr = GetFileAttributesW(to.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(to.c_str(), attr & ~DWORD(FILE_ATTRIBUTE_READONLY));
        if (MoveFileExW(temp.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            done();
            return true;
        }
        error = GetLastError();
    }
    DeleteFileW(temp.c_str());
    SetLastError(error);
    return failed();
}

bool FolderFs::read(const std::string& name, std::string& text) {
    const std::wstring p = at(name);
    return !p.empty() && paths::readFile(p, text, 256 * 1024);
}

}  // namespace pfn::launcher
