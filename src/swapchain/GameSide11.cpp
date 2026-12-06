// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include <wrl/client.h>

#include <vector>

#include "../core/Log.h"
#include "../engine/Engine.h"
#include "../engine/Store.h"
#include "../engine/TestDump.h"
#include "../hooks/Hooks.h"
#include "DepthCapture.h"
#include "GameSide.h"

using Microsoft::WRL::ComPtr;

namespace pfn {

DXGI_FORMAT storageFormat(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_UNORM: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

DXGI_FORMAT typelessFormat(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_TYPELESS;
    case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_TYPELESS;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

namespace {

class GameSide11 final : public GameSide {
public:
    explicit GameSide11(ID3D11Device* device) : device_(device) {}
    ~GameSide11() override {
        if (ctx_) Depth::forget(ctx_.Get());
        dropBuffers();
    }

    bool init(Engine& engine, std::string& why) override {
        if (FAILED(device_.As(&device5_))) { why = "the game's Direct3D 11 device has no shared fences (Windows 10 1703 or newer)"; return false; }
        device_->GetImmediateContext(&ctx_);
        if (FAILED(ctx_.As(&ctx4_))) { why = "the game's Direct3D 11 context has no fences"; return false; }
        if (FAILED(device5_->OpenSharedFence(engine.readyFenceHandle(), IID_PPV_ARGS(&ready_))) ||
            FAILED(device5_->OpenSharedFence(engine.freeFenceHandle(), IID_PPV_ARGS(&free_)))) {
            why = "the shared fences could not be opened on the game's device";
            return false;
        }
        return true;
    }

    bool makeBuffers(UINT, UINT width, UINT height, DXGI_FORMAT format, DXGI_FORMAT storage, UINT usage, DXGI_SAMPLE_DESC samples,
                     std::string& why) override {
        dropBuffers();
        const DXGI_FORMAT typeless = typelessFormat(format);
        D3D11_TEXTURE2D_DESC d{};
        d.Width = width;
        d.Height = height;
        d.MipLevels = d.ArraySize = 1;
        d.Format = typeless != DXGI_FORMAT_UNKNOWN ? typeless : format;
        d.SampleDesc = samples.Count ? samples : DXGI_SAMPLE_DESC{1, 0};
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (d.SampleDesc.Count == 1 || (usage & DXGI_USAGE_SHADER_INPUT)) d.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
        if (usage & DXGI_USAGE_UNORDERED_ACCESS) d.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
        hooks::Internal guard;
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &buffer_))) { why = "the game's back buffer could not be made"; return false; }
        format_ = format;
        storage_ = storage;
        width_ = width;
        height_ = height;
        multisampled_ = d.SampleDesc.Count > 1;
        if (typeless != DXGI_FORMAT_UNKNOWN) hooks::registerTypeless(buffer_.Get(), format);
        typeless_ = typeless != DXGI_FORMAT_UNKNOWN;
        return true;
    }

    void dropBuffers() override {
        if (!buffer_) return;
        if (typeless_) hooks::unregisterTypeless(buffer_.Get());
        slotsGeneration_ = ~0u;
        for (auto& s : slots_) s.Reset();
        for (auto& t : twins_) t.Reset();
        buffer_.Reset();
        if (ctx_) ctx_->Flush();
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

    bool copy(Engine& engine, UINT, int slot, UINT64 waitFree, UINT64 signalReady) override {
        depthCopied_ = 0;
        // The game's depth buffer, while frame generation runs with "Use the game's depth" on.
        Settings set = Store::get().settings();
        if (testMode_ < 0) testMode_ = TestDump::environmentSettings(testSettings_) ? 1 : 0;
        if (testMode_) set = testSettings_;
        const bool wantDepth = set.enabled && set.useDepth && set.fgMultiplier > 1;
        Depth::Frame depth;
        if (wantDepth && Depth::follow(ctx_.Get(), width_, height_)) {
            depth = Depth::atPresent(ctx_.Get());
            if (depth.source && engine.depthFormat() != depth.format && !engine.enableDepth(depth.format)) depth = Depth::Frame{};
        }
        if (slotsGeneration_ != engine.generation()) {
            ComPtr<ID3D11Device1> d1;
            if (FAILED(device_.As(&d1))) return false;
            for (int i = 0; i < Engine::kSlots; ++i) {
                slots_[i].Reset();
                if (FAILED(d1->OpenSharedResource1(engine.slotHandle(i), IID_PPV_ARGS(&slots_[i])))) {
                    PFN_LOG("game side: shared texture %d could not be opened", i);
                    return false;
                }
                twins_[i].Reset();
                if (engine.depthHandle(i) && FAILED(d1->OpenSharedResource1(engine.depthHandle(i), IID_PPV_ARGS(&twins_[i]))))
                    PFN_LOG("game side: depth texture %d could not be opened (frames go without depth)", i);
            }
            slotsGeneration_ = engine.generation();
        }
        ctx4_->Wait(free_.Get(), waitFree);
        if (multisampled_) ctx_->ResolveSubresource(slots_[slot].Get(), 0, buffer_.Get(), 0, storage_);
        else ctx_->CopyResource(slots_[slot].Get(), buffer_.Get());
        if (depth.source && twins_[slot] && engine.depthFormat() == depth.format) {
            ctx_->CopyResource(twins_[slot].Get(), depth.source);
            depthCopied_ = depth.convention;
        }
        ctx4_->Signal(ready_.Get(), signalReady);
        ctx_->Flush();
        if (wantDepth) Depth::endFrame(ctx_.Get());
        return true;
    }

    int depthCopied() const override { return depthCopied_; }

    const char* api() const override { return "Direct3D 11"; }

private:
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11Device5> device5_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<ID3D11DeviceContext4> ctx4_;
    ComPtr<ID3D11Fence> ready_, free_;
    ComPtr<ID3D11Texture2D> buffer_;
    using Depth = depth::Capture<depth::Api11>;
    ComPtr<ID3D11Texture2D> slots_[Engine::kSlots];
    ComPtr<ID3D11Texture2D> twins_[Engine::kSlots];     // the engine's depth twins, opened on the game's device
    UINT width_ = 0, height_ = 0;
    int depthCopied_ = 0;
    int testMode_ = -1;
    Settings testSettings_;
    unsigned slotsGeneration_ = ~0u;
    DXGI_FORMAT format_ = DXGI_FORMAT_UNKNOWN, storage_ = DXGI_FORMAT_UNKNOWN;
    bool multisampled_ = false;
    bool typeless_ = false;
};

}  // namespace

std::unique_ptr<GameSide> makeGameSide11(ID3D11Device* device) { return std::make_unique<GameSide11>(device); }

}  // namespace pfn
