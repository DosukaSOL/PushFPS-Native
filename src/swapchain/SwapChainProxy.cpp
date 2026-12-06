// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "SwapChainProxy.h"

#include <d3d10_1.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>

#include "../core/Log.h"
#include "../core/Pacing.h"
#include "../engine/Engine.h"
#include "../engine/Store.h"
#include "../front/Deliver.h"
#include "../hooks/Hooks.h"
#include "GameSide.h"

using Microsoft::WRL::ComPtr;

namespace pfn {
namespace {

class SwapChainProxy final : public IDXGISwapChain4 {
public:
    SwapChainProxy(IUnknown* factory, IUnknown* device, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1& desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC& fs,
                   std::unique_ptr<Engine> engine, std::unique_ptr<GameSide> side)
        : factory_(factory), device_(device), hwnd_(hwnd), desc_(desc), fullscreen_(fs), engine_(std::move(engine)), side_(std::move(side)) {
        if (desc_.Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) {
            latency_ = CreateSemaphoreW(nullptr, LONG(maxLatency_), 16, nullptr);
            engine_->setLatencySemaphore(latency_);
        }
    }

    ~SwapChainProxy() {
        // The game's copies finish first, then the engine stops, then the game's half goes.
        side_->dropBuffers();
        engine_.reset();
        side_.reset();
        if (latency_) CloseHandle(latency_);
        PFN_LOG("swapchain released");
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDXGIObject) || riid == __uuidof(IDXGIDeviceSubObject) || riid == __uuidof(IDXGISwapChain) ||
            riid == __uuidof(IDXGISwapChain1) || riid == __uuidof(IDXGISwapChain2) || riid == __uuidof(IDXGISwapChain3) || riid == __uuidof(IDXGISwapChain4)) {
            *out = static_cast<IDXGISwapChain4*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }

    // IDXGIObject
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID g, UINT size, const void* data) override { return real()->SetPrivateData(g, size, data); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID g, const IUnknown* u) override { return real()->SetPrivateDataInterface(g, u); }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID g, UINT* size, void* data) override { return real()->GetPrivateData(g, size, data); }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID riid, void** out) override { return factory_ ? factory_->QueryInterface(riid, out) : E_NOINTERFACE; }

    // IDXGIDeviceSubObject. What the swapchain was made with: a Direct3D 10 or 11 device, or with Direct3D 12
    // the queue it presents from. As Windows' own swapchain does, a Direct3D 12 one also answers for the
    // device the queue belongs to (programs ask it for exactly that).
    // (Held against Windows' own in the build: a Direct3D 12 swapchain answers for the device its queue
    // belongs to and for nothing else; asked for the queue itself, Windows says E_NOINTERFACE.)
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        ComPtr<ID3D12CommandQueue> queue;
        if (SUCCEEDED(device_.As(&queue))) return queue->GetDevice(riid, out);
        return device_->QueryInterface(riid, out);
    }

    // IDXGISwapChain
    HRESULT STDMETHODCALLTYPE Present(UINT sync, UINT flags) override { return present(sync, flags); }
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT index, REFIID riid, void** out) override {
        if (!out) return DXGI_ERROR_INVALID_CALL;      // Windows' own answer for it, not E_POINTER
        *out = nullptr;
        if (index >= desc_.BufferCount) return DXGI_ERROR_INVALID_CALL;
        // With Direct3D 11 the game always draws into buffer 0, as with a real swapchain.
        return side_->getBuffer(side_->bufferCount() == 1 ? 0 : index, riid, out);
    }
    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL fs, IDXGIOutput* target) override {
        const HRESULT hr = engine_->setFullscreenState(fs, target);
        if (SUCCEEDED(hr)) fullscreen_.Windowed = !fs;
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL* fs, IDXGIOutput** target) override { return engine_->getFullscreenState(fs, target); }
    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC* d) override {
        if (!d) return E_INVALIDARG;                   // Windows' own answer for it, not E_POINTER
        *d = DXGI_SWAP_CHAIN_DESC{};
        d->BufferDesc.Width = desc_.Width;
        d->BufferDesc.Height = desc_.Height;
        d->BufferDesc.Format = desc_.Format;
        d->BufferDesc.RefreshRate = fullscreen_.RefreshRate;
        d->BufferDesc.ScanlineOrdering = fullscreen_.ScanlineOrdering;
        d->BufferDesc.Scaling = fullscreen_.Scaling;
        d->SampleDesc = desc_.SampleDesc;
        d->BufferUsage = desc_.BufferUsage;
        d->BufferCount = desc_.BufferCount;
        d->OutputWindow = hwnd_;
        BOOL fs = FALSE;
        engine_->getFullscreenState(&fs, nullptr);
        d->Windowed = !fs;
        d->SwapEffect = desc_.SwapEffect;
        d->Flags = desc_.Flags;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags) override {
        return resize(count, w, h, format, flags);
    }
    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC* mode) override { return real()->ResizeTarget(mode); }
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput** out) override { return real()->GetContainingOutput(out); }
    // When the screen last showed a frame is Windows' own answer (the screen is the same). How many presents
    // have been shown is given in the game's own numbers: Windows' count is of PushFPS Native's swapchain,
    // which also presents the frames in between, and a game that holds it against GetLastPresentCount (how
    // many of my presents are still on their way?) must get both in the same count.
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS* s) override {
        const HRESULT hr = real()->GetFrameStatistics(s);
        if (hr == S_OK && s) {
            const unsigned waiting = engine_->framesWaiting();
            s->PresentCount = waiting >= presents_ ? 0 : presents_ - waiting;
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT* n) override {
        if (!n) return E_POINTER;
        *n = presents_;
        return S_OK;
    }

    // IDXGISwapChain1
    HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_SWAP_CHAIN_DESC1* d) override {
        if (!d) return E_POINTER;
        *d = desc_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFullscreenDesc(DXGI_SWAP_CHAIN_FULLSCREEN_DESC* d) override {
        if (!d) return E_POINTER;
        *d = fullscreen_;
        BOOL fs = FALSE;
        engine_->getFullscreenState(&fs, nullptr);
        d->Windowed = !fs;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetHwnd(HWND* h) override {
        if (!h) return E_POINTER;
        *h = hwnd_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCoreWindow(REFIID, void** out) override {
        if (out) *out = nullptr;
        return DXGI_ERROR_INVALID_CALL;
    }
    // A present of only parts of the picture: dirty rectangles the game drew again, and a part of the frame
    // before that Windows is to move (a scroll). The frame shown for it is the frame before, scrolled, with
    // the dirty rectangles over it; the game side brings the game's buffer to exactly that before it is
    // copied (src/swapchain/GameSide.h composePartial). Where that cannot be done the buffer is shown as it
    // is, and the log says so once: never silently.
    HRESULT STDMETHODCALLTYPE Present1(UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* parts) override {
        if (parts && !(flags & DXGI_PRESENT_TEST) && (parts->DirtyRectsCount || parts->pScrollRect)) {
            if (parts->DirtyRectsCount && !parts->pDirtyRects) return DXGI_ERROR_INVALID_CALL;
            partial_ = true;
            if (!side_->composePartial(index_, *parts) && !partialSaid_) {
                partialSaid_ = true;
                PFN_LOG("Present1: this program presents parts of its picture (%u dirty rectangles%s) in a way that cannot be put together for %s here: "
                        "its buffer is shown as it is, which can show stale parts",
                        parts->DirtyRectsCount, parts->pScrollRect ? ", a scroll" : "", side_->api());
            }
        }
        return present(sync, flags);
    }
    BOOL STDMETHODCALLTYPE IsTemporaryMonoSupported() override { return FALSE; }
    HRESULT STDMETHODCALLTYPE GetRestrictToOutput(IDXGIOutput** out) override { return real()->GetRestrictToOutput(out); }
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(const DXGI_RGBA* c) override { return real()->SetBackgroundColor(c); }
    HRESULT STDMETHODCALLTYPE GetBackgroundColor(DXGI_RGBA* c) override { return real()->GetBackgroundColor(c); }
    // The rotation and the source size are Windows' to honour, on PushFPS Native's own swapchain: that one
    // has the game's size and shows the game's picture as it is, so what Windows does with it is what it
    // would have done with the game's. (The menu and a recording are of the whole picture all the same;
    // the log says once when a program uses either.)
    HRESULT STDMETHODCALLTYPE SetRotation(DXGI_MODE_ROTATION r) override {
        if (r != DXGI_MODE_ROTATION_IDENTITY && r != DXGI_MODE_ROTATION_UNSPECIFIED && !rotationSaid_) {
            rotationSaid_ = true;
            PFN_LOG("SetRotation %u: this program draws its picture turned for the screen; Windows shows it as asked, the menu and recordings are turned with it", unsigned(r));
        }
        return real()->SetRotation(r);
    }
    HRESULT STDMETHODCALLTYPE GetRotation(DXGI_MODE_ROTATION* r) override { return real()->GetRotation(r); }

    // IDXGISwapChain2
    HRESULT STDMETHODCALLTYPE SetSourceSize(UINT w, UINT h) override {
        if ((w != desc_.Width || h != desc_.Height) && w && h && !sourceSaid_) {
            sourceSaid_ = true;
            PFN_LOG("SetSourceSize %ux%u of %ux%u: this program shows a part of its buffers (a resolution that changes while it plays); Windows shows that part as asked, "
                    "frames are made from the whole buffer, and the menu and recordings are of the whole buffer",
                    w, h, desc_.Width, desc_.Height);
        }
        return real()->SetSourceSize(w, h);
    }
    HRESULT STDMETHODCALLTYPE GetSourceSize(UINT* w, UINT* h) override { return real()->GetSourceSize(w, h); }
    // Only a swapchain made with the waitable object has a frame latency of its own; Windows refuses these
    // two for any other, and so does this.
    // (Windows takes more than the sixteen its documentation names; so does this. What is kept waiting for
    // the game is sixteen frames at most all the same.)
    HRESULT STDMETHODCALLTYPE SetMaximumFrameLatency(UINT n) override {
        if (!latency_ || n < 1) return DXGI_ERROR_INVALID_CALL;
        const UINT held = std::min<UINT>(n, 16), was = std::min<UINT>(maxLatency_, 16);
        if (held > was) ReleaseSemaphore(latency_, LONG(held - was), nullptr);
        maxLatency_ = n;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMaximumFrameLatency(UINT* n) override {
        if (!latency_) return DXGI_ERROR_INVALID_CALL;
        if (!n) return E_POINTER;
        *n = maxLatency_;
        return S_OK;
    }
    HANDLE STDMETHODCALLTYPE GetFrameLatencyWaitableObject() override {
        if (!latency_) return nullptr;
        HANDLE copy = nullptr;
        // Like DXGI's, the handle given out is the caller's to close.
        DuplicateHandle(GetCurrentProcess(), latency_, GetCurrentProcess(), &copy, 0, FALSE, DUPLICATE_SAME_ACCESS);
        return copy;
    }
    HRESULT STDMETHODCALLTYPE SetMatrixTransform(const DXGI_MATRIX_3X2_F*) override { return DXGI_ERROR_INVALID_CALL; }
    HRESULT STDMETHODCALLTYPE GetMatrixTransform(DXGI_MATRIX_3X2_F*) override { return DXGI_ERROR_INVALID_CALL; }

    // IDXGISwapChain3
    UINT STDMETHODCALLTYPE GetCurrentBackBufferIndex() override { return index_; }
    HRESULT STDMETHODCALLTYPE CheckColorSpaceSupport(DXGI_COLOR_SPACE_TYPE cs, UINT* support) override {
        if (!support) return E_POINTER;
        *support = 0;
        // What the game's own format can carry, as long as the screen can show it.
        const DXGI_FORMAT f = storageFormat(desc_.Format);
        if (cs == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709) { *support = DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT; return S_OK; }
        UINT realSupport = 0;
        real()->CheckColorSpaceSupport(cs, &realSupport);
        ComPtr<IDXGIOutput> out;
        ComPtr<IDXGIOutput6> o6;
        DXGI_OUTPUT_DESC1 od{};
        const bool hdrScreen = SUCCEEDED(real()->GetContainingOutput(&out)) && SUCCEEDED(out.As(&o6)) && SUCCEEDED(o6->GetDesc1(&od)) &&
                               od.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
        if ((cs == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 && f == DXGI_FORMAT_R10G10B10A2_UNORM && (hdrScreen || realSupport)) ||
            (cs == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 && f == DXGI_FORMAT_R16G16B16A16_FLOAT))
            *support = DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetColorSpace1(DXGI_COLOR_SPACE_TYPE cs) override { return engine_->setColorSpace(cs); }
    // The same as ResizeBuffers, with the graphics card (node) each buffer lives on and the queue each is
    // presented from. PushFPS Native's frames go through one card and one queue: anything else is refused
    // before anything is changed, never taken and ignored.
    HRESULT STDMETHODCALLTYPE ResizeBuffers1(UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags, const UINT* nodes, IUnknown* const* queues) override {
        const UINT n = count ? count : desc_.BufferCount;
        if (n > 16) return DXGI_ERROR_INVALID_CALL;
        for (UINT i = 0; i < n; ++i) {
            if (nodes && nodes[i] > 1) {
                PFN_LOG("ResizeBuffers1 refused: buffer %u is asked for on another graphics card (node mask 0x%x)", i, nodes[i]);
                return DXGI_ERROR_INVALID_CALL;
            }
            if (queues && queues[i] && queues[i] != queues[0]) {
                PFN_LOG("ResizeBuffers1 refused: the buffers are to be presented from different queues");
                return DXGI_ERROR_INVALID_CALL;
            }
        }
        if (queues && queues[0] && !side_->presentsFrom(queues[0])) {
            PFN_LOG("ResizeBuffers1 refused: the queue named is not one this swapchain's frames can go through");
            return DXGI_ERROR_INVALID_CALL;
        }
        return resize(count, w, h, format, flags);
    }

    // IDXGISwapChain4
    HRESULT STDMETHODCALLTYPE SetHDRMetaData(DXGI_HDR_METADATA_TYPE type, UINT size, void* data) override { return engine_->setHdrMetadata(type, size, data); }

private:
    IDXGISwapChain4* real() const { return engine_->realSwapChain(); }

    HRESULT present(UINT sync, UINT flags) {
        if (flags & DXGI_PRESENT_TEST) {
            const HRESULT now = engine_->status();
            return now == DXGI_STATUS_OCCLUDED || now == DXGI_ERROR_DEVICE_REMOVED || now == DXGI_ERROR_DEVICE_RESET ? now : S_OK;
        }
        const bool doNotWait = (flags & DXGI_PRESENT_DO_NOT_WAIT) != 0;
        const bool handed = deliverer_.deliver(*engine_, sync, flags, doNotWait, [&](int slot, UINT64 waitFree, UINT64 signalReady) {
            if (!side_->copy(*engine_, index_, slot, waitFree, signalReady)) return Deliverer::Copied::Failed;
            deliverer_.depth = side_->depthCopied();
            return side_->keyed() ? Deliverer::Copied::Keyed : Deliverer::Copied::Gpu;
        });
        if (!handed && doNotWait) return DXGI_ERROR_WAS_STILL_DRAWING;
        if (partial_) side_->afterPresent(index_);
        if (side_->bufferCount() > 1) index_ = (index_ + 1) % side_->bufferCount();
        ++presents_;
        const HRESULT st = engine_->status();
        if (st == DXGI_STATUS_OCCLUDED || st == DXGI_ERROR_DEVICE_REMOVED || st == DXGI_ERROR_DEVICE_RESET) return st;
        return S_OK;
    }

    // All or nothing. Everything is checked before anything is changed; then the engine changes size (by
    // itself all or nothing: when it fails it is as it was), then the game's new buffers are made aside and
    // take the old ones' place only when every one of them exists. When they cannot be made the engine goes
    // back to the size the game's buffers still have. So after a failure the game goes on as before with the
    // buffers it had; where even that is impossible no frame is taken any more and the game is told
    // (Engine::unusable).
    HRESULT resize(UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags) {
        if (side_->buffersInUse()) {
            PFN_LOG("ResizeBuffers refused: the game still holds a back buffer");
            return DXGI_ERROR_INVALID_CALL;
        }
        if (count == 0) count = desc_.BufferCount;
        if (format == DXGI_FORMAT_UNKNOWN) format = desc_.Format;
        const DXGI_FORMAT storage = storageFormat(format);
        if (storage == DXGI_FORMAT_UNKNOWN || count > 16) return E_INVALIDARG;      // as Windows answers a format or a count it does not take
        if (w == 0 || h == 0) {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            if (w == 0) w = UINT(std::max<LONG>(rc.right - rc.left, 1));
            if (h == 0) h = UINT(std::max<LONG>(rc.bottom - rc.top, 1));
        }
        if (w > 16384 || h > 16384) return DXGI_ERROR_INVALID_CALL;
        // A kind of swapchain PushFPS Native does not stand in for (at creation the game gets Windows' own
        // for these; a swapchain cannot become one afterwards).
        const UINT cannot = DXGI_SWAP_CHAIN_FLAG_GDI_COMPATIBLE | DXGI_SWAP_CHAIN_FLAG_DISPLAY_ONLY | DXGI_SWAP_CHAIN_FLAG_RESTRICTED_CONTENT |
                            DXGI_SWAP_CHAIN_FLAG_HW_PROTECTED | DXGI_SWAP_CHAIN_FLAG_FOREGROUND_LAYER | DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO |
                            DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO | DXGI_SWAP_CHAIN_FLAG_RESTRICT_SHARED_RESOURCE_DRIVER;
        if (flags & cannot) {
            PFN_LOG("ResizeBuffers refused: swapchain flags 0x%x", flags);
            return DXGI_ERROR_INVALID_CALL;
        }
        ++resizes_;
        HRESULT hr = engine_->resize(w, h, storage);
        if (FAILED(hr)) {
            PFN_LOG("ResizeBuffers to %ux%u failed (0x%08lx): the game's buffers are as they were", w, h, static_cast<unsigned long>(hr));
            return hr;
        }
        std::string why;
        if (engine_->actOut("buffers", int(resizes_))) why = "test: the game's back buffers are taken for impossible to make";
        if (!why.empty() || !side_->makeBuffers(count, w, h, format, storage, desc_.BufferUsage, desc_.SampleDesc, why)) {
            const HRESULT back = engine_->resize(desc_.Width, desc_.Height, storageFormat(desc_.Format), false);
            PFN_LOG("ResizeBuffers to %ux%u failed: %s. The game's buffers are as they were%s", w, h, why.c_str(),
                    SUCCEEDED(back) ? "." : ", but PushFPS Native could not go back to their size: no frame is taken until a resize works.");
            return E_OUTOFMEMORY;
        }
        desc_.BufferCount = count;
        desc_.Width = w;
        desc_.Height = h;
        desc_.Format = format;
        // The waitable object is there or not as the swapchain was made (Windows does not let that change either).
        desc_.Flags = (flags & ~UINT(DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT)) | (desc_.Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
        index_ = 0;
        return S_OK;
    }

    std::atomic<ULONG> refs_{1};
    ComPtr<IUnknown> factory_;
    ComPtr<IUnknown> device_;
    HWND hwnd_;
    DXGI_SWAP_CHAIN_DESC1 desc_;
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullscreen_;
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<GameSide> side_;
    UINT index_ = 0;
    UINT presents_ = 0;
    UINT resizes_ = 0;
    bool partial_ = false;          // a present of only parts of the picture has come (Present1)
    bool partialSaid_ = false;
    bool rotationSaid_ = false, sourceSaid_ = false;
    UINT maxLatency_ = 1;
    HANDLE latency_ = nullptr;
    Deliverer deliverer_;
};

}  // namespace

HRESULT createSwapChainProxy(IUnknown* factory, IUnknown* device, HWND hwnd, DXGI_SWAP_CHAIN_DESC1& desc,
                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC& fullscreen, IDXGIOutput* output, IDXGISwapChain1** out) {
    if (!hwnd || !IsWindow(hwnd) || !out) return S_FALSE;
    const DXGI_FORMAT storage = storageFormat(desc.Format);
    if (storage == DXGI_FORMAT_UNKNOWN) { PFN_LOG("not handled: format %u", unsigned(desc.Format)); return S_FALSE; }
    if (desc.Stereo || desc.BufferCount < 1 || desc.BufferCount > 16) { PFN_LOG("not handled: stereo or buffer count %u", desc.BufferCount); return S_FALSE; }
    const UINT unsupported = DXGI_SWAP_CHAIN_FLAG_GDI_COMPATIBLE | DXGI_SWAP_CHAIN_FLAG_DISPLAY_ONLY | DXGI_SWAP_CHAIN_FLAG_RESTRICTED_CONTENT |
                             DXGI_SWAP_CHAIN_FLAG_HW_PROTECTED | DXGI_SWAP_CHAIN_FLAG_FOREGROUND_LAYER | DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO |
                             DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO | DXGI_SWAP_CHAIN_FLAG_RESTRICT_SHARED_RESOURCE_DRIVER;
    if (desc.Flags & unsupported) { PFN_LOG("not handled: swapchain flags 0x%x", desc.Flags); return S_FALSE; }

    Engine::Init init;
    std::unique_ptr<GameSide> side;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D11Device> d11;
    ComPtr<ID3D10Device> d10;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&d10)))) {
        // Asked first: a Direct3D 10 device may answer for Direct3D 11 too, but its game wants Direct3D 10 buffers.
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC ad{};
        if (FAILED(d10.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&ad))) return S_FALSE;
        init.luid = ad.AdapterLuid;
        init.api = "Direct3D 10";
        init.keyedMutex = true;
        side = makeGameSide10(d10.Get());
    } else if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&queue)))) {
        ComPtr<ID3D12Device> d12;
        if (FAILED(queue->GetDevice(IID_PPV_ARGS(&d12)))) return S_FALSE;
        init.luid = d12->GetAdapterLuid();
        init.api = "Direct3D 12";
        side = makeGameSide12(queue.Get());
        if (typelessFormat(desc.Format) != DXGI_FORMAT_UNKNOWN) hooks::hookD3D12Views(d12.Get());
    } else if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&d11)))) {
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC ad{};
        if (FAILED(d11.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&ad))) return S_FALSE;
        init.luid = ad.AdapterLuid;
        init.api = "Direct3D 11";
        side = makeGameSide11(d11.Get());
        if (typelessFormat(desc.Format) != DXGI_FORMAT_UNKNOWN) hooks::hookD3D11Views(d11.Get());
    } else {
        PFN_LOG("not handled: neither a Direct3D 10 or 11 device nor a Direct3D 12 queue");
        return S_FALSE;
    }
    if (desc.Width == 0 || desc.Height == 0) {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        if (desc.Width == 0) desc.Width = UINT(std::max<LONG>(rc.right - rc.left, 1));
        if (desc.Height == 0) desc.Height = UINT(std::max<LONG>(rc.bottom - rc.top, 1));
    }
    init.hwnd = hwnd;
    init.width = desc.Width;
    init.height = desc.Height;
    init.storage = storage;
    init.fullscreen = fullscreen;
    init.output = output;
    std::string why;
    std::unique_ptr<Engine> engine;
    {
        hooks::Internal guard;
        engine = Engine::create(init, why);
    }
    if (!engine) { PFN_LOG("not handled: %s. The game gets its own swapchain, untouched.", why.c_str()); return S_FALSE; }
    if (!side->init(*engine, why) || !side->makeBuffers(desc.BufferCount, desc.Width, desc.Height, desc.Format, storage, desc.BufferUsage, desc.SampleDesc, why)) {
        PFN_LOG("not handled: %s. The game gets its own swapchain, untouched.", why.c_str());
        side.reset();
        engine.reset();
        return S_FALSE;
    }
    PFN_LOG("swapchain: %s, %ux%u, format %u, %u buffers, swap effect %u, flags 0x%x", init.api, desc.Width, desc.Height, unsigned(desc.Format),
            desc.BufferCount, unsigned(desc.SwapEffect), desc.Flags);
    *out = new SwapChainProxy(factory, device, hwnd, desc, fullscreen, std::move(engine), std::move(side));
    return S_OK;
}

}  // namespace pfn
