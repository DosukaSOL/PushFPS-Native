// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The few functions PushFPS Native takes over (with MinHook, in place in Windows' own modules):
// swapchain creation, view creation and GetDesc for the back buffers it hands the game, and, while
// its menu is open, raw mouse input and cursor clipping. The other libraries' own functions are in
// src/front.
#pragma once
#include <windows.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <atomic>
#include <string>

namespace pfn::hooks {

// The first call decides whether PushFPS Native works in this program at all (the off switch, the
// program it was installed for, anti-cheat, Steam's record, the settings); every library's first
// call asks. MinHook is started when the answer is yes.
bool decide();
// An anti-cheat's module is loaded in this process right now (asked again every few seconds while the game
// runs: some are loaded late). `which` gets its name.
bool antiCheatLoaded(std::string& which);
// The game's own upscaler and frame generation, by the libraries the game has loaded (SessionReport.h has
// the names). Loaded says the game has it, not that it is switched on in the game's options.
void ownGraphicsLibraries(bool& dlss, bool& fsr, bool& xess, bool& frameGen);
// Called by the DXGI factory exports: decide(), then the swapchain hooks (once).
void onFactory();
// Some library's frames go through PushFPS Native (for the readout and the tests).
bool active();
void setActive();

// MinHook in place in a Windows module's function; logs and returns false when it fails.
bool hook(void* target, void* detour, void** original, const char* what);
void* vtableEntry(void* object, int index);
// A graphics driver's own module (in the driver store) made the call: its business, left alone.
bool calledByDriver(void* returnAddress);
// The calling thread is inside PushFPS Native's own work (Internal below).
bool internalCall();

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
