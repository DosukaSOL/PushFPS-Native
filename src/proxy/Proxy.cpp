// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// PushFPS Native's one DLL stands in for whichever graphics library the game loads from its own folder:
// the app copies it there as dxgi.dll, d3d9.dll, d3d8.dll, opengl32.dll or vulkan-1.dll (Windows
// looks beside the program first for all five). The file name it was loaded under says which: that
// library's real file is loaded from System32 (or, if the user kept another mod, its renamed file
// <name>.chain.dll) and every call PushFPS Native does not handle itself jumps straight to it. The
// exports of the other four groups are there but unused.
#include "Proxy.h"

#include <windows.h>

#include <mutex>
#include <string>

#include "ExportList.h"

extern "C" {
void* g_pfnRealProcs[pfn::proxy::kExportCount] = {};
}

namespace {

HMODULE g_self = nullptr;
int g_group = -1;                               // the library this file was loaded as; -1: none of them
HMODULE g_real = nullptr;                       // where that group's calls go: System32's file or the chained mod
HMODULE g_system[pfn::proxy::kGroupCount] = {}; // System32's files, loaded when first needed
bool g_chained = false;
std::mutex g_systemMutex;

// For an export the real library lacks (an older Windows): a call returns "not implemented".
extern "C" long pfn_missing_export() { return long(0x80004001L); }

std::wstring systemPath(const wchar_t* file) {
    wchar_t sys[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::wstring(sys) + L"\\" + file;
}

std::wstring folderOf(HMODULE m) {
    std::wstring p(32768, L'\0');
    const DWORD n = GetModuleFileNameW(m, p.data(), DWORD(p.size()));
    p.resize(n);
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? std::wstring(L".") : p.substr(0, s);
}

std::wstring lowerFileOf(HMODULE m) {
    std::wstring p(32768, L'\0');
    const DWORD n = GetModuleFileNameW(m, p.data(), DWORD(p.size()));
    p.resize(n);
    const size_t s = p.find_last_of(L"\\/");
    std::wstring f = s == std::wstring::npos ? p : p.substr(s + 1);
    for (wchar_t& c : f) c = wchar_t(towlower(c));
    return f;
}

// A name every real file of the group exports: a chained mod without it is not that library.
const char* probeFor(int group) {
    switch (group) {
    case pfn::proxy::kDxgi: return "CreateDXGIFactory1";
    case pfn::proxy::kD3d9: return "Direct3DCreate9";
    case pfn::proxy::kD3d8: return "Direct3DCreate8";
    case pfn::proxy::kOpenGL: return "wglSwapBuffers";
    case pfn::proxy::kVulkan: return "vkGetInstanceProcAddr";
    default: return "";
    }
}

void loadReal() {
    const std::wstring me = lowerFileOf(g_self);
    for (int g = 0; g < pfn::proxy::kGroupCount; ++g)
        if (me == pfn::proxy::kGroupFile[g]) g_group = g;
    if (g_group >= 0) {
        g_system[g_group] = LoadLibraryExW(systemPath(pfn::proxy::kGroupFile[g_group]).c_str(), nullptr, 0);
        g_real = g_system[g_group];
        // A mod the user kept beside the game under <name>.chain.dll (the app renames it when
        // installing). It must not be PushFPS Native itself.
        const std::wstring chain = folderOf(g_self) + L"\\" + pfn::proxy::kGroupChain[g_group];
        if (GetFileAttributesW(chain.c_str()) != INVALID_FILE_ATTRIBUTES) {
            HMODULE c = LoadLibraryExW(chain.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
            if (c && c != g_self && GetProcAddress(c, probeFor(g_group)) && !GetProcAddress(c, "PushFPSNativeVersion")) {
                g_real = c;
                g_chained = true;
            } else if (c && c != g_self) {
                FreeLibrary(c);
            }
        }
    }
    for (int i = 0; i < pfn::proxy::kExportCount; ++i) {
        const pfn::proxy::Export& e = pfn::proxy::kExports[i];
        FARPROC p = nullptr;
        if (int(e.group) == g_group) {
            const char* what = e.name ? e.name : reinterpret_cast<const char*>(uintptr_t(e.ordinal));
            if (g_real) p = GetProcAddress(g_real, what);
            if (!p && g_system[g_group]) p = GetProcAddress(g_system[g_group], what);
        }
        g_pfnRealProcs[i] = p ? reinterpret_cast<void*>(p) : reinterpret_cast<void*>(&pfn_missing_export);
    }
}

}  // namespace

namespace pfn::proxy {

HMODULE self() { return g_self; }
int group() { return g_group; }
bool chained() { return g_chained; }
HMODULE realModule() { return g_real; }
const wchar_t* groupFile() { return g_group >= 0 ? kGroupFile[g_group] : L"(none)"; }
void* realProc(int index) { return g_pfnRealProcs[index]; }
bool realProcPresent(int index) { return g_pfnRealProcs[index] != reinterpret_cast<void*>(&pfn_missing_export); }

HMODULE systemModule(int g) {
    if (g < 0 || g >= kGroupCount) return nullptr;
    std::lock_guard<std::mutex> lock(g_systemMutex);
    if (!g_system[g]) g_system[g] = LoadLibraryExW(systemPath(kGroupFile[g]).c_str(), nullptr, 0);
    return g_system[g];
}

HMODULE systemDxgi() { return systemModule(kDxgi); }

}  // namespace pfn::proxy

extern "C" {

// Lets the app and a chained copy recognise this file as PushFPS Native.
const char* pfn_PushFPSNativeVersion() { return PFN_VERSION_STRING; }

}  // extern "C"

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = instance;
        DisableThreadLibraryCalls(instance);
        // Only the real library is loaded here; everything else waits for the game's first call.
        loadReal();
        // Never unloaded: hooks and window procedures may point into this module until the process ends.
        HMODULE pin = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&DllMain), &pin);
    }
    return TRUE;
}
