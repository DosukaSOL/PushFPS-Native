// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The swapchain the game gets: an IDXGISwapChain4 of PushFPS Native's whose back buffers are textures
// on the game's own device. Present hands the finished frame to the engine; everything else answers
// as a real swapchain would. Returns S_FALSE (the game then gets a real swapchain, untouched) whenever
// PushFPS Native cannot handle the request: an unusual format, stereo, GDI, a missing feature.
#pragma once
#include <dxgi1_6.h>

namespace pfn {

HRESULT createSwapChainProxy(IUnknown* factory, IUnknown* device, HWND hwnd, DXGI_SWAP_CHAIN_DESC1& desc,
                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC& fullscreen, IDXGIOutput* output, IDXGISwapChain1** out);

}  // namespace pfn
