// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The few functions PushFPS Native takes over (with MinHook, in place in Windows' own modules):
// swapchain creation, view creation and GetDesc for the back buffers it hands the game, and, while
// its menu is open, raw mouse input and cursor clipping.
#pragma once
#include <windows.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <atomic>

namespace pfn::hooks {

// Called by the factory exports. The first call decides whether PushFPS Native works in this game
// at all (anti-cheat, the off switch, the settings) and installs the swapchain hooks if so.
void onFactory();
bool active();

// While set on a thread, the hooks pass every call straight on (PushFPS Native's own objects).
struct Internal {
    Internal();
    ~Internal();
    Internal(const Internal&) = delete;
    Internal& operator=(const Internal&) = delete;
};

// PushFPS Native's own swapchain, made without passing through its own hook.
HRESULT createSwapChainForHwnd(IDXGIFactory2* factory, IUnknown* device, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* desc,
                               const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* output, IDXGISwapChain1** out);

// Back buffers made typeless (so the game may view them as sRGB, as it may a real swapchain buffer):
// views asked for without a description get the typed format, and GetDesc reports it.
void hookD3D11Views(ID3D11Device* device);
void hookD3D12Views(ID3D12Device* device);
void registerTypeless(const void* resource, DXGI_FORMAT typed);
void unregisterTypeless(const void* resource);

// Input while the menu is open.
void hookInput();
extern std::atomic<bool> g_menuOpen;

}  // namespace pfn::hooks
