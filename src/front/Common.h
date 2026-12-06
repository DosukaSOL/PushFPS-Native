// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What the OpenGL and Vulkan fronts share: finding the graphics card and the format for a frame.
#pragma once
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <string>

#include "../engine/Engine.h"

namespace pfn::front {

// The graphics card showing the window (the one its monitor hangs on), or the first one.
LUID adapterForWindow(HWND hwnd);
// Whether a card with this LUID exists (a library may report a zero or stale one).
bool adapterExists(const LUID& luid);

// A Direct3D 11 device of PushFPS Native's own on the game's card, for a library that hands its
// frame over in a texture of that device (OpenGL through WGL_NV_DX_interop): it copies the texture
// into the engine's shared texture, ordered by the shared fences, like Direct3D 11's own game side.
class Copier11 {
public:
    bool init(const LUID& luid, Engine& engine, std::string& why);
    ID3D11Device* device() const { return device_.Get(); }
    bool copy(Engine& engine, ID3D11Texture2D* source, int slot, UINT64 waitFree, UINT64 signalReady);

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    Com<ID3D11Device> device_;
    Com<ID3D11Device5> device5_;
    Com<ID3D11DeviceContext> ctx_;
    Com<ID3D11DeviceContext4> ctx4_;
    Com<ID3D11Fence> ready_, free_;
    Com<ID3D11Texture2D> slots_[Engine::kSlots];
    unsigned slotsGeneration_ = ~0u;
};

}  // namespace pfn::front
