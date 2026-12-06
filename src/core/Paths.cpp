// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Paths.h"

#include <windows.h>
#include <shlobj.h>

#include <vector>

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

std::wstring logFile() { return dataFolder() + L"\\logs\\" + safeName(gameExeName()) + L".log"; }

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
