// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// PushFPS Native is loaded as the game's dxgi.dll (the file sits next to the game's executable, and
// Windows looks there first for dxgi.dll). It loads the real one from System32 (or, if the user kept
// another mod, its renamed file dxgi.chain.dll) and passes every call on; the factory functions are
// where PushFPS Native's own work starts.
#include <windows.h>
#include <dxgi1_6.h>

#include <string>

#include "../hooks/Hooks.h"
#include "ExportList.h"

extern "C" {
void* g_pfnRealProcs[pfn::proxy::kExportCount] = {};
}

namespace {

HMODULE g_self = nullptr;
HMODULE g_real = nullptr;          // what the calls go to: System32's dxgi.dll or the chained mod
HMODULE g_system = nullptr;        // always System32's dxgi.dll
bool g_chained = false;            // a dxgi.chain.dll took the calls

// For an export the real module lacks (an older Windows): a call returns "not implemented".
extern "C" HRESULT pfn_missing_export() { return E_NOTIMPL; }

std::wstring folderOf(HMODULE m) {
    std::wstring p(32768, L'\0');
    const DWORD n = GetModuleFileNameW(m, p.data(), DWORD(p.size()));
    p.resize(n);
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? std::wstring(L".") : p.substr(0, s);
}

void loadReal() {
    wchar_t sys[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    const std::wstring systemDxgi = std::wstring(sys) + L"\\dxgi.dll";
    g_system = LoadLibraryExW(systemDxgi.c_str(), nullptr, 0);
    g_real = g_system;
    // A mod the user kept beside the game under the name dxgi.chain.dll (the launcher renames it when
    // installing). It must not be PushFPS Native itself.
    const std::wstring chain = folderOf(g_self) + L"\\dxgi.chain.dll";
    if (GetFileAttributesW(chain.c_str()) != INVALID_FILE_ATTRIBUTES) {
        HMODULE c = LoadLibraryExW(chain.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (c && c != g_self && GetProcAddress(c, "CreateDXGIFactory1") && !GetProcAddress(c, "PushFPSNativeVersion")) { g_real = c; g_chained = true; }
        else if (c && c != g_self) FreeLibrary(c);
    }
    for (int i = 0; i < pfn::proxy::kExportCount; ++i) {
        FARPROC p = g_real ? GetProcAddress(g_real, pfn::proxy::kExports[i]) : nullptr;
        if (!p && g_system) p = GetProcAddress(g_system, pfn::proxy::kExports[i]);
        g_pfnRealProcs[i] = p ? reinterpret_cast<void*>(p) : reinterpret_cast<void*>(&pfn_missing_export);
    }
}

using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);
using CreateFactory2Fn = HRESULT(WINAPI*)(UINT, REFIID, void**);

}  // namespace

namespace pfn::proxy {
HMODULE systemDxgi() { return g_system; }
HMODULE self() { return g_self; }
bool chained() { return g_chained; }
}  // namespace pfn::proxy

extern "C" {

// Lets the launcher and a chained copy recognise this file as PushFPS Native.
const char* pfn_PushFPSNativeVersion() { return PFN_VERSION_STRING; }

HRESULT WINAPI pfn_CreateDXGIFactory(REFIID riid, void** factory) {
    pfn::hooks::onFactory();
    return reinterpret_cast<CreateFactoryFn>(g_pfnRealProcs[pfn::proxy::kIndexCreateDXGIFactory])(riid, factory);
}

HRESULT WINAPI pfn_CreateDXGIFactory1(REFIID riid, void** factory) {
    pfn::hooks::onFactory();
    return reinterpret_cast<CreateFactoryFn>(g_pfnRealProcs[pfn::proxy::kIndexCreateDXGIFactory1])(riid, factory);
}

HRESULT WINAPI pfn_CreateDXGIFactory2(UINT flags, REFIID riid, void** factory) {
    pfn::hooks::onFactory();
    return reinterpret_cast<CreateFactory2Fn>(g_pfnRealProcs[pfn::proxy::kIndexCreateDXGIFactory2])(flags, riid, factory);
}

}  // extern "C"

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = instance;
        DisableThreadLibraryCalls(instance);
        // Only the real module is loaded here; everything else waits for the game's first call.
        loadReal();
        // Never unloaded: hooks and window procedures may point into this module until the process ends.
        HMODULE pin = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&DllMain), &pin);
    }
    return TRUE;
}
