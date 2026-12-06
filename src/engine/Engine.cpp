// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Engine.h"

#include "../record/SoundCapture.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "../core/Log.h"
#include "../core/Session.h"
#include "../hooks/Hooks.h"
#include "../proxy/Proxy.h"
#include "Store.h"
#include "TestDump.h"


namespace pfn {
namespace {

UINT encodingFor(DXGI_FORMAT storage, DXGI_COLOR_SPACE_TYPE cs) {
    if (storage == DXGI_FORMAT_R16G16B16A16_FLOAT) return 1;
    if (storage == DXGI_FORMAT_R10G10B10A2_UNORM && cs == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) return 2;
    return 0;
}

const char* formatName(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: return "8-bit";
    case DXGI_FORMAT_B8G8R8A8_UNORM: return "8-bit";
    case DXGI_FORMAT_R10G10B10A2_UNORM: return "10-bit";
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return "16-bit float";
    case DXGI_FORMAT_B8G8R8X8_UNORM: return "8-bit";
    case DXGI_FORMAT_B5G6R5_UNORM: case DXGI_FORMAT_B5G5R5A1_UNORM: return "16-bit";
    default: return "other";
    }
}

}  // namespace

std::unique_ptr<Engine> Engine::create(const Init& init, std::string& why) {
    std::unique_ptr<Engine> e(new Engine());
    if (!e->start(init, why)) return nullptr;
    return e;
}

double Engine::now() const {
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) / double(freq_.QuadPart);
}

void Engine::waitUntil(double t) {
    double left = t - now();
    if (left <= 0) return;
    if (left > 0.25) left = 0.25;
    if (timer_ && left > 0.0015) {
        LARGE_INTEGER due{};
        due.QuadPart = -LONGLONG((left - 0.001) * 1e7);
        if (SetWaitableTimerEx(timer_, &due, 0, nullptr, nullptr, nullptr, 0)) WaitForSingleObject(timer_, 300);
    }
    while (now() < t) YieldProcessor();
}

bool Engine::start(const Init& init, std::string& why) {
    QueryPerformanceFrequency(&freq_);
    hwnd_ = init.hwnd;
    width_ = init.width;
    height_ = init.height;
    storage_ = init.storage;
    gameColorSpace_ = init.colorSpace;
    encoding_ = encodingFor(storage_, gameColorSpace_);
    api_ = init.api;
    fullscreen_ = !init.fullscreen.Windowed;
    keyed_ = init.keyedMutex;
    reenterFullscreen_ = init.reenterFullscreen;
    wantFullscreen_ = !init.fullscreen.Windowed;

    HMODULE sys = proxy::systemDxgi();
    auto createFactory2 = sys ? reinterpret_cast<HRESULT(WINAPI*)(UINT, REFIID, void**)>(GetProcAddress(sys, "CreateDXGIFactory2")) : nullptr;
    Com<IDXGIFactory4> f4;
    if (!createFactory2 || FAILED(createFactory2(0, IID_PPV_ARGS(&f4)))) { why = "no DXGI 1.4 factory"; return false; }
    factory_ = f4;
    Com<IDXGIAdapter1> adapter;
    if (FAILED(f4->EnumAdapterByLuid(init.luid, IID_PPV_ARGS(&adapter)))) { why = "the game's graphics card was not found"; return false; }
    Com<IDXGIFactory5> f5;
    BOOL tearing = FALSE;
    if (SUCCEEDED(f4.As(&f5))) f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof tearing);
    tearing_ = tearing != FALSE;

    Com<ID3D11Device> dev;
    Com<ID3D11DeviceContext> ctx;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    {
        hooks::Internal guard;
        HRESULT hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                       D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        if (FAILED(hr)) hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels + 1, 1,
                                               D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        if (FAILED(hr)) { why = "no Direct3D 11 device on the game's graphics card"; return false; }
    }
    if (FAILED(dev.As(&device_)) || FAILED(ctx.As(&ctx_))) { why = "Direct3D 11.4 is missing (Windows 10 1703 or newer is needed)"; return false; }
    if (FAILED(device_->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&readyFence_))) ||
        FAILED(device_->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&freeFence_))) ||
        FAILED(readyFence_->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &readyShared_)) ||
        FAILED(freeFence_->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &freeShared_))) {
        why = "shared fences are not supported";
        return false;
    }
    if (!fg_.init(device_.Get(), why) || !present_.init(device_.Get(), why)) return false;
    if (!makeSwapChain(init, why)) return false;
    if (!makeSlots(why) || !makeGenerated(1, why) || !fg_.resize(width_, height_, why)) return false;
    test_ = TestDump::fromEnvironment(device_.Get());
    recorder_ = rec::Recorder::create(device_.Get(), ctx_.Get());
    if (!recorder_) PFN_LOG("recording unavailable: its shader could not be made");
    else if (test_) recorder_->setTest(test_->folder(), test_->pieceSeconds());
    overlay_ = std::make_unique<Overlay>();
    if (!overlay_->init(device_.Get(), ctx_.Get(), hwnd_, why) || !overlay_->resize(width_, height_)) {
        PFN_LOG("menu unavailable: %s", why.c_str());
        overlay_.reset();
        why.clear();
    }
    for (int k = 0; k < 4; ++k) {
        D3D11_QUERY_DESC qd{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        D3D11_QUERY_DESC qt{D3D11_QUERY_TIMESTAMP, 0};
        device_->CreateQuery(&qd, &tsDisjoint_[k]);
        device_->CreateQuery(&qt, &tsStart_[k]);
        device_->CreateQuery(&qt, &tsEnd_[k]);
    }
    timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer_) timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    updateDisplay();
    thread_ = std::thread([this] { presenterMain(); });
    PFN_LOG("engine: %s, %ux%u %s, tearing %s", api_, width_, height_, formatName(storage_), tearing_ ? "allowed" : "not allowed");
    return true;
}

Engine::~Engine() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        quit_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    recorder_.reset();           // finishes every file being written
    overlay_.reset();
    if (ctx_) { ctx_->ClearState(); ctx_->Flush(); }
    if (swap_) {
        BOOL fs = FALSE;
        if (SUCCEEDED(swap_->GetFullscreenState(&fs, nullptr)) && fs) swap_->SetFullscreenState(FALSE, nullptr);
    }
    dropSlots();
    if (readyShared_) CloseHandle(readyShared_);
    if (freeShared_) CloseHandle(freeShared_);
    if (timer_) CloseHandle(timer_);
}

DXGI_FORMAT Engine::outputFormat(bool hdr) const {
    if (encoding_ == 1) return DXGI_FORMAT_R16G16B16A16_FLOAT;
    if (encoding_ == 2) return DXGI_FORMAT_R10G10B10A2_UNORM;
    if (hdr) return DXGI_FORMAT_R16G16B16A16_FLOAT;
    // A swapchain takes only these; Direct3D 9's own formats (16-bit colour, no alpha) are shown in 8-bit BGRA.
    if (storage_ == DXGI_FORMAT_R8G8B8A8_UNORM || storage_ == DXGI_FORMAT_B8G8R8A8_UNORM) return storage_;
    return DXGI_FORMAT_B8G8R8A8_UNORM;
}

bool Engine::makeSwapChain(const Init& init, std::string& why) {
    output_ = outputFormat(false);
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = width_;
    d.Height = height_;
    d.Format = output_;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 3;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    d.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fs = init.fullscreen;
    Com<IDXGISwapChain1> sc;
    const HRESULT hr = hooks::createSwapChainForHwnd(factory_.Get(), device_.Get(), hwnd_, &d, &fs, init.output, &sc);
    if (FAILED(hr)) { char b[64]; std::snprintf(b, sizeof b, "the swapchain could not be made (0x%08lx)", static_cast<unsigned long>(hr)); why = b; return false; }
    if (FAILED(sc.As(&swap_))) { why = "DXGI 1.5 swapchains are missing"; return false; }
    factory_->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
    swap_->SetMaximumFrameLatency(1);
    realWaitable_ = swap_->GetFrameLatencyWaitableObject();
    outputColorSpace_ = encoding_ == 1 ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709
                        : encoding_ == 2 ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    swap_->SetColorSpace1(outputColorSpace_);
    return makeBackBufferView() || (why = "the back buffer could not be used", false);
}

bool Engine::makeBackBufferView() {
    backRtv_.Reset();
    Com<ID3D11Texture2D> back;
    if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    return SUCCEEDED(device_->CreateRenderTargetView(back.Get(), nullptr, &backRtv_));
}

bool Engine::makeSlots(std::string& why) {
    for (int i = 0; i < kSlots; ++i) {
        Slot& s = slots_[i];
        s.tex.Reset();
        s.srv.Reset();
        s.mutex.Reset();
        s.shared = nullptr;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = width_;
        d.Height = height_;
        d.MipLevels = d.ArraySize = 1;
        d.Format = storage_;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        auto make = [&](UINT misc) {
            d.MiscFlags = misc;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            HRESULT hr = device_->CreateTexture2D(&d, nullptr, &s.tex);
            if (FAILED(hr)) {            // 16-bit colour (Direct3D 9) may not be a render target on every card
                d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                hr = device_->CreateTexture2D(&d, nullptr, &s.tex);
            }
            return hr;
        };
        HRESULT hr = S_OK;
        if (keyed_) {
            Com<IDXGIResource> r;
            hr = make(D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX);
            if (SUCCEEDED(hr)) hr = s.tex.As(&s.mutex);
            if (SUCCEEDED(hr)) hr = s.tex.As(&r);
            if (SUCCEEDED(hr)) hr = r->GetSharedHandle(&s.shared);
            if (SUCCEEDED(hr) && !s.shared) hr = E_FAIL;
            if (FAILED(hr) && i == 0) {
                // A card without keyed mutexes (Windows' software renderer has none): plain shared
                // textures, handed over on the processor (the game side waits for its copy, the engine for
                // its reading).
                PFN_LOG("Direct3D 10: no keyed mutexes on this card (0x%08lx): frames are handed over on the processor", static_cast<unsigned long>(hr));
                s.tex.Reset();
                s.mutex.Reset();
                s.shared = nullptr;
                keyed_ = false;
                cpuSync_ = true;
            } else if (FAILED(hr)) {
                why = "shared frame textures with a keyed mutex";
                return false;
            }
        }
        if (cpuSync_) {
            Com<IDXGIResource> r;
            hr = make(D3D11_RESOURCE_MISC_SHARED);
            if (SUCCEEDED(hr)) hr = s.tex.As(&r);
            if (SUCCEEDED(hr)) hr = r->GetSharedHandle(&s.shared);
            if (FAILED(hr) || !s.shared) {
                why = "shared frame textures";
                return false;
            }
        } else if (!keyed_) {
            Com<IDXGIResource1> r;
            hr = make(D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE);
            if (SUCCEEDED(hr)) hr = s.tex.As(&r);
            if (SUCCEEDED(hr)) hr = r->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &s.shared);
            if (FAILED(hr)) {
                why = "shared frame handles";
                return false;
            }
        }
        if (FAILED(device_->CreateShaderResourceView(s.tex.Get(), nullptr, &s.srv))) {
            why = "shared frame textures";
            return false;
        }
        s.state = Slot::Free;
        s.freeValue = freeCounter_;
    }
    if (depthOn_) {
        std::string depthWhy;
        if (!makeDepth(depthWhy)) {          // frames go on without depth
            PFN_LOG("depth: %s", depthWhy.c_str());
            depthOn_ = false;
        }
    }
    ++generation_;
    return true;
}

// The depth twins: 32-bit floats the game side draws the game's depth into (every card shares R32_FLOAT;
// not every card shares a depth format). Made aside first, so a card that refuses changes nothing.
bool Engine::makeDepth(std::string& why) {
    if (keyed_ || cpuSync_) { why = "not for this library"; return false; }
    Com<ID3D11Texture2D> tex[kSlots];
    Com<ID3D11ShaderResourceView> srv[kSlots];
    HANDLE shared[kSlots] = {};
    bool ok = true;
    for (int i = 0; i < kSlots && ok; ++i) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = width_;
        d.Height = height_;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R32_FLOAT;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        d.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
        Com<IDXGIResource1> r;
        ok = SUCCEEDED(device_->CreateTexture2D(&d, nullptr, &tex[i])) && SUCCEEDED(device_->CreateShaderResourceView(tex[i].Get(), nullptr, &srv[i])) &&
             SUCCEEDED(tex[i].As(&r)) && SUCCEEDED(r->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &shared[i]));
    }
    if (!ok) {
        for (HANDLE h : shared)
            if (h) CloseHandle(h);
        why = "shared depth textures";
        return false;
    }
    for (int i = 0; i < kSlots; ++i) {
        if (slots_[i].depthShared) CloseHandle(slots_[i].depthShared);
        slots_[i].depth = tex[i];
        slots_[i].depthSrv = srv[i];
        slots_[i].depthShared = shared[i];
    }
    return true;
}

bool Engine::enableDepth() {
    if (depthOn_ && slots_[0].depth) return true;
    if (keyed_ || cpuSync_ || depthRefused_) return false;
    // No pause: until this returns no frame carries depth (submit() is on this same thread), so the
    // presenter never reads the twins being put in place.
    std::string why;
    if (!makeDepth(why)) {
        PFN_LOG("depth: %s", why.c_str());
        depthRefused_ = true;           // not asked again every frame
        return false;
    }
    depthOn_ = true;
    ++generation_;
    PFN_LOG("depth: the game's depth buffer is used");
    return true;
}

void Engine::dropSlots() {
    for (Slot& s : slots_) {
        if (s.shared && !keyed_ && !cpuSync_) CloseHandle(s.shared);     // legacy handles are not closed
        if (s.depthShared) CloseHandle(s.depthShared);
        s = Slot{};
    }
}

bool Engine::makeGenerated(int count, std::string& why) {
    for (int k = 0; k < kMaxGenerated; ++k) {
        generated_[k].Reset();
        generatedSrv_[k].Reset();
        generatedUav_[k].Reset();
    }
    generatedCount_ = 0;
    for (int k = 0; k < count && k < kMaxGenerated; ++k) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = width_;
        d.Height = height_;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &generated_[k])) ||
            FAILED(device_->CreateShaderResourceView(generated_[k].Get(), nullptr, &generatedSrv_[k])) ||
            FAILED(device_->CreateUnorderedAccessView(generated_[k].Get(), nullptr, &generatedUav_[k]))) {
            why = "made-frame textures";
            return false;
        }
        generatedCount_ = k + 1;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// The game's thread

int Engine::acquire(DWORD timeoutMs, UINT64& freeValue) {
    std::unique_lock<std::mutex> lock(mutex_);
    auto freeSlot = [this] {
        for (int i = 0; i < kSlots; ++i)
            if (slots_[i].state == Slot::Free) return i;
        return -1;
    };
    // One frame waits at most: the game never runs further ahead of what is shown than that.
    const bool ok = cv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return quit_ || (queue_.empty() && freeSlot() >= 0); });
    if (!ok || quit_) return -1;
    const int i = freeSlot();
    slots_[i].state = Slot::Writing;
    freeValue = slots_[i].freeValue;
    return i;
}

void Engine::giveBack(int slot) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (slot >= 0 && slot < kSlots && slots_[slot].state == Slot::Writing) slots_[slot].state = Slot::Free;
    cv_.notify_all();
}

void Engine::submit(int slot, UINT64 readyValue, UINT syncInterval, UINT flags, int depth) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slots_[slot].state = Slot::Queued;
        Frame f;
        f.slot = slot;
        f.ready = readyValue;
        f.depth = slots_[slot].depth ? depth : 0;
        f.sync = syncInterval;
        f.flags = flags;
        f.time = now();
        queue_.push_back(f);
    }
    cv_.notify_all();
}

void Engine::submitPixels(int slot, std::shared_ptr<std::vector<unsigned char>> pixels, UINT pitch, UINT syncInterval, UINT flags) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slots_[slot].state = Slot::Queued;
        Frame f;
        f.slot = slot;
        f.sync = syncInterval;
        f.flags = flags;
        f.time = now();
        f.pixels = std::move(pixels);
        f.pitch = pitch;
        queue_.push_back(std::move(f));
    }
    cv_.notify_all();
}

bool Engine::waitReady(UINT64 value, DWORD timeoutMs) {
    if (!readyFence_ || readyFence_->GetCompletedValue() >= value) return true;
    HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!e) return false;
    bool done = SUCCEEDED(readyFence_->SetEventOnCompletion(value, e)) && WaitForSingleObject(e, timeoutMs) == WAIT_OBJECT_0;
    CloseHandle(e);
    return done;
}

// A frame taken out of the queue unshown (a pause): a texture behind a keyed mutex is handed back
// to the game with key 0, as the presenter would have.
void Engine::dropQueued(const Frame& f) {
    Slot& s = slots_[f.slot];
    if (s.mutex && SUCCEEDED(s.mutex->AcquireSync(1, 500))) s.mutex->ReleaseSync(0);
    s.state = Slot::Free;
}

void Engine::pause() {
    std::unique_lock<std::mutex> lock(mutex_);
    pauseWanted_ = true;
    cv_.notify_all();
    if (!cv_.wait_for(lock, std::chrono::seconds(3), [&] { return paused_ || quit_ || failed_; }))
        PFN_LOG("pause: the presenter did not stop within 3 s");
    while (!queue_.empty()) {
        dropQueued(queue_.front());
        queue_.pop_front();
        if (latencySemaphore_) ReleaseSemaphore(latencySemaphore_, 1, nullptr);
    }
}

void Engine::resume() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pauseWanted_ = false;
    }
    cv_.notify_all();
}

bool Engine::fallBackToProcessorSync(std::string& why) {
    if (cpuSync_) return true;
    if (!keyed_) { why = "not for this library"; return false; }
    pause();
    held_ = -1;
    ctx_->ClearState();
    ctx_->Flush();
    dropSlots();
    keyed_ = false;
    cpuSync_ = true;
    const bool ok = makeSlots(why);
    resume();
    PFN_LOG("Direct3D 10: the game cannot open keyed-mutex textures here: frames are handed over on the processor%s", ok ? "" : " (could not be made)");
    return ok;
}

HRESULT Engine::resize(UINT width, UINT height, DXGI_FORMAT storage) {
    pause();
    held_ = -1;
    heldDepth_ = 0;
    fg_.forget();
    pacer_.reset();
    backRtv_.Reset();
    ctx_->ClearState();
    ctx_->Flush();
    width_ = width;
    height_ = height;
    storage_ = storage;
    encoding_ = encodingFor(storage_, gameColorSpace_);
    if (encoding_ != 0) hdrActive_ = false;
    output_ = outputFormat(hdrActive_);
    HRESULT hr = swap_->ResizeBuffers(3, width_, height_, output_, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0));
    if (SUCCEEDED(hr)) {
        outputColorSpace_ = output_ == DXGI_FORMAT_R16G16B16A16_FLOAT ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709
                            : encoding_ == 2 ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        swap_->SetColorSpace1(outputColorSpace_);
        std::string why;
        dropSlots();
        if (!makeBackBufferView() || !makeSlots(why) || !makeGenerated(std::max(generatedCount_, 1), why) || !fg_.resize(width_, height_, why)) {
            PFN_LOG("resize: %s", why.c_str());
            hr = E_FAIL;
        }
        if (overlay_) overlay_->resize(width_, height_);
    }
    PFN_LOG("resize %ux%u %s: 0x%08lx", width_, height_, formatName(storage_), static_cast<unsigned long>(hr));
    resume();
    return hr;
}

HRESULT Engine::setFullscreenState(BOOL fullscreen, IDXGIOutput* target) {
    wantFullscreen_ = fullscreen != FALSE;
    pause();
    const HRESULT hr = swap_->SetFullscreenState(fullscreen, target);
    BOOL now = FALSE;
    swap_->GetFullscreenState(&now, nullptr);
    fullscreen_ = now != FALSE;
    resume();
    return hr;
}

HRESULT Engine::getFullscreenState(BOOL* fullscreen, IDXGIOutput** target) { return swap_->GetFullscreenState(fullscreen, target); }

HRESULT Engine::setColorSpace(DXGI_COLOR_SPACE_TYPE cs) {
    UINT support = 0;
    if (FAILED(swap_->CheckColorSpaceSupport(cs, &support)) || !(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)) {
        // The game's own buffers may be HDR10 while PushFPS Native's are made for Native HDR: say yes
        // to what the game's format can carry, and follow it.
        if (!(storage_ == DXGI_FORMAT_R10G10B10A2_UNORM && cs == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) &&
            !(storage_ == DXGI_FORMAT_R16G16B16A16_FLOAT && cs == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709) && cs != DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)
            return E_INVALIDARG;
    }
    if (cs == gameColorSpace_) return S_OK;
    gameColorSpace_ = cs;
    // A change of encoding changes the output format: the same path as a resize.
    return resize(width_, height_, storage_);
}

HRESULT Engine::setHdrMetadata(DXGI_HDR_METADATA_TYPE type, UINT size, void* data) {
    if (encoding_ != 2 && encoding_ != 1) return S_OK;          // PushFPS Native's own HDR keeps Windows' defaults
    return swap_->SetHDRMetaData(type, size, data);
}

void Engine::maintain() {
    // Direct3D 9 knows nothing of DXGI's fullscreen: after alt-tab it is entered again by PushFPS
    // Native once the game's window is in front again (tried at most once a second).
    if (reenterFullscreen_ && wantFullscreen_ && !fullscreen_.load() && !failed_ && GetForegroundWindow() == hwnd_ && !IsIconic(hwnd_)) {
        const double t = now();
        if (t - fullscreenTriedAt_ > 1.0) {
            fullscreenTriedAt_ = t;
            const HRESULT hr = setFullscreenState(TRUE, nullptr);
            PFN_LOG("fullscreen entered again: 0x%08lx", static_cast<unsigned long>(hr));
        }
    }
    const bool want = hdrWanted_.load() && encoding_ == 0 && !fullscreen_.load();
    if (want == hdrActive_ || failed_) return;
    pause();
    backRtv_.Reset();
    ctx_->ClearState();
    ctx_->Flush();
    output_ = outputFormat(want);
    const HRESULT hr = swap_->ResizeBuffers(3, width_, height_, output_, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0));
    if (SUCCEEDED(hr)) {
        hdrActive_ = want;
        outputColorSpace_ = want ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        swap_->SetColorSpace1(outputColorSpace_);
    }
    makeBackBufferView();
    PFN_LOG("Native HDR %s: 0x%08lx", want ? "on" : "off", static_cast<unsigned long>(hr));
    resume();
}

// ---------------------------------------------------------------------------------------------
// The presenter thread

// Runs the presenter loop, and returns false with the code when it ends by an exception. Kept apart:
// a function with __try may hold no object that needs destroying.
bool Engine::guardedLoop(unsigned long& code) {
#if defined(_MSC_VER)
    __try {
        presenterLoop();
        return true;
    } __except (code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    (void)code;
    presenterLoop();
    return true;
#endif
}

void Engine::presenterMain() {
    unsigned long code = 0;
    if (!guardedLoop(code)) {
        PFN_LOG("presenter stopped by exception 0x%08lx; the game is shown without effects from now on", code);
        failed_ = true;
    }
    if (failed_) {
        // Keep showing the game: from here on every frame is shown untouched, still on this thread.
        std::unique_lock<std::mutex> lock(mutex_);
        while (!quit_) {
            if (pauseWanted_) { paused_ = true; cv_.notify_all(); cv_.wait(lock, [&] { return quit_ || !pauseWanted_; }); paused_ = false; continue; }
            if (queue_.empty()) { cv_.wait(lock); continue; }
            const Frame f = queue_.front();
            queue_.pop_front();
            lock.unlock();
            if (f.ready) ctx_->Wait(readyFence_.Get(), f.ready);
            IDXGIKeyedMutex* km = slots_[f.slot].mutex.Get();
            const bool taken = !km || km->AcquireSync(1, 2000) == S_OK;
            Com<ID3D11Texture2D> back;
            if (taken && SUCCEEDED(swap_->GetBuffer(0, IID_PPV_ARGS(&back))) && output_ == storage_) ctx_->CopyResource(back.Get(), slots_[f.slot].tex.Get());
            status_ = swap_->Present(1, 0);
            ctx_->Signal(freeFence_.Get(), ++freeCounter_);
            if (km && taken) km->ReleaseSync(0);
            ctx_->Flush();
            waitFreeDone();
            lock.lock();
            slots_[f.slot].freeValue = freeCounter_;
            slots_[f.slot].state = Slot::Free;
            if (held_ >= 0) { slots_[held_].state = Slot::Free; held_ = -1; }
            if (latencySemaphore_) ReleaseSemaphore(latencySemaphore_, 1, nullptr);
            cv_.notify_all();
        }
    }
}

void Engine::presenterLoop() {
    // Named for debuggers and crash reports; looked up, so an older Windows without it still loads the DLL.
    using SetDescriptionFn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    if (auto setDescription = reinterpret_cast<SetDescriptionFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")))
        setDescription(GetCurrentThread(), L"PushFPS Native presenter");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (true) {
        Frame f;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] { return quit_ || pauseWanted_ || !queue_.empty(); });
            if (quit_) return;
            if (pauseWanted_) {
                paused_ = true;
                cv_.notify_all();
                cv_.wait(lock, [&] { return quit_ || !pauseWanted_; });
                paused_ = false;
                continue;
            }
            f = queue_.front();
            queue_.pop_front();
        }
        Settings s = Store::get().settings();
        if (test_) test_->override(s);
        if (session::shutOff.load(std::memory_order_relaxed)) s.switchEverythingOff();      // after the test's own settings too
        process(f, s);
        Store::get().tick();
    }
}

void Engine::waitFreeDone() {
    if (!cpuSync_ || freeFence_->GetCompletedValue() >= freeCounter_) return;
    HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (e && SUCCEEDED(freeFence_->SetEventOnCompletion(freeCounter_, e))) WaitForSingleObject(e, 2000);
    if (e) CloseHandle(e);
}

void Engine::releaseSlot(int slot) {
    ctx_->Signal(freeFence_.Get(), ++freeCounter_);
    if (slots_[slot].mutex) slots_[slot].mutex->ReleaseSync(0);
    ctx_->Flush();
    waitFreeDone();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        slots_[slot].freeValue = freeCounter_;
        slots_[slot].state = Slot::Free;
    }
    cv_.notify_all();
}

void Engine::updateDisplay() {
    Com<IDXGIOutput> out;
    if (!swap_ || FAILED(swap_->GetContainingOutput(&out))) return;
    Com<IDXGIOutput6> o6;
    if (SUCCEEDED(out.As(&o6))) {
        DXGI_OUTPUT_DESC1 d{};
        if (SUCCEEDED(o6->GetDesc1(&d))) {
            displayHdr_ = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            displayPeak_ = d.MaxLuminance;
            DEVMODEW dm{};
            dm.dmSize = sizeof dm;
            if (EnumDisplaySettingsW(d.DeviceName, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) refreshHz_ = float(dm.dmDisplayFrequency);
        }
    }
}

void Engine::process(const Frame& f, const Settings& sIn) {
    Settings s = sIn;
    const double t0 = now();
    if (t0 - displayCheckedAt_ > 2.0) {
        updateDisplay();
        displayCheckedAt_ = t0;
        // Some anti-cheats are loaded long after the game has started. From the moment one is seen the game
        // is shown untouched for the rest of the session: no frames made, no HDR, no menu, no recording.
        std::string which;
        if (!session::shutOff.load() && hooks::antiCheatLoaded(which)) {
            session::shutOff.store(true);
            PFN_LOG("switched off for the rest of this session: %s was loaded into the game. PushFPS Native does nothing in games with anti-cheat; "
                    "remove it from this game with its app.",
                    which.c_str());
            log::flush();
            if (recorder_) {
                const rec::Status st = recorder_->status();
                if (st.recording) recorder_->act(rec::Recorder::Action::ToggleRecording);
                if (st.comparing) recorder_->act(rec::Recorder::Action::ToggleCompare);
            }
            s.switchEverythingOff();            // from this very frame on
        }
    }
    hdrWanted_ = s.enabled && s.hdr && displayHdr_ && encoding_ == 0;
    if (f.pixels) ctx_->UpdateSubresource(slots_[f.slot].tex.Get(), 0, nullptr, f.pixels->data(), f.pitch, 0);
    if (f.ready) ctx_->Wait(readyFence_.Get(), f.ready);
    if (slots_[f.slot].mutex && slots_[f.slot].mutex->AcquireSync(1, 2000) != S_OK) PFN_LOG("a frame's keyed mutex was not handed over in 2 s");

    const int wanted = s.enabled ? s.fgMultiplier : 1;
    if (wanted > 1) pacer_.realFrame(f.time);
    // Adaptive (fgMode 1): frames at a steady output rate (the target, or the screen's refresh), each
    // made for the moment it is shown, so a game at 45 FPS on a 120 Hz screen gets 2.67 frames per frame
    // with every one on a refresh. The schedule is a list of moments within the pair (0: frame A itself).
    const double interval = pacer_.interval();
    double target = s.fgTarget > 0 ? double(s.fgTarget) : double(refreshHz_);
    if (refreshHz_ > 0) target = std::min(target, double(refreshHz_));
    const bool adaptive = wanted > 1 && s.fgMode == 1 && !test_ && target > 0 && interval > 0;
    double ticks[kMaxGenerated];
    int tickCount = 0;
    int m = wanted;
    if (adaptive) {
        const double r = std::min(interval * target, double(wanted));
        ratio_ = float(r);
        tickCount = clock_.ticks(r, kMaxGenerated, ticks);
        m = tickCount ? tickCount + 1 : 1;     // frames needed: up to tickCount made ones
    } else {
        ratio_ = 0;
        clock_.reset();
        // As many frames as the screen can show in one of the game's frames, up to the multiplier chosen:
        // a game at 40 FPS on a 120 Hz screen gets three frames per frame even at 4X, and one running at
        // the screen's own rate gets none made (each would only replace the next real one).
        if (wanted > 1 && !test_ && refreshHz_ > 0 && interval > 0) m = std::clamp(int(std::lround(interval * double(refreshHz_))), 1, wanted);
    }
    // A long gap (loading, alt-tab) is not bridged; tests on the software renderer are slow, not paused.
    if (m - 1 > generatedCount_) {
        std::string why;
        if (!makeGenerated(m - 1, why)) {
            PFN_LOG("frame generation: %s", why.c_str());
            m = generatedCount_ + 1;
            tickCount = std::min(tickCount, generatedCount_);
        }
    }
    const bool pair = m > 1 && held_ >= 0 && (f.time - heldTime_ < FramePacer::kGap || test_);
    if (!pair) clock_.reset();
    // The game's depth, when both frames of the pair have it in the same convention.
    const int depthMode = s.useDepth && heldDepth_ != 0 && f.depth == heldDepth_ ? f.depth : 0;
    ID3D11ShaderResourceView* depthA = depthMode && held_ >= 0 ? slots_[held_].depthSrv.Get() : nullptr;
    ID3D11ShaderResourceView* depthB = depthMode ? slots_[f.slot].depthSrv.Get() : nullptr;
    if (wanted > 1) {
        const int q = tsIndex_;
        if (!tsPending_[q]) {
            ctx_->Begin(tsDisjoint_[q].Get());
            ctx_->End(tsStart_[q].Get());
        }
        fg_.analyze(ctx_.Get(), slots_[f.slot].srv.Get(), encoding_, pair);
        if (pair && adaptive) {
            for (int k = 0; k < tickCount; ++k)
                if (ticks[k] > 0)
                    fg_.interpolate(ctx_.Get(), slots_[held_].srv.Get(), slots_[f.slot].srv.Get(), float(ticks[k]), s.holdStill, s.fastMotion, depthA, depthB,
                                    depthMode, generatedUav_[k].Get());
        } else if (pair) {
            for (int k = 1; k < m; ++k)
                fg_.interpolate(ctx_.Get(), slots_[held_].srv.Get(), slots_[f.slot].srv.Get(), float(k) / float(m), s.holdStill, s.fastMotion, depthA, depthB,
                                depthMode, generatedUav_[k - 1].Get());
        }
        if (!tsPending_[q]) {
            ctx_->End(tsEnd_[q].Get());
            ctx_->End(tsDisjoint_[q].Get());
            tsPending_[q] = true;
        }
        tsIndex_ = (tsIndex_ + 1) & 3;
        for (int k = 0; k < 4; ++k) {
            if (!tsPending_[k]) continue;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
            UINT64 a = 0, b = 0;
            if (ctx_->GetData(tsDisjoint_[k].Get(), &dj, sizeof dj, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                ctx_->GetData(tsStart_[k].Get(), &a, sizeof a, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                ctx_->GetData(tsEnd_[k].Get(), &b, sizeof b, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
                if (!dj.Disjoint && dj.Frequency && b > a) fgMs_ = fgMs_ * 0.9f + 0.1f * float(double(b - a) * 1000.0 / double(dj.Frequency));
                tsPending_[k] = false;
            }
        }
        if (test_ && pair) test_->onGenerated(ctx_.Get(), generated_, m - 1, fg_.statsBuffer(), slots_[held_].tex.Get(), slots_[f.slot].tex.Get(),
                                         depthMode ? slots_[held_].depth.Get() : nullptr, depthMode ? slots_[f.slot].depth.Get() : nullptr, depthMode);
    } else {
        fg_.forget();
        pacer_.reset();
    }

    // The menu and readout, drawn once a real frame and laid over every frame shown for it.
    bool overlay = false;
    if (overlay_) {
        OverlayInfo info;
        info.gameFps = gameFps_;
        info.shownFps = shownFps_;
        info.fgMs = fgMs_;
        info.multiplier = pair ? (adaptive ? tickCount : m) : 1;
        info.fgRunning = pair;
        info.adaptive = adaptive;
        info.ratio = ratio_;
        info.depth = depthMode != 0;
        info.fgWhyNot = wanted > 1 && m == 1 && held_ >= 0 ? "The game already runs as fast as the screen refreshes: no frames are needed in between."
                        : wanted > 1 && !pair ? "Starting: frames are made from the next pair on." : "";
        info.displayHdr = displayHdr_;
        info.displayPeak = displayPeak_;
        info.refreshHz = refreshHz_;
        info.gameHdr = encoding_ != 0;
        info.api = api_;
        info.format = formatName(storage_);
        info.width = width_;
        info.height = height_;
        info.tearing = tearing_ && !fullscreen_.load();
        info.fullscreen = fullscreen_.load();
        info.testMenu = test_ && test_->menu();
        info.testTab = test_ ? test_->tab() : -1;
        for (int k = 0; k < frameTimeCount_; ++k)
            frameTimesOrdered_[k] = frameTimes_[(frameTimeNext_ - frameTimeCount_ + k + kFrameTimes) % kFrameTimes];
        info.frameTimes = frameTimesOrdered_;
        info.frameTimeCount = frameTimeCount_;
        if (recorder_) info.record = recorder_->status();
        bool changed = false;
        Settings edit = s;
        overlay = overlay_->frame(info, edit, changed);
        if (changed && !test_) { Store::get().set(edit); s = Store::get().settings(); }
    }
    // Recording: the settings once a real frame, the keys and buttons, test mode's script.
    if (recorder_) {
        ++realFrames_;
        recorder_->update(s, width_, height_, gameFps_, shownFps_);
        auto act = [&](int a) {
            const std::string t = recorder_->act(rec::Recorder::Action(a));
            PFN_LOG("recording action %d: %s", a, t.c_str());
            if (overlay_) overlay_->toast(t);
        };
        if (overlay_) {
            const int a = overlay_->takeAction();
            if (a >= 0) act(a);
        }
        if (test_)
            for (int a : test_->recordActions(realFrames_)) act(a);
        const rec::Status st = recorder_->status();
        if (!st.lastSaved.empty() && st.lastSaved != lastSaved_) {
            lastSaved_ = st.lastSaved;
            if (overlay_) overlay_->toast("Saved: " + st.lastSaved, 4000);
        }
    }

    const bool vrr = s.pacing == 1;
    const UINT tear = tearing_ && !fullscreen_.load() ? DXGI_PRESENT_ALLOW_TEARING : 0;
    const double base = now();
    if (pair && adaptive) {
        // Every tick waits for its moment; with vertical sync the present then lands on the next refresh.
        const double first = ticks[0];
        for (int k = 0; k < tickCount; ++k) {
            waitUntil(base + (ticks[k] - first) * interval);
            show(ticks[k] > 0 ? generatedSrv_[k].Get() : slots_[held_].srv.Get(), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, ticks[k] <= 0);
        }
        clock_.next();
    } else if (pair) {
        for (int k = 1; k < m; ++k) {
            if (vrr) waitUntil(base + pacer_.dueAfter(k, m));
            show(generatedSrv_[k - 1].Get(), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, false);
        }
        if (vrr) waitUntil(base + pacer_.dueAfter(m, m));
        show(slots_[f.slot].srv.Get(), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, true);
    } else if (wanted > 1) {
        show(slots_[f.slot].srv.Get(), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, true);
    } else {
        show(slots_[f.slot].srv.Get(), s, overlay, std::min(f.sync, 4u), (f.flags & DXGI_PRESENT_ALLOW_TEARING) ? tear : 0, true);
    }
    if (test_) test_->onRealShown();

    if (held_ >= 0 && held_ != f.slot) releaseSlot(held_);
    if (wanted > 1) {
        held_ = f.slot;
        heldTime_ = f.time;
        heldDepth_ = f.depth;
        std::lock_guard<std::mutex> lock(mutex_);
        slots_[f.slot].state = Slot::Held;
    } else {
        held_ = -1;
        heldDepth_ = 0;
        releaseSlot(f.slot);
    }
    if (latencySemaphore_) ReleaseSemaphore(latencySemaphore_, 1, nullptr);

    ++fpsGameFrames_;
    if (t0 - fpsWindowStart_ >= 1.0) {
        const double span = t0 - fpsWindowStart_;
        if (fpsWindowStart_ > 0 && span < 3.0) {
            gameFps_ = float(fpsGameFrames_ / span);
            shownFps_ = float(fpsShown_ / span);
        }
        fpsWindowStart_ = t0;
        fpsGameFrames_ = 0;
        fpsShown_ = 0;
    }
}

void Engine::show(ID3D11ShaderResourceView* src, const Settings& s, bool overlay, UINT sync, UINT flags, bool real) {
    // Bounded: a minimised or covered window may not signal for a long time.
    if (realWaitable_) WaitForSingleObjectEx(realWaitable_, 100, FALSE);
    if (!backRtv_) return;
    PresentConstants c{};
    c.srcW = INT(width_);
    c.srcH = INT(height_);
    c.inEncoding = encoding_;
    c.outMode = output_ == DXGI_FORMAT_R16G16B16A16_FLOAT ? 1u : (encoding_ == 2 ? 2u : 0u);
    c.hdrConvert = hdrActive_ && encoding_ == 0 ? 1u : 0u;
    c.gammaMode = UINT(s.gamma == 0 ? 0 : 1);
    const bool on = s.enabled;
    c.sharpen = on ? s.sharpen : 0.0f;
    c.brightness = on ? s.brightness : 1.0f;
    c.contrast = on ? s.contrast : 1.0f;
    c.saturation = on ? s.saturation : 1.0f;
    c.paperNits = s.paperNits;
    c.peakNits = s.peakNits > 0 ? s.peakNits : (displayPeak_ > 0 ? displayPeak_ : 1000.0f);
    c.peakNits = std::max(c.peakNits, c.paperNits);
    c.highlights = s.highlights;
    c.hdrSaturation = s.hdrSaturation;
    c.overlayNits = encoding_ == 0 ? s.paperNits : 203.0f;
    c.compareSplit = s.compare && on ? 0.5f : 0.0f;
    present_.draw(ctx_.Get(), src, backRtv_.Get(), width_, height_, c);
    if (overlay && overlay_) present_.overlay(ctx_.Get(), overlay_->srv(), backRtv_.Get(), width_, height_, c);
    if (test_ && overlay) test_->beforePresent(ctx_.Get(), swap_.Get());
    HRESULT hr = swap_->Present(sync, flags);
    if (hr == DXGI_ERROR_INVALID_CALL && flags) hr = swap_->Present(sync, 0);
    // A recording gets the frame as shown (SDR, without the menu) and, for a comparison clip, the
    // game's own frame (every real one, without sharpening or colour).
    if (recorder_ && recorder_->wantsFrames() && recorder_->madeTarget()) {
        PresentConstants rc = c;
        rc.outMode = 0;
        rc.hdrConvert = 0;
        rc.compareSplit = 0;
        present_.draw(ctx_.Get(), src, recorder_->madeTarget(), width_, height_, rc);
        if (real && recorder_->wantsOriginal() && recorder_->originalTarget()) {
            PresentConstants oc = rc;
            oc.sharpen = 0;
            oc.brightness = oc.contrast = oc.saturation = 1;
            present_.draw(ctx_.Get(), src, recorder_->originalTarget(), width_, height_, oc);
        }
        recorder_->frameShown(rec::now100ns(), real);
    }
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) PFN_LOG("present: device removed (0x%08lx, reason 0x%08lx)", static_cast<unsigned long>(hr), static_cast<unsigned long>(device_->GetDeviceRemovedReason()));
    status_ = hr;
    ++presents_;
    ++fpsShown_;
    const double t = now();
    if (lastShown_ > 0 && t - lastShown_ < 1.0) {
        frameTimes_[frameTimeNext_] = float((t - lastShown_) * 1000.0);
        frameTimeNext_ = (frameTimeNext_ + 1) % kFrameTimes;
        frameTimeCount_ = std::min(frameTimeCount_ + 1, kFrameTimes);
    }
    lastShown_ = t;
}

}  // namespace pfn
