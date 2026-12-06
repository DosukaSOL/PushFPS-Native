// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A check of the proxy itself, without a game. PushFPS Native's DLL lies beside this program under the
// names given (dxgi, d3d9, d3d8, opengl32, vulkan-1); PushFPS Native's own work is switched off
// (PUSHFPS_NATIVE_DISABLE=1), so every call must come back exactly as System32's own library answers it.
//   ProxyProbe <library>... [--threads N]   the first calls of every library are made by N threads at the
//                                           same moment, and every answer is compared with System32's
//   ProxyProbe <library> --missing          the functions named in PUSHFPS_NATIVE_TEST_MISSING are treated
//                                           by the DLL as missing: each must answer "not there" in its own
//                                           calling convention (the stack is checked in 32-bit)
//   ProxyProbe <library> --stopped <name>   calls a missing function that has no such answer: the DLL must
//                                           stop this program (exit code 0xC0000139), never return
#include <windows.h>
#include <psapi.h>
#include <unknwn.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

std::atomic<int> g_failures{0};
std::atomic<int> g_checks{0};
bool g_quiet = false;

void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failures;
    if (!ok || !g_quiet) std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
}

const GUID kIidFactory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
const GUID kIidUnknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

std::wstring folder() {
    wchar_t p[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
    std::wstring s = p;
    return s.substr(0, s.find_last_of(L"\\/"));
}

struct Library {
    std::string name;
    HMODULE ours = nullptr, system = nullptr;
    template <class F> F our(const char* n) const { return reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(ours, n))); }
    template <class F> F sys(const char* n) const { return system ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(system, n))) : nullptr; }
};

std::wstring fileOf(const Library& l) { return std::wstring(l.name.begin(), l.name.end()) + L".dll"; }

bool open(Library& l) {
    l.ours = LoadLibraryW((folder() + L"\\" + fileOf(l)).c_str());
    if (!l.ours || !GetProcAddress(l.ours, "PushFPSNativeVersion")) {
        std::printf("FAIL %s.dll beside this program is not PushFPS Native's\n", l.name.c_str());
        return false;
    }
    return true;
}

// Whether another file of the library's name (System32's own) is loaded in this program.
bool realOneLoaded(const Library& l) {
    HMODULE mods[1024];
    DWORD needed = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &needed)) return false;
    const std::wstring file = fileOf(l);
    for (DWORD k = 0; k < needed / sizeof(HMODULE) && k < 1024; ++k) {
        wchar_t name[MAX_PATH] = {};
        if (mods[k] != l.ours && K32GetModuleBaseNameW(GetCurrentProcess(), mods[k], name, MAX_PATH) && _wcsicmp(name, file.c_str()) == 0) return true;
    }
    return false;
}

void openSystem(Library& l) {
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    l.system = LoadLibraryW((std::wstring(sys) + L"\\" + fileOf(l)).c_str());
}

// Calls `fn` as the stdcall function it is, with `count` pointer-sized arguments, and returns what it
// answers. In 32-bit `moved` gets how far off the stack pointer was afterwards: the called function takes
// its own arguments off, and a fallback that takes off the wrong number of bytes is caught here. (In
// 64-bit the caller owns the stack and the first four arguments travel in registers.)
#if defined(_MSC_VER) && defined(_M_IX86)
__declspec(noinline) uintptr_t callStd(void* fn, const uintptr_t* args, int count, int* moved) {
    unsigned result = 0;
    int delta = 0;
    __asm {
        mov ebx, esp
        mov ecx, count
        mov edx, args
    next_argument:
        test ecx, ecx
        jz make_call
        dec ecx
        push dword ptr [edx + ecx * 4]
        jmp next_argument
    make_call:
        call fn
        mov ecx, ebx
        sub ecx, esp
        mov esp, ebx
        mov result, eax
        mov delta, ecx
    }
    *moved = delta;
    return result;
}
#else
uintptr_t callStd(void* fn, const uintptr_t* args, int count, int* moved) {
    uintptr_t a[4] = {};
    for (int k = 0; k < count && k < 4; ++k) a[k] = args[k];
    *moved = 0;
    return reinterpret_cast<uintptr_t(WINAPI*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t)>(fn)(a[0], a[1], a[2], a[3]);
}
#endif

// --- Every answer against System32's own ------------------------------------------------------------

void callsDxgi(const Library& l, int turn) {
    using Create1 = HRESULT(WINAPI*)(REFIID, void**);
    using Debug1 = HRESULT(WINAPI*)(UINT, REFIID, void**);
    for (int k = 0; k < 2; ++k) {
        if ((turn + k) % 2 == 0) {
            IUnknown* f = nullptr;
            const HRESULT hr = l.our<Create1>("CreateDXGIFactory1")(kIidFactory1, reinterpret_cast<void**>(&f));
            check(SUCCEEDED(hr) && f, "dxgi: CreateDXGIFactory1 gives a factory");
            if (f) f->Release();
        } else {
            IUnknown* a = nullptr;
            IUnknown* b = nullptr;
            const HRESULT ours = l.our<Debug1>("DXGIGetDebugInterface1")(0, kIidUnknown, reinterpret_cast<void**>(&a));
            const HRESULT sys = l.sys<Debug1>("DXGIGetDebugInterface1")(0, kIidUnknown, reinterpret_cast<void**>(&b));
            // PushFPS Native can answer this call in three ways only: with what Windows' function returns
            // (it passes the call on), with its own "not there" (E_NOTIMPL, when it found no function to pass
            // on to), or by stopping the program. Windows' function itself answers differently from one call
            // to the next while its debug library is being looked for from several threads at once (on the
            // build machine, about once in two hundred starts: 0x887A002D "component missing" for the first
            // call and success for the one right after it). So a difference is PushFPS Native's doing only
            // when its answer is its own "not there".
            const bool passedOn = ours == sys || ours != E_NOTIMPL;
            if (ours != sys) std::printf("%s dxgi: DXGIGetDebugInterface1 gave 0x%08lX through PushFPS Native and 0x%08lX from System32 directly\n", passedOn ? "NOTE" : "FAIL", static_cast<unsigned long>(ours), static_cast<unsigned long>(sys));
            check(passedOn, "dxgi: DXGIGetDebugInterface1 is passed on to System32's");
            if (a) a->Release();
            if (b) b->Release();
        }
    }
}

void callsD3d9(const Library& l, int turn) {
    using Status = DWORD(WINAPI*)();
    using Repeat = BOOL(WINAPI*)();
    using Create = IUnknown*(WINAPI*)(UINT);
    for (int k = 0; k < 3; ++k) {
        switch ((turn + k) % 3) {
        case 0: check(l.our<Status>("D3DPERF_GetStatus")() == l.sys<Status>("D3DPERF_GetStatus")(), "d3d9: D3DPERF_GetStatus answers as System32's"); break;
        case 1:
            check(l.our<Repeat>("D3DPERF_QueryRepeatFrame")() == l.sys<Repeat>("D3DPERF_QueryRepeatFrame")(), "d3d9: D3DPERF_QueryRepeatFrame answers as System32's");
            break;
        default: {
            IUnknown* a = l.our<Create>("Direct3DCreate9")(32);
            IUnknown* b = l.sys<Create>("Direct3DCreate9")(32);
            check((a != nullptr) == (b != nullptr), "d3d9: Direct3DCreate9 answers as System32's");
            if (a) a->Release();
            if (b) b->Release();
        }
        }
    }
}

void callsD3d8(const Library& l, int) {
    using Create = IUnknown*(WINAPI*)(UINT);
    auto sys = l.sys<Create>("Direct3DCreate8");
    IUnknown* a = l.our<Create>("Direct3DCreate8")(220);
    IUnknown* b = sys ? sys(220) : nullptr;
    check((a != nullptr) == (b != nullptr), "d3d8: Direct3DCreate8 answers as System32's");
    if (a) a->Release();
    if (b) b->Release();
}

void callsOpenGL(const Library& l, int turn) {
    using Context = HGLRC(WINAPI*)();
    using Dc = HDC(WINAPI*)();
    using Error = unsigned(WINAPI*)();
    using Proc = PROC(WINAPI*)(LPCSTR);
    for (int k = 0; k < 4; ++k) {
        switch ((turn + k) % 4) {
        case 0: check(l.our<Context>("wglGetCurrentContext")() == l.sys<Context>("wglGetCurrentContext")(), "opengl32: wglGetCurrentContext answers as System32's"); break;
        case 1: check(l.our<Dc>("wglGetCurrentDC")() == l.sys<Dc>("wglGetCurrentDC")(), "opengl32: wglGetCurrentDC answers as System32's"); break;
        case 2: check(l.our<Error>("glGetError")() == l.sys<Error>("glGetError")(), "opengl32: glGetError answers as System32's"); break;
        default:
            check(l.our<Proc>("wglGetProcAddress")("wglSwapIntervalEXT") == l.sys<Proc>("wglGetProcAddress")("wglSwapIntervalEXT"),
                  "opengl32: wglGetProcAddress answers as System32's (no context: nothing)");
        }
    }
}

void callsVulkan(const Library& l, int turn) {
    using Version = long(WINAPI*)(unsigned*);
    using Extensions = long(WINAPI*)(const char*, unsigned*, void*);
    for (int k = 0; k < 2; ++k) {
        if ((turn + k) % 2 == 0) {
            unsigned a = 0, b = 1u << 22;
            const long ra = l.our<Version>("vkEnumerateInstanceVersion")(&a);
            auto sys = l.sys<Version>("vkEnumerateInstanceVersion");
            const long rb = sys ? sys(&b) : 0;
            check(ra == rb && a == b, "vulkan-1: vkEnumerateInstanceVersion answers as System32's (Vulkan 1.0 where there is none)");
        } else {
            unsigned a = 7, b = 0;
            const long ra = l.our<Extensions>("vkEnumerateInstanceExtensionProperties")(nullptr, &a, nullptr);
            auto sys = l.sys<Extensions>("vkEnumerateInstanceExtensionProperties");
            const long rb = sys ? sys(nullptr, &b, nullptr) : 0;
            check(ra == rb && a == b, "vulkan-1: vkEnumerateInstanceExtensionProperties answers as System32's");
        }
    }
}

void calls(const Library& l, int turn) {
    if (l.name == "dxgi") callsDxgi(l, turn);
    else if (l.name == "d3d9") callsD3d9(l, turn);
    else if (l.name == "d3d8") callsD3d8(l, turn);
    else if (l.name == "opengl32") callsOpenGL(l, turn);
    else if (l.name == "vulkan-1") callsVulkan(l, turn);
}

// --- A function the real library "does not have" ---------------------------------------------------

void missing(const Library& l, const std::string& name) {
    const std::string what = l.name + ": missing " + name + " answers \"not there\" in its own convention";
    const std::string stack = l.name + ": missing " + name + " leaves the stack as it found it";
    void* p = reinterpret_cast<void*>(GetProcAddress(l.ours, name.c_str()));
    if (!p) { check(false, (name + " is exported").c_str()); return; }
    void* out = reinterpret_cast<void*>(uintptr_t(1));       // must come back untouched or cleared, never filled
    unsigned number = 7;
    // A create info with nothing in it but its type: enough for a loader, and never read here.
    struct Info { unsigned type; const void* next; unsigned flags; const void* app; unsigned layers; const void* layerNames; unsigned exts; const void* extNames; } info{};
    info.type = 1;
    const uintptr_t U = uintptr_t(&kIidUnknown), F = uintptr_t(&kIidFactory1), O = uintptr_t(&out), N = uintptr_t(&number);
    struct Case { const char* name; int count; uintptr_t args[4]; int kind; };      // kind 0: E_NOTIMPL, 1: 0 or null, 2: Vulkan (below)
    const Case cases[] = {
        {"DXGIGetDebugInterface1", 3, {0, U, O}, 0},
        {"DXGIDeclareAdapterRemovalSupport", 0, {}, 0},
        {"DXGIDisableVBlankVirtualization", 0, {}, 0},
        {"CreateDXGIFactory", 2, {F, O}, 0},
        {"CreateDXGIFactory1", 2, {F, O}, 0},
        {"CreateDXGIFactory2", 3, {0, F, O}, 0},
        {"Direct3DCreate9On12", 3, {32, 0, 0}, 1},
        {"Direct3DCreate9On12Ex", 4, {32, 0, 0, O}, 0},
        {"D3DPERF_GetStatus", 0, {}, 1},
        {"D3DPERF_QueryRepeatFrame", 0, {}, 1},
        {"D3DPERF_EndEvent", 0, {}, 1},
        {"D3DPERF_BeginEvent", 2, {0, uintptr_t(L"probe")}, 1},
        {"D3DPERF_SetMarker", 2, {0, uintptr_t(L"probe")}, 1},
        {"D3DPERF_SetRegion", 2, {0, uintptr_t(L"probe")}, 1},
        {"D3DPERF_SetOptions", 1, {0}, 1},
        {"Direct3DCreate9", 1, {32}, 1},
        {"Direct3DCreate9Ex", 2, {32, O}, 0},
        {"Direct3DCreate8", 1, {220}, 1},
        {"vkEnumerateInstanceVersion", 1, {N}, 2},
        {"vkEnumerateInstanceExtensionProperties", 3, {0, N, 0}, 2},
        {"vkEnumerateInstanceLayerProperties", 2, {N, 0}, 2},
        {"vkCreateInstance", 3, {uintptr_t(&info), 0, O}, 2},
        {"vkGetInstanceProcAddr", 2, {0, uintptr_t("vkCreateInstance")}, 1},
        {"vkGetDeviceProcAddr", 2, {0, uintptr_t("vkCreateInstance")}, 1},
    };
    for (const Case& c : cases) {
        if (name != c.name) continue;
        int moved = 0;
        const uintptr_t r = callStd(p, c.args, c.count, &moved);
        bool ok = false;
        if (c.kind == 0) ok = unsigned(r) == 0x80004001u;
        else if (c.kind == 1) ok = r == 0;
        else if (name == "vkEnumerateInstanceVersion") ok = int(r) == 0 && number == (1u << 22);                 // Vulkan 1.0
        else if (name == "vkCreateInstance") ok = int(r) == -9;                                                  // VK_ERROR_INCOMPATIBLE_DRIVER
        else ok = int(r) == 0 && number == 0;                                                                    // nothing to list
        check(ok, what.c_str());
        check(moved == 0, stack.c_str());
        return;
    }
    check(false, ("this program has no check for " + name).c_str());
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<Library> libraries;
    int threads = 16;
    bool missingMode = false;
    std::string stopped;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--missing") missingMode = true;
        else if (a == "--stopped" && i + 1 < argc) stopped = argv[++i];
        else if (a == "--quiet") g_quiet = true;
        else libraries.push_back({a});
    }
    if (libraries.empty()) { std::printf("usage: ProxyProbe <dxgi|d3d9|d3d8|opengl32|vulkan-1>... [--threads N] [--missing] [--stopped <name>] [--quiet]\n"); return 2; }
    SetEnvironmentVariableW(L"PUSHFPS_NATIVE_DISABLE", L"1");
    for (Library& l : libraries)
        if (!open(l)) return 1;
    // PushFPS Native's DLL is loaded and nothing has been called yet: it must not have loaded the real
    // library (Windows held its loader lock while it was being loaded).
    for (const Library& l : libraries) check(!realOneLoaded(l), (l.name + ": nothing was loaded while PushFPS Native's DLL itself was").c_str());
    for (Library& l : libraries) openSystem(l);

    if (!stopped.empty()) {
        void* p = reinterpret_cast<void*>(GetProcAddress(libraries[0].ours, stopped.c_str()));
        if (!p) { std::printf("FAIL %s is not exported\n", stopped.c_str()); return 1; }
        std::fflush(stdout);
        reinterpret_cast<void(WINAPI*)()>(p)();
        std::printf("FAIL the call of the missing %s came back\n", stopped.c_str());
        return 1;
    }
    if (missingMode) {
        char names[1024] = {};
        GetEnvironmentVariableA("PUSHFPS_NATIVE_TEST_MISSING", names, sizeof names);
        std::string list = names;
        size_t at = 0;
        int count = 0;
        while (at <= list.size()) {
            const size_t comma = list.find(',', at);
            const std::string name = list.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
            if (!name.empty()) { missing(libraries[0], name); ++count; }
            if (comma == std::string::npos) break;
            at = comma + 1;
        }
        check(count > 0, "PUSHFPS_NATIVE_TEST_MISSING names at least one function");
        std::printf(g_failures ? "%d FAILED\n" : "all passed (%d checks)\n", g_failures ? g_failures.load() : g_checks.load());
        return g_failures ? 1 : 0;
    }

    // Every thread waits at the same gate, so the first calls of every library arrive together.
    HANDLE gate = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            WaitForSingleObject(gate, INFINITE);
            for (size_t k = 0; k < libraries.size(); ++k) calls(libraries[(k + size_t(t)) % libraries.size()], t);
        });
    Sleep(50);
    SetEvent(gate);
    for (std::thread& t : pool) t.join();
    CloseHandle(gate);
    // And once more, in order, now that everything is found.
    for (const Library& l : libraries) calls(l, 0);
    if (g_failures) std::printf("%d FAILED of %d checks\n", g_failures.load(), g_checks.load());
    else if (!g_quiet) std::printf("all passed (%d checks, %d threads)\n", g_checks.load(), threads);
    return g_failures ? 1 : 0;
}
