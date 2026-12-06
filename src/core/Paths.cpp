// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Paths.h"

#include <windows.h>
#include <shlobj.h>

#include <vector>

#include "GameProfile.h"
#include "Settings.h"
#include "Sha256.h"

namespace pfn::paths {

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::wstring dataFolder() {
    wchar_t buf[MAX_PATH] = {};
    std::wstring base;
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) base = buf;
    else if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr, SHGFP_TYPE_CURRENT, buf))) base = buf;
    else if (GetTempPathW(MAX_PATH, buf)) base = buf;
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    const std::wstring out = base + L"\\PushFPS Native";
    CreateDirectoryW(out.c_str(), nullptr);
    CreateDirectoryW((out + L"\\games").c_str(), nullptr);
    CreateDirectoryW((out + L"\\logs").c_str(), nullptr);
    return out;
}

std::wstring gameExePath() {
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), DWORD(buf.size()));
    buf.resize(n);
    return buf;
}

std::wstring gameExeName() {
    const std::wstring p = gameExePath();
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? p : p.substr(s + 1);
}

std::wstring gameFolder() {
    const std::wstring p = gameExePath();
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? std::wstring(L".") : p.substr(0, s);
}

// A file name made safe: only the exe's own name, with anything a path could misuse replaced.
static std::wstring safeName(std::wstring n) {
    for (wchar_t& c : n)
        if (c < 32 || c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' || c == L'"' || c == L'<' || c == L'>' || c == L'|') c = L'_';
    if (n.empty() || n == L"." || n == L"..") n = L"game";
    return n;
}

std::wstring settingsFile(const std::wstring& exeName) { return dataFolder() + L"\\games\\" + safeName(exeName) + L".ini"; }

namespace {
// Whether a program is still where a settings file says its game is. Asked only of a path on a drive that
// is there and is this PC's own (a fixed, removable or RAM disk): a path on a network drive, on a drive
// that is not plugged in, or of any other shape is never opened, and counts as still there (nothing is
// taken over on a guess, and no file's text makes a game reach out to another computer).
bool programStillThere(const std::string& utf8) {
    const std::wstring p = widen(utf8);
    if (p.size() < 4 || p[1] != L':' || p[2] != L'\\' || !((p[0] >= L'A' && p[0] <= L'Z') || (p[0] >= L'a' && p[0] <= L'z'))) return true;
    const wchar_t root[4] = {p[0], L':', L'\\', 0};
    const UINT kind = GetDriveTypeW(root);
    if (kind != DRIVE_FIXED && kind != DRIVE_REMOVABLE && kind != DRIVE_RAMDISK) return true;
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    const DWORD e = GetLastError();
    return !(e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND);
}
}  // namespace

GameFiles gameFiles(const std::wstring& exePath) {
    GameFiles f;
    const size_t slash = exePath.find_last_of(L"\\/");
    const std::wstring exeName = slash == std::wstring::npos ? exePath : exePath.substr(slash + 1);
    // The true path of the program itself (every link followed, the names as the disk has them); where
    // Windows cannot give one (a network share, a file that is not there), the path as it was given.
    const std::wstring shown = shownPath(exePath);
    f.path = narrow(shown.empty() ? exePath : shown);
    f.id = profile::idOf(f.path);
    const std::string exe = narrow(exeName);
    const std::wstring games = dataFolder() + L"\\games\\", logs = dataFolder() + L"\\logs\\";
    const std::wstring plain = widen(profile::plainStem(exe)), own = widen(profile::ownStem(exe, f.path));
    profile::Found found;
    found.ownThere = GetFileAttributesW((games + own + L".ini").c_str()) != INVALID_FILE_ATTRIBUTES;
    found.plainThere = GetFileAttributesW((games + plain + L".ini").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (found.plainThere && !found.ownThere) {
        std::string text;
        if (readFile(games + plain + L".ini", text, 64 * 1024)) found.plainGame = settings_file::parse(text).gamePath;
        found.plainGameThere = found.plainGame.empty() || programStillThere(found.plainGame);
    }
    const profile::Choice c = profile::choose(f.path, found);
    f.own = c.own;
    f.claim = c.claim;
    f.keepFor = c.keepFor;
    if (!c.keepFor.empty()) f.keepAs = games + widen(profile::ownStem(exe, c.keepFor)) + L".ini";
    f.settings = games + (c.own ? own : plain) + L".ini";
    f.log = logs + (c.own ? own : plain) + L".log";
    // Always under the game's own name, in a folder of its own: it never changes with which game holds the
    // plain names, and is never taken for a settings file.
    f.session = dataFolder() + L"\\sessions\\" + own + L".ini";
    f.readFrom = f.settings;
    if (c.own && !found.ownThere) {
        // No file of its own yet, and the plain one is another game's. Was this game moved? Then one game of
        // the same file name is gone from its place, and its settings are this game's start.
        std::vector<profile::Other> others;
        WIN32_FIND_DATAW d{};
        HANDLE h = FindFirstFileW((games + plain + L".????????.ini").c_str(), &d);
        if (h != INVALID_HANDLE_VALUE) {
            int looked = 0;
            do {
                const std::wstring name = d.cFileName;
                if (name.size() != plain.size() + 13 || name.compare(name.size() - 4, 4, L".ini") != 0 || ++looked > 64) continue;
                std::string text;
                if (!readFile(games + name, text, 64 * 1024)) continue;
                profile::Other o;
                o.file = narrow(name);
                o.game = settings_file::parse(text).gamePath;
                o.gameThere = o.game.empty() || programStillThere(o.game);
                others.push_back(o);
            } while (FindNextFileW(h, &d));
            FindClose(h);
        }
        const std::string from = profile::startFrom(f.path, others);
        if (!from.empty()) f.readFrom = games + widen(from);
    }
    return f;
}

Settings loadGameSettings(const GameFiles& f) {
    std::string text;
    readFile(f.readFrom, text, 64 * 1024);
    return settings_file::parse(text);
}

namespace {
// One lock for everything that reads a settings file, changes it and writes it back: the game's menu and
// the app. Where the lock cannot even be opened (another account made it), the write goes ahead as it did
// before there was a lock: a file is still replaced whole or not at all.
struct GamesLock {
    HANDLE h = nullptr;
    bool free = true;
    explicit GamesLock(DWORD waitMs) {
        h = CreateMutexW(nullptr, FALSE, L"Local\\PushFPSNative.games");
        if (!h) return;
        const DWORD w = WaitForSingleObject(h, waitMs);
        free = w == WAIT_OBJECT_0 || w == WAIT_ABANDONED;
        if (!free) {
            CloseHandle(h);
            h = nullptr;
        }
    }
    ~GamesLock() {
        if (!h) return;
        ReleaseMutex(h);
        CloseHandle(h);
    }
};
}  // namespace

std::wstring saveGameSettings(const std::wstring& exePath, const Settings& in, unsigned waitMs) {
    GamesLock lock(waitMs);
    if (!lock.free) return {};
    const GameFiles f = gameFiles(exePath);
    if (!f.keepAs.empty() && GetFileAttributesW(f.keepAs.c_str()) == INVALID_FILE_ATTRIBUTES) {
        // The plain file's former game is gone from its place. Its settings are kept under that game's own
        // name before this game's take their place; nothing is taken over that could not be kept.
        std::string was;
        if (!readFile(f.settings, was, 64 * 1024) || !writeFileAtomically(f.keepAs, was)) return {};
    }
    Settings s = in;
    s.gamePath = f.path;
    return writeFileAtomically(f.settings, settings_file::write(s)) ? f.settings : std::wstring();
}

const GameFiles& ownGameFiles() {
    static const GameFiles files = gameFiles(gameExePath());
    return files;
}

std::wstring logFile() { return ownGameFiles().log; }

bool readFile(const std::wstring& path, std::string& out, size_t maxBytes) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart >= 0 && size.QuadPart <= LONGLONG(maxBytes);
    if (ok) {
        out.resize(size_t(size.QuadPart));
        DWORD got = 0;
        ok = out.empty() || (ReadFile(f, out.data(), DWORD(out.size()), &got, nullptr) && got == out.size());
    }
    CloseHandle(f);
    return ok;
}

bool writeFileAtomically(const std::wstring& path, const std::string& data) {
    const std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(f, data.data(), DWORD(data.size()), &written, nullptr) && written == data.size();
    CloseHandle(f);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(tmp.c_str());            // the file it was for is held by something else: leave nothing behind
    return false;
}

bool sha256File(const std::wstring& path, std::string& sha256) {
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
    if (!ok || total != size.QuadPart) {
        SetLastError(ok ? ERROR_READ_FAULT : error);
        return false;
    }
    sha256 = sha.hex();
    return true;
}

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

std::wstring shownPath(const std::wstring& folder) {
    std::wstring path;
    if (!truePath(folder, path)) return {};
    if (path.compare(0, 8, L"\\\\?\\UNC\\") == 0) return {};
    if (path.compare(0, 4, L"\\\\?\\") != 0 || path.size() < 7 || path[5] != L':') return {};
    return path.substr(4);
}

}  // namespace pfn::paths
