// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Direct3D 10's half. Direct3D 10 opens neither shared fences nor NT handles, so the frames go through
// shared textures with a keyed mutex (legacy handles, Engine::Init::keyedMutex): the game's copy
// takes key 0 and gives key 1, PushFPS Native's presenter takes key 1 and gives key 0. Direct3D 10
// swapchain buffers are made in the game's own format (sRGB formats included, as DXGI did then).
#include <d3d10_1.h>
#include <wrl/client.h>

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
        if (!engine.keyedMutex()) { why = "the engine was not made for Direct3D 10"; return false; }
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
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &buffer_))) { why = "the game's back buffer could not be made"; return false; }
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

    bool copy(Engine& engine, UINT, int slot, UINT64, UINT64) override {
        if (slotsGeneration_ != engine.generation()) {
            for (int i = 0; i < Engine::kSlots; ++i) {
                slots_[i].Reset();
                mutexes_[i].Reset();
                if (FAILED(device_->OpenSharedResource(engine.slotHandle(i), IID_PPV_ARGS(&slots_[i]))) || FAILED(slots_[i].As(&mutexes_[i]))) {
                    PFN_LOG("game side: shared texture %d could not be opened on Direct3D 10", i);
                    return false;
                }
            }
            slotsGeneration_ = engine.generation();
        }
        if (mutexes_[slot]->AcquireSync(0, 1000) != S_OK) {
            PFN_LOG("game side: a shared texture was not handed back in 1 s");
            return false;
        }
        if (multisampled_) device_->ResolveSubresource(slots_[slot].Get(), 0, buffer_.Get(), 0, storage_);
        else device_->CopyResource(slots_[slot].Get(), buffer_.Get());
        mutexes_[slot]->ReleaseSync(1);
        device_->Flush();
        return true;
    }

    const char* api() const override { return "Direct3D 10"; }

private:
    ComPtr<ID3D10Device> device_;
    ComPtr<ID3D10Texture2D> buffer_;
    ComPtr<ID3D10Texture2D> slots_[Engine::kSlots];
    ComPtr<IDXGIKeyedMutex> mutexes_[Engine::kSlots];
    unsigned slotsGeneration_ = ~0u;
    DXGI_FORMAT storage_ = DXGI_FORMAT_UNKNOWN;
    bool multisampled_ = false;
};

}  // namespace

std::unique_ptr<GameSide> makeGameSide10(ID3D10Device* device) { return std::make_unique<GameSide10>(device); }

}  // namespace pfn
