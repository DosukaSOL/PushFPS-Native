// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The game's half: the back buffers the game draws into (made on the game's own device, in its own
// API), and the copy of a finished one into PushFPS Native's shared texture, on the game's queue,
// ordered by the shared fences.
#pragma once
#include <d3d10_1.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <memory>
#include <string>

namespace pfn {

class Engine;

class GameSide {
public:
    virtual ~GameSide() = default;
    virtual bool init(Engine& engine, std::string& why) = 0;
    // `format` as the game asked for it; `storage` its typed, non-sRGB form; 8-bit buffers are made
    // typeless so the game may view them as sRGB. The new buffers are made aside: only when every one of
    // them exists do they take the place of the ones the game has. False: those are still there, untouched.
    virtual bool makeBuffers(UINT count, UINT width, UINT height, DXGI_FORMAT format, DXGI_FORMAT storage, UINT usage, DXGI_SAMPLE_DESC samples,
                             std::string& why) = 0;
    virtual void dropBuffers() = 0;
    virtual bool buffersInUse() = 0;
    virtual HRESULT getBuffer(UINT index, REFIID riid, void** out) = 0;
    virtual UINT bufferCount() const = 0;     // how many the game can address (1 for Direct3D 11)
    virtual bool copy(Engine& engine, UINT buffer, int slot, UINT64 waitFree, UINT64 signalReady) = 0;
    // A present of only parts of the picture (IDXGISwapChain1::Present1 with dirty rectangles or a scroll):
    // the game's buffer `buffer` is brought to the frame Windows would show for it: the frame before,
    // scrolled, with the dirty rectangles from the buffer over it. True when the buffer then holds that
    // whole frame (also when there was nothing to do); false where this library's buffers cannot be composed
    // that way (the caller shows the buffer as it is, and says so once).
    virtual bool composePartial(UINT buffer, const DXGI_PRESENT_PARAMETERS& parts) {
        (void)buffer;
        return parts.DirtyRectsCount == 0 && !parts.pScrollRect;
    }
    // Every present of a swapchain that has had a partial one: the frame just shown is kept for the next.
    virtual void afterPresent(UINT buffer) { (void)buffer; }
    // IDXGISwapChain3::ResizeBuffers1 names the queue each buffer is presented from. True when frames can go
    // on from `queue` for every buffer (the one the swapchain was made with, or, for Direct3D 12, another
    // direct queue of the same device, which is then used from here on).
    virtual bool presentsFrom(IUnknown* queue) = 0;
    // The copy hands the texture over with its keyed mutex rather than the shared fences (Direct3D 10).
    virtual bool keyed() const { return false; }
    // The last copy also copied the game's depth buffer into the slot's depth twin: its convention
    // (1 standard, 2 reversed), or 0.
    virtual int depthCopied() const { return 0; }
    virtual const char* api() const = 0;
};

std::unique_ptr<GameSide> makeGameSide10(ID3D10Device* device);
std::unique_ptr<GameSide> makeGameSide11(ID3D11Device* device);
std::unique_ptr<GameSide> makeGameSide12(ID3D12CommandQueue* queue);

// The format the frames are stored and shown in, or UNKNOWN when PushFPS Native does not handle it.
DXGI_FORMAT storageFormat(DXGI_FORMAT f);
DXGI_FORMAT typelessFormat(DXGI_FORMAT f);

}  // namespace pfn
