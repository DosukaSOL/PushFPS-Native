// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Copier12.h"

#include "../core/Log.h"

namespace pfn {

Copier12::~Copier12() {
    waitIdle();
    if (event_) CloseHandle(event_);
}

bool Copier12::init(ID3D12Device* device, ID3D12CommandQueue* queue, Engine& engine, std::string& why) {
    device_ = device;
    queue_ = queue;
    if (FAILED(device_->OpenSharedHandle(engine.readyFenceHandle(), IID_PPV_ARGS(&ready_))) ||
        FAILED(device_->OpenSharedHandle(engine.freeFenceHandle(), IID_PPV_ARGS(&free_)))) {
        why = "the shared fences could not be opened on Direct3D 12";
        return false;
    }
    if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&copyFence_)))) { why = "a fence"; return false; }
    for (auto& a : allocators_)
        if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a.allocator)))) { why = "a command allocator"; return false; }
    if (FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators_[0].allocator.Get(), nullptr, IID_PPV_ARGS(&list_)))) {
        why = "a command list";
        return false;
    }
    list_->Close();
    list_->SetName(L"PushFPS Native frame copy");
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event_) { why = "an event"; return false; }
    return true;
}

void Copier12::waitIdle() {
    if (!copyFence_ || copyFence_->GetCompletedValue() >= copyValue_) return;
    copyFence_->SetEventOnCompletion(copyValue_, event_);
    WaitForSingleObject(event_, 5000);
}

UINT64 Copier12::copy(Engine& engine, ID3D12Resource* source, D3D12_RESOURCE_STATES state, int slot, UINT64 waitFree, UINT64 signalReady,
                      DXGI_FORMAT resolveFormat) {
    if (slotsGeneration_ != engine.generation()) {
        waitIdle();
        for (int i = 0; i < Engine::kSlots; ++i) {
            slots_[i].Reset();
            if (FAILED(device_->OpenSharedHandle(engine.slotHandle(i), IID_PPV_ARGS(&slots_[i])))) {
                PFN_LOG("shared texture %d could not be opened on Direct3D 12", i);
                return 0;
            }
        }
        slotsGeneration_ = engine.generation();
    }
    Allocator& a = allocators_[next_];
    next_ = (next_ + 1) % kAllocators;
    if (copyFence_->GetCompletedValue() < a.value) {
        copyFence_->SetEventOnCompletion(a.value, event_);
        WaitForSingleObject(event_, 2000);
    }
    if (FAILED(a.allocator->Reset()) || FAILED(list_->Reset(a.allocator.Get(), nullptr))) return 0;
    const D3D12_RESOURCE_DESC sd = source->GetDesc();
    const bool resolve = sd.SampleDesc.Count > 1;
    const D3D12_RESOURCE_STATES srcState = resolve ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE;
    const D3D12_RESOURCE_STATES dstState = resolve ? D3D12_RESOURCE_STATE_RESOLVE_DEST : D3D12_RESOURCE_STATE_COPY_DEST;
    D3D12_RESOURCE_BARRIER b[2]{};
    b[0].Type = b[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b[0].Transition.pResource = source;
    b[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b[0].Transition.StateBefore = state;
    b[0].Transition.StateAfter = srcState;
    b[1].Transition.pResource = slots_[slot].Get();
    b[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    b[1].Transition.StateAfter = dstState;
    const UINT count = state == srcState ? 1 : 2;
    list_->ResourceBarrier(count, state == srcState ? &b[1] : b);
    if (resolve) list_->ResolveSubresource(slots_[slot].Get(), 0, source, 0, resolveFormat);
    else list_->CopyResource(slots_[slot].Get(), source);
    std::swap(b[0].Transition.StateBefore, b[0].Transition.StateAfter);
    std::swap(b[1].Transition.StateBefore, b[1].Transition.StateAfter);
    list_->ResourceBarrier(count, state == srcState ? &b[1] : b);
    if (FAILED(list_->Close())) return 0;
    queue_->Wait(free_.Get(), waitFree);
    ID3D12CommandList* lists[] = {list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    queue_->Signal(ready_.Get(), signalReady);
    a.value = ++copyValue_;
    queue_->Signal(copyFence_.Get(), a.value);
    return a.value;
}

}  // namespace pfn
