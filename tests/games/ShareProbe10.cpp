// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A diagnosis, not a test: which shared textures a Direct3D 10.1 device can open from a Direct3D 11 device on
// the same adapter (and the other way round), on this machine. Prints one line per kind; always exits 0.
//   ShareProbe10 [--warp]
#include <d3d10_1.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdio>
#include <cstring>
#include <initializer_list>

using Microsoft::WRL::ComPtr;

static const char* fmtName(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: return "R8G8B8A8_UNORM";
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return "R8G8B8A8_TYPELESS";
    case DXGI_FORMAT_B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
    default: return "?";
    }
}

int main(int argc, char** argv) {
    const bool warp = argc > 1 && std::strcmp(argv[1], "--warp") == 0;
    ComPtr<ID3D10Device1> d10;
    HRESULT hr = D3D10CreateDevice1(nullptr, warp ? D3D10_DRIVER_TYPE_WARP : D3D10_DRIVER_TYPE_HARDWARE, nullptr, D3D10_CREATE_DEVICE_BGRA_SUPPORT,
                                    D3D10_FEATURE_LEVEL_10_1, D3D10_1_SDK_VERSION, &d10);
    std::printf("probe: Direct3D 10.1 device (%s): 0x%08lx\n", warp ? "WARP" : "hardware", static_cast<unsigned long>(hr));
    if (FAILED(hr)) return 0;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC ad{};
    d10.As(&dxgi);
    dxgi->GetAdapter(&adapter);
    adapter->GetDesc(&ad);
    std::printf("probe: adapter %ls, LUID %08lx:%08lx\n", ad.Description, static_cast<unsigned long>(ad.AdapterLuid.HighPart),
                static_cast<unsigned long>(ad.AdapterLuid.LowPart));

    const D3D_FEATURE_LEVEL levelSets[2][3] = {{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1}, {D3D_FEATURE_LEVEL_10_1}};
    for (int set = 0; set < 2; ++set) {
        ComPtr<ID3D11Device> d11;
        D3D_FEATURE_LEVEL got{};
        hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levelSets[set], set == 0 ? 3 : 1,
                               D3D11_SDK_VERSION, &d11, &got, nullptr);
        std::printf("probe: Direct3D 11 device on that adapter (levels %s): 0x%08lx, level 0x%x\n", set == 0 ? "11_1..10_1" : "10_1",
                    static_cast<unsigned long>(hr), unsigned(got));
        if (FAILED(hr)) continue;
        const DXGI_FORMAT formats[3] = {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM};
        const UINT binds[2] = {D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, D3D11_BIND_SHADER_RESOURCE};
        const UINT miscs[2] = {D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX, D3D11_RESOURCE_MISC_SHARED};
        for (DXGI_FORMAT f : formats)
            for (UINT b : binds)
                for (UINT m : miscs) {
                    D3D11_TEXTURE2D_DESC d{};
                    d.Width = 320;
                    d.Height = 184;
                    d.MipLevels = d.ArraySize = 1;
                    d.Format = f;
                    d.SampleDesc.Count = 1;
                    d.BindFlags = b;
                    d.MiscFlags = m;
                    ComPtr<ID3D11Texture2D> t;
                    HANDLE h = nullptr;
                    ComPtr<IDXGIResource> r;
                    HRESULT made = d11->CreateTexture2D(&d, nullptr, &t);
                    if (SUCCEEDED(made)) made = t.As(&r);
                    if (SUCCEEDED(made)) made = r->GetSharedHandle(&h);
                    HRESULT opened = E_FAIL, openedDxgi = E_FAIL;
                    if (SUCCEEDED(made)) {
                        ComPtr<ID3D10Texture2D> o;
                        opened = d10->OpenSharedResource(h, IID_PPV_ARGS(&o));
                        ComPtr<IDXGIResource> o2;
                        openedDxgi = d10->OpenSharedResource(h, IID_PPV_ARGS(&o2));
                    }
                    std::printf("probe: 11 -> 10  %-18s %-6s %-9s made 0x%08lx open 0x%08lx open(dxgi) 0x%08lx\n", fmtName(f), b == binds[0] ? "RT+SRV" : "SRV",
                                m == miscs[0] ? "keyed" : "shared", static_cast<unsigned long>(made), static_cast<unsigned long>(opened),
                                static_cast<unsigned long>(openedDxgi));
                }
        // The other way: made by Direct3D 10.1, opened by Direct3D 11.
        for (DXGI_FORMAT f : formats)
            for (UINT m : {UINT(D3D10_RESOURCE_MISC_SHARED_KEYEDMUTEX), UINT(D3D10_RESOURCE_MISC_SHARED)}) {
                D3D10_TEXTURE2D_DESC d{};
                d.Width = 320;
                d.Height = 184;
                d.MipLevels = d.ArraySize = 1;
                d.Format = f;
                d.SampleDesc.Count = 1;
                d.BindFlags = D3D10_BIND_SHADER_RESOURCE | D3D10_BIND_RENDER_TARGET;
                d.MiscFlags = m;
                ComPtr<ID3D10Texture2D> t;
                HANDLE h = nullptr;
                ComPtr<IDXGIResource> r;
                HRESULT made = d10->CreateTexture2D(&d, nullptr, &t);
                if (SUCCEEDED(made)) made = t.As(&r);
                if (SUCCEEDED(made)) made = r->GetSharedHandle(&h);
                HRESULT opened = E_FAIL;
                if (SUCCEEDED(made)) {
                    ComPtr<ID3D11Texture2D> o;
                    opened = d11->OpenSharedResource(h, IID_PPV_ARGS(&o));
                }
                std::printf("probe: 10 -> 11  %-18s RT+SRV %-9s made 0x%08lx open 0x%08lx\n", fmtName(f), m == UINT(D3D10_RESOURCE_MISC_SHARED_KEYEDMUTEX) ? "keyed" : "shared",
                            static_cast<unsigned long>(made), static_cast<unsigned long>(opened));
            }
    }
    return 0;
}
