// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "D3D9.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../core/Log.h"
#include "../engine/Engine.h"
#include "../hooks/Hooks.h"
#include "../proxy/ExportList.h"
#include "../proxy/Proxy.h"
#include "Copier12.h"
#include "D3D9On12.h"
#include "Deliver.h"

using Microsoft::WRL::ComPtr;

namespace pfn::d3d9 {
namespace {

using Create9Fn = IDirect3D9*(WINAPI*)(UINT);
using Create9ExFn = HRESULT(WINAPI*)(UINT, IDirect3D9Ex**);
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using CreateDeviceExFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, D3DDISPLAYMODEEX*,
                                                     IDirect3DDevice9Ex**);
using ReleaseFn = ULONG(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using PresentExFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
using ResetExFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, D3DPRESENT_PARAMETERS*, D3DDISPLAYMODEEX*);
using SwapPresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);

CreateDeviceFn g_createDevice = nullptr;
CreateDeviceExFn g_createDeviceEx = nullptr;
ReleaseFn g_release = nullptr;
ResetFn g_reset = nullptr;
PresentFn g_present = nullptr;
PresentExFn g_presentEx = nullptr;
ResetExFn g_resetEx = nullptr;
SwapPresentFn g_swapPresent = nullptr;
std::once_flag g_createHooked, g_createExHooked, g_deviceHooked, g_deviceExHooked;

constexpr HRESULT kPresentOccluded = 0x08760868L;     // S_PRESENT_OCCLUDED

// The format a lent-out back buffer is stored in by PushFPS Native (typed, never sRGB); UNKNOWN:
// not one it handles.
DXGI_FORMAT storageFor(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS: case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: case DXGI_FORMAT_R10G10B10A2_UNORM: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: case DXGI_FORMAT_R16G16B16A16_FLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_B5G6R5_UNORM: return DXGI_FORMAT_B5G6R5_UNORM;
    case DXGI_FORMAT_B5G5R5A1_UNORM: return DXGI_FORMAT_B5G5R5A1_UNORM;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

UINT syncFor(UINT interval) {
    switch (interval) {
    case D3DPRESENT_INTERVAL_IMMEDIATE: return 0;
    case D3DPRESENT_INTERVAL_TWO: return 2;
    case D3DPRESENT_INTERVAL_THREE: return 3;
    case D3DPRESENT_INTERVAL_FOUR: return 4;
    default: return 1;
    }
}

// What the game's device is really made with: always windowed (PushFPS Native's own swapchain shows
// the frames, in fullscreen when the game asked for it), never throttled by Direct3D 9 itself (it
// never presents), and no window-bound flip model.
D3DPRESENT_PARAMETERS forced(const D3DPRESENT_PARAMETERS& pp) {
    D3DPRESENT_PARAMETERS m = pp;
    m.Windowed = TRUE;
    m.FullScreen_RefreshRateInHz = 0;
    m.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    if (m.SwapEffect == D3DSWAPEFFECT_FLIPEX || m.SwapEffect == D3DSWAPEFFECT_OVERLAY) m.SwapEffect = D3DSWAPEFFECT_DISCARD;
    return m;
}

// What Direct3D 9 fills in for the game (sizes and counts it chose); the rest stays as the game asked.
void writeBack(D3DPRESENT_PARAMETERS& game, const D3DPRESENT_PARAMETERS& used) {
    game.BackBufferWidth = used.BackBufferWidth;
    game.BackBufferHeight = used.BackBufferHeight;
    game.BackBufferFormat = used.BackBufferFormat;
    game.BackBufferCount = used.BackBufferCount;
}

struct Front {
    IDirect3DDevice9* device = nullptr;   // the key; no reference held, the game's release ends the device
    HWND hwnd = nullptr;
    ComPtr<ID3D12Device> d12;
    ComPtr<ID3D12CommandQueue> queue;
    std::unique_ptr<Engine> engine;
    Copier12 copier;                      // after the engine: its copies finish first when the front goes
    Deliverer deliverer;
    ComPtr<IDirect3DQuery9> flush;
    DXGI_FORMAT storage = DXGI_FORMAT_UNKNOWN;
    UINT sync = 1;
    bool windowed = true;
};

std::mutex g_mutex;
std::vector<std::unique_ptr<Front>> g_fronts;

Front* find(const void* device) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& f : g_fronts)
        if (f->device == device) return f.get();
    return nullptr;
}

ComPtr<d3d9on12::Device9On12> on12Of(IDirect3DDevice9* device) {
    ComPtr<d3d9on12::Device9On12> on12;
    device->QueryInterface(d3d9on12::kIidDevice9On12, reinterpret_cast<void**>(on12.GetAddressOf()));
    return on12;
}

// The back buffer's own format, read from the Direct3D 12 resource behind it.
DXGI_FORMAT backBufferFormat(IDirect3DDevice9* device, d3d9on12::Device9On12* on12, ID3D12CommandQueue* queue, UINT& w, UINT& h) {
    ComPtr<IDirect3DSurface9> bb;
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return DXGI_FORMAT_UNKNOWN;
    ComPtr<ID3D12Resource> r;
    if (FAILED(on12->UnwrapUnderlyingResource(bb.Get(), queue, IID_PPV_ARGS(&r)))) return DXGI_FORMAT_UNKNOWN;
    const D3D12_RESOURCE_DESC d = r->GetDesc();
    on12->ReturnUnderlyingResource(bb.Get(), 0, nullptr, nullptr);
    w = UINT(d.Width);
    h = d.Height;
    return d.Format;
}

void makeFlushQuery(Front& f) {
    f.flush.Reset();
    f.device->CreateQuery(D3DQUERYTYPE_EVENT, &f.flush);
}

void installDeviceHooks(IDirect3DDevice9* device);

// A device just made by the game with forced() parameters: PushFPS Native takes its frames, or says
// why not (the caller then makes it again exactly as the game asked).
bool attach(IDirect3DDevice9* device, HWND window, const D3DPRESENT_PARAMETERS& asked, std::string& why) {
    ComPtr<d3d9on12::Device9On12> on12 = on12Of(device);
    if (!on12) { why = "the device does not run on D3D9On12"; return false; }
    auto f = std::make_unique<Front>();
    f->device = device;
    f->hwnd = asked.hDeviceWindow ? asked.hDeviceWindow : window;
    if (!f->hwnd || !IsWindow(f->hwnd)) { why = "no window"; return false; }
    if (FAILED(on12->GetD3D12Device(IID_PPV_ARGS(&f->d12)))) { why = "D3D9On12 lends no Direct3D 12 device"; return false; }
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(f->d12->CreateCommandQueue(&qd, IID_PPV_ARGS(&f->queue)))) { why = "a Direct3D 12 queue"; return false; }
    UINT w = 0, h = 0;
    const DXGI_FORMAT bf = backBufferFormat(device, on12.Get(), f->queue.Get(), w, h);
    f->storage = storageFor(bf);
    if (f->storage == DXGI_FORMAT_UNKNOWN) { why = "back buffer format " + std::to_string(unsigned(bf)) + " (or resource interop missing: Windows 10 2004 or newer)"; return false; }
    Engine::Init init;
    init.luid = f->d12->GetAdapterLuid();
    init.hwnd = f->hwnd;
    init.width = w;
    init.height = h;
    init.storage = f->storage;
    init.fullscreen.Windowed = asked.Windowed;
    init.fullscreen.RefreshRate = {asked.FullScreen_RefreshRateInHz, asked.FullScreen_RefreshRateInHz ? 1u : 0u};
    init.api = "Direct3D 9";
    init.reenterFullscreen = true;
    {
        hooks::Internal guard;
        f->engine = Engine::create(init, why);
    }
    if (!f->engine) return false;
    if (!f->copier.init(f->d12.Get(), f->queue.Get(), *f->engine, why)) return false;
    f->sync = syncFor(asked.PresentationInterval);
    f->windowed = asked.Windowed != FALSE;
    makeFlushQuery(*f);
    installDeviceHooks(device);
    PFN_LOG("Direct3D 9 device: %ux%u, format %u, %s, interval %u", w, h, unsigned(bf), asked.Windowed ? "windowed" : "fullscreen", f->sync);
    hooks::setActive();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_fronts.push_back(std::move(f));
    return true;
}

HRESULT present(Front& f, IDirect3DDevice9* device, DWORD flags) {
    ComPtr<d3d9on12::Device9On12> on12 = on12Of(device);
    ComPtr<IDirect3DSurface9> bb;
    if (!on12 || FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return D3D_OK;
    // Everything the game drew goes to the graphics card now (Direct3D 9 would at its own Present).
    if (f.flush) f.flush->Issue(D3DISSUE_END), f.flush->GetData(nullptr, 0, D3DGETDATA_FLUSH);
    const bool doNotWait = (flags & D3DPRESENT_DONOTWAIT) != 0;
    const UINT dxgiFlags = f.sync == 0 ? DXGI_PRESENT_ALLOW_TEARING : 0;
    const bool handed = f.deliverer.deliver(*f.engine, f.sync, dxgiFlags, doNotWait, [&](int slot, UINT64 waitFree, UINT64 signalReady) {
        ComPtr<ID3D12Resource> r;
        if (FAILED(on12->UnwrapUnderlyingResource(bb.Get(), f.queue.Get(), IID_PPV_ARGS(&r)))) return Deliverer::Copied::Failed;
        UINT64 done = f.copier.copy(*f.engine, r.Get(), D3D12_RESOURCE_STATE_COMMON, slot, waitFree, signalReady, f.storage);
        ID3D12Fence* fence = f.copier.copyFence();
        on12->ReturnUnderlyingResource(bb.Get(), done ? 1 : 0, done ? &done : nullptr, done ? &fence : nullptr);
        return done ? Deliverer::Copied::Gpu : Deliverer::Copied::Failed;
    });
    if (!handed && doNotWait) return D3DERR_WASSTILLDRAWING;
    // PushFPS Native's own graphics device is gone: nothing is shown any more, and the game is not told
    // that all is well. (The picture comes back when the game makes its device again.)
    if (f.engine->lost()) return D3DERR_DEVICELOST;
    return f.engine->status() == DXGI_STATUS_OCCLUDED ? kPresentOccluded : D3D_OK;
}

// After a Reset: the new back buffer size and format, and fullscreen as now asked.
void afterReset(Front& f, IDirect3DDevice9* device, const D3DPRESENT_PARAMETERS& asked) {
    ComPtr<d3d9on12::Device9On12> on12 = on12Of(device);
    UINT w = 0, h = 0;
    const DXGI_FORMAT storage = on12 ? storageFor(backBufferFormat(device, on12.Get(), f.queue.Get(), w, h)) : DXGI_FORMAT_UNKNOWN;
    if (storage == DXGI_FORMAT_UNKNOWN) { PFN_LOG("Direct3D 9 reset: the new back buffer cannot be read"); return; }
    f.copier.waitIdle();
    f.storage = storage;
    // The game's device has its new size already: the old one is of no use, so nothing is put back. When the
    // frame textures cannot be made for it the game is told its device is lost (Present), resets again, and
    // this is tried again.
    f.engine->resize(w, h, storage, false);
    if ((asked.Windowed != FALSE) != f.windowed) {
        f.windowed = asked.Windowed != FALSE;
        f.engine->setFullscreenState(f.windowed ? FALSE : TRUE, nullptr);
    }
    f.sync = syncFor(asked.PresentationInterval);
    makeFlushQuery(f);
    PFN_LOG("Direct3D 9 reset: %ux%u, %s", w, h, f.windowed ? "windowed" : "fullscreen");
}

// --- The hooked functions ----------------------------------------------------------------------

ULONG STDMETHODCALLTYPE hRelease(IDirect3DDevice9* device) {
    const ULONG n = g_release(device);
    if (n == 0) {
        std::unique_ptr<Front> gone;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            for (auto it = g_fronts.begin(); it != g_fronts.end(); ++it)
                if ((*it)->device == device) { gone = std::move(*it); g_fronts.erase(it); break; }
        }
        if (gone) PFN_LOG("Direct3D 9 device released");
    }
    return n;
}

HRESULT STDMETHODCALLTYPE hPresent(IDirect3DDevice9* device, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty) {
    Front* f = hooks::internalCall() ? nullptr : find(device);
    if (!f || (window && window != f->hwnd)) return g_present(device, src, dst, window, dirty);
    return present(*f, device, 0);
}

HRESULT STDMETHODCALLTYPE hPresentEx(IDirect3DDevice9Ex* device, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty, DWORD flags) {
    Front* f = hooks::internalCall() ? nullptr : find(device);
    if (!f || (window && window != f->hwnd)) return g_presentEx(device, src, dst, window, dirty, flags);
    return present(*f, device, flags);
}

HRESULT STDMETHODCALLTYPE hSwapPresent(IDirect3DSwapChain9* swap, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty, DWORD flags) {
    if (hooks::internalCall()) return g_swapPresent(swap, src, dst, window, dirty, flags);
    ComPtr<IDirect3DDevice9> device;
    ComPtr<IDirect3DSwapChain9> implicit;
    Front* f = SUCCEEDED(swap->GetDevice(&device)) ? find(device.Get()) : nullptr;
    // Only the device's own swapchain; another one (a tool window) is presented by Direct3D 9.
    if (!f || FAILED(device->GetSwapChain(0, &implicit)) || implicit.Get() != swap || (window && window != f->hwnd))
        return g_swapPresent(swap, src, dst, window, dirty, flags);
    return present(*f, device.Get(), flags);
}

HRESULT STDMETHODCALLTYPE hReset(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* pp) {
    Front* f = (hooks::internalCall() || !pp) ? nullptr : find(device);
    if (!f) return g_reset(device, pp);
    // Direct3D 9 (not 9Ex) resets only once every object of the default pool is gone, PushFPS Native's
    // own query included; the copies of the back buffer finish first.
    f->copier.waitIdle();
    f->flush.Reset();
    D3DPRESENT_PARAMETERS used = forced(*pp);
    const HRESULT hr = g_reset(device, &used);
    if (FAILED(hr)) {
        makeFlushQuery(*f);
        return hr;
    }
    writeBack(*pp, used);
    afterReset(*f, device, *pp);
    return hr;
}

HRESULT STDMETHODCALLTYPE hResetEx(IDirect3DDevice9Ex* device, D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* mode) {
    Front* f = (hooks::internalCall() || !pp) ? nullptr : find(device);
    if (!f) return g_resetEx(device, pp, mode);
    D3DPRESENT_PARAMETERS used = forced(*pp);
    const HRESULT hr = g_resetEx(device, &used, nullptr);
    if (FAILED(hr)) return hr;
    writeBack(*pp, used);
    afterReset(*f, device, *pp);
    return hr;
}

HRESULT STDMETHODCALLTYPE hCreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS* pp,
                                        IDirect3DDevice9** out) {
    if (hooks::internalCall() || !pp || !out) return g_createDevice(d3d, adapter, type, focus, flags, pp, out);
    D3DPRESENT_PARAMETERS used = forced(*pp);
    HRESULT hr = g_createDevice(d3d, adapter, type, focus, flags, &used, out);
    if (SUCCEEDED(hr) && *out) {
        std::string why;
        if (attach(*out, focus, *pp, why)) {
            writeBack(*pp, used);
            return hr;
        }
        PFN_LOG("Direct3D 9 not handled: %s. The device is made again as the game asked.", why.c_str());
        (*out)->Release();
        *out = nullptr;
    }
    return g_createDevice(d3d, adapter, type, focus, flags, pp, out);
}

HRESULT STDMETHODCALLTYPE hCreateDeviceEx(IDirect3D9Ex* d3d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS* pp,
                                          D3DDISPLAYMODEEX* mode, IDirect3DDevice9Ex** out) {
    if (hooks::internalCall() || !pp || !out) return g_createDeviceEx(d3d, adapter, type, focus, flags, pp, mode, out);
    D3DPRESENT_PARAMETERS used = forced(*pp);
    HRESULT hr = g_createDeviceEx(d3d, adapter, type, focus, flags, &used, nullptr, out);
    if (SUCCEEDED(hr) && *out) {
        std::string why;
        if (attach(*out, focus, *pp, why)) {
            writeBack(*pp, used);
            return hr;
        }
        PFN_LOG("Direct3D 9 not handled: %s. The device is made again as the game asked.", why.c_str());
        (*out)->Release();
        *out = nullptr;
    }
    return g_createDeviceEx(d3d, adapter, type, focus, flags, pp, mode, out);
}

void installDeviceHooks(IDirect3DDevice9* device) {
    std::call_once(g_deviceHooked, [&] {
        hooks::Internal guard;
        hooks::hook(hooks::vtableEntry(device, 2), reinterpret_cast<void*>(&hRelease), reinterpret_cast<void**>(&g_release), "D3D9 Device::Release");
        hooks::hook(hooks::vtableEntry(device, 16), reinterpret_cast<void*>(&hReset), reinterpret_cast<void**>(&g_reset), "D3D9 Device::Reset");
        hooks::hook(hooks::vtableEntry(device, 17), reinterpret_cast<void*>(&hPresent), reinterpret_cast<void**>(&g_present), "D3D9 Device::Present");
        ComPtr<IDirect3DSwapChain9> swap;
        if (SUCCEEDED(device->GetSwapChain(0, &swap)))
            hooks::hook(hooks::vtableEntry(swap.Get(), 3), reinterpret_cast<void*>(&hSwapPresent), reinterpret_cast<void**>(&g_swapPresent), "D3D9 SwapChain::Present");
    });
    ComPtr<IDirect3DDevice9Ex> ex;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&ex))))
        std::call_once(g_deviceExHooked, [&] {
            hooks::Internal guard;
            hooks::hook(hooks::vtableEntry(ex.Get(), 121), reinterpret_cast<void*>(&hPresentEx), reinterpret_cast<void**>(&g_presentEx), "D3D9 Device::PresentEx");
            hooks::hook(hooks::vtableEntry(ex.Get(), 132), reinterpret_cast<void*>(&hResetEx), reinterpret_cast<void**>(&g_resetEx), "D3D9 Device::ResetEx");
        });
}

// The real Direct3DCreate9: as d3d9.dll the one behind this file (System32's or a chained mod's); as
// d3d8.dll (d3d8to9 asking) System32's own.
void* realCreate(const char* name, int index) {
    if (proxy::group() == proxy::kD3d9) return proxy::realProc(index);
    HMODULE sys = proxy::systemModule(proxy::kD3d9);
    return sys ? reinterpret_cast<void*>(GetProcAddress(sys, name)) : nullptr;
}

bool useOn12() {
    if (!hooks::decide()) return false;
    if (proxy::group() == proxy::kD3d9 && proxy::chained()) {
        PFN_LOG("off for Direct3D 9: another mod's d3d9.dll beside the game takes it (kept as d3d9.chain.dll)");
        return false;
    }
    return true;
}

}  // namespace

IDirect3D9* create(UINT sdkVersion) {
    auto real = reinterpret_cast<Create9Fn>(realCreate("Direct3DCreate9", proxy::index::Direct3DCreate9));
    if (!useOn12()) return real ? real(sdkVersion) : nullptr;
    auto on12 = reinterpret_cast<d3d9on12::Create9On12Fn>(GetProcAddress(proxy::systemModule(proxy::kD3d9), "Direct3DCreate9On12"));
    d3d9on12::Args args{};
    args.Enable9On12 = TRUE;
    IDirect3D9* d3d = on12 ? on12(sdkVersion, &args, 1) : nullptr;
    if (!d3d) {
        PFN_LOG("off for Direct3D 9: D3D9On12 is not available in this Windows");
        return real ? real(sdkVersion) : nullptr;
    }
    std::call_once(g_createHooked, [&] {
        hooks::hook(hooks::vtableEntry(d3d, 16), reinterpret_cast<void*>(&hCreateDevice), reinterpret_cast<void**>(&g_createDevice), "D3D9 CreateDevice");
    });
    return d3d;
}

HRESULT createEx(UINT sdkVersion, IDirect3D9Ex** out) {
    auto real = reinterpret_cast<Create9ExFn>(realCreate("Direct3DCreate9Ex", proxy::index::Direct3DCreate9Ex));
    if (!out) return D3DERR_INVALIDCALL;
    if (!useOn12()) return real ? real(sdkVersion, out) : D3DERR_NOTAVAILABLE;
    auto on12 = reinterpret_cast<d3d9on12::Create9On12ExFn>(GetProcAddress(proxy::systemModule(proxy::kD3d9), "Direct3DCreate9On12Ex"));
    d3d9on12::Args args{};
    args.Enable9On12 = TRUE;
    if (!on12 || FAILED(on12(sdkVersion, &args, 1, out)) || !*out) {
        PFN_LOG("off for Direct3D 9Ex: D3D9On12 is not available in this Windows");
        return real ? real(sdkVersion, out) : D3DERR_NOTAVAILABLE;
    }
    std::call_once(g_createHooked, [&] {
        hooks::hook(hooks::vtableEntry(*out, 16), reinterpret_cast<void*>(&hCreateDevice), reinterpret_cast<void**>(&g_createDevice), "D3D9 CreateDevice");
    });
    std::call_once(g_createExHooked, [&] {
        hooks::hook(hooks::vtableEntry(*out, 20), reinterpret_cast<void*>(&hCreateDeviceEx), reinterpret_cast<void**>(&g_createDeviceEx), "D3D9 CreateDeviceEx");
    });
    return S_OK;
}

}  // namespace pfn::d3d9

extern "C" {

IDirect3D9* WINAPI pfn_Direct3DCreate9(UINT sdkVersion) { return pfn::d3d9::create(sdkVersion); }

HRESULT WINAPI pfn_Direct3DCreate9Ex(UINT sdkVersion, IDirect3D9Ex** out) { return pfn::d3d9::createEx(sdkVersion, out); }

// In Direct3D 8 and 9 alike (a debug-runtime switch): passed to whichever this file stands in for.
void WINAPI pfn_DebugSetMute() {
    using Fn = void(WINAPI*)();
    const int g = pfn::proxy::group();
    if (g == pfn::proxy::kD3d9) {
        if (pfn::proxy::realProcPresent(pfn::proxy::index::DebugSetMute)) reinterpret_cast<Fn>(pfn::proxy::realProc(pfn::proxy::index::DebugSetMute))();
    } else if (g == pfn::proxy::kD3d8) {
        HMODULE m = pfn::proxy::systemModule(pfn::proxy::kD3d8);
        if (auto fn = m ? reinterpret_cast<Fn>(GetProcAddress(m, "DebugSetMute")) : nullptr) fn();
    }
}

}  // extern "C"
