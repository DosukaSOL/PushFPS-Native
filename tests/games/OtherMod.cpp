// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// Stands in for another mod's dxgi.dll (ReShade, for example) in the tests: it passes the factory
// functions on to Windows' own dxgi.dll, as such a mod does, and nothing else.
#include <windows.h>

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

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
