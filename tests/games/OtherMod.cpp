// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// Stands in for another mod's dxgi.dll (ReShade, for example) in the tests: it passes the factory
// functions on to Windows' own dxgi.dll, as such a mod does, and nothing else.
//
// With OTHERMOD_CALL_BACK=1 it also behaves badly, as some mods do: while Windows is still loading it, it
// calls the dxgi.dll that is beside it (PushFPS Native, which is loading it at that very moment), both a
// function PushFPS Native passes on and one it writes itself, and notes what came back in
// othermod-callback.txt. PushFPS Native must answer with Windows' own functions and must not hang.
#include <windows.h>
#include <unknwn.h>

#include <string>

namespace {
HMODULE realDxgi() {
    static HMODULE m = [] {
        wchar_t sys[MAX_PATH] = {};
        GetSystemDirectoryW(sys, MAX_PATH);
        return LoadLibraryW((std::wstring(sys) + L"\\dxgi.dll").c_str());
    }();
    return m;
}
template <class F> F real(const char* name) { return reinterpret_cast<F>(GetProcAddress(realDxgi(), name)); }
}  // namespace

extern "C" HRESULT WINAPI other_CreateDXGIFactory(REFIID riid, void** f) {
    return real<HRESULT(WINAPI*)(REFIID, void**)>("CreateDXGIFactory")(riid, f);
}
extern "C" HRESULT WINAPI other_CreateDXGIFactory1(REFIID riid, void** f) {
    return real<HRESULT(WINAPI*)(REFIID, void**)>("CreateDXGIFactory1")(riid, f);
}
extern "C" HRESULT WINAPI other_CreateDXGIFactory2(UINT flags, REFIID riid, void** f) {
    return real<HRESULT(WINAPI*)(UINT, REFIID, void**)>("CreateDXGIFactory2")(flags, riid, f);
}

namespace {
void callBack(HINSTANCE self) {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(self, path, MAX_PATH * 2);
    std::wstring folder = path;
    folder = folder.substr(0, folder.find_last_of(L"\\/"));
    HMODULE beside = GetModuleHandleW((folder + L"\\dxgi.dll").c_str());
    char text[512] = "the dxgi.dll beside this mod is not loaded\r\n";
    if (beside && beside != self) {
        const GUID unknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
        const GUID factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
        auto debug = reinterpret_cast<HRESULT(WINAPI*)(UINT, REFIID, void**)>(reinterpret_cast<void*>(GetProcAddress(beside, "DXGIGetDebugInterface1")));
        auto create = reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(reinterpret_cast<void*>(GetProcAddress(beside, "CreateDXGIFactory1")));
        auto sysDebug = real<HRESULT(WINAPI*)(UINT, REFIID, void**)>("DXGIGetDebugInterface1");
        auto sysCreate = real<HRESULT(WINAPI*)(REFIID, void**)>("CreateDXGIFactory1");
        IUnknown* a = nullptr;
        IUnknown* b = nullptr;
        IUnknown* f = nullptr;
        IUnknown* g = nullptr;
        const HRESULT passedOn = debug ? debug(0, unknown, reinterpret_cast<void**>(&a)) : E_POINTER;
        const HRESULT windows = sysDebug ? sysDebug(0, unknown, reinterpret_cast<void**>(&b)) : E_POINTER;
        // Windows itself may refuse to make a factory while a DLL is still being loaded: what counts is that
        // the call comes back, and with Windows' own answer.
        const HRESULT made = create ? create(factory1, reinterpret_cast<void**>(&f)) : E_POINTER;
        const HRESULT windowsMade = sysCreate ? sysCreate(factory1, reinterpret_cast<void**>(&g)) : E_POINTER;
        wsprintfA(text, "passed on: %s\r\nfactory: %s (0x%08X, Windows' own 0x%08X)\r\n", passedOn == windows ? "as Windows answers" : "DIFFERENT",
                  made == windowsMade && (f != nullptr) == (g != nullptr) ? "as Windows answers" : "DIFFERENT", unsigned(made), unsigned(windowsMade));
        if (a) a->Release();
        if (b) b->Release();
        if (f) f->Release();
        if (g) g->Release();
    }
    HANDLE h = CreateFileW((folder + L"\\othermod-callback.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD n = 0;
        WriteFile(h, text, DWORD(lstrlenA(text)), &n, nullptr);
        CloseHandle(h);
    }
}
}  // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    wchar_t on[4] = {};
    if (reason == DLL_PROCESS_ATTACH && GetEnvironmentVariableW(L"OTHERMOD_CALL_BACK", on, 4) && on[0] == L'1') callBack(self);
    return TRUE;
}
