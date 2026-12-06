// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include <wrl/client.h>

#include <algorithm>
#include <vector>

#include "../core/Log.h"
#include "../engine/Engine.h"
#include "../engine/Store.h"
#include "../engine/TestDump.h"
#include "../hooks/Hooks.h"
#include "DepthCapture.h"
#include "GameSide.h"
#include "depth_copy_ps.h"
#include "depth_copy_vs.h"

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

// The game's depth into the engine's twin, on the game's device: a copy into a texture of its own that
// can be read (the game's depth buffer may not be), then one triangle that writes it as floats. The
// game's whole pipeline state is put aside for it and given back exactly (SwapDeviceContextState).
class DepthCopier {
public:
    bool init(ID3D11Device* device, ID3D11DeviceContext* ctx) {
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&device1_))) || FAILED(ctx->QueryInterface(IID_PPV_ARGS(&ctx1_)))) return false;
        hooks::Internal guard;
        if (FAILED(device->CreateVertexShader(g_depth_copy_vs, sizeof g_depth_copy_vs, nullptr, &vs_)) ||
            FAILED(device->CreatePixelShader(g_depth_copy_ps, sizeof g_depth_copy_ps, nullptr, &ps_)))
            return false;
        const D3D_FEATURE_LEVEL level = device->GetFeatureLevel();
        const UINT flags = (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0;
        return SUCCEEDED(device1_->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), nullptr, &state_));
    }
    bool copy(ID3D11Texture2D* source, DXGI_FORMAT typeless, ID3D11RenderTargetView* target, UINT w, UINT h) {
        DXGI_FORMAT view = DXGI_FORMAT_UNKNOWN;
        switch (typeless) {
        case DXGI_FORMAT_R24G8_TYPELESS: view = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; break;
        case DXGI_FORMAT_R32_TYPELESS: view = DXGI_FORMAT_R32_FLOAT; break;
        case DXGI_FORMAT_R16_TYPELESS: view = DXGI_FORMAT_R16_UNORM; break;
        case DXGI_FORMAT_R32G8X24_TYPELESS: view = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS; break;
        default: return false;
        }
        hooks::Internal guard;
        if (!readable_ || format_ != typeless || w_ != w || h_ != h) {
            readable_.Reset();
            srv_.Reset();
            D3D11_TEXTURE2D_DESC d{};
            d.Width = w;
            d.Height = h;
            d.MipLevels = d.ArraySize = 1;
            d.Format = typeless;
            d.SampleDesc.Count = 1;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SHADER_RESOURCE_VIEW_DESC v{};
            v.Format = view;
            v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            v.Texture2D.MipLevels = 1;
            ComPtr<ID3D11Device> device;
            ctx1_->GetDevice(&device);
            if (FAILED(device->CreateTexture2D(&d, nullptr, &readable_)) || FAILED(device->CreateShaderResourceView(readable_.Get(), &v, &srv_))) {
                readable_.Reset();
                return false;
            }
            format_ = typeless;
            w_ = w;
            h_ = h;
        }
        ctx1_->CopyResource(readable_.Get(), source);
        ComPtr<ID3DDeviceContextState> game;
        ctx1_->SwapDeviceContextState(state_.Get(), &game);
        ctx1_->IASetInputLayout(nullptr);
        ctx1_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx1_->VSSetShader(vs_.Get(), nullptr, 0);
        ctx1_->PSSetShader(ps_.Get(), nullptr, 0);
        ctx1_->PSSetShaderResources(0, 1, srv_.GetAddressOf());
        ctx1_->OMSetRenderTargets(1, &target, nullptr);
        const D3D11_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
        ctx1_->RSSetViewports(1, &vp);
        ctx1_->Draw(3, 0);
        ID3D11ShaderResourceView* none = nullptr;
        ctx1_->PSSetShaderResources(0, 1, &none);
        ctx1_->OMSetRenderTargets(0, nullptr, nullptr);
        ctx1_->SwapDeviceContextState(game.Get(), nullptr);
        return true;
    }

private:
    ComPtr<ID3D11Device1> device1_;
    ComPtr<ID3D11DeviceContext1> ctx1_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3DDeviceContextState> state_;
    ComPtr<ID3D11Texture2D> readable_;
    ComPtr<ID3D11ShaderResourceView> srv_;
    DXGI_FORMAT format_ = DXGI_FORMAT_UNKNOWN;
    UINT w_ = 0, h_ = 0;
};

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
        // Aside first: the buffer the game has stays until the new one exists.
        ComPtr<ID3D11Texture2D> made;
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &made))) { why = "the game's back buffer could not be made"; return false; }
        dropBuffers();
        buffer_ = made;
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
        for (auto& t : twinTargets_) t.Reset();
        buffer_.Reset();
        shown_.Reset();
        scratch_.Reset();
        if (ctx_) ctx_->Flush();
    }

    // Direct3D 11 has one buffer the game draws into, and PushFPS Native never touches it: what the game
    // did not draw again is still there from the frame before. So a present of dirty rectangles alone needs
    // nothing: the buffer is the whole frame. A scroll does: Windows would move a part of the frame before,
    // which the game did not draw at its new place.
    bool composePartial(UINT, const DXGI_PRESENT_PARAMETERS& parts) override {
        if (!buffer_) return false;
        if (multisampled_) return !parts.pScrollRect;
        D3D11_TEXTURE2D_DESC d{};
        buffer_->GetDesc(&d);
        hooks::Internal guard;
        if (!shown_) {
            // The first present of parts: from here on the frame shown is kept after every present
            // (afterPresent), for a scroll to move. For this very present it is not there yet: the buffer as
            // it is stands in for it, which is the frame before but for this frame's own dirty rectangles.
            D3D11_TEXTURE2D_DESC sd = d;
            sd.BindFlags = D3D11_BIND_RENDER_TARGET;
            sd.MiscFlags = 0;
            if (FAILED(device_->CreateTexture2D(&sd, nullptr, &shown_)) || FAILED(device_->CreateTexture2D(&sd, nullptr, &scratch_))) {
                shown_.Reset();
                scratch_.Reset();
                return !parts.pScrollRect;
            }
            ctx_->CopyResource(shown_.Get(), buffer_.Get());
        }
        if (!parts.pScrollRect) return true;
        // The frame before, its scrolled part moved, then what the game drew for this frame.
        const LONG w = LONG(d.Width), h = LONG(d.Height);
        const POINT offset = parts.pScrollOffset ? *parts.pScrollOffset : POINT{0, 0};
        ctx_->CopyResource(scratch_.Get(), shown_.Get());
        RECT to = *parts.pScrollRect;                      // where the moved part lands
        to.left = std::max(to.left, std::max<LONG>(0, offset.x));
        to.top = std::max(to.top, std::max<LONG>(0, offset.y));
        to.right = std::min(to.right, std::min(w, w + offset.x));
        to.bottom = std::min(to.bottom, std::min(h, h + offset.y));
        if (to.right > to.left && to.bottom > to.top) {
            const D3D11_BOX from{UINT(to.left - offset.x), UINT(to.top - offset.y), 0, UINT(to.right - offset.x), UINT(to.bottom - offset.y), 1};
            ctx_->CopySubresourceRegion(scratch_.Get(), 0, UINT(to.left), UINT(to.top), 0, shown_.Get(), 0, &from);
        }
        for (UINT i = 0; i < parts.DirtyRectsCount && parts.pDirtyRects; ++i) {
            RECT r = parts.pDirtyRects[i];
            r.left = std::max<LONG>(r.left, 0);
            r.top = std::max<LONG>(r.top, 0);
            r.right = std::min(r.right, w);
            r.bottom = std::min(r.bottom, h);
            if (r.right <= r.left || r.bottom <= r.top) continue;
            const D3D11_BOX box{UINT(r.left), UINT(r.top), 0, UINT(r.right), UINT(r.bottom), 1};
            ctx_->CopySubresourceRegion(scratch_.Get(), 0, UINT(r.left), UINT(r.top), 0, buffer_.Get(), 0, &box);
        }
        ctx_->CopyResource(buffer_.Get(), scratch_.Get());
        return true;
    }

    void afterPresent(UINT) override {
        if (shown_ && buffer_) ctx_->CopyResource(shown_.Get(), buffer_.Get());
    }

    bool presentsFrom(IUnknown* queue) override {
        ComPtr<IUnknown> asked, mine;
        return queue && SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&asked))) && SUCCEEDED(device_.As(&mine)) && asked == mine;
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
            if (depth.source && !copierTried_) {
                copierTried_ = true;
                copierOk_ = copier_.init(device_.Get(), ctx_.Get());
                if (!copierOk_) PFN_LOG("depth: the game's device cannot copy its depth (no Direct3D 11.1 context state)");
            }
            if (depth.source && (!copierOk_ || !engine.enableDepth())) depth = Depth::Frame{};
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
                twinTargets_[i].Reset();
                if (engine.depthHandle(i) && (FAILED(d1->OpenSharedResource1(engine.depthHandle(i), IID_PPV_ARGS(&twins_[i]))) ||
                                              FAILED(device_->CreateRenderTargetView(twins_[i].Get(), nullptr, &twinTargets_[i])))) {
                    twins_[i].Reset();
                    twinTargets_[i].Reset();
                    PFN_LOG("game side: depth texture %d could not be opened (frames go without depth)", i);
                }
            }
            slotsGeneration_ = engine.generation();
        }
        ctx4_->Wait(free_.Get(), waitFree);
        if (multisampled_) ctx_->ResolveSubresource(slots_[slot].Get(), 0, buffer_.Get(), 0, storage_);
        else ctx_->CopyResource(slots_[slot].Get(), buffer_.Get());
        if (depth.source && twinTargets_[slot] && copier_.copy(depth.source, depth.format, twinTargets_[slot].Get(), width_, height_)) depthCopied_ = depth.convention;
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
    ComPtr<ID3D11Texture2D> shown_, scratch_;           // partial presents: the frame last shown, and one being put together
    using Depth = depth::Capture<depth::Api11>;
    ComPtr<ID3D11Texture2D> slots_[Engine::kSlots];
    ComPtr<ID3D11Texture2D> twins_[Engine::kSlots];     // the engine's depth twins, opened on the game's device
    ComPtr<ID3D11RenderTargetView> twinTargets_[Engine::kSlots];
    DepthCopier copier_;
    bool copierTried_ = false, copierOk_ = false;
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
