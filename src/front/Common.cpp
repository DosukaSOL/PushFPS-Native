// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Common.h"

#include <wrl/client.h>

#include "../core/Log.h"
#include "../hooks/Hooks.h"
#include "../proxy/Proxy.h"

using Microsoft::WRL::ComPtr;

namespace pfn::front {
namespace {

ComPtr<IDXGIFactory1> factory() {
    ComPtr<IDXGIFactory1> f;
    HMODULE sys = proxy::systemDxgi();
    auto create1 = sys ? reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(GetProcAddress(sys, "CreateDXGIFactory1")) : nullptr;
    if (create1) create1(IID_PPV_ARGS(&f));
    return f;
}

}  // namespace

LUID adapterForWindow(HWND hwnd) {
    LUID first{};
    ComPtr<IDXGIFactory1> f = factory();
    if (!f) return first;
    const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; SUCCEEDED(f->EnumAdapters1(i, &a)); ++i, a.Reset()) {
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        if (i == 0) first = d.AdapterLuid;
        ComPtr<IDXGIOutput> o;
        for (UINT k = 0; SUCCEEDED(a->EnumOutputs(k, &o)); ++k, o.Reset()) {
            DXGI_OUTPUT_DESC od{};
            if (SUCCEEDED(o->GetDesc(&od)) && od.Monitor == monitor) return d.AdapterLuid;
        }
    }
    return first;
}

bool adapterExists(const LUID& luid) {
    if (luid.LowPart == 0 && luid.HighPart == 0) return false;
    ComPtr<IDXGIFactory1> f = factory();
    ComPtr<IDXGIFactory4> f4;
    ComPtr<IDXGIAdapter1> a;
    return f && SUCCEEDED(f.As(&f4)) && SUCCEEDED(f4->EnumAdapterByLuid(luid, IID_PPV_ARGS(&a)));
}

bool Copier11::init(const LUID& luid, Engine& engine, std::string& why) {
    ComPtr<IDXGIFactory1> f = factory();
    ComPtr<IDXGIFactory4> f4;
    ComPtr<IDXGIAdapter1> adapter;
    if (!f || FAILED(f.As(&f4)) || FAILED(f4->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)))) { why = "the graphics card"; return false; }
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    {
        hooks::Internal guard;
        if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &device_, nullptr, &ctx_)) &&
            FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels + 1, 1, D3D11_SDK_VERSION, &device_, nullptr, &ctx_))) {
            why = "a Direct3D 11 device for the copies";
            return false;
        }
    }
    if (FAILED(device_.As(&device5_)) || FAILED(ctx_.As(&ctx4_))) { why = "Direct3D 11.4"; return false; }
    if (FAILED(device5_->OpenSharedFence(engine.readyFenceHandle(), IID_PPV_ARGS(&ready_))) ||
        FAILED(device5_->OpenSharedFence(engine.freeFenceHandle(), IID_PPV_ARGS(&free_)))) {
        why = "the shared fences";
        return false;
    }
    return true;
}

bool Copier11::copy(Engine& engine, ID3D11Texture2D* source, int slot, UINT64 waitFree, UINT64 signalReady) {
    if (slotsGeneration_ != engine.generation()) {
        ComPtr<ID3D11Device1> d1;
        if (FAILED(device_.As(&d1))) return false;
        for (int i = 0; i < Engine::kSlots; ++i) {
            slots_[i].Reset();
            if (FAILED(d1->OpenSharedResource1(engine.slotHandle(i), IID_PPV_ARGS(&slots_[i])))) {
                PFN_LOG("shared texture %d could not be opened", i);
                return false;
            }
        }
        slotsGeneration_ = engine.generation();
    }
    ctx4_->Wait(free_.Get(), waitFree);
    ctx_->CopyResource(slots_[slot].Get(), source);
    ctx4_->Signal(ready_.Get(), signalReady);
    ctx_->Flush();
    return true;
}

}  // namespace pfn::front
