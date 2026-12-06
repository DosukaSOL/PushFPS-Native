// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The Direct3D 12 test game: Scene.h's frames copied into the swapchain's buffers from an upload
// buffer, one command list a frame, waiting for each before the next (simple, as a test can be).
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "TestCommon.h"

using Microsoft::WRL::ComPtr;

int main(int argc, char** argv) {
    testgame::Args a = testgame::parse(argc, argv);
    HWND hwnd = testgame::window(a, L"PushFPS Native test game (Direct3D 12)");
    ComPtr<IDXGIFactory4> factory;
    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return testgame::fail("CreateDXGIFactory2", hr);
    ComPtr<IDXGIAdapter> adapter;
    if (a.warp) factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter));
    ComPtr<ID3D12Device> device;
    hr = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
    if (FAILED(hr)) return testgame::fail("D3D12CreateDevice", hr);
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue;
    device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue));
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = UINT(a.width);
    d.Height = UINT(a.height);
    d.Format = a.bgra ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 3;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.Flags = a.waitable ? DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT : 0;
    ComPtr<IDXGISwapChain1> swap1;
    hr = factory->CreateSwapChainForHwnd(queue.Get(), hwnd, &d, nullptr, nullptr, &swap1);
    if (FAILED(hr)) return testgame::fail("CreateSwapChainForHwnd", hr);
    ComPtr<IDXGISwapChain3> swap;
    if (FAILED(swap1.As(&swap))) return testgame::fail("IDXGISwapChain3", E_NOINTERFACE);
    HANDLE waitable = a.waitable ? swap->GetFrameLatencyWaitableObject() : nullptr;

    ComPtr<ID3D12DescriptorHeap> rtvHeap;
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 2;
    device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvHeap));
    for (UINT i = 0; i < d.BufferCount; ++i) {
        ComPtr<ID3D12Resource> b;
        hr = swap->GetBuffer(i, IID_PPV_ARGS(&b));
        if (FAILED(hr)) return testgame::fail("GetBuffer", hr);
        const D3D12_RESOURCE_DESC rd = b->GetDesc();
        if (rd.Format != d.Format || rd.Width != d.Width || rd.Height != d.Height) {
            std::printf("FAIL GetDesc reports format %u %llux%u\n", unsigned(rd.Format), (unsigned long long)rd.Width, rd.Height);
            return 1;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE h = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(b.Get(), nullptr, h);              // no description: the typed format
        D3D12_RENDER_TARGET_VIEW_DESC srgb{};
        srgb.Format = a.bgra ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        srgb.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        h.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        device->CreateRenderTargetView(b.Get(), &srgb, h);
    }
    const UINT pitch = (UINT(a.width) * 4 + 255) & ~255u;
    D3D12_HEAP_PROPERTIES up{};
    up.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = UINT64(pitch) * UINT(a.height);
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> upload;
    hr = device->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload));
    if (FAILED(hr)) return testgame::fail("upload buffer", hr);
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12GraphicsCommandList> list;
    device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
    device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&list));
    list->Close();
    ComPtr<ID3D12Fence> fence;
    device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    UINT64 value = 0;
    for (int k = 0; k < a.frames; ++k) {
        testgame::pump();
        if (waitable) WaitForSingleObjectEx(waitable, 1000, TRUE);
        // Half way: a resize to the same size, as a game does after alt-tab, with nothing of its own holding a
        // buffer (the frame before has finished on the graphics card: waited for below).
        if (a.resize && k == a.frames / 2) {
            hr = swap->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, d.Flags);
            if (FAILED(hr) && !a.resizeMayFail) return testgame::fail("ResizeBuffers", hr);
            if (FAILED(hr)) std::printf("ResizeBuffers failed (0x%08lx): going on with the buffers as they were\n", (unsigned long)hr);
            DXGI_SWAP_CHAIN_DESC1 after{};
            swap->GetDesc1(&after);
            if (after.Width != d.Width || after.Height != d.Height) return testgame::fail("the size after ResizeBuffers", E_FAIL);
        }
        const std::vector<unsigned char> px = testgame::drawn(a, k);
        const testgame::Parts parts = testgame::partsFor(a, k);
        unsigned char* mapped = nullptr;
        upload->Map(0, nullptr, reinterpret_cast<void**>(&mapped));
        for (int y = 0; y < a.height; ++y) memcpy(mapped + size_t(y) * pitch, px.data() + size_t(y) * a.width * 4, size_t(a.width) * 4);
        upload->Unmap(0, nullptr);
        const UINT i = swap->GetCurrentBackBufferIndex();
        ComPtr<ID3D12Resource> back;
        swap->GetBuffer(i, IID_PPV_ARGS(&back));
        alloc->Reset();
        list->Reset(alloc.Get(), nullptr);
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = back.Get();
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        list->ResourceBarrier(1, &b);
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = back.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = upload.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint.Footprint.Format = d.Format;
        src.PlacedFootprint.Footprint.Width = UINT(a.width);
        src.PlacedFootprint.Footprint.Height = UINT(a.height);
        src.PlacedFootprint.Footprint.Depth = 1;
        src.PlacedFootprint.Footprint.RowPitch = pitch;
        if (parts.dirtyCount) {
            // Only the dirty rectangles are drawn; the rest of the buffer is what it was.
            for (UINT r = 0; r < parts.dirtyCount; ++r) {
                const RECT& rect = parts.dirty[r];
                const D3D12_BOX box{UINT(rect.left), UINT(rect.top), 0, UINT(rect.right), UINT(rect.bottom), 1};
                list->CopyTextureRegion(&dst, UINT(rect.left), UINT(rect.top), 0, &src, &box);
            }
        } else {
            list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        }
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(1, &b);
        list->Close();
        ID3D12CommandList* lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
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
            hr = swap->Present1(UINT(a.sync), 0, &pp);
        } else {
            hr = swap->Present(UINT(a.sync), 0);
        }
        if (a.expectLost && (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)) return testgame::toldLost(k, hr);
        if (FAILED(hr)) return testgame::fail("Present", hr);
        queue->Signal(fence.Get(), ++value);
        fence->SetEventOnCompletion(value, ev);
        WaitForSingleObject(ev, 5000);
    }
    if (waitable) CloseHandle(waitable);
    if (a.expectLost) return testgame::neverTold();
    std::printf("OK %d frames shown\n", a.frames);
    return 0;
}
