// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Direct3D 10's half. Direct3D 10 opens neither shared fences nor NT handles, so the frames go through
// shared textures with a keyed mutex (legacy handles, Engine::Init::keyedMutex): the game's copy
// takes key 0 and gives key 1, PushFPS Native's presenter takes key 1 and gives key 0. On a card without
// keyed mutexes (Engine::processorSync) they are plain shared textures: the copy is waited for here, on the
// processor, before the frame is handed over (the engine waits for its own reading before giving a texture
// back). Direct3D 10 swapchain buffers are made in the game's own format (sRGB formats included, as DXGI
// did then).
#include <d3d10_1.h>
#include <wrl/client.h>

#include <cstdio>

#include "../core/Log.h"
#include "../engine/Engine.h"
#include "../hooks/Hooks.h"
#include "GameSide.h"

using Microsoft::WRL::ComPtr;

namespace pfn {
namespace {

class GameSide10 final : public GameSide {
public:
    explicit GameSide10(ID3D10Device* device) : device_(device) {}
    ~GameSide10() override { dropBuffers(); }

    bool init(Engine& engine, std::string& why) override {
        if (!engine.keyedMutex() && !engine.processorSync()) { why = "the engine was not made for Direct3D 10"; return false; }
        // Opened now, while the game can still get its own swapchain if this card cannot share them. Keyed
        // mutexes first; plain shared textures handed over on the processor when this card refuses those.
        if (!open(engine, why)) {
            if (!engine.keyedMutex()) return false;
            PFN_LOG("game side: %s; trying shared textures without keyed mutexes", why.c_str());
            if (!engine.fallBackToProcessorSync(why)) return false;
            slotsGeneration_ = ~0u;
            if (!open(engine, why)) return false;
        }
        return true;
    }

    bool makeBuffers(UINT, UINT width, UINT height, DXGI_FORMAT format, DXGI_FORMAT storage, UINT usage, DXGI_SAMPLE_DESC samples,
                     std::string& why) override {
        D3D10_TEXTURE2D_DESC d{};
        d.Width = width;
        d.Height = height;
        d.MipLevels = d.ArraySize = 1;
        d.Format = format;
        d.SampleDesc = samples.Count ? samples : DXGI_SAMPLE_DESC{1, 0};
        d.Usage = D3D10_USAGE_DEFAULT;
        d.BindFlags = D3D10_BIND_RENDER_TARGET;
        if (d.SampleDesc.Count == 1 || (usage & DXGI_USAGE_SHADER_INPUT)) d.BindFlags |= D3D10_BIND_SHADER_RESOURCE;
        hooks::Internal guard;
        // Aside first: the buffer the game has stays until the new one exists.
        ComPtr<ID3D10Texture2D> made;
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &made))) { why = "the game's back buffer could not be made"; return false; }
        buffer_ = made;
        storage_ = storage;
        multisampled_ = d.SampleDesc.Count > 1;
        return true;
    }

    void dropBuffers() override {
        slotsGeneration_ = ~0u;
        for (auto& s : slots_) s.Reset();
        for (auto& m : mutexes_) m.Reset();
        buffer_.Reset();
        if (device_) device_->Flush();
    }

    bool buffersInUse() override {
        if (!buffer_) return false;
        buffer_->AddRef();
        return buffer_->Release() > 1;
    }

    HRESULT getBuffer(UINT, REFIID riid, void** out) override {
        if (!buffer_) return DXGI_ERROR_INVALID_CALL;
        return buffer_->QueryInterface(riid, out);
    }

    UINT bufferCount() const override { return 1; }
    bool keyed() const override { return true; }
    bool presentsFrom(IUnknown* queue) override {
        ComPtr<IUnknown> asked, mine;
        return queue && device_ && SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&asked))) && SUCCEEDED(device_->QueryInterface(IID_PPV_ARGS(&mine))) && asked == mine;
    }

    // The engine's shared textures, opened on the game's device (again after the engine made new ones).
    bool open(Engine& engine, std::string& why) {
        if (slotsGeneration_ == engine.generation()) return true;
        hooks::Internal guard;
        for (int i = 0; i < Engine::kSlots; ++i) {
            slots_[i].Reset();
            mutexes_[i].Reset();
            HRESULT hr = device_->OpenSharedResource(engine.slotHandle(i), IID_PPV_ARGS(&slots_[i]));
            if (FAILED(hr)) {          // some drivers hand out only the resource or the DXGI interface
                ComPtr<ID3D10Resource> r;
                ComPtr<IDXGIResource> d;
                if (SUCCEEDED(device_->OpenSharedResource(engine.slotHandle(i), IID_PPV_ARGS(&r)))) hr = r.As(&slots_[i]);
                else if (SUCCEEDED(device_->OpenSharedResource(engine.slotHandle(i), IID_PPV_ARGS(&d)))) hr = d.As(&slots_[i]);
            }
            if (SUCCEEDED(hr) && engine.keyedMutex()) hr = slots_[i].As(&mutexes_[i]);
            if (FAILED(hr)) {
                char t[96];
                std::snprintf(t, sizeof t, "Direct3D 10 cannot open PushFPS Native's frames on this graphics card (0x%08lx)", static_cast<unsigned long>(hr));
                why = t;
                slots_[i].Reset();
                return false;
            }
        }
        // Handed over on the processor (from the start, or since the keyed mutexes failed): the end of each
        // copy is waited for with an event query.
        if (!engine.keyedMutex() && !done_) {
            D3D10_QUERY_DESC qd{D3D10_QUERY_EVENT, 0};
            if (FAILED(device_->CreateQuery(&qd, &done_))) { why = "a Direct3D 10 event query"; return false; }
        }
        slotsGeneration_ = engine.generation();
        return true;
    }

    bool copy(Engine& engine, UINT, int slot, UINT64, UINT64) override {
        if (slotsGeneration_ != engine.generation()) {
            std::string why;
            if (!open(engine, why)) {
                PFN_LOG("game side: %s", why.c_str());
                return false;
            }
        }
        // The key (0: the game may write) is the game's only when AcquireSync says S_OK: a timeout and an
        // abandoned mutex are not failures as an HRESULT, and neither gives the right to write or to release.
        IDXGIKeyedMutex* km = mutexes_[slot].Get();
        if (km && km->AcquireSync(0, 1000) != S_OK) {
            PFN_LOG("game side: a shared texture was not handed back in 1 s");
            return false;
        }
        if (multisampled_) device_->ResolveSubresource(slots_[slot].Get(), 0, buffer_.Get(), 0, storage_);
        else device_->CopyResource(slots_[slot].Get(), buffer_.Get());
        if (km) {
            km->ReleaseSync(1);
            device_->Flush();
            return true;
        }
        // Processor sync: the copy has finished before the frame is handed over.
        if (!done_) return false;
        done_->End();
        device_->Flush();
        // A copy of one frame takes a fraction of a millisecond: asked a few times at once, then with the
        // thread asleep in between, for at most a second.
        const DWORD start = GetTickCount();
        BOOL finished = FALSE;
        for (int asked = 0; done_->GetData(&finished, sizeof finished, 0) != S_OK || !finished; ++asked) {
            if (GetTickCount() - start > 1000) {
                PFN_LOG("game side: a copy did not finish in 1 s");
                return false;
            }
            if (asked < 64) SwitchToThread();
            else Sleep(1);
        }
        return true;
    }

    const char* api() const override { return "Direct3D 10"; }

private:
    ComPtr<ID3D10Device> device_;
    ComPtr<ID3D10Texture2D> buffer_;
    ComPtr<ID3D10Texture2D> slots_[Engine::kSlots];
    ComPtr<IDXGIKeyedMutex> mutexes_[Engine::kSlots];
    ComPtr<ID3D10Query> done_;          // processor sync: the end of a copy
    unsigned slotsGeneration_ = ~0u;
    DXGI_FORMAT storage_ = DXGI_FORMAT_UNKNOWN;
    bool multisampled_ = false;
};

}  // namespace

std::unique_ptr<GameSide> makeGameSide10(ID3D10Device* device) { return std::make_unique<GameSide10>(device); }

}  // namespace pfn
