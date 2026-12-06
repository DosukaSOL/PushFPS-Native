// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The game's depth buffer, for Direct3D 11 (the way ReShade finds it): hooks on the game's
// context report every depth buffer bound, every draw and every clear to a DepthChooser, which picks
// the scene's depth buffer and says when to copy it. Only the context of the device whose swapchain
// PushFPS Native has is followed; deferred contexts (command lists) are not seen, so a game that draws
// its scene only through them gets no depth, and nothing else changes.
//
// The hooks are put in when frame generation first runs with "Use the game's depth" on, and stay; with
// it off they only pass the calls on. The vtable indices are checked against the Windows headers' C
// layout by VtableCheck.c at build time.
#pragma once
#include <d3d11_4.h>
#include <wrl/client.h>

#include <atomic>
#include <type_traits>

#include "../core/DepthChooser.h"
#include "../core/Log.h"
#include "../hooks/Hooks.h"

namespace pfn::depth {

// The typeless format of a depth texture's format family, or UNKNOWN for one PushFPS Native does not read.
inline DXGI_FORMAT typelessDepth(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_D24_UNORM_S8_UINT: case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_R24_UNORM_X8_TYPELESS: return DXGI_FORMAT_R24G8_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT: case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_R32_FLOAT: return DXGI_FORMAT_R32_TYPELESS;
    case DXGI_FORMAT_D16_UNORM: case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_R16_UNORM: return DXGI_FORMAT_R16_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS: return DXGI_FORMAT_R32G8X24_TYPELESS;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

struct Api11 {
    using Context = ID3D11DeviceContext;
    using Device = ID3D11Device;
    using Dsv = ID3D11DepthStencilView;
    using Rtv = ID3D11RenderTargetView;
    using Texture = ID3D11Texture2D;
    using Resource = ID3D11Resource;
    using TextureDesc = D3D11_TEXTURE2D_DESC;
    static constexpr UINT kClearDepth = D3D11_CLEAR_DEPTH;
    static constexpr int kDrawIndexed = 12, kDraw = 13, kDrawIndexedInstanced = 20, kDrawInstanced = 21, kSetTargets = 33, kSetTargetsUav = 34,
                         kDrawAuto = 38, kDrawIndexedInstancedIndirect = 39, kDrawInstancedIndirect = 40, kClearDepthView = 53, kClearState = 110;
    static constexpr const char* kName = "Direct3D 11";
    static void copy(Context* c, Texture* dst, Texture* src) { c->CopyResource(dst, src); }
    static bool create(Device* d, const TextureDesc& desc, Texture** out) { return SUCCEEDED(d->CreateTexture2D(&desc, nullptr, out)); }
    static void device(Context* c, Device** out) { c->GetDevice(out); }
};

template <class Api>
class Capture {
public:
    using Context = typename Api::Context;
    using Texture = typename Api::Texture;
    using Dsv = typename Api::Dsv;

    // This frame's depth, decided at Present: the texture to copy from (valid until endFrame()), its
    // typeless format and its convention (DepthChooser::Convention).
    struct Frame {
        Texture* source = nullptr;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        int convention = 0;
    };

    // The game's thread: follow `context` (the device's immediate context) for a back buffer of this
    // size; puts the hooks in the first time. False when they could not be put in.
    static bool follow(Context* context, UINT width, UINT height) {
        State& s = state();
        AcquireSRWLockExclusive(&s.lock);
        if (s.context != context) {
            s.chooser = DepthChooser{};
            s.chosenTex.Reset();
            s.saved.Reset();
            s.savedFrom = 0;
        }
        s.context = context;
        s.width = width;
        s.height = height;
        ReleaseSRWLockExclusive(&s.lock);
        if (s.installed.load()) return s.hooked;
        s.installed = true;
        s.hooked = install(context);
        if (s.hooked) PFN_LOG("depth: following %s's depth buffers", Api::kName);
        return s.hooked;
    }
    // Stops following it (the game side goes away).
    static void forget(Context* context) {
        State& s = state();
        AcquireSRWLockExclusive(&s.lock);
        if (s.context == context) {
            s.context = nullptr;
            s.chosenTex.Reset();
            s.saved.Reset();
            s.chooser = DepthChooser{};
        }
        ReleaseSRWLockExclusive(&s.lock);
    }

    // At Present, on the game's thread.
    static Frame atPresent(Context* context) {
        State& s = state();
        Frame f;
        AcquireSRWLockExclusive(&s.lock);
        if (s.context == context && s.chosenTex) {
            if (s.chooser.atPresent()) f.source = s.chosenTex.Get();
            else if (s.chooser.copied() && s.saved && s.savedFrom == s.chooser.chosen()) f.source = s.saved.Get();
            f.convention = s.chooser.convention();
            typename Api::TextureDesc d{};
            s.chosenTex->GetDesc(&d);
            f.format = typelessDepth(d.Format);
            if (!f.source || !f.convention || f.format == DXGI_FORMAT_UNKNOWN) f = Frame{};
        }
        ReleaseSRWLockExclusive(&s.lock);
        return f;
    }
    // After the frame's copy: picks the depth buffer for the next frame.
    static void endFrame(Context* context) {
        State& s = state();
        AcquireSRWLockExclusive(&s.lock);
        if (s.context == context) {
            const DepthChooser::Key before = s.chooser.chosen();
            const DepthChooser::Key now = s.chooser.endFrame();
            if (now != before) {
                s.chosenTex.Reset();
                for (auto& r : s.refs)
                    if (DepthChooser::Key(r.Get()) == now) s.chosenTex = r;
            }
            for (auto& r : s.refs) r.Reset();
            s.refCount = 0;
        }
        ReleaseSRWLockExclusive(&s.lock);
    }

private:
    struct State {
        SRWLOCK lock = SRWLOCK_INIT;
        Context* context = nullptr;          // the followed context (not owned: the game side holds it)
        UINT width = 0, height = 0;
        DepthChooser chooser;
        Microsoft::WRL::ComPtr<Texture> chosenTex;
        Microsoft::WRL::ComPtr<Texture> saved;   // a copy taken before a clear
        DepthChooser::Key savedFrom = 0;
        Microsoft::WRL::ComPtr<Texture> refs[64];   // this frame's eligible depth buffers, held until endFrame()
        int refCount = 0;
        std::atomic<bool> installed{false};
        bool hooked = false;
    };
    static State& state() {
        static State s;
        return s;
    }

    // The texture behind a depth view, if it is one PushFPS Native can use; holds it for this frame.
    static DepthChooser::Key keyOf(State& s, Dsv* dsv, bool& eligible) {
        eligible = false;
        if (!dsv) return 0;
        Microsoft::WRL::ComPtr<typename Api::Texture> tex;
        {
            Microsoft::WRL::ComPtr<typename Api::Resource> r;
            dsv->GetResource(&r);
            if (!r || FAILED(r.As(&tex))) return DepthChooser::Key(r.Get());
        }
        typename Api::TextureDesc d{};
        tex->GetDesc(&d);
        eligible = d.Width == s.width && d.Height == s.height && d.SampleDesc.Count == 1 && d.ArraySize == 1 && typelessDepth(d.Format) != DXGI_FORMAT_UNKNOWN;
        const DepthChooser::Key key = DepthChooser::Key(tex.Get());
        if (eligible) {
            bool held = false;
            for (int k = 0; k < s.refCount; ++k)
                if (DepthChooser::Key(s.refs[k].Get()) == key) held = true;
            if (!held && s.refCount < 64) s.refs[s.refCount++] = tex;
        }
        return key;
    }

    static void bound(Context* c, Dsv* dsv) {
        State& s = state();
        if (c != s.context || hooks::internalCall()) return;
        AcquireSRWLockExclusive(&s.lock);
        bool eligible = false;
        const DepthChooser::Key key = keyOf(s, dsv, eligible);
        s.chooser.bind(key, eligible);
        ReleaseSRWLockExclusive(&s.lock);
    }
    static void drawn(Context* c) {
        State& s = state();
        if (c == s.context) s.chooser.draw();      // no lock: counting only (see DepthChooser)
    }
    static void cleared(Context* c, Dsv* dsv, UINT flags, float depth) {
        State& s = state();
        if (c != s.context || !dsv || !(flags & Api::kClearDepth) || hooks::internalCall()) return;
        AcquireSRWLockExclusive(&s.lock);
        bool eligible = false;
        const DepthChooser::Key key = keyOf(s, dsv, eligible);
        if (s.chooser.clear(key, depth) && s.chosenTex) {
            typename Api::TextureDesc d{};
            s.chosenTex->GetDesc(&d);
            bool fits = false;
            if (s.saved) {
                typename Api::TextureDesc e{};
                s.saved->GetDesc(&e);
                fits = e.Width == d.Width && e.Height == d.Height && e.Format == typelessDepth(d.Format);
            }
            if (!fits) {
                s.saved.Reset();
                d.Format = typelessDepth(d.Format);
                d.BindFlags = 0;
                d.CPUAccessFlags = 0;
                d.MiscFlags = 0;
                d.Usage = decltype(d.Usage)(0);   // DEFAULT
                d.MipLevels = 1;
                Microsoft::WRL::ComPtr<typename Api::Device> dev;
                Api::device(c, &dev);
                hooks::Internal guard;
                if (dev) Api::create(dev.Get(), d, &s.saved);
            }
            if (s.saved) {
                hooks::Internal guard;
                Api::copy(c, s.saved.Get(), s.chosenTex.Get());
                s.savedFrom = key;
            }
        }
        ReleaseSRWLockExclusive(&s.lock);
    }
    static void reset(Context* c) {
        State& s = state();
        if (c != s.context) return;
        AcquireSRWLockExclusive(&s.lock);
        s.chooser.unbind();
        ReleaseSRWLockExclusive(&s.lock);
    }

    // The hooks: the original function of each, and a detour that reports and passes the call on.
    template <int Index, class... A>
    struct Draw {
        using Fn = void(STDMETHODCALLTYPE*)(Context*, A...);
        static inline Fn original = nullptr;
        static void STDMETHODCALLTYPE detour(Context* c, A... a) {
            drawn(c);
            original(c, a...);
        }
        static bool put(Context* c, const char* what) {
            return hooks::hook(hooks::vtableEntry(c, Index), reinterpret_cast<void*>(&detour), reinterpret_cast<void**>(&original), what);
        }
    };
    using SetTargetsFn = void(STDMETHODCALLTYPE*)(Context*, UINT, typename Api::Rtv* const*, Dsv*);
    static inline SetTargetsFn setTargets_ = nullptr;
    static void STDMETHODCALLTYPE setTargets(Context* c, UINT n, typename Api::Rtv* const* rtv, Dsv* dsv) {
        bound(c, dsv);
        setTargets_(c, n, rtv, dsv);
    }
    using SetTargetsUavFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*, UINT, UINT,
                                                     ID3D11UnorderedAccessView* const*, const UINT*);
    static inline SetTargetsUavFn setTargetsUav_ = nullptr;
    static void STDMETHODCALLTYPE setTargetsUav(ID3D11DeviceContext* c, UINT n, ID3D11RenderTargetView* const* rtv, ID3D11DepthStencilView* dsv, UINT start,
                                                UINT count, ID3D11UnorderedAccessView* const* uav, const UINT* initial) {
        if constexpr (std::is_same_v<Context, ID3D11DeviceContext>)
            if (n != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL) bound(c, dsv);
        setTargetsUav_(c, n, rtv, dsv, start, count, uav, initial);
    }
    using ClearFn = void(STDMETHODCALLTYPE*)(Context*, Dsv*, UINT, FLOAT, UINT8);
    static inline ClearFn clear_ = nullptr;
    static void STDMETHODCALLTYPE clear(Context* c, Dsv* dsv, UINT flags, FLOAT depth, UINT8 stencil) {
        cleared(c, dsv, flags, depth);
        clear_(c, dsv, flags, depth, stencil);
    }
    using ClearStateFn = void(STDMETHODCALLTYPE*)(Context*);
    static inline ClearStateFn clearState_ = nullptr;
    static void STDMETHODCALLTYPE clearState(Context* c) {
        reset(c);
        clearState_(c);
    }

    static bool install(Context* c) {
        bool ok = hooks::hook(hooks::vtableEntry(c, Api::kSetTargets), reinterpret_cast<void*>(&setTargets), reinterpret_cast<void**>(&setTargets_),
                              "depth: OMSetRenderTargets") &&
                  hooks::hook(hooks::vtableEntry(c, Api::kClearDepthView), reinterpret_cast<void*>(&clear), reinterpret_cast<void**>(&clear_),
                              "depth: ClearDepthStencilView") &&
                  hooks::hook(hooks::vtableEntry(c, Api::kClearState), reinterpret_cast<void*>(&clearState), reinterpret_cast<void**>(&clearState_),
                              "depth: ClearState") &&
                  Draw<Api::kDrawIndexed, UINT, UINT, INT>::put(c, "depth: DrawIndexed") && Draw<Api::kDraw, UINT, UINT>::put(c, "depth: Draw") &&
                  Draw<Api::kDrawIndexedInstanced, UINT, UINT, UINT, INT, UINT>::put(c, "depth: DrawIndexedInstanced") &&
                  Draw<Api::kDrawInstanced, UINT, UINT, UINT, UINT>::put(c, "depth: DrawInstanced") && Draw<Api::kDrawAuto>::put(c, "depth: DrawAuto");
        if constexpr (std::is_same_v<Context, ID3D11DeviceContext>) {
            ok = ok &&
                 hooks::hook(hooks::vtableEntry(c, Api11::kSetTargetsUav), reinterpret_cast<void*>(&setTargetsUav), reinterpret_cast<void**>(&setTargetsUav_),
                             "depth: OMSetRenderTargetsAndUnorderedAccessViews") &&
                 Draw<Api11::kDrawIndexedInstancedIndirect, ID3D11Buffer*, UINT>::put(c, "depth: DrawIndexedInstancedIndirect") &&
                 Draw<Api11::kDrawInstancedIndirect, ID3D11Buffer*, UINT>::put(c, "depth: DrawInstancedIndirect");
        }
        return ok;
    }
};

}  // namespace pfn::depth
