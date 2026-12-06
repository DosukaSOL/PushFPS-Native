// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// A small Direct3D 11 "game" for the integration test: it shows Scene.h's frames through a DXGI
// swapchain the way a game does, and checks what a game relies on (views without a description,
// sRGB views of the back buffer, GetDesc, ResizeBuffers). With PushFPS Native's dxgi.dll beside it,
// everything goes through PushFPS Native; without it, through Windows' own.
#include <d3d11_4.h>
#include <d3dcompiler.h>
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

    // --depth: the scene's depth drawn into a depth buffer of the back buffer's size (one full-screen
    // triangle writing SV_Depth from a texture), cleared every frame, as a game's scene pass would.
    ComPtr<ID3D11Texture2D> depthTex, depthValues;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11ShaderResourceView> depthSrv;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11DepthStencilState> dss;
    if (a.depth) {
        static const char kHlsl[] =
            "Texture2D<float> D : register(t0);\n"
            "float4 vs(uint id : SV_VertexID) : SV_Position { float2 p = float2((id << 1) & 2, id & 2); return float4(p * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
            "float ps(float4 p : SV_Position) : SV_Depth { return D.Load(int3(p.xy, 0)); }\n";
        ComPtr<ID3DBlob> vb, pb, err;
        if (FAILED(D3DCompile(kHlsl, sizeof kHlsl - 1, "depth", nullptr, nullptr, "vs", "vs_4_0", 0, 0, &vb, &err)) ||
            FAILED(D3DCompile(kHlsl, sizeof kHlsl - 1, "depth", nullptr, nullptr, "ps", "ps_4_0", 0, 0, &pb, &err)))
            return testgame::fail("D3DCompile", E_FAIL);
        device->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &vs);
        device->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &ps);
        D3D11_TEXTURE2D_DESC td{};
        td.Width = UINT(a.width);
        td.Height = UINT(a.height);
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R24G8_TYPELESS;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        hr = device->CreateTexture2D(&td, nullptr, &depthTex);
        if (FAILED(hr)) return testgame::fail("a depth buffer", hr);
        D3D11_DEPTH_STENCIL_VIEW_DESC dd{};
        dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        hr = device->CreateDepthStencilView(depthTex.Get(), &dd, &dsv);
        if (FAILED(hr)) return testgame::fail("a depth view", hr);
        td.Format = DXGI_FORMAT_R32_FLOAT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        hr = device->CreateTexture2D(&td, nullptr, &depthValues);
        if (FAILED(hr) || FAILED(device->CreateShaderResourceView(depthValues.Get(), nullptr, &depthSrv))) return testgame::fail("depth values", hr);
        D3D11_DEPTH_STENCIL_DESC sd{};
        sd.DepthEnable = TRUE;
        sd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        sd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        device->CreateDepthStencilState(&sd, &dss);
    }

    const ULONGLONG started = GetTickCount64();
    bool failedResize = false, askedAgain = false;
    int shown = 0;
    testgame::Args now = a;         // --stress: the size the buffers have at the moment
    for (int k = 0; k < a.frames || double(GetTickCount64() - started) < a.seconds * 1000.0; ++k, ++shown) {
        testgame::pump();
        if (waitable) WaitForSingleObjectEx(waitable, 1000, TRUE);
        if (k == 10 && !a.lateModule.empty()) {
            const HMODULE late = LoadLibraryA(a.lateModule.c_str());
            std::printf("%s the late module %s\n", late ? "loaded" : "COULD NOT LOAD", a.lateModule.c_str());
            if (!late) return 1;
        }
        // Half way: a resize to the same size, as a game does after alt-tab, with its buffers released.
        // --stress: the buffers change size every third frame, and the window is minimised and restored in
        // between, as a player dragging a window's edge and switching away and back would have it.
        if (a.stress && k > 0 && k % 3 == 0) {
            static const int sizes[4][2] = {{400, 240}, {256, 144}, {640, 360}, {320, 184}};
            const int* size = sizes[(k / 3) % 4];
            hr = swap->ResizeBuffers(0, UINT(size[0]), UINT(size[1]), DXGI_FORMAT_UNKNOWN, d.Flags);
            if (FAILED(hr) && !a.resizeMayFail) return testgame::fail("ResizeBuffers (stress)", hr);
            if (FAILED(hr)) {
                // The buffers are as they were: the game goes on at the size it had.
                std::printf("ResizeBuffers to %dx%d failed (0x%08lx): going on at %dx%d\n", size[0], size[1], (unsigned long)hr, now.width, now.height);
            } else {
                now.width = size[0];
                now.height = size[1];
            }
        }
        if (a.stress && k % 7 == 5) ShowWindow(hwnd, SW_MINIMIZE);
        if (a.stress && k % 7 == 6) ShowWindow(hwnd, SW_RESTORE);
        if (a.resize && !a.stress && k == a.frames / 2 && k < a.frames) {
            hr = swap->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, d.Flags);
            if (FAILED(hr) && !a.resizeMayFail) return testgame::fail("ResizeBuffers", hr);
        }
        if (a.resize && !a.stress && k == a.frames / 2 && k < a.frames && FAILED(hr)) {
            // A careful game: the resize failed, its buffers are as they were, it goes on with them.
            std::printf("ResizeBuffers failed (0x%08lx): going on with the buffers as they were\n", (unsigned long)hr);
            failedResize = true;
            if (checkBuffer()) return 1;
        } else if (a.resize && !a.stress && k == a.frames / 2 && k < a.frames) {
            // Zero sizes mean the window's client area, as with Windows' own swapchain.
            RECT rc{};
            GetClientRect(hwnd, &rc);
            expectW = UINT(rc.right - rc.left);
            expectH = UINT(rc.bottom - rc.top);
            if (checkBuffer()) return 1;
            // The frames are drawn at the size the test started with: put it back for them.
            hr = swap->ResizeBuffers(0, d.Width, d.Height, DXGI_FORMAT_UNKNOWN, d.Flags);
            if (FAILED(hr) && !a.resizeMayFail) return testgame::fail("ResizeBuffers back", hr);
            if (FAILED(hr)) {
                std::printf("ResizeBuffers back failed (0x%08lx): going on with the buffers as they were\n", (unsigned long)hr);
                failedResize = true;
            }
            expectW = d.Width;
            expectH = d.Height;
            if (checkBuffer()) return 1;
        }
        ComPtr<ID3D11Texture2D> back;
        hr = swap->GetBuffer(0, IID_PPV_ARGS(&back));
        if (FAILED(hr)) return testgame::fail("GetBuffer", hr);
        const std::vector<unsigned char> px = testgame::drawn(now, k);
        const testgame::Parts parts = testgame::partsFor(now, k);
        if (parts.dirtyCount) {
            // Only the dirty rectangles are drawn; the rest of the buffer is what it was.
            for (UINT i = 0; i < parts.dirtyCount; ++i) {
                const RECT& r = parts.dirty[i];
                const D3D11_BOX box{UINT(r.left), UINT(r.top), 0, UINT(r.right), UINT(r.bottom), 1};
                ctx->UpdateSubresource(back.Get(), 0, &box, px.data() + (size_t(r.top) * now.width + r.left) * 4, UINT(now.width) * 4, 0);
            }
        } else {
            ctx->UpdateSubresource(back.Get(), 0, nullptr, px.data(), UINT(now.width) * 4, 0);
        }
        back.Reset();
        if (a.depth) {
            const std::vector<float> dv = testgame::depthValues(a, k);
            ctx->UpdateSubresource(depthValues.Get(), 0, nullptr, dv.data(), UINT(a.width) * 4, 0);
            ctx->OMSetRenderTargets(0, nullptr, dsv.Get());
            ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, a.depth == 2 ? 0.0f : 1.0f, 0);
            D3D11_VIEWPORT vp{0, 0, float(a.width), float(a.height), 0, 1};
            ctx->RSSetViewports(1, &vp);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->IASetInputLayout(nullptr);
            ctx->VSSetShader(vs.Get(), nullptr, 0);
            ctx->PSSetShader(ps.Get(), nullptr, 0);
            ctx->PSSetShaderResources(0, 1, depthSrv.GetAddressOf());
            ctx->OMSetDepthStencilState(dss.Get(), 0);
            ctx->Draw(3, 0);
            ctx->OMSetRenderTargets(0, nullptr, nullptr);
        }
        if (parts.dirtyCount) {
            DXGI_PRESENT_PARAMETERS pp{};
            pp.DirtyRectsCount = parts.dirtyCount;
            pp.pDirtyRects = const_cast<RECT*>(parts.dirty);
            RECT scrollRect = parts.scrollRect;
            POINT offset = parts.offset;
            if (parts.scroll) {
                pp.pScrollRect = &scrollRect;
                pp.pScrollOffset = &offset;
            }
            ComPtr<IDXGISwapChain1> swap1;
            hr = swap.As(&swap1);
            if (SUCCEEDED(hr)) hr = swap1->Present1(UINT(a.sync), 0, &pp);
        } else {
            hr = swap->Present(UINT(a.sync), 0);
        }
        if (a.resizeAgain && failedResize && (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) && !askedAgain) {
            // Told that the device is gone right after a resize that failed: asked once more.
            askedAgain = true;
            hr = swap->ResizeBuffers(0, d.Width, d.Height, DXGI_FORMAT_UNKNOWN, d.Flags);
            std::printf("told the device is gone after the failed resize; ResizeBuffers again: 0x%08lx\n", (unsigned long)hr);
            if (FAILED(hr)) return testgame::fail("ResizeBuffers again", hr);
            continue;
        }
        if (a.expectLost && (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)) return testgame::toldLost(k, hr);
        if (FAILED(hr)) return testgame::fail("Present", hr);
    }
    if (a.expectLost) return testgame::neverTold();
    if (waitable) CloseHandle(waitable);
    std::printf("OK %d frames shown\n", shown);
    return 0;
}
