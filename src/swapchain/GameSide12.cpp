// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include <wrl/client.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "../core/Log.h"
#include "../engine/Engine.h"
#include "../hooks/Hooks.h"
#include "GameSide.h"

using Microsoft::WRL::ComPtr;

namespace pfn {
namespace {

class GameSide12 final : public GameSide {
public:
    explicit GameSide12(ID3D12CommandQueue* queue) : queue_(queue) {}
    ~GameSide12() override {
        dropBuffers();
        if (event_) CloseHandle(event_);
    }

    bool init(Engine& engine, std::string& why) override {
        if (FAILED(queue_->GetDevice(IID_PPV_ARGS(&device_)))) { why = "the game's Direct3D 12 device"; return false; }
        const D3D12_COMMAND_QUEUE_DESC qd = queue_->GetDesc();
        if (qd.Type != D3D12_COMMAND_LIST_TYPE_DIRECT) { why = "the swapchain's queue is not a direct queue"; return false; }
        if (FAILED(device_->OpenSharedHandle(engine.readyFenceHandle(), IID_PPV_ARGS(&ready_))) ||
            FAILED(device_->OpenSharedHandle(engine.freeFenceHandle(), IID_PPV_ARGS(&free_)))) {
            why = "the shared fences could not be opened on the game's device";
            return false;
        }
        if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&copyFence_)))) { why = "a fence on the game's device"; return false; }
        for (auto& a : allocators_)
            if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a.allocator)))) { why = "a command allocator"; return false; }
        if (FAILED(device_->CreateCommandList(qd.NodeMask, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators_[0].allocator.Get(), nullptr, IID_PPV_ARGS(&list_)))) {
            why = "a command list";
            return false;
        }
        list_->Close();
        list_->SetName(L"PushFPS Native frame copy");
        event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        node_ = qd.NodeMask;
        return event_ != nullptr || (why = "an event", false);
    }

    bool makeBuffers(UINT count, UINT width, UINT height, DXGI_FORMAT format, DXGI_FORMAT, UINT usage, DXGI_SAMPLE_DESC, std::string& why) override {
        const DXGI_FORMAT typeless = typelessFormat(format);
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        hp.CreationNodeMask = hp.VisibleNodeMask = node_ ? node_ : 1;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = width;
        d.Height = height;
        d.DepthOrArraySize = 1;
        d.MipLevels = 1;
        d.Format = typeless != DXGI_FORMAT_UNKNOWN ? typeless : format;
        d.SampleDesc.Count = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        if (usage & DXGI_USAGE_UNORDERED_ACCESS) d.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        // Aside first: the buffers the game has stay until every new one exists.
        std::vector<ComPtr<ID3D12Resource>> made(count);
        for (UINT i = 0; i < count; ++i) {
            if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_PRESENT, nullptr, IID_PPV_ARGS(&made[i])))) {
                why = "the game's back buffers could not be made";
                return false;
            }
            wchar_t name[64];
            swprintf(name, 64, L"PushFPS Native back buffer %u", i);
            made[i]->SetName(name);
        }
        dropBuffers();
        buffers_ = std::move(made);
        typeless_ = typeless != DXGI_FORMAT_UNKNOWN;
        if (typeless_)
            for (auto& b : buffers_) hooks::registerTypeless(b.Get(), format);
        return true;
    }

    void dropBuffers() override {
        waitIdle();
        for (auto& b : buffers_)
            if (typeless_) hooks::unregisterTypeless(b.Get());
        buffers_.clear();
        scratch_.Reset();
        for (auto& s : slots_) s.Reset();
        slotsGeneration_ = ~0u;
    }

    bool buffersInUse() override {
        for (auto& b : buffers_) {
            b->AddRef();
            if (b->Release() > 1) return true;
        }
        return false;
    }

    HRESULT getBuffer(UINT index, REFIID riid, void** out) override {
        if (index >= buffers_.size()) return DXGI_ERROR_INVALID_CALL;
        return buffers_[index]->QueryInterface(riid, out);
    }

    UINT bufferCount() const override { return UINT(buffers_.size()); }

    bool presentsFrom(IUnknown* queue) override {
        ComPtr<ID3D12CommandQueue> asked;
        if (!queue || FAILED(queue->QueryInterface(IID_PPV_ARGS(&asked)))) return false;
        if (asked == queue_) return true;
        // Another queue of the game's: frames are copied on it from here on, once everything queued on the
        // one before has finished.
        ComPtr<ID3D12Device> its;
        const D3D12_COMMAND_QUEUE_DESC qd = asked->GetDesc();
        if (FAILED(asked->GetDevice(IID_PPV_ARGS(&its))) || its != device_ || qd.Type != D3D12_COMMAND_LIST_TYPE_DIRECT || qd.NodeMask != node_) return false;
        waitIdle();
        queue_ = asked;
        PFN_LOG("game side: frames are presented from another queue of the game's from here on");
        return true;
    }

    bool copy(Engine& engine, UINT buffer, int slot, UINT64 waitFree, UINT64 signalReady) override {
        if (buffer >= buffers_.size()) return false;
        if (slotsGeneration_ != engine.generation()) {
            waitIdle();
            for (int i = 0; i < Engine::kSlots; ++i) {
                slots_[i].Reset();
                if (FAILED(device_->OpenSharedHandle(engine.slotHandle(i), IID_PPV_ARGS(&slots_[i])))) {
                    PFN_LOG("game side: shared texture %d could not be opened on Direct3D 12", i);
                    return false;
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
        if (FAILED(a.allocator->Reset()) || FAILED(list_->Reset(a.allocator.Get(), nullptr))) return false;
        D3D12_RESOURCE_BARRIER b[2]{};
        b[0].Type = b[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b[0].Transition.pResource = buffers_[buffer].Get();
        b[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        b[1].Transition.pResource = slots_[slot].Get();
        b[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        b[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        list_->ResourceBarrier(2, b);
        list_->CopyResource(slots_[slot].Get(), buffers_[buffer].Get());
        std::swap(b[0].Transition.StateBefore, b[0].Transition.StateAfter);
        std::swap(b[1].Transition.StateBefore, b[1].Transition.StateAfter);
        list_->ResourceBarrier(2, b);
        if (FAILED(list_->Close())) return false;
        queue_->Wait(free_.Get(), waitFree);
        ID3D12CommandList* lists[] = {list_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        queue_->Signal(ready_.Get(), signalReady);
        a.value = ++copyValue_;
        queue_->Signal(copyFence_.Get(), a.value);
        return true;
    }

    // The frame before is the buffer presented before this one (each was brought to its whole frame when it
    // was presented). The frame for this present: that frame, its scrolled part moved, with the dirty
    // rectangles as the game drew them into this buffer; put together in a texture of its own and copied
    // into the buffer, on the game's queue, before the buffer is copied for PushFPS Native.
    bool composePartial(UINT buffer, const DXGI_PRESENT_PARAMETERS& parts) override {
        const UINT count = UINT(buffers_.size());
        if (buffer >= count || count < 2) return false;
        ID3D12Resource* now = buffers_[buffer].Get();
        ID3D12Resource* before = buffers_[(buffer + count - 1) % count].Get();
        const D3D12_RESOURCE_DESC d = now->GetDesc();
        if (!scratch_) {
            D3D12_HEAP_PROPERTIES hp{};
            hp.Type = D3D12_HEAP_TYPE_DEFAULT;
            hp.CreationNodeMask = hp.VisibleNodeMask = node_ ? node_ : 1;
            D3D12_RESOURCE_DESC sd = d;
            sd.Flags = D3D12_RESOURCE_FLAG_NONE;
            if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &sd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&scratch_)))) return false;
        }
        Allocator& a = allocators_[next_];
        next_ = (next_ + 1) % kAllocators;
        if (copyFence_->GetCompletedValue() < a.value) {
            copyFence_->SetEventOnCompletion(a.value, event_);
            WaitForSingleObject(event_, 2000);
        }
        if (FAILED(a.allocator->Reset()) || FAILED(list_->Reset(a.allocator.Get(), nullptr))) return false;
        const auto to = [](ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES state) {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = r;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = from;
            b.Transition.StateAfter = state;
            return b;
        };
        const auto place = [](ID3D12Resource* r) {
            D3D12_TEXTURE_COPY_LOCATION l{};
            l.pResource = r;
            l.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            return l;
        };
        const LONG w = LONG(d.Width), h = LONG(d.Height);
        D3D12_RESOURCE_BARRIER in[] = {to(before, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE), to(now, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE)};
        list_->ResourceBarrier(2, in);
        list_->CopyResource(scratch_.Get(), before);
        const D3D12_TEXTURE_COPY_LOCATION dst = place(scratch_.Get()), fromBefore = place(before), fromNow = place(now);
        if (parts.pScrollRect) {
            const POINT offset = parts.pScrollOffset ? *parts.pScrollOffset : POINT{0, 0};
            RECT at = *parts.pScrollRect;                  // where the moved part lands
            at.left = std::max(at.left, std::max<LONG>(0, offset.x));
            at.top = std::max(at.top, std::max<LONG>(0, offset.y));
            at.right = std::min(at.right, std::min(w, w + offset.x));
            at.bottom = std::min(at.bottom, std::min(h, h + offset.y));
            if (at.right > at.left && at.bottom > at.top) {
                const D3D12_BOX box{UINT(at.left - offset.x), UINT(at.top - offset.y), 0, UINT(at.right - offset.x), UINT(at.bottom - offset.y), 1};
                list_->CopyTextureRegion(&dst, UINT(at.left), UINT(at.top), 0, &fromBefore, &box);
            }
        }
        for (UINT i = 0; i < parts.DirtyRectsCount && parts.pDirtyRects; ++i) {
            RECT r = parts.pDirtyRects[i];
            r.left = std::max<LONG>(r.left, 0);
            r.top = std::max<LONG>(r.top, 0);
            r.right = std::min(r.right, w);
            r.bottom = std::min(r.bottom, h);
            if (r.right <= r.left || r.bottom <= r.top) continue;
            const D3D12_BOX box{UINT(r.left), UINT(r.top), 0, UINT(r.right), UINT(r.bottom), 1};
            list_->CopyTextureRegion(&dst, UINT(r.left), UINT(r.top), 0, &fromNow, &box);
        }
        D3D12_RESOURCE_BARRIER turn[] = {to(now, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST),
                                         to(scratch_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE)};
        list_->ResourceBarrier(2, turn);
        list_->CopyResource(now, scratch_.Get());
        D3D12_RESOURCE_BARRIER out[] = {to(now, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT), to(before, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT),
                                        to(scratch_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST)};
        list_->ResourceBarrier(3, out);
        if (FAILED(list_->Close())) return false;
        ID3D12CommandList* lists[] = {list_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        a.value = ++copyValue_;
        queue_->Signal(copyFence_.Get(), a.value);
        return true;
    }

    const char* api() const override { return "Direct3D 12"; }

private:
    void waitIdle() {
        if (!copyFence_ || copyFence_->GetCompletedValue() >= copyValue_) return;
        copyFence_->SetEventOnCompletion(copyValue_, event_);
        WaitForSingleObject(event_, 5000);
    }

    static constexpr int kAllocators = 4;
    struct Allocator {
        ComPtr<ID3D12CommandAllocator> allocator;
        UINT64 value = 0;
    };
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12Fence> ready_, free_, copyFence_;
    ComPtr<ID3D12GraphicsCommandList> list_;
    Allocator allocators_[kAllocators];
    int next_ = 0;
    UINT64 copyValue_ = 0;
    HANDLE event_ = nullptr;
    UINT node_ = 0;
    std::vector<ComPtr<ID3D12Resource>> buffers_;
    ComPtr<ID3D12Resource> scratch_;          // partial presents: the frame being put together
    ComPtr<ID3D12Resource> slots_[Engine::kSlots];
    unsigned slotsGeneration_ = ~0u;
    bool typeless_ = false;
};

}  // namespace

std::unique_ptr<GameSide> makeGameSide12(ID3D12CommandQueue* queue) { return std::make_unique<GameSide12>(queue); }

}  // namespace pfn
