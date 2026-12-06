// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// PushFPS Native's one DLL stands in for whichever graphics library the game loads from its own folder:
// the app copies it there as dxgi.dll, d3d9.dll, d3d8.dll, opengl32.dll or vulkan-1.dll (Windows
// looks beside the program first for all five). The file name it was loaded under says which: that
// library's real file is loaded from System32 (or, if the user kept another mod, its renamed file
// <name>.chain.dll) and every call PushFPS Native does not handle itself jumps straight to it. The
// exports of the other four groups are there but unused.
//
// Nothing is loaded while this DLL itself is being loaded: Windows holds its loader lock then, and
// loading a library under it (a kept mod above all, whose own start-up is not ours to know) is what
// Microsoft's rules for DllMain forbid. The real library is found at the first call of any export
// instead (ensure()), on whichever thread makes it. No lock of PushFPS Native's own is held while Windows
// loads a library or looks a function up, so no thread can wait for this file while it holds the loader
// lock and another waits the other way round: two threads that make the first call together both do the
// (identical) work, and one result is kept.
#include "Proxy.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <string>

#include "../core/Log.h"
#include "../core/Paths.h"
#include "ExportList.h"

extern "C" {
// thunks_*: one entry an export. Each starts at "find it at the first call" (pfn_lazy_<index>, which calls
// pfn_resolve) and holds the real function once it is found.
extern void* g_pfnRealProcs[pfn::proxy::kExportCount];
// thunks_*: what a call gets when the real library has no such function.
extern void* g_pfnMissing[pfn::proxy::kExportCount];
void* __cdecl pfn_resolve(int index);
void __cdecl pfn_missing_called(int index);
}

namespace {

using pfn::proxy::kExportCount;
using pfn::proxy::kGroupCount;

HMODULE g_self = nullptr;

struct Loaded {
    int group = -1;                 // the library this file was loaded as; -1: none of the five
    HMODULE real = nullptr;         // where that group's calls go: System32's file or the kept mod
    HMODULE system = nullptr;       // System32's file of the group
    bool chained = false;
};
struct Resolved {
    Loaded l;
    void* procs[kExportCount] = {};
};

Loaded g_loaded;                                 // written once, under g_publish, before g_ready
std::atomic<bool> g_ready{false};
SRWLOCK g_publish = SRWLOCK_INIT;                // held only while the finished result is copied in: nothing is loaded under it
std::atomic<HMODULE> g_system[kGroupCount];      // System32's files, each loaded when first needed
// This thread is inside load(): a library it is loading (a kept mod) may call back into this file, and
// gets System32's own functions for the time being.
thread_local Loaded* t_loading = nullptr;

std::wstring systemPath(const wchar_t* file) {
    wchar_t sys[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::wstring(sys) + L"\\" + file;
}

std::wstring pathOf(HMODULE m) {
    std::wstring p(32768, L'\0');
    const DWORD n = GetModuleFileNameW(m, p.data(), DWORD(p.size()));
    p.resize(n);
    return p;
}

std::wstring folderOf(HMODULE m) {
    const std::wstring p = pathOf(m);
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? std::wstring(L".") : p.substr(0, s);
}

std::wstring lowerFileOf(HMODULE m) {
    const std::wstring p = pathOf(m);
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

// System32's own file of a group. Loaded without any lock of ours; when two threads get here together
// both ask Windows (which counts the second as one more reference to the same module).
HMODULE systemOf(int g) {
    if (g < 0 || g >= kGroupCount) return nullptr;
    HMODULE m = g_system[g].load(std::memory_order_acquire);
    if (m) return m;
    const std::wstring path = systemPath(pfn::proxy::kGroupFile[g]);
    m = path.empty() ? nullptr : LoadLibraryExW(path.c_str(), nullptr, 0);
    if (m) g_system[g].store(m, std::memory_order_release);
    return m;
}

const char* nameOrOrdinal(const pfn::proxy::Export& e) {
    return e.name ? e.name : reinterpret_cast<const char*>(uintptr_t(e.ordinal));
}

// Test mode only (PUSHFPS_NATIVE_TEST_DIR set): the names in PUSHFPS_NATIVE_TEST_MISSING, separated by
// commas, are treated as functions the real library does not have, so the build can check what a call
// to a missing function gets.
bool testMissing(const pfn::proxy::Export& e) {
    static const std::string list = [] {
        wchar_t dir[4] = {};
        char names[1024] = {};
        if (!GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_DIR", dir, 4) && GetLastError() == ERROR_ENVVAR_NOT_FOUND) return std::string();
        const DWORD n = GetEnvironmentVariableA("PUSHFPS_NATIVE_TEST_MISSING", names, sizeof names);
        return n > 0 && n < sizeof names ? "," + std::string(names) + "," : std::string();
    }();
    return e.name && !list.empty() && list.find("," + std::string(e.name) + ",") != std::string::npos;
}

void* procIn(const Loaded& l, int index, bool systemOnly) {
    const pfn::proxy::Export& e = pfn::proxy::kExports[index];
    FARPROC p = nullptr;
    if (int(e.group) == l.group && !testMissing(e)) {
        if (l.real && !systemOnly) p = GetProcAddress(l.real, nameOrOrdinal(e));
        if (!p && l.system) p = GetProcAddress(l.system, nameOrOrdinal(e));
    }
    return p ? reinterpret_cast<void*>(p) : g_pfnMissing[index];
}

// Which library this file is, and the real one behind it. `l` is filled in as it goes: a kept mod that
// calls back into this file while it is being loaded finds the group and System32's library there.
void load(Loaded& l) {
    const std::wstring me = lowerFileOf(g_self);
    for (int g = 0; g < kGroupCount; ++g)
        if (me == pfn::proxy::kGroupFile[g]) l.group = g;
    if (l.group < 0) return;
    l.system = systemOf(l.group);
    l.real = l.system;
    // A mod the user kept beside the game under <name>.chain.dll (the app renames it when
    // installing). It must not be PushFPS Native itself.
    const std::wstring chain = folderOf(g_self) + L"\\" + pfn::proxy::kGroupChain[l.group];
    if (GetFileAttributesW(chain.c_str()) != INVALID_FILE_ATTRIBUTES) {
        HMODULE c = LoadLibraryExW(chain.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (c && c != g_self && GetProcAddress(c, probeFor(l.group)) && !GetProcAddress(c, "PushFPSNativeVersion")) {
            l.real = c;
            l.chained = true;
        } else if (c && c != g_self) {
            FreeLibrary(c);
        }
    }
}

// The first call of any export, on any thread; later calls return at once.
void ensure() {
    if (g_ready.load(std::memory_order_acquire) || t_loading) return;
    Resolved r;
    t_loading = &r.l;
    load(r.l);
    for (int i = 0; i < kExportCount; ++i) r.procs[i] = procIn(r.l, i, false);
    // Never unloaded from here on: hooks and window procedures may point into this module until the
    // process ends. (A program that only loads and frees this file, calling nothing, lets it go.)
    HMODULE pin = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&g_ready), &pin);
    t_loading = nullptr;
    // Only memory is written under the lock: the first result is kept, a second thread's identical one dropped.
    AcquireSRWLockExclusive(&g_publish);
    if (!g_ready.load(std::memory_order_relaxed)) {
        g_loaded = r.l;
        for (int i = 0; i < kExportCount; ++i) InterlockedExchangePointer(&g_pfnRealProcs[i], r.procs[i]);
        g_ready.store(true, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&g_publish);
}

// The finished state, or this thread's own while it is still loading.
const Loaded& state() {
    if (!g_ready.load(std::memory_order_acquire)) {
        if (t_loading) return *t_loading;
        ensure();
    }
    return g_loaded;
}

}  // namespace

namespace pfn::proxy {

HMODULE self() { return g_self; }
void ensureLoaded() { ensure(); }
bool loading() { return t_loading != nullptr; }
int group() { return state().group; }
bool chained() { return state().chained; }
HMODULE realModule() { return state().real; }
const wchar_t* groupFile() {
    const int g = group();
    return g >= 0 ? kGroupFile[g] : L"(none)";
}

void* realProc(int index) {
    if (index < 0 || index >= kExportCount) return nullptr;
    if (!g_ready.load(std::memory_order_acquire)) {
        // Re-entered while this thread loads the real library or a kept mod: System32's own function.
        if (t_loading) return procIn(*t_loading, index, true);
        ensure();
    }
    return g_pfnRealProcs[index];
}

bool realProcPresent(int index) { return index >= 0 && index < kExportCount && realProc(index) != g_pfnMissing[index]; }

HMODULE systemModule(int g) { return systemOf(g); }
HMODULE systemDxgi() { return systemOf(kDxgi); }

}  // namespace pfn::proxy

extern "C" {

// Lets the app and a chained copy recognise this file as PushFPS Native.
const char* pfn_PushFPSNativeVersion() { return PFN_VERSION_STRING; }

// From an export's first call (thunks_*: pfn_lazy_<index>): the function the call goes on to.
void* __cdecl pfn_resolve(int index) {
    void* p = pfn::proxy::realProc(index);
    return p ? p : g_pfnMissing[0];
}

// The game called a function the real library does not have, and no answer in its own calling convention
// is known (exports.txt names the ones that have one). Windows refuses to start a program that imports
// such a function; here the program is stopped the same way, with the reason in the log.
void __cdecl pfn_missing_called(int index) {
    const pfn::proxy::Export& e = pfn::proxy::kExports[index >= 0 && index < kExportCount ? index : 0];
    char name[96];
    if (e.name) std::snprintf(name, sizeof name, "%s", e.name);
    else std::snprintf(name, sizeof name, "export number %u", unsigned(e.ordinal));
    pfn::log::open(pfn::paths::logFile());
    PFN_LOG("stopped: the game called %s, which %s on this PC does not have (or which could not be loaded). PushFPS Native cannot stand in "
            "for it: remove PushFPS Native from this game with its app.",
            name, pfn::paths::narrow(pfn::proxy::kGroupFile[e.group]).c_str());
    pfn::log::flush();
    OutputDebugStringA("PushFPS Native: the game called a function its graphics library does not have on this PC; see PushFPS Native's log.\n");
    TerminateProcess(GetCurrentProcess(), 0xC0000139u);       // STATUS_ENTRYPOINT_NOT_FOUND, as Windows reports a missing import
    for (;;) Sleep(1000);
}

// What a program may ask of the Vulkan loader before it has an instance, for a PC whose loader lacks the
// function (or has no loader at all): Vulkan 1.0, no extensions and no layers, and no instance to be had.
long WINAPI pfn_fallback_vkCreateInstance(const void*, const void*, void*) { return -9; }      // VK_ERROR_INCOMPATIBLE_DRIVER
long WINAPI pfn_fallback_vkEnumerateInstanceExtensionProperties(const char*, unsigned* count, void*) {
    if (count) *count = 0;
    return 0;
}
long WINAPI pfn_fallback_vkEnumerateInstanceLayerProperties(unsigned* count, void*) {
    if (count) *count = 0;
    return 0;
}
long WINAPI pfn_fallback_vkEnumerateInstanceVersion(unsigned* version) {
    if (version) *version = 1u << 22;        // VK_API_VERSION_1_0
    return 0;
}

}  // extern "C"

// Windows holds its loader lock here: nothing is loaded, nothing is started (see the top of this file).
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
