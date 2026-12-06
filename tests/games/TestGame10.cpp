// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// A small Direct3D 10 "game" for the integration test: Scene.h's frames go into the back buffer of a
// swapchain made by D3D10CreateDeviceAndSwapChain1 (through DXGI, so through PushFPS Native's dxgi.dll
// when it is beside the game), with a resize half way.
#include <d3d10_1.h>
#include <wrl/client.h>

#include "TestCommon.h"

using Microsoft::WRL::ComPtr;

int main(int argc, char** argv) {
    testgame::Args a = testgame::parse(argc, argv);
    HWND hwnd = testgame::window(a, L"PushFPS Native test game (Direct3D 10)");
    DXGI_SWAP_CHAIN_DESC d{};
    d.BufferDesc.Width = UINT(a.width);
    d.BufferDesc.Height = UINT(a.height);
    d.BufferDesc.Format = a.bgra ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 1;
    d.OutputWindow = hwnd;
    d.Windowed = TRUE;
    d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    ComPtr<ID3D10Device1> device;
    ComPtr<IDXGISwapChain> swap;
    HRESULT hr = D3D10CreateDeviceAndSwapChain1(nullptr, a.warp ? D3D10_DRIVER_TYPE_WARP : D3D10_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                                D3D10_FEATURE_LEVEL_10_0, D3D10_1_SDK_VERSION, &d, &swap, &device);
    if (FAILED(hr)) return testgame::fail("D3D10CreateDeviceAndSwapChain1", hr);
    for (int k = 0; k < a.frames; ++k) {
        testgame::pump();
        if (a.resize && k == a.frames / 2) {
            if (FAILED(hr = swap->ResizeBuffers(0, UINT(a.width), UINT(a.height), DXGI_FORMAT_UNKNOWN, 0))) return testgame::fail("ResizeBuffers", hr);
        }
        ComPtr<ID3D10Texture2D> back;
        if (FAILED(hr = swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return testgame::fail("GetBuffer", hr);
        D3D10_TEXTURE2D_DESC td{};
        back->GetDesc(&td);
        if (td.Width != UINT(a.width) || td.Height != UINT(a.height)) return testgame::fail("GetDesc", 0);
        ComPtr<ID3D10RenderTargetView> rtv;
        if (FAILED(hr = device->CreateRenderTargetView(back.Get(), nullptr, &rtv))) return testgame::fail("CreateRenderTargetView", hr);
        const std::vector<unsigned char> px = testgame::frame(a, k);
        device->UpdateSubresource(back.Get(), 0, nullptr, px.data(), UINT(a.width) * 4, 0);
        rtv.Reset();
        back.Reset();
        hr = swap->Present(UINT(a.sync), 0);
        if (a.expectLost && (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)) return testgame::toldLost(k, hr);
        if (FAILED(hr)) return testgame::fail("Present", hr);
    }
    if (a.expectLost) return testgame::neverTold();
    std::printf("OK %d frames shown\n", a.frames);
    return 0;
}
