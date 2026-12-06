// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// A small Direct3D 8 "game" for the integration test: Scene.h's frames go into the back buffer through
// an image surface and CopyRects, then Present. It loads d3d8.dll by name, as a game does (PushFPS
// Native's file beside it, or Windows' own), and uses d3d8to9's declarations of Direct3D 8.
#include <d3d9.h>

#include "../../third_party/d3d8to9/d3d8.hpp"
#include "TestCommon.h"

int main(int argc, char** argv) {
    testgame::Args a = testgame::parse(argc, argv);
    a.bgra = true;
    HWND hwnd = testgame::window(a, L"PushFPS Native test game (Direct3D 8)");
    HMODULE d3d8 = LoadLibraryW(L"d3d8.dll");
    using Create8 = IDirect3D8*(WINAPI*)(UINT);
    auto create = d3d8 ? reinterpret_cast<Create8>(GetProcAddress(d3d8, "Direct3DCreate8")) : nullptr;
    if (!create) return testgame::fail("d3d8.dll", 0);
    IDirect3D8* d3d = create(220);
    if (!d3d) return testgame::fail("Direct3DCreate8", 0);
    D3DPRESENT_PARAMETERS8 pp{};
    pp.BackBufferWidth = UINT(a.width);
    pp.BackBufferHeight = UINT(a.height);
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hwnd;
    pp.Windowed = TRUE;
    IDirect3DDevice8* device = nullptr;
    HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &device);
    if (FAILED(hr)) return testgame::fail("CreateDevice", hr);
    IDirect3DSurface8* image = nullptr;
    if (FAILED(hr = device->CreateImageSurface(UINT(a.width), UINT(a.height), D3DFMT_X8R8G8B8, &image))) return testgame::fail("CreateImageSurface", hr);
    for (int k = 0; k < a.frames; ++k) {
        testgame::pump();
        const std::vector<unsigned char> px = testgame::frame(a, k);
        D3DLOCKED_RECT lr{};
        if (FAILED(hr = image->LockRect(&lr, nullptr, 0))) return testgame::fail("LockRect", hr);
        for (int y = 0; y < a.height; ++y)
            std::memcpy(static_cast<unsigned char*>(lr.pBits) + size_t(y) * lr.Pitch, px.data() + size_t(y) * a.width * 4, size_t(a.width) * 4);
        image->UnlockRect();
        IDirect3DSurface8* bb = nullptr;
        if (FAILED(hr = device->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb))) return testgame::fail("GetBackBuffer", hr);
        hr = device->CopyRects(image, nullptr, 0, bb, nullptr);
        bb->Release();
        if (FAILED(hr)) return testgame::fail("CopyRects", hr);
        if (FAILED(hr = device->Present(nullptr, nullptr, nullptr, nullptr))) return testgame::fail("Present", hr);
    }
    image->Release();
    device->Release();
    d3d->Release();
    std::printf("OK %d frames shown\n", a.frames);
    return 0;
}
