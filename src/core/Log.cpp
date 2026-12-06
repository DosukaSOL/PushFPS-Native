// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Log.h"

#include "Redact.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace pfn::log {
namespace {
std::mutex g_mutex;
HANDLE g_file = INVALID_HANDLE_VALUE;
LARGE_INTEGER g_start{};
LARGE_INTEGER g_freq{};
long g_lines = 0;
std::string g_profile;                 // the Windows user's own folder: never written (Redact.h)
constexpr long kMaxLines = 20000;      // a runaway message cannot fill the disk
}  // namespace

void open(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE) return;
    std::wstring old = path;
    const size_t dot = old.rfind(L".log");
    if (dot != std::wstring::npos) old.replace(dot, 4, L".old.log");
    MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
    g_file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    {
        wchar_t profile[MAX_PATH] = {};
        const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
        char narrow[MAX_PATH * 3] = {};
        if (n > 0 && n < MAX_PATH && WideCharToMultiByte(CP_UTF8, 0, profile, -1, narrow, sizeof narrow, nullptr, nullptr) > 0) g_profile = narrow;
    }
    QueryPerformanceFrequency(&g_freq);
    QueryPerformanceCounter(&g_start);
}

void write(const char* fmt, ...) {
    char body[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(body, sizeof body, fmt, args);
    va_end(args);
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const double s = g_freq.QuadPart ? double(now.QuadPart - g_start.QuadPart) / double(g_freq.QuadPart) : 0.0;
    char line[1100];
    std::lock_guard<std::mutex> lock(g_mutex);
    // The user's own folder is named %USERPROFILE%: its name is the user's name, and logs get sent to others.
    const int n = std::snprintf(line, sizeof line, "[%9.3f] %s\r\n", s, g_profile.empty() ? body : redact::withoutUserFolder(body, g_profile).c_str());
    if (g_file == INVALID_HANDLE_VALUE || g_lines >= kMaxLines || n <= 0) return;
    ++g_lines;
    DWORD written = 0;
    WriteFile(g_file, line, DWORD(n < int(sizeof line) ? n : int(sizeof line) - 1), &written, nullptr);
}

void flush() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE) FlushFileBuffers(g_file);
}

}  // namespace pfn::log
