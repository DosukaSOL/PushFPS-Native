// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Engine.h"

#include "../record/SoundCapture.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "../core/Log.h"
#include "../core/Paths.h"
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
    {
        DXGI_ADAPTER_DESC1 card{};
        if (SUCCEEDED(adapter->GetDesc1(&card))) {
            sessionFacts_.card = paths::narrow(card.Description);
            sessionFacts_.vendor = card.VendorId;
            sessionFacts_.memoryMb = unsigned(card.DedicatedVideoMemory >> 20);
        }
    }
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
    if (test_) {
        char faults[256] = {};
        const DWORD n = GetEnvironmentVariableA("PUSHFPS_NATIVE_TEST_FAULT", faults, sizeof faults);
        if (n > 0 && n < sizeof faults) testFaults_ = "," + std::string(faults) + ",";
    }
    enhancer_ = enhance::Enhancer::create(device_.Get(), ctx_.Get(), init.luid, test_ ? test_->folder() : std::wstring());
    recorder_ = rec::Recorder::create(device_.Get(), ctx_.Get());
    if (!recorder_) PFN_LOG("recording unavailable: its shader could not be made");
    else if (test_) recorder_->setTest(test_->folder(), test_->pieceSeconds(), test_->partSeconds(), test_->partBytes());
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
        device_->CreateQuery(&qt, &tsAnalysed_[k]);
        device_->CreateQuery(&qt, &tsMaking_[k]);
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
    {
        // What went wrong in this session, if anything did. A refused step is a fault of PushFPS Native's own
        // (the build fails on that line in a test game's log).
        const own::Counters c = counters_;
        if (c.violations) PFN_LOG("ownership: %u steps were refused in this session", c.violations);
        if (c.unavailable() + c.freeTimeouts + c.pauseTimeouts + c.reclaimed)
            PFN_LOG("this session: %d frames taken, %u not shown (%u key not handed over, %u key abandoned, %u copy not finished, %u device gone, %u stale); "
                    "%u readings not finished in time, %u textures taken back into use, %u times the presenter did not stop in time",
                    processed_, c.unavailable(), c.keyTimeouts, c.keyAbandoned, c.readyTimeouts, c.lostFrames, c.staleFrames, c.freeTimeouts, c.reclaimed,
                    c.pauseTimeouts);
    }
    enhancer_.reset();           // lets go of the model (its own thread, given five seconds)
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
        own::madeAnew(s.own);
        s.own.freeValue = freeCounter_;
    }
    ++epoch_;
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
            if (slots_[i].own.state == own::State::Free) return i;
        return -1;
    };
    // One frame waits at most: the game never runs further ahead of what is shown than that.
    const bool ok = cv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return quit_ || lost() || (queue_.empty() && freeSlot() >= 0); });
    if (!ok || quit_ || lost()) return -1;
    const int i = freeSlot();
    if (i < 0 || !own::gameTakes(slots_[i].own, counters_)) return -1;
    freeValue = slots_[i].own.freeValue;
    return i;
}

void Engine::giveBack(int slot) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (slot >= 0 && slot < kSlots) own::gameGivesBack(slots_[slot].own, counters_);
    cv_.notify_all();
}

bool Engine::waitFree(UINT64 value, DWORD timeoutMs) {
    if (testFault("free", ++freeAsked_)) return false;
    if (!freeFence_ || freeFence_->GetCompletedValue() >= value) return true;
    HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!e) return false;
    const bool done = SUCCEEDED(freeFence_->SetEventOnCompletion(value, e)) && WaitForSingleObject(e, timeoutMs) == WAIT_OBJECT_0;
    CloseHandle(e);
    return done;
}

void Engine::busy(int slot, UINT64 freeValue) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot >= 0 && slot < kSlots) own::gameFindsItBusy(slots_[slot].own, freeValue, counters_);
    }
    noteFault("the last reading of a frame texture was not finished in time: the game's frame was not copied into it");
    cv_.notify_all();
}

own::Counters Engine::faults() {
    std::lock_guard<std::mutex> lock(mutex_);
    return counters_;
}

unsigned Engine::framesWaiting() {
    std::lock_guard<std::mutex> lock(mutex_);
    unsigned n = 0;
    for (const Slot& s : slots_) n += s.own.state == own::State::Queued || s.own.state == own::State::Reading ? 1u : 0u;
    return n;
}

void Engine::noteFault(const char* what) {
    const unsigned n = faultLines_.fetch_add(1);
    if (n < 12 || n % 600 == 0) PFN_LOG("%s (%u so far in this session)", what, n + 1);
}

// Test mode only: PUSHFPS_NATIVE_TEST_FAULT names failures to act out, as "ready@12,free@5,lost@40": the
// kind, and the count (from 1) at which it happens. For most kinds that is the number of the real frame the
// presenter takes from the queue (ready: the game's copy never finishes; key: the keyed mutex is not handed
// over; lost: the graphics device is gone; throw: an exception in the presenter; throw2: one more, while
// frames are shown untouched). For free it is the game side's question about the free fence, for pause the
// pause asked for. The build uses it to walk the paths a healthy machine never takes.
bool Engine::testFault(const char* kind, int count) {
    if (testFaults_.empty()) return false;
    return testFaults_.find("," + std::string(kind) + "@" + std::to_string(count) + ",") != std::string::npos;
}

void Engine::submit(int slot, UINT64 readyValue, UINT syncInterval, UINT flags, int depth) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlots || !own::gameSubmits(slots_[slot].own, counters_)) return;
        Frame f;
        f.epoch = epoch_;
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
        if (slot < 0 || slot >= kSlots || !own::gameSubmits(slots_[slot].own, counters_)) return;
        Frame f;
        f.epoch = epoch_;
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

own::Key Engine::takeKey(Slot& s, DWORD timeoutMs) {
    if (!s.mutex) return own::Key::NotKeyed;
    const HRESULT hr = s.mutex->AcquireSync(1, timeoutMs);
    if (hr == S_OK) return own::Key::Owned;                        // (the two below are not failures as an HRESULT)
    if (hr == HRESULT(WAIT_TIMEOUT)) return own::Key::TimedOut;
    if (hr == HRESULT(WAIT_ABANDONED)) return own::Key::Abandoned;
    return own::Key::Failed;
}

// A frame taken out of the queue unshown (a pause; mutex_ held, the presenter stopped): a texture behind a
// keyed mutex is handed back to the game with key 0, as the presenter would have. When the key cannot be
// taken the texture is set aside, not called free.
void Engine::dropQueued(const Frame& f) {
    if (f.epoch != epoch_) return;                  // its textures are gone: the slot's state is the new texture's
    Slot& s = slots_[f.slot];
    if (!s.mutex) {
        own::frameDropped(s.own, lost_.load() ? own::Dropped::DeviceLost : own::Dropped::AtPause, counters_);
        return;
    }
    if (own::engineTakes(s.own, takeKey(s, 500), counters_)) {
        const own::Released r = own::engineReleases(s.own, s.own.freeValue, true, counters_);
        if (r.releaseKey) s.mutex->ReleaseSync(0);
    }
}

bool Engine::pause() {
    std::unique_lock<std::mutex> lock(mutex_);
    pauseWanted_ = true;
    cv_.notify_all();
    // The presenter stops between two frames. Nothing is changed under a presenter that has not stopped.
    if (testFault("pause", ++pauses_) || !cv_.wait_for(lock, std::chrono::seconds(5), [&] { return paused_ || quit_ || ended_; })) {
        ++counters_.pauseTimeouts;
        PFN_LOG("the presenter did not stop within 5 s: what needed it stopped is not done");
        return false;
    }
    while (!queue_.empty()) {
        dropQueued(queue_.front());
        queue_.pop_front();
        if (latencySemaphore_) ReleaseSemaphore(latencySemaphore_, 1, nullptr);
    }
    return true;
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
    if (!pause()) {
        resume();
        why = "the presenter did not stop";
        return false;
    }
    if (held_ >= 0) {               // the frame kept for the next pair: its key goes back before its texture goes
        const int was = held_;
        held_ = -1;
        releaseSlot(was);
    }
    ctx_->ClearState();
    ctx_->Flush();
    dropSlots();
    keyed_ = false;
    cpuSync_ = true;
    const bool ok = makeSlots(why);
    resume();
    PFN_LOG("Direct3D 10: keyed-mutex textures are not used here: frames are handed over on the processor%s", ok ? "" : " (could not be made)");
    return ok;
}

// Everything that depends on the frames' size, format and colour space, made for these values: the
// swapchain's buffers, the back buffer's view, the shared frame textures, the made frames' textures, frame
// generation's own, the menu's. `failAt` (test mode): 1 fails as the swapchain's own resize would, 2 as the
// textures after it would.
HRESULT Engine::applyShape(UINT width, UINT height, DXGI_FORMAT storage, DXGI_COLOR_SPACE_TYPE colorSpace, bool hdr, int failAt) {
    backRtv_.Reset();
    ctx_->ClearState();
    ctx_->Flush();
    width_ = width;
    height_ = height;
    storage_ = storage;
    gameColorSpace_ = colorSpace;
    encoding_ = encodingFor(storage_, gameColorSpace_);
    hdrActive_ = hdr && encoding_ == 0;
    output_ = outputFormat(hdrActive_);
    HRESULT hr = failAt == 1 ? E_OUTOFMEMORY
                             : swap_->ResizeBuffers(3, width_, height_, output_, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0));
    if (FAILED(hr)) return hr;
    outputColorSpace_ = output_ == DXGI_FORMAT_R16G16B16A16_FLOAT ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709
                        : encoding_ == 2 ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    swap_->SetColorSpace1(outputColorSpace_);
    std::string why;
    dropSlots();
    if (failAt == 2) why = "test: the frame textures are taken for impossible to make";
    if (failAt == 2 || !makeBackBufferView() || !makeSlots(why) || !makeGenerated(std::max(generatedCount_, 1), why) || !fg_.resize(width_, height_, why) ||
        (overlay_ && !overlay_->resize(width_, height_))) {
        PFN_LOG("resize to %ux%u %s: %s could not be made", width_, height_, formatName(storage_), why.empty() ? "a view or the menu's texture" : why.c_str());
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

HRESULT Engine::reshape(UINT width, UINT height, DXGI_FORMAT storage, DXGI_COLOR_SPACE_TYPE colorSpace, bool putBack) {
    if (lost_.load()) return status_.load() == S_OK ? DXGI_ERROR_DEVICE_REMOVED : status_.load();
    if (!pause()) {
        resume();
        return DXGI_ERROR_WAS_STILL_DRAWING;
    }
    ++resizes_;
    if (held_ >= 0) {               // the frame kept for the next pair goes back first
        const int was = held_;
        held_ = -1;
        releaseSlot(was);
    }
    heldDepth_ = 0;
    fg_.forget();
    if (enhancer_) enhancer_->forget();
    pacer_.reset();
    phase_.reset();
    // What it is now, to put back when a step fails. An engine that is unusable already has nothing to put back.
    const UINT wasWidth = width_, wasHeight = height_;
    const DXGI_FORMAT wasStorage = storage_;
    const DXGI_COLOR_SPACE_TYPE wasColorSpace = gameColorSpace_;
    const bool wasHdr = hdrActive_, wasUnusable = unusable_.load();
    const int failAt = testFault("resize", resizes_) ? 1 : testFault("resizetextures", resizes_) ? 2 : 0;
    HRESULT hr = applyShape(width, height, storage, colorSpace, hdrActive_, failAt);
    if (SUCCEEDED(hr)) {
        if (wasUnusable) {
            unusable_ = false;
            status_ = S_OK;
            PFN_LOG("resize %ux%u %s: frames are taken again", width_, height_, formatName(storage_));
        } else {
            PFN_LOG("resize %ux%u %s: 0x%08lx", width_, height_, formatName(storage_), static_cast<unsigned long>(hr));
        }
    } else if (putBack && !wasUnusable) {
        const HRESULT back = applyShape(wasWidth, wasHeight, wasStorage, wasColorSpace, wasHdr, testFault("resizeback", resizes_) ? 2 : 0);
        if (SUCCEEDED(back)) {
            PFN_LOG("resize to %ux%u %s failed (0x%08lx): everything is as it was, at %ux%u", width, height, formatName(storage), static_cast<unsigned long>(hr), width_, height_);
        } else {
            PFN_LOG("resize to %ux%u %s failed (0x%08lx), and what there was could not be made again (0x%08lx): no frame is taken until a resize works; the game is told", width,
                    height, formatName(storage), static_cast<unsigned long>(hr), static_cast<unsigned long>(back));
            unusable_ = true;
        }
    } else {
        PFN_LOG("resize to %ux%u %s failed (0x%08lx): no frame is taken until a resize works; the game is told", width, height, formatName(storage),
                static_cast<unsigned long>(hr));
        unusable_ = true;
    }
    if (unusable_.load()) {
        // Nothing half-made stays: no frame textures, so nothing can be copied into one of another size.
        backRtv_.Reset();
        dropSlots();
        ++generation_;
        status_ = DXGI_ERROR_DEVICE_REMOVED;
        log::flush();
        stopExtras(false);          // the menu closes and a recording ends; what is switched on stays for when frames come again
    }
    resume();
    cv_.notify_all();
    return hr;
}

HRESULT Engine::resize(UINT width, UINT height, DXGI_FORMAT storage, bool putBack) { return reshape(width, height, storage, gameColorSpace_, putBack); }

HRESULT Engine::setFullscreenState(BOOL fullscreen, IDXGIOutput* target) {
    wantFullscreen_ = fullscreen != FALSE;
    if (!pause()) {
        resume();
        return DXGI_ERROR_WAS_STILL_DRAWING;
    }
    const HRESULT hr = swap_->SetFullscreenState(fullscreen, target);
    BOOL now = FALSE;
    swap_->GetFullscreenState(&now, nullptr);
    fullscreen_ = now != FALSE;
    resume();
    return hr;
}

HRESULT Engine::getFullscreenState(BOOL* fullscreen, IDXGIOutput** target) { return swap_->GetFullscreenState(fullscreen, target); }

HRESULT Engine::setColorSpace(DXGI_COLOR_SPACE_TYPE cs) {
    // Taken: what PushFPS Native has a path for, and nothing else (encodingFor): sRGB; HDR10 from a 10-bit
    // picture; scRGB from a 16-bit float one. The game's own buffers may be HDR10 while PushFPS Native's
    // are made for Native HDR: it says yes to what the game's format can carry, and follows it. Anything
    // else is refused, also where Windows would take it (an 8-bit picture declared as HDR10, a wide-gamut
    // SDR space): taken, it would be shown as plain sRGB, which is taking it and ignoring it.
    if (!(storage_ == DXGI_FORMAT_R10G10B10A2_UNORM && cs == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) &&
        !(storage_ == DXGI_FORMAT_R16G16B16A16_FLOAT && cs == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709) && cs != DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)
        return E_INVALIDARG;
    if (cs == gameColorSpace_) return S_OK;
    // A change of encoding changes the output format: the same path as a resize, and as all or nothing.
    return reshape(width_, height_, storage_, cs, true);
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
    // The keyed mutex failed several frames in a row: frames are handed over on the processor from here on
    // (the way that runs wherever keyed mutexes cannot be opened at all).
    if (wantProcessorSync_.exchange(false) && keyed_) {
        std::string why;
        if (!fallBackToProcessorSync(why)) PFN_LOG("Direct3D 10: the other way of handing frames over could not be set up (%s)", why.c_str());
    }
    const bool want = hdrWanted_.load() && encoding_ == 0 && !fullscreen_.load();
    if (want == hdrActive_ || failed_ || lost()) return;
    // The output's format changes (Native HDR on or off): the swapchain's buffers are made again in the other
    // format. When that fails they are as they were, and it is not tried again at every frame.
    const double t = now();
    if (t - hdrTriedAt_ < 5.0) return;
    if (!pause()) {             // tried again at the next frame
        resume();
        return;
    }
    backRtv_.Reset();
    ctx_->ClearState();
    ctx_->Flush();
    const DXGI_FORMAT wanted = outputFormat(want);
    const UINT flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    const HRESULT hr = testFault("output", ++outputChanges_) ? E_OUTOFMEMORY : swap_->ResizeBuffers(3, width_, height_, wanted, flags);
    if (SUCCEEDED(hr)) {
        output_ = wanted;
        hdrActive_ = want;
        outputColorSpace_ = want ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        swap_->SetColorSpace1(outputColorSpace_);
    } else {
        hdrTriedAt_ = t;
    }
    PFN_LOG("Native HDR %s: 0x%08lx%s", want ? "on" : "off", static_cast<unsigned long>(hr), FAILED(hr) ? " (the picture stays as it was; tried again in a while)" : "");
    if (!makeBackBufferView()) {
        // The swapchain has buffers nothing can be drawn into: nothing would be shown, so it is not passed off
        // as a working picture.
        PFN_LOG("the back buffer could not be used after a change of the output's format: no frame is taken until a resize works; the game is told");
        unusable_ = true;
        dropSlots();
        ++generation_;
        status_ = DXGI_ERROR_DEVICE_REMOVED;
        log::flush();
        stopExtras(false);
    }
    resume();
    cv_.notify_all();
}

// ---------------------------------------------------------------------------------------------
// The presenter thread

// Runs one of the presenter's loops, and returns false with the code when it ends by an exception. Kept
// apart: a function with __try may hold no object that needs destroying.
bool Engine::guarded(void (Engine::*loop)(), unsigned long& code) {
#if defined(_MSC_VER)
    __try {
        (this->*loop)();
        return true;
    } __except (code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    (void)code;
    (this->*loop)();
    return true;
#endif
}

void Engine::presenterMain() {
    unsigned long code = 0;
    if (!guarded(&Engine::presenterLoop, code)) {
        PFN_LOG("presenter stopped by exception 0x%08lx; the game is shown without effects from now on", code);
        log::flush();
        failed_ = true;
        // Keep showing the game: from here on every frame is shown untouched, still on this thread.
        if (!guarded(&Engine::plainLoop, code)) {
            // A second time. Nothing more is shown, and that is not passed off as a working picture: the
            // game's Present answers "device removed" from here on (its own way of starting over is the way
            // back), and nothing is copied or waited for any more.
            PFN_LOG("showing the game untouched stopped by exception 0x%08lx as well: nothing more is shown; the game is told its device is gone", code);
            log::flush();
            hooks::g_menuOpen.store(false);
            status_ = DXGI_ERROR_DEVICE_REMOVED;
            lost_ = true;
        }
    }
    // What the session ran at, a last time (a fault in that is not the game's concern).
    unsigned long ignored = 0;
    guarded(&Engine::writeSessionAtEnd, ignored);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ended_ = true;
    }
    cv_.notify_all();
}

// One second of the game, for the report of the session (the presenter, where the frame rates are worked out).
void Engine::sampleSession(double now) {
    if (session::shutOff.load(std::memory_order_relaxed)) return;
    session_report::Sample s;
    s.gameFps = gameFps_;
    s.shownFps = shownFps_;
    s.fgRunning = sessionPair_;
    s.multiplier = sessionMultiplier_;
    s.adaptive = sessionAdaptive_;
    s.fgMs = fgMs_;
    if (enhancer_) {
        const enhance::Status st = enhancer_->status();
        s.enhanceRunning = st.why == enhance::Why::Ok;
        s.enhanceMs = st.ms;
        s.modelWidth = st.modelW;
        s.modelHeight = st.modelH;
    }
    s.hdrOn = sessionHdr_;
    session_.second(s);
    if (now - sessionWrittenAt_ >= 30.0) {
        sessionWrittenAt_ = now;
        writeSession(false);
    }
}

// The session so far, into the game's own file in PushFPS Native's data folder. While the game runs the
// file is written by a short thread of its own (a disk is never waited for by the presenter); at the end
// by the presenter itself. A session too short to say anything replaces no older one.
void Engine::writeSession(bool atEnd) {
    if (session::shutOff.load(std::memory_order_relaxed)) return;
    if (session_.seconds() < session_report::kWorthKeeping) return;
    session_report::Report r = sessionFacts_;
    session_.summarise(r);
    r.version = PFN_VERSION_STRING;
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    const unsigned long long ticks = (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    r.when = ticks > 116444736000000000ull ? (ticks - 116444736000000000ull) / 10000000ull : 0;
    r.api = api_ ? api_ : "";
    r.width = width_;
    r.height = height_;
    r.gameHdr = encoding_ != 0;
    r.fullscreen = fullscreen_.load();
    r.refreshHz = refreshHz_;
    r.displayHdr = displayHdr_;
    r.displayPeak = displayPeak_;
    hooks::ownGraphicsLibraries(r.ownDlss, r.ownFsr, r.ownXess, r.ownFrameGen);
    const std::wstring file = paths::ownGameFiles().session;
    const std::string text = session_report::write(r);
    const auto write = [file, text] {
        const size_t slash = file.find_last_of(L'\\');
        if (slash != std::wstring::npos) CreateDirectoryW(file.substr(0, slash).c_str(), nullptr);
        paths::writeFileAtomically(file, text);
    };
    const std::shared_ptr<std::atomic<bool>> writing = sessionWriting_;
    if (atEnd) {
        // An earlier write may still be under way (it holds the same temporary name): give it a moment.
        for (int k = 0; k < 50 && writing->load(); ++k) Sleep(10);
        write();
        PFN_LOG("session: %u s measured, the game at %.0f FPS (slow moments %.0f); written for the app", r.seconds, double(r.gameFps), double(r.gameFpsLow));
        return;
    }
    if (writing->exchange(true)) return;      // the write before this one has not come back: this one is left out
    std::thread([write, writing] {
        write();
        writing->store(false);
    }).detach();
}

// The menu gives the game its keys and mouse back, and a recording in progress is finished and closed.
void Engine::stopExtras(bool forGood) {
    hooks::g_menuOpen.store(false);
    if (forGood && enhancer_) enhancer_->stop();
    if (!recorder_) return;
    const rec::Status st = recorder_->status();
    if (st.recording) recorder_->act(rec::Recorder::Action::ToggleRecording);
    if (st.comparing) recorder_->act(rec::Recorder::Action::ToggleCompare);
}

// The graphics device was removed or reset (the presenter). From here on nothing is read or shown, the
// game side copies nothing more, and the game's own Present answers with this result: its way of making
// a new device (and with it a new swapchain) is the way back.
void Engine::deviceGone(HRESULT hr) {
    if (lost_.exchange(true)) return;
    const HRESULT reason = device_ ? device_->GetDeviceRemovedReason() : hr;
    PFN_LOG("the graphics device is gone (0x%08lx, reason 0x%08lx): nothing more is shown; the game is told so", static_cast<unsigned long>(hr),
            static_cast<unsigned long>(reason));
    log::flush();
    stopExtras();
    cv_.notify_all();
}

// After an exception in the presenter's loop: no frames made, no HDR, no menu, no recording. Each of the
// game's frames is copied to the screen as it is.
void Engine::plainLoop() {
    stopExtras();
    // The frame that was being worked on when the exception came: its texture goes back to the game.
    for (int i = 0; i < kSlots; ++i) {
        bool reading = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            reading = slots_[i].own.state == own::State::Reading;
        }
        if (reading) releaseSlot(i);
    }
    std::unique_lock<std::mutex> lock(mutex_);
    while (!quit_) {
        if (pauseWanted_) { paused_ = true; cv_.notify_all(); cv_.wait(lock, [&] { return quit_ || !pauseWanted_; }); paused_ = false; continue; }
        if (queue_.empty()) { cv_.wait(lock); continue; }
        const Frame f = queue_.front();
        queue_.pop_front();
        lock.unlock();
        ++processed_;
        reclaimStuck();
        // The frame kept for the pair that will never be made goes back first.
        if (held_ >= 0) {
            const int was = held_;
            held_ = -1;
            releaseSlot(was);
        }
        if (takeFrame(f)) {
#if defined(_MSC_VER)
            if (testFault("throw2", processed_)) RaiseException(0xE0504E02, 0, 0, nullptr);
#endif
            if (f.pixels) ctx_->UpdateSubresource(slots_[f.slot].tex.Get(), 0, nullptr, f.pixels->data(), f.pitch, 0);
            Com<ID3D11Texture2D> back;
            if (SUCCEEDED(swap_->GetBuffer(0, IID_PPV_ARGS(&back))) && output_ == storage_) ctx_->CopyResource(back.Get(), slots_[f.slot].tex.Get());
            back.Reset();
            const HRESULT hr = swap_->Present(1, 0);
            status_ = hr;
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) deviceGone(hr);
            releaseSlot(f.slot);
        }
        lock.lock();
        if (latencySemaphore_) ReleaseSemaphore(latencySemaphore_, 1, nullptr);
        cv_.notify_all();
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
        const double idleFrom = now();      // a frame that comes after this is begun at once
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
        // How long a frame takes to be ready is counted from its arrival when the presenter was free for it, and
        // from when the presenter got to it otherwise: time it spent waiting behind the pair before is not part
        // of it (and counting it would make Even frame timing's own wait feed itself).
        startedFrom_ = f.time >= idleFrom ? f.time : now();
        Settings s = Store::get().settings();
        if (test_) test_->override(s);
        if (session::shutOff.load(std::memory_order_relaxed)) s.switchEverythingOff();      // after the test's own settings too
        process(f, s);
        Store::get().tick();
    }
}

// Where the game does not wait for the free fence on its graphics queue (frames handed over on the
// processor), the presenter waits here until its own reading has really finished.
bool Engine::waitFreeDone() {
    if (!cpuSync_ || freeFence_->GetCompletedValue() >= freeCounter_) return true;
    HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    const bool done = e && SUCCEEDED(freeFence_->SetEventOnCompletion(freeCounter_, e)) && WaitForSingleObject(e, 2000) == WAIT_OBJECT_0;
    if (e) CloseHandle(e);
    return done;
}

// The presenter is done with a texture it owns: the free fence is signalled, the keyed mutex goes back to
// the game with key 0 if (and only if) the presenter holds it, and the texture is free again. A reading
// that has not finished in time leaves it set aside instead, until it has.
void Engine::releaseSlot(int slot) {
    Slot& s = slots_[slot];
    bool holdsKey = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!own::mayRead(s.own)) {
            own::engineReleases(s.own, freeCounter_, true, counters_);      // refused, and counted
            return;
        }
        holdsKey = own::keyGoesBack(s.own, counters_);      // the one release this key gets, whatever follows
    }
    ctx_->Signal(freeFence_.Get(), ++freeCounter_);
    if (holdsKey && s.mutex) s.mutex->ReleaseSync(0);
    ctx_->Flush();
    const bool done = waitFreeDone();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        own::engineReleases(s.own, freeCounter_, done, counters_);
    }
    if (!done) noteFault("the reading of a frame texture did not finish within 2 s: it is set aside until it has");
    cv_.notify_all();
}

// Textures a failed hand-over set aside are looked at again before every frame: a key that was not handed
// over is asked for once more, without waiting, and given straight back to the game; a reading that had
// not finished is checked against the free fence. Until then nobody reads or writes them.
void Engine::reclaimStuck() {
    for (int i = 0; i < kSlots; ++i) {
        Slot& s = slots_[i];
        own::Stuck why;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (s.own.state != own::State::Stuck) continue;
            why = s.own.stuck;
        }
        if (lost_.load()) continue;
        const own::Key key = why == own::Stuck::KeyNotHandedOver ? takeKey(s, 0) : own::Key::NotKeyed;
        const UINT64 completed = freeFence_->GetCompletedValue();
        own::Released r;
        bool freed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            r = own::reclaim(s.own, key, completed, counters_);
            freed = s.own.state == own::State::Free;
        }
        if (r.releaseKey && s.mutex) s.mutex->ReleaseSync(0);
        if (freed) {
            PFN_LOG("a frame texture that had been set aside is in use again");
            cv_.notify_all();
        }
    }
}

// The presenter is about to use a frame from the queue. True: it owns the frame's texture and may read
// it. False: the frame is not shown and nothing of it is read; why is counted and logged.
bool Engine::takeFrame(const Frame& f) {
    if (f.epoch != epoch_) {            // copied into textures that were made anew since (never expected: a pause empties the queue)
        std::lock_guard<std::mutex> lock(mutex_);
        ++counters_.staleFrames;
        return false;
    }
    Slot& s = slots_[f.slot];
    if (testFault("lost", processed_) && !lost_.load()) {
        PFN_LOG("test: the graphics device is taken for gone from frame %d on", processed_);
        status_ = DXGI_ERROR_DEVICE_REMOVED;
        deviceGone(DXGI_ERROR_DEVICE_REMOVED);
    }
    if (lost_.load()) {
        // Not read, and with a keyed mutex the key is not asked for: with the device gone nothing would come
        // of it, and no texture is handed out again (acquire() gives none from here on).
        std::lock_guard<std::mutex> lock(mutex_);
        own::frameDropped(s.own, own::Dropped::DeviceLost, counters_);
        cv_.notify_all();
        return false;
    }
    // The game's copy of this frame has to be finished. That is waited for here, with a deadline, before
    // anything is queued on PushFPS Native's own graphics queue: a copy that never finishes (the game's
    // device hung or gone) costs one frame, not the presenter.
    if (f.ready && (testFault("ready", processed_) || !waitReady(f.ready, 3000))) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            own::frameNotReady(s.own, counters_);
        }
        noteFault("the game's copy of a frame did not finish within 3 s: the frame is not shown");
        cv_.notify_all();
        return false;
    }
    if (f.ready) ctx_->Wait(readyFence_.Get(), f.ready);
    const own::Key key = s.mutex && testFault("key", processed_) ? own::Key::TimedOut : takeKey(s, 2000);
    bool owned = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        owned = own::engineTakes(s.own, key, counters_);
    }
    if (!owned) {
        noteFault(key == own::Key::Abandoned ? "a frame's keyed mutex was abandoned: its texture is not used again"
                                             : "a frame's keyed mutex was not handed over within 2 s: the frame is not shown, its texture is set aside");
        // Three in a row: this card's keyed mutexes are not to be relied on. The game's thread switches to
        // handing frames over on the processor (maintain()).
        if (++keyFailuresInARow_ >= 3 && keyed_) wantProcessorSync_.store(true);
        return false;
    }
    keyFailuresInARow_ = 0;
    return true;
}

void Engine::updateDisplay() {
    bool refresh = false;
    Com<IDXGIOutput> out;
    Com<IDXGIOutput6> o6;
    if (swap_ && SUCCEEDED(swap_->GetContainingOutput(&out)) && SUCCEEDED(out.As(&o6))) {
        DXGI_OUTPUT_DESC1 d{};
        if (SUCCEEDED(o6->GetDesc1(&d))) {
            displayHdr_ = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            displayPeak_ = d.MaxLuminance;
            DEVMODEW dm{};
            dm.dmSize = sizeof dm;
            if (EnumDisplaySettingsW(d.DeviceName, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) {
                refreshHz_ = float(dm.dmDisplayFrequency);
                refresh = true;
            }
        }
    }
    // A graphics card that names no screen for the window (a card with no screen of its own plugged in,
    // Windows' software renderer): Windows itself says which screen the window is on, and how fast it is.
    if (!refresh && hwnd_) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof mi;
        DEVMODEW dm{};
        dm.dmSize = sizeof dm;
        const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        if (monitor && GetMonitorInfoW(monitor, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
            refreshHz_ = float(dm.dmDisplayFrequency);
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
    ++processed_;
    reclaimStuck();
    if (!takeFrame(f)) {
        // Not shown. The game's waiting for its latency object must not hang on a frame that never came.
        if (latencySemaphore_) ReleaseSemaphore(latencySemaphore_, 1, nullptr);
        return;
    }
#if defined(_MSC_VER)
    if (testFault("throw", processed_)) RaiseException(0xE0504E01, 0, 0, nullptr);      // test mode: as a fault inside a graphics driver would
#endif
    if (f.pixels) ctx_->UpdateSubresource(slots_[f.slot].tex.Get(), 0, nullptr, f.pixels->data(), f.pitch, 0);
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
    // The motion between this frame and the one before, worked out from the game's own frames (not from the
    // enhanced pictures: the model needs the motion before it has made this frame's picture, and the game's
    // frames are the steadier ground). Frame generation uses it, and so does AI picture enhancement: the
    // model keeps a history, and has to be told where each place of the picture was a frame ago.
    const bool modelWanted = enhancer_ && enhancer_->wants(s, width_, height_, encoding_);
    const bool follows = lastReal_ > 0 && (f.time - lastReal_ < FramePacer::kGap || test_);
    lastReal_ = f.time;
    const bool mayPair = m > 1 && held_ >= 0 && (f.time - heldTime_ < FramePacer::kGap || test_);
    const bool analysed = wanted > 1 || modelWanted;
    const bool motionPair = analysed && fg_.ready() && (mayPair || (modelWanted && follows));
    const int q = tsIndex_;
    const bool timed = wanted > 1 && !tsPending_[q];
    if (analysed) {
        if (timed) {
            ctx_->Begin(tsDisjoint_[q].Get());
            ctx_->End(tsStart_[q].Get());
        }
        // With no frames to make, only the motion the model needs (newer to older) is worked out in full.
        fg_.analyze(ctx_.Get(), slots_[f.slot].srv.Get(), encoding_, motionPair, wanted <= 1);
        if (timed) ctx_->End(tsAnalysed_[q].Get());
    } else {
        fg_.forget();
    }
    // AI picture enhancement: this frame's enhanced picture, made before anything else reads the frame. From
    // here on picture() is what is shown and what frames are made from; the game's own frame stays in its
    // texture (a comparison clip's original side).
    enhance::Motion motion;
    if (motionPair) {
        motion.field = fg_.backward();
        motion.stats = fg_.stats();
        motion.fieldW = fg_.fieldWidth();
        motion.fieldH = fg_.fieldHeight();
        motion.cutBefore = fg_.cutBefore();
    }
    const bool enhancedNow = enhancer_ && enhancer_->frame(f.slot, slots_[f.slot].srv.Get(), width_, height_, encoding_, s, motion) != nullptr;
    const bool enhancedHeld = held_ >= 0 && enhancer_ && enhancer_->picture(held_) != nullptr;
    // No frames between an enhanced picture and one that is not (the feature just started or stopped).
    const bool pair = mayPair && motionPair && enhancedNow == enhancedHeld;
    if (!pair) clock_.reset();
    // The game's depth, when both frames of the pair have it in the same convention.
    const int depthMode = s.useDepth && heldDepth_ != 0 && f.depth == heldDepth_ ? f.depth : 0;
    ID3D11ShaderResourceView* depthA = depthMode && held_ >= 0 ? slots_[held_].depthSrv.Get() : nullptr;
    ID3D11ShaderResourceView* depthB = depthMode ? slots_[f.slot].depthSrv.Get() : nullptr;
    if (wanted > 1) {
        if (timed) ctx_->End(tsMaking_[q].Get());
        if (pair) fg_.feedStill(ctx_.Get());
        if (pair && adaptive) {
            for (int k = 0; k < tickCount; ++k)
                if (ticks[k] > 0)
                    fg_.interpolate(ctx_.Get(), picture(held_), picture(f.slot), float(ticks[k]), s.holdStill, s.fastMotion, depthA, depthB, depthMode,
                                    generatedUav_[k].Get());
        } else if (pair) {
            for (int k = 1; k < m; ++k)
                fg_.interpolate(ctx_.Get(), picture(held_), picture(f.slot), float(k) / float(m), s.holdStill, s.fastMotion, depthA, depthB, depthMode,
                                generatedUav_[k - 1].Get());
        }
        if (timed) {
            ctx_->End(tsEnd_[q].Get());
            ctx_->End(tsDisjoint_[q].Get());
            tsPending_[q] = true;
        }
        tsIndex_ = (tsIndex_ + 1) & 3;
        for (int k = 0; k < 4; ++k) {
            if (!tsPending_[k]) continue;
            // The analysis and the making of the frames, without what the model does in between.
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
            UINT64 a = 0, a1 = 0, b0 = 0, b = 0;
            if (ctx_->GetData(tsDisjoint_[k].Get(), &dj, sizeof dj, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                ctx_->GetData(tsStart_[k].Get(), &a, sizeof a, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                ctx_->GetData(tsAnalysed_[k].Get(), &a1, sizeof a1, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                ctx_->GetData(tsMaking_[k].Get(), &b0, sizeof b0, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                ctx_->GetData(tsEnd_[k].Get(), &b, sizeof b, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
                if (!dj.Disjoint && dj.Frequency && a1 >= a && b >= b0 && (a1 - a) + (b - b0) > 0)
                    fgMs_ = fgMs_ * 0.9f + 0.1f * float(double((a1 - a) + (b - b0)) * 1000.0 / double(dj.Frequency));
                tsPending_[k] = false;
            }
        }
        if (test_ && pair) test_->onGenerated(ctx_.Get(), generated_, m - 1, fg_.statsBuffer(), pictureTexture(held_), pictureTexture(f.slot),
                                         depthMode ? slots_[held_].depth.Get() : nullptr, depthMode ? slots_[f.slot].depth.Get() : nullptr, depthMode,
                                         enhancedNow ? slots_[held_].tex.Get() : nullptr, enhancedNow ? slots_[f.slot].tex.Get() : nullptr);
    } else {
        pacer_.reset();
    }

    // For this second's sample of the session: what ran for this frame.
    sessionPair_ = pair;
    sessionMultiplier_ = pair ? std::clamp(adaptive ? tickCount : m, 1, 4) : 1;
    sessionAdaptive_ = pair && adaptive;
    sessionHdr_ = s.hdr && displayHdr_ && encoding_ == 0;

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
        info.evenWaitMs = s.evenTiming && wanted > 1 && (adaptive || s.pacing == 1) ? float(phase_.delay() * 1000.0) : -1.0f;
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
        if (enhancer_) info.enhance = enhancer_->status();
        else info.enhance.why = sizeof(void*) == 4 ? enhance::Why::Not64Bit : enhance::Why::StartFailed;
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
        // A file that was not saved, or not as asked, is told where the player looks, not only in the menu.
        if (st.notes != recordNotes_) {
            recordNotes_ = st.notes;
            if (overlay_ && !st.note.empty()) overlay_->toast("Recording: " + st.note, 8000);
        }
    }

    const bool vrr = s.pacing == 1;
    const UINT tear = tearing_ && !fullscreen_.load() ? DXGI_PRESENT_ALLOW_TEARING : 0;
    const double ready = now();
    double base = ready;
    // Even frame timing: where frames wait for their moment (adaptive, or VRR pacing), a pair is spread from its
    // arrival plus a learned delay instead of from the moment it is ready, so a frame that took a little longer
    // does not move the whole pair (Pacing.h PresentPhase). Never so long that the pair ends late.
    const bool even = s.evenTiming && wanted > 1 && (adaptive || vrr);
    if (even) {
        if (pair && interval > 0) {
            const double span = adaptive ? (ticks[tickCount - 1] - ticks[0]) * interval : pacer_.dueAfter(m, m);
            phase_.observe(f.time, ready - startedFrom_, interval / 4);
            base = std::max(ready, f.time + phase_.wait(interval, span));
        }
        // In the log when it starts, when it has first learned a delay, and every ten seconds.
        const bool learned = !evenLearned_ && phase_.delay() > 0;
        if (learned || evenLogged_ == 0 || ready - evenLogged_ > 10.0) {
            evenLogged_ = ready;
            evenLearned_ = evenLearned_ || learned;
            PFN_LOG("even timing: a pair's first frame waits up to %.2f ms after its arrival (this frame was ready after %.2f ms; the game's frame is %.2f ms)",
                    phase_.delay() * 1000.0, (ready - startedFrom_) * 1000.0, interval * 1000.0);
        }
    } else {
        phase_.reset();
        evenLogged_ = 0;
        evenLearned_ = false;
    }
    if (pair && adaptive) {
        // Every tick waits for its moment; with vertical sync the present then lands on the next refresh.
        const double first = ticks[0];
        for (int k = 0; k < tickCount; ++k) {
            waitUntil(base + (ticks[k] - first) * interval);
            if (ticks[k] > 0) show(generatedSrv_[k].Get(), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, nullptr);
            else show(picture(held_), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, slots_[held_].srv.Get());
        }
        clock_.next();
    } else if (pair) {
        for (int k = 1; k < m; ++k) {
            if (vrr) waitUntil(base + pacer_.dueAfter(k, m));
            show(generatedSrv_[k - 1].Get(), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, nullptr);
        }
        if (vrr) waitUntil(base + pacer_.dueAfter(m, m));
        show(picture(f.slot), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, slots_[f.slot].srv.Get());
    } else if (wanted > 1) {
        show(picture(f.slot), s, overlay, vrr ? 0 : 1, vrr ? tear : 0, slots_[f.slot].srv.Get());
    } else {
        show(picture(f.slot), s, overlay, std::min(f.sync, 4u), (f.flags & DXGI_PRESENT_ALLOW_TEARING) ? tear : 0, slots_[f.slot].srv.Get());
    }
    if (test_) test_->onRealShown();

    if (held_ >= 0 && held_ != f.slot) releaseSlot(held_);
    if (wanted > 1) {
        held_ = f.slot;
        heldTime_ = f.time;
        heldDepth_ = f.depth;
        std::lock_guard<std::mutex> lock(mutex_);
        own::engineHolds(slots_[f.slot].own, counters_);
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
            sampleSession(t0);
        }
        fpsWindowStart_ = t0;
        fpsGameFrames_ = 0;
        fpsShown_ = 0;
    }
}

ID3D11ShaderResourceView* Engine::picture(int slot) const {
    ID3D11ShaderResourceView* enhanced = enhancer_ ? enhancer_->picture(slot) : nullptr;
    return enhanced ? enhanced : slots_[slot].srv.Get();
}

ID3D11Texture2D* Engine::pictureTexture(int slot) const {
    ID3D11Texture2D* enhanced = enhancer_ ? enhancer_->texture(slot) : nullptr;
    return enhanced ? enhanced : slots_[slot].tex.Get();
}

void Engine::show(ID3D11ShaderResourceView* src, const Settings& s, bool overlay, UINT sync, UINT flags, ID3D11ShaderResourceView* original) {
    const bool real = original != nullptr;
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
            present_.draw(ctx_.Get(), original, recorder_->originalTarget(), width_, height_, oc);
        }
        recorder_->frameShown(rec::now100ns(), real);
    }
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) deviceGone(hr);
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
