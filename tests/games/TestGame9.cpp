// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// A small Direct3D 9 "game" for the integration test: Scene.h's frames go into the back buffer through
// a system-memory surface and Present, as an old game shows them; half way it resets the device, as a
// game does after alt-tab. --ex makes it a Direct3D 9Ex game. With PushFPS Native's file beside it as
// d3d9.dll, everything goes through PushFPS Native; without it, through Windows' own Direct3D 9.
#include <d3d9.h>
#include <wrl/client.h>

#include "TestCommon.h"

using Microsoft::WRL::ComPtr;

int main(int argc, char** argv) {
    testgame::Args a = testgame::parse(argc, argv);
    bool ex = false;
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--ex") ex = true;
    a.bgra = true;                      // Direct3D 9's X8R8G8B8 is BGRA in memory
    HWND hwnd = testgame::window(a, L"PushFPS Native test game (Direct3D 9)");
    ComPtr<IDirect3D9> d3d;
    ComPtr<IDirect3D9Ex> d3dEx;
    if (ex) {
        HRESULT hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3dEx);
        if (FAILED(hr)) return testgame::fail("Direct3DCreate9Ex", hr);
        d3d = d3dEx;
    } else {
        d3d.Attach(Direct3DCreate9(D3D_SDK_VERSION));
        if (!d3d) return testgame::fail("Direct3DCreate9", 0);
    }
    D3DPRESENT_PARAMETERS pp{};
    pp.BackBufferWidth = UINT(a.width);
    pp.BackBufferHeight = UINT(a.height);
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hwnd;
    pp.Windowed = TRUE;
    pp.PresentationInterval = a.sync ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    ComPtr<IDirect3DDevice9> device;
    ComPtr<IDirect3DDevice9Ex> deviceEx;
    const DWORD flags = D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE;
    HRESULT hr = ex ? d3dEx->CreateDeviceEx(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, flags, &pp, nullptr, &deviceEx)
                    : d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, flags, &pp, &device);
    if (FAILED(hr)) return testgame::fail("CreateDevice", hr);
    if (ex) device = deviceEx;
    ComPtr<IDirect3DSurface9> staging;
    auto makeStaging = [&]() -> HRESULT {
        staging.Reset();
        return device->CreateOffscreenPlainSurface(UINT(a.width), UINT(a.height), D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &staging, nullptr);
    };
    if (FAILED(hr = makeStaging())) return testgame::fail("CreateOffscreenPlainSurface", hr);
    auto checkBuffer = [&]() -> int {
        ComPtr<IDirect3DSurface9> bb;
        HRESULT h = device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
        if (FAILED(h)) return testgame::fail("GetBackBuffer", h);
        D3DSURFACE_DESC d{};
        bb->GetDesc(&d);
        if (d.Width != UINT(a.width) || d.Height != UINT(a.height) || d.Format != D3DFMT_X8R8G8B8) {
            std::printf("FAIL back buffer %ux%u format %u\n", d.Width, d.Height, unsigned(d.Format));
            return 1;
        }
        return 0;
    };
    if (checkBuffer()) return 1;
    for (int k = 0; k < a.frames; ++k) {
        testgame::pump();
        if (a.resize && k == a.frames / 2) {
            // A reset with the same size, as after alt-tab: every Direct3D 9 game handles this.
            hr = ex ? deviceEx->ResetEx(&pp, nullptr) : device->Reset(&pp);
            if (FAILED(hr)) return testgame::fail("Reset", hr);
            if (checkBuffer()) return 1;
        }
        const std::vector<unsigned char> px = testgame::frame(a, k);
        D3DLOCKED_RECT lr{};
        if (FAILED(hr = staging->LockRect(&lr, nullptr, 0))) return testgame::fail("LockRect", hr);
        for (int y = 0; y < a.height; ++y)
            std::memcpy(static_cast<unsigned char*>(lr.pBits) + size_t(y) * lr.Pitch, px.data() + size_t(y) * a.width * 4, size_t(a.width) * 4);
        staging->UnlockRect();
        ComPtr<IDirect3DSurface9> bb;
        if (FAILED(hr = device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return testgame::fail("GetBackBuffer", hr);
        if (FAILED(hr = device->UpdateSurface(staging.Get(), nullptr, bb.Get(), nullptr))) return testgame::fail("UpdateSurface", hr);
        bb.Reset();
        hr = ex ? deviceEx->PresentEx(nullptr, nullptr, nullptr, nullptr, 0) : device->Present(nullptr, nullptr, nullptr, nullptr);
        if (a.expectLost && hr == D3DERR_DEVICELOST) return testgame::toldLost(k, hr);
        if (FAILED(hr)) return testgame::fail("Present", hr);
    }
    if (a.expectLost) return testgame::neverTold();
    std::printf("OK %d frames shown\n", a.frames);
    return 0;
}
