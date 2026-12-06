// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Copies a Direct3D 12 resource the game drew into PushFPS Native's shared texture, on a Direct3D 12
// queue, ordered by the shared fences: for libraries that run on Direct3D 12 underneath (Direct3D 9
// through Windows' own D3D9On12). Its own fence tells when a copy has finished.
#pragma once
#include <d3d12.h>
#include <wrl/client.h>

#include <string>

#include "../engine/Engine.h"

namespace pfn {

class Copier12 {
public:
    ~Copier12();
    bool init(ID3D12Device* device, ID3D12CommandQueue* queue, Engine& engine, std::string& why);
    // Copies `source` (in `state` before and after) into shared texture `slot`: the queue waits for
    // `waitFree`, copies (resolving a multisampled source in `resolveFormat`) and signals `signalReady`.
    // Returns the value of copyFence() that is reached when the copy is done, or 0 when it failed.
    UINT64 copy(Engine& engine, ID3D12Resource* source, D3D12_RESOURCE_STATES state, int slot, UINT64 waitFree, UINT64 signalReady,
                DXGI_FORMAT resolveFormat);
    ID3D12Fence* copyFence() const { return copyFence_.Get(); }
    ID3D12CommandQueue* queue() const { return queue_.Get(); }
    void waitIdle();

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    static constexpr int kAllocators = 4;
    struct Allocator {
        Com<ID3D12CommandAllocator> allocator;
        UINT64 value = 0;
    };
    Com<ID3D12Device> device_;
    Com<ID3D12CommandQueue> queue_;
    Com<ID3D12Fence> ready_, free_, copyFence_;
    Com<ID3D12GraphicsCommandList> list_;
    Allocator allocators_[kAllocators];
    int next_ = 0;
    UINT64 copyValue_ = 0;
    HANDLE event_ = nullptr;
    Com<ID3D12Resource> slots_[Engine::kSlots];
    unsigned slotsGeneration_ = ~0u;
};

}  // namespace pfn
