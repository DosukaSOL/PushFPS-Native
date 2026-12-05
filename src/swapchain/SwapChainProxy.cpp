// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "SwapChainProxy.h"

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
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        freq_ = double(f.QuadPart);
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

    // IDXGIDeviceSubObject
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void** out) override { return device_->QueryInterface(riid, out); }

    // IDXGISwapChain
    HRESULT STDMETHODCALLTYPE Present(UINT sync, UINT flags) override { return present(sync, flags); }
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT index, REFIID riid, void** out) override {
        if (!out) return E_POINTER;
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
        if (!d) return E_POINTER;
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
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS* s) override { return real()->GetFrameStatistics(s); }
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
    HRESULT STDMETHODCALLTYPE Present1(UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS*) override { return present(sync, flags); }
    BOOL STDMETHODCALLTYPE IsTemporaryMonoSupported() override { return FALSE; }
    HRESULT STDMETHODCALLTYPE GetRestrictToOutput(IDXGIOutput** out) override { return real()->GetRestrictToOutput(out); }
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(const DXGI_RGBA* c) override { return real()->SetBackgroundColor(c); }
    HRESULT STDMETHODCALLTYPE GetBackgroundColor(DXGI_RGBA* c) override { return real()->GetBackgroundColor(c); }
    HRESULT STDMETHODCALLTYPE SetRotation(DXGI_MODE_ROTATION r) override { return real()->SetRotation(r); }
    HRESULT STDMETHODCALLTYPE GetRotation(DXGI_MODE_ROTATION* r) override { return real()->GetRotation(r); }

    // IDXGISwapChain2
    HRESULT STDMETHODCALLTYPE SetSourceSize(UINT w, UINT h) override { return real()->SetSourceSize(w, h); }
    HRESULT STDMETHODCALLTYPE GetSourceSize(UINT* w, UINT* h) override { return real()->GetSourceSize(w, h); }
    HRESULT STDMETHODCALLTYPE SetMaximumFrameLatency(UINT n) override {
        if (n < 1 || n > 16) return DXGI_ERROR_INVALID_CALL;
        if (latency_ && n > maxLatency_) ReleaseSemaphore(latency_, LONG(n - maxLatency_), nullptr);
        maxLatency_ = n;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMaximumFrameLatency(UINT* n) override {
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
    HRESULT STDMETHODCALLTYPE ResizeBuffers1(UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags, const UINT*, IUnknown* const*) override {
        return resize(count, w, h, format, flags);
    }

    // IDXGISwapChain4
    HRESULT STDMETHODCALLTYPE SetHDRMetaData(DXGI_HDR_METADATA_TYPE type, UINT size, void* data) override { return engine_->setHdrMetadata(type, size, data); }

private:
    IDXGISwapChain4* real() const { return engine_->realSwapChain(); }

    double now() const {
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        return double(t.QuadPart) / freq_;
    }

    HRESULT present(UINT sync, UINT flags) {
        if (flags & DXGI_PRESENT_TEST) return engine_->status() == DXGI_STATUS_OCCLUDED ? DXGI_STATUS_OCCLUDED : S_OK;
        engine_->maintain();
        const Settings s = Store::get().settings();
        if (s.enabled && s.fpsLimit > 0) {
            const double start = now();
            const double wait = limiter_.wait(start, s.fpsLimit);
            if (wait > 0.0) {
                if (wait > 0.002) Sleep(DWORD((wait - 0.0015) * 1000.0));
                while (now() < start + wait) YieldProcessor();
            }
        }
        UINT64 freeValue = 0;
        const int slot = engine_->acquire((flags & DXGI_PRESENT_DO_NOT_WAIT) ? 0 : 1000, freeValue);
        if (slot < 0) {
            if (flags & DXGI_PRESENT_DO_NOT_WAIT) return DXGI_ERROR_WAS_STILL_DRAWING;
            ++dropped_;
            if (dropped_ < 10 || (dropped_ % 600) == 0) PFN_LOG("a frame was dropped: nothing was free for 1 s (%u so far)", dropped_);
        } else {
            const UINT64 ready = engine_->nextReadyValue();
            if (side_->copy(*engine_, index_, slot, freeValue, ready)) engine_->submit(slot, ready, sync, flags);
            else engine_->giveBack(slot);
        }
        if (side_->bufferCount() > 1) index_ = (index_ + 1) % side_->bufferCount();
        ++presents_;
        const HRESULT st = engine_->status();
        if (st == DXGI_STATUS_OCCLUDED || st == DXGI_ERROR_DEVICE_REMOVED || st == DXGI_ERROR_DEVICE_RESET) return st;
        return S_OK;
    }

    HRESULT resize(UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags) {
        if (side_->buffersInUse()) {
            PFN_LOG("ResizeBuffers refused: the game still holds a back buffer");
            return DXGI_ERROR_INVALID_CALL;
        }
        if (count == 0) count = desc_.BufferCount;
        if (format == DXGI_FORMAT_UNKNOWN) format = desc_.Format;
        const DXGI_FORMAT storage = storageFormat(format);
        if (storage == DXGI_FORMAT_UNKNOWN || count > 16) return DXGI_ERROR_INVALID_CALL;
        if (w == 0 || h == 0) {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            if (w == 0) w = UINT(std::max<LONG>(rc.right - rc.left, 1));
            if (h == 0) h = UINT(std::max<LONG>(rc.bottom - rc.top, 1));
        }
        side_->dropBuffers();
        HRESULT hr = engine_->resize(w, h, storage);
        std::string why;
        if (FAILED(hr) || !side_->makeBuffers(count, w, h, format, storage, desc_.BufferUsage, desc_.SampleDesc, why)) {
            PFN_LOG("resize failed: %s", why.c_str());
            return FAILED(hr) ? hr : E_OUTOFMEMORY;
        }
        desc_.BufferCount = count;
        desc_.Width = w;
        desc_.Height = h;
        desc_.Format = format;
        desc_.Flags = flags;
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
    UINT dropped_ = 0;
    UINT maxLatency_ = 1;
    HANDLE latency_ = nullptr;
    FrameLimiter limiter_;
    double freq_ = 1;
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
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&queue)))) {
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
        PFN_LOG("not handled: neither a Direct3D 11 device nor a Direct3D 12 queue");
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
