// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Windows' Direct3D 9 on 12 interface (d3d9on12.h of the Windows SDK, Windows 10 2004 and newer),
// declared here so the DLL builds with any SDK. D3D9On12 is part of Windows' own d3d9.dll: a Direct3D
// 9 device running on Direct3D 12, whose resources can be lent out as Direct3D 12 resources.
#pragma once
#include <d3d9.h>
#include <d3d12.h>

namespace pfn::d3d9on12 {

constexpr UINT kMaxQueues = 2;

struct Args {                      // D3D9ON12_ARGS
    BOOL Enable9On12;
    IUnknown* pD3D12Device;        // null: D3D9On12 makes its own on the adapter the game chooses
    IUnknown* ppD3D12Queues[kMaxQueues];
    UINT NumQueues;
    UINT NodeMask;
};

using Create9On12Fn = IDirect3D9*(WINAPI*)(UINT sdkVersion, Args* overrides, UINT overrideCount);
using Create9On12ExFn = HRESULT(WINAPI*)(UINT sdkVersion, Args* overrides, UINT overrideCount, IDirect3D9Ex** out);

// IID_IDirect3DDevice9On12 {e7fda234-b589-4049-940d-8878977531c8}
inline constexpr GUID kIidDevice9On12 = {0xe7fda234, 0xb589, 0x4049, {0x94, 0x0d, 0x88, 0x78, 0x97, 0x75, 0x31, 0xc8}};

struct Device9On12 : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetD3D12Device(REFIID riid, void** device) = 0;
    // The resource behind a Direct3D 9 one, checked out to `queue` (which gets waits for the work
    // still pending on it); it is in the COMMON state.
    virtual HRESULT STDMETHODCALLTYPE UnwrapUnderlyingResource(IDirect3DResource9* resource, ID3D12CommandQueue* queue, REFIID riid, void** out) = 0;
    // Checks it back in: D3D9On12 waits for the fences to reach their values before it uses it again.
    virtual HRESULT STDMETHODCALLTYPE ReturnUnderlyingResource(IDirect3DResource9* resource, UINT syncCount, UINT64* signalValues, ID3D12Fence** fences) = 0;
};

}  // namespace pfn::d3d9on12
