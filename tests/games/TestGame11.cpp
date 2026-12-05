// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// A small Direct3D 11 "game" for the integration test: it shows Scene.h's frames through a DXGI
// swapchain the way a game does, and checks what a game relies on (views without a description,
// sRGB views of the back buffer, GetDesc, ResizeBuffers). With PushFPS Native's dxgi.dll beside it,
// everything goes through PushFPS Native; without it, through Windows' own.
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "TestCommon.h"

using Microsoft::WRL::ComPtr;

int main(int argc, char** argv) {
    testgame::Args a = testgame::parse(argc, argv);
    HWND hwnd = testgame::window(a, L"PushFPS Native test game (Direct3D 11)");
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    HRESULT hr = D3D11CreateDevice(nullptr, a.warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                   D3D11_SDK_VERSION, &device, nullptr, &ctx);
    if (FAILED(hr)) return testgame::fail("D3D11CreateDevice", hr);
    ComPtr<IDXGIFactory2> factory;
    hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return testgame::fail("CreateDXGIFactory2", hr);
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = UINT(a.width);
    d.Height = UINT(a.height);
    d.Format = a.bgra ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.Flags = a.waitable ? DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT : 0;
    ComPtr<IDXGISwapChain1> swap;
    hr = factory->CreateSwapChainForHwnd(device.Get(), hwnd, &d, nullptr, nullptr, &swap);
    if (FAILED(hr)) return testgame::fail("CreateSwapChainForHwnd", hr);
    ComPtr<IDXGISwapChain2> swap2;
    HANDLE waitable = nullptr;
    if (a.waitable && SUCCEEDED(swap.As(&swap2))) waitable = swap2->GetFrameLatencyWaitableObject();

    UINT expectW = d.Width, expectH = d.Height;
    auto checkBuffer = [&]() -> int {
        ComPtr<ID3D11Texture2D> back;
        HRESULT h = swap->GetBuffer(0, IID_PPV_ARGS(&back));
        if (FAILED(h)) return testgame::fail("GetBuffer", h);
        D3D11_TEXTURE2D_DESC td{};
        back->GetDesc(&td);
        if (td.Format != d.Format || td.Width != expectW || td.Height != expectH) {
            std::printf("FAIL GetDesc reports format %u %ux%u, expected %u %ux%u\n", unsigned(td.Format), td.Width, td.Height, unsigned(d.Format), expectW, expectH);
            return 1;
        }
        ComPtr<ID3D11RenderTargetView> plain, srgb;
        h = device->CreateRenderTargetView(back.Get(), nullptr, &plain);
        if (FAILED(h)) return testgame::fail("CreateRenderTargetView without a description", h);
        D3D11_RENDER_TARGET_VIEW_DESC rd{};
        rd.Format = a.bgra ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        h = device->CreateRenderTargetView(back.Get(), &rd, &srgb);
        if (FAILED(h)) return testgame::fail("an sRGB view of the back buffer", h);
        return 0;
    };
    if (checkBuffer()) return 1;

    for (int k = 0; k < a.frames; ++k) {
        testgame::pump();
        if (waitable) WaitForSingleObjectEx(waitable, 1000, TRUE);
        // Half way: a resize to the same size, as a game does after alt-tab, with its buffers released.
        if (a.resize && k == a.frames / 2) {
            hr = swap->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, d.Flags);
            if (FAILED(hr)) return testgame::fail("ResizeBuffers", hr);
            // Zero sizes mean the window's client area, as with Windows' own swapchain.
            RECT rc{};
            GetClientRect(hwnd, &rc);
            expectW = UINT(rc.right - rc.left);
            expectH = UINT(rc.bottom - rc.top);
            if (checkBuffer()) return 1;
            // The frames are drawn at the size the test started with: put it back for them.
            hr = swap->ResizeBuffers(0, d.Width, d.Height, DXGI_FORMAT_UNKNOWN, d.Flags);
            if (FAILED(hr)) return testgame::fail("ResizeBuffers back", hr);
            expectW = d.Width;
            expectH = d.Height;
            if (checkBuffer()) return 1;
        }
        ComPtr<ID3D11Texture2D> back;
        hr = swap->GetBuffer(0, IID_PPV_ARGS(&back));
        if (FAILED(hr)) return testgame::fail("GetBuffer", hr);
        const std::vector<unsigned char> px = testgame::frame(a, k);
        ctx->UpdateSubresource(back.Get(), 0, nullptr, px.data(), UINT(a.width) * 4, 0);
        back.Reset();
        hr = swap->Present(UINT(a.sync), 0);
        if (FAILED(hr)) return testgame::fail("Present", hr);
    }
    if (waitable) CloseHandle(waitable);
    std::printf("OK %d frames shown\n", a.frames);
    return 0;
}
