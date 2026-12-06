// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// As dxgi.dll: the three factory functions are where PushFPS Native's work starts (Direct3D 10, 11
// and 12 all make their swapchains through a DXGI factory). Everything else jumps to the real file.
#include <windows.h>
#include <dxgi1_6.h>

#include "../hooks/Hooks.h"
#include "../proxy/ExportList.h"
#include "../proxy/Proxy.h"

namespace {
using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);
using CreateFactory2Fn = HRESULT(WINAPI*)(UINT, REFIID, void**);
namespace ix = pfn::proxy::index;
}  // namespace

extern "C" {

HRESULT WINAPI pfn_CreateDXGIFactory(REFIID riid, void** factory) {
    pfn::hooks::onFactory();
    return reinterpret_cast<CreateFactoryFn>(pfn::proxy::realProc(ix::CreateDXGIFactory))(riid, factory);
}

HRESULT WINAPI pfn_CreateDXGIFactory1(REFIID riid, void** factory) {
    pfn::hooks::onFactory();
    return reinterpret_cast<CreateFactoryFn>(pfn::proxy::realProc(ix::CreateDXGIFactory1))(riid, factory);
}

HRESULT WINAPI pfn_CreateDXGIFactory2(UINT flags, REFIID riid, void** factory) {
    pfn::hooks::onFactory();
    return reinterpret_cast<CreateFactory2Fn>(pfn::proxy::realProc(ix::CreateDXGIFactory2))(flags, riid, factory);
}

}  // extern "C"
