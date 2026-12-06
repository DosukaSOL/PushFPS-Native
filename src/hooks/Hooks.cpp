// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Hooks.h"

#include <psapi.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#include <cwctype>
#include <wrl/client.h>

#include <MinHook.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#include "../core/AntiCheat.h"
#include "../core/Eligibility.h"
#include "../core/InstallIdentity.h"
#include "../core/Session.h"
#include "../core/SessionReport.h"
#include "../core/SteamLookup.h"
#include "../core/Log.h"
#include "../core/Paths.h"
#include "../core/Settings.h"
#include "../proxy/Proxy.h"
#include "../swapchain/SwapChainProxy.h"

using Microsoft::WRL::ComPtr;


#if defined(_MSC_VER)
#define PFN_RETURN_ADDRESS() _ReturnAddress()
#else
#define PFN_RETURN_ADDRESS() __builtin_return_address(0)
#endif

namespace pfn::hooks {

std::atomic<bool> g_menuOpen{false};

namespace {

std::once_flag g_once;
bool hookImpl(void* target, void* detour, void** original, const char* what);
std::atomic<bool> g_active{false};
thread_local int g_internal = 0;

// ---------------------------------------------------------------------------------------------
// Swapchain creation

using CreateSwapChainFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
using CreateSwapChainForHwndFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
CreateSwapChainFn g_createSwapChain = nullptr;
CreateSwapChainForHwndFn g_createSwapChainForHwnd = nullptr;

// A swapchain a graphics driver makes for itself (its Vulkan or OpenGL layer presenting through DXGI)
// is the driver's business: such callers live in the driver store, and are left alone.
bool calledByDriverImpl(void* returnAddress) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(returnAddress), &m) || !m)
        return false;
    // Another copy of PushFPS Native loaded under another name (its own swapchain): left alone too.
    if (m != proxy::self() && GetProcAddress(m, "PushFPSNativeVersion")) return true;
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(m, path, MAX_PATH * 2);
    std::wstring p = path;
    for (wchar_t& c : p) c = wchar_t(towlower(c));
    return p.find(L"\\driverstore\\") != std::wstring::npos;
}

HRESULT STDMETHODCALLTYPE hookCreateSwapChain(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** out) {
    if (g_internal > 0 || !desc || !out || !device || calledByDriverImpl(PFN_RETURN_ADDRESS())) return g_createSwapChain(factory, device, desc, out);
    DXGI_SWAP_CHAIN_DESC1 d1{};
    d1.Width = desc->BufferDesc.Width;
    d1.Height = desc->BufferDesc.Height;
    d1.Format = desc->BufferDesc.Format;
    d1.Stereo = FALSE;
    d1.SampleDesc = desc->SampleDesc;
    d1.BufferUsage = desc->BufferUsage;
    d1.BufferCount = desc->BufferCount;
    d1.Scaling = DXGI_SCALING_STRETCH;
    d1.SwapEffect = desc->SwapEffect;
    d1.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    d1.Flags = desc->Flags;
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fs{};
    fs.RefreshRate = desc->BufferDesc.RefreshRate;
    fs.ScanlineOrdering = desc->BufferDesc.ScanlineOrdering;
    fs.Scaling = desc->BufferDesc.Scaling;
    fs.Windowed = desc->Windowed;
    IDXGISwapChain1* sc1 = nullptr;
    const HRESULT hr = createSwapChainProxy(factory, device, desc->OutputWindow, d1, fs, nullptr, &sc1);
    if (hr == S_FALSE || !sc1) return g_createSwapChain(factory, device, desc, out);
    if (FAILED(hr)) return hr;
    *out = sc1;
    return hr;
}

HRESULT STDMETHODCALLTYPE hookCreateSwapChainForHwnd(IDXGIFactory2* factory, IUnknown* device, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* desc,
                                                     const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* output, IDXGISwapChain1** out) {
    if (g_internal > 0 || !desc || !out || !device || calledByDriverImpl(PFN_RETURN_ADDRESS()))
        return g_createSwapChainForHwnd(factory, device, hwnd, desc, fs, output, out);
    DXGI_SWAP_CHAIN_DESC1 d1 = *desc;
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC f{};
    f.Windowed = TRUE;
    f.RefreshRate.Denominator = 1;      // what Windows' own swapchain says it has when none was given: 0/1
    if (fs) f = *fs;
    const HRESULT hr = createSwapChainProxy(factory, device, hwnd, d1, f, output, out);
    if (hr == S_FALSE) return g_createSwapChainForHwnd(factory, device, hwnd, desc, fs, output, out);
    return hr;
}

// ---------------------------------------------------------------------------------------------
// Typeless back buffers

struct TypelessEntry {
    std::atomic<const void*> resource{nullptr};
    std::atomic<int> format{0};
};
constexpr int kTypelessSlots = 64;
TypelessEntry g_typeless[kTypelessSlots];

// Who called: the Direct3D runtimes themselves call GetDesc on a texture to check a view's format,
// and must see the truth (typeless), or they refuse the very sRGB views the typeless buffer is for.
// Only the game's own code is told the typed format.
bool calledByRuntime(void* returnAddress) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(returnAddress), &m) || !m)
        return false;
    struct Known { std::atomic<HMODULE> module{nullptr}; std::atomic<int> runtime{0}; };
    static Known cache[32];
    for (Known& k : cache)
        if (k.module.load(std::memory_order_acquire) == m) return k.runtime.load(std::memory_order_relaxed) != 0;
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(m, path, MAX_PATH);
    std::wstring name = path;
    const size_t cut = name.find_last_of(L"\\/");
    if (cut != std::wstring::npos) name = name.substr(cut + 1);
    for (wchar_t& c : name) c = wchar_t(towlower(c));
    static const wchar_t* kRuntime[] = {L"d3d11.dll", L"d3d12.dll", L"d3d12core.dll", L"dxgi.dll", L"d3d10warp.dll", L"d3d11on12.dll",
                                        L"d3d12sdklayers.dll", L"dxgidebug.dll", L"d3d11_3sdklayers.dll", L"d3d11sdklayers.dll"};
    bool runtime = false;
    for (const wchar_t* r : kRuntime) runtime = runtime || name == r;
    static std::mutex insert;
    std::lock_guard<std::mutex> lock(insert);
    for (Known& k : cache) {
        const HMODULE there = k.module.load(std::memory_order_relaxed);
        if (there == m) break;
        if (there == nullptr) {
            k.runtime.store(runtime ? 1 : 0, std::memory_order_relaxed);
            k.module.store(m, std::memory_order_release);
            break;
        }
    }
    return runtime;
}

DXGI_FORMAT typedFor(const void* r) {
    if (!r) return DXGI_FORMAT_UNKNOWN;
    for (auto& e : g_typeless)
        if (e.resource.load(std::memory_order_acquire) == r) return DXGI_FORMAT(e.format.load(std::memory_order_relaxed));
    return DXGI_FORMAT_UNKNOWN;
}

// D3D11
using D11CreateSrv = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, ID3D11Resource*, const D3D11_SHADER_RESOURCE_VIEW_DESC*, ID3D11ShaderResourceView**);
using D11CreateUav = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, ID3D11Resource*, const D3D11_UNORDERED_ACCESS_VIEW_DESC*, ID3D11UnorderedAccessView**);
using D11CreateRtv = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, ID3D11Resource*, const D3D11_RENDER_TARGET_VIEW_DESC*, ID3D11RenderTargetView**);
using D11CreateSrv1 = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device3*, ID3D11Resource*, const D3D11_SHADER_RESOURCE_VIEW_DESC1*, ID3D11ShaderResourceView1**);
using D11CreateUav1 = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device3*, ID3D11Resource*, const D3D11_UNORDERED_ACCESS_VIEW_DESC1*, ID3D11UnorderedAccessView1**);
using D11CreateRtv1 = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device3*, ID3D11Resource*, const D3D11_RENDER_TARGET_VIEW_DESC1*, ID3D11RenderTargetView1**);
using D11GetDesc = void(STDMETHODCALLTYPE*)(ID3D11Texture2D*, D3D11_TEXTURE2D_DESC*);
using D11GetDesc1 = void(STDMETHODCALLTYPE*)(ID3D11Texture2D1*, D3D11_TEXTURE2D_DESC1*);
D11CreateSrv g_d11Srv = nullptr;
D11CreateUav g_d11Uav = nullptr;
D11CreateRtv g_d11Rtv = nullptr;
D11CreateSrv1 g_d11Srv1 = nullptr;
D11CreateUav1 g_d11Uav1 = nullptr;
D11CreateRtv1 g_d11Rtv1 = nullptr;
D11GetDesc g_d11GetDesc = nullptr;
D11GetDesc1 g_d11GetDesc1 = nullptr;

HRESULT STDMETHODCALLTYPE hD11Srv(ID3D11Device* d, ID3D11Resource* r, const D3D11_SHADER_RESOURCE_VIEW_DESC* desc, ID3D11ShaderResourceView** out) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d11Srv(d, r, desc, out);
    D3D11_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = f;
    v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    v.Texture2D.MipLevels = 1;
    return g_d11Srv(d, r, &v, out);
}
HRESULT STDMETHODCALLTYPE hD11Uav(ID3D11Device* d, ID3D11Resource* r, const D3D11_UNORDERED_ACCESS_VIEW_DESC* desc, ID3D11UnorderedAccessView** out) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d11Uav(d, r, desc, out);
    D3D11_UNORDERED_ACCESS_VIEW_DESC v{};
    v.Format = f;
    v.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
    return g_d11Uav(d, r, &v, out);
}
HRESULT STDMETHODCALLTYPE hD11Rtv(ID3D11Device* d, ID3D11Resource* r, const D3D11_RENDER_TARGET_VIEW_DESC* desc, ID3D11RenderTargetView** out) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d11Rtv(d, r, desc, out);
    D3D11_RENDER_TARGET_VIEW_DESC v{};
    v.Format = f;
    v.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    return g_d11Rtv(d, r, &v, out);
}
HRESULT STDMETHODCALLTYPE hD11Srv1(ID3D11Device3* d, ID3D11Resource* r, const D3D11_SHADER_RESOURCE_VIEW_DESC1* desc, ID3D11ShaderResourceView1** out) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d11Srv1(d, r, desc, out);
    D3D11_SHADER_RESOURCE_VIEW_DESC1 v{};
    v.Format = f;
    v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    v.Texture2D.MipLevels = 1;
    return g_d11Srv1(d, r, &v, out);
}
HRESULT STDMETHODCALLTYPE hD11Uav1(ID3D11Device3* d, ID3D11Resource* r, const D3D11_UNORDERED_ACCESS_VIEW_DESC1* desc, ID3D11UnorderedAccessView1** out) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d11Uav1(d, r, desc, out);
    D3D11_UNORDERED_ACCESS_VIEW_DESC1 v{};
    v.Format = f;
    v.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
    return g_d11Uav1(d, r, &v, out);
}
HRESULT STDMETHODCALLTYPE hD11Rtv1(ID3D11Device3* d, ID3D11Resource* r, const D3D11_RENDER_TARGET_VIEW_DESC1* desc, ID3D11RenderTargetView1** out) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d11Rtv1(d, r, desc, out);
    D3D11_RENDER_TARGET_VIEW_DESC1 v{};
    v.Format = f;
    v.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    return g_d11Rtv1(d, r, &v, out);
}
void STDMETHODCALLTYPE hD11GetDesc(ID3D11Texture2D* t, D3D11_TEXTURE2D_DESC* d) {
    g_d11GetDesc(t, d);
    if (d) { const DXGI_FORMAT f = typedFor(t); if (f != DXGI_FORMAT_UNKNOWN && !calledByRuntime(PFN_RETURN_ADDRESS())) d->Format = f; }
}
void STDMETHODCALLTYPE hD11GetDesc1(ID3D11Texture2D1* t, D3D11_TEXTURE2D_DESC1* d) {
    g_d11GetDesc1(t, d);
    if (d) { const DXGI_FORMAT f = typedFor(t); if (f != DXGI_FORMAT_UNKNOWN && !calledByRuntime(PFN_RETURN_ADDRESS())) d->Format = f; }
}

// D3D12. ID3D12Resource::GetDesc returns its structure through a hidden pointer after `this`.
using D12CreateSrv = void(STDMETHODCALLTYPE*)(ID3D12Device*, ID3D12Resource*, const D3D12_SHADER_RESOURCE_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE);
using D12CreateUav = void(STDMETHODCALLTYPE*)(ID3D12Device*, ID3D12Resource*, ID3D12Resource*, const D3D12_UNORDERED_ACCESS_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE);
using D12CreateRtv = void(STDMETHODCALLTYPE*)(ID3D12Device*, ID3D12Resource*, const D3D12_RENDER_TARGET_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE);
using D12GetDesc = D3D12_RESOURCE_DESC*(STDMETHODCALLTYPE*)(ID3D12Resource*, D3D12_RESOURCE_DESC*);
using D12GetDesc1 = D3D12_RESOURCE_DESC1*(STDMETHODCALLTYPE*)(ID3D12Resource2*, D3D12_RESOURCE_DESC1*);
D12CreateSrv g_d12Srv = nullptr;
D12CreateUav g_d12Uav = nullptr;
D12CreateRtv g_d12Rtv = nullptr;
D12GetDesc g_d12GetDesc = nullptr;
D12GetDesc1 g_d12GetDesc1 = nullptr;

void STDMETHODCALLTYPE hD12Srv(ID3D12Device* d, ID3D12Resource* r, const D3D12_SHADER_RESOURCE_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d12Srv(d, r, desc, h);
    D3D12_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = f;
    v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    v.Texture2D.MipLevels = 1;
    g_d12Srv(d, r, &v, h);
}
void STDMETHODCALLTYPE hD12Uav(ID3D12Device* d, ID3D12Resource* r, ID3D12Resource* counter, const D3D12_UNORDERED_ACCESS_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d12Uav(d, r, counter, desc, h);
    D3D12_UNORDERED_ACCESS_VIEW_DESC v{};
    v.Format = f;
    v.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    g_d12Uav(d, r, counter, &v, h);
}
void STDMETHODCALLTYPE hD12Rtv(ID3D12Device* d, ID3D12Resource* r, const D3D12_RENDER_TARGET_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    const DXGI_FORMAT f = desc ? DXGI_FORMAT_UNKNOWN : typedFor(r);
    if (f == DXGI_FORMAT_UNKNOWN) return g_d12Rtv(d, r, desc, h);
    D3D12_RENDER_TARGET_VIEW_DESC v{};
    v.Format = f;
    v.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    g_d12Rtv(d, r, &v, h);
}
D3D12_RESOURCE_DESC* STDMETHODCALLTYPE hD12GetDesc(ID3D12Resource* r, D3D12_RESOURCE_DESC* out) {
    D3D12_RESOURCE_DESC* d = g_d12GetDesc(r, out);
    if (d) { const DXGI_FORMAT f = typedFor(r); if (f != DXGI_FORMAT_UNKNOWN && !calledByRuntime(PFN_RETURN_ADDRESS())) d->Format = f; }
    return d;
}
D3D12_RESOURCE_DESC1* STDMETHODCALLTYPE hD12GetDesc1(ID3D12Resource2* r, D3D12_RESOURCE_DESC1* out) {
    D3D12_RESOURCE_DESC1* d = g_d12GetDesc1(r, out);
    if (d) { const DXGI_FORMAT f = typedFor(r); if (f != DXGI_FORMAT_UNKNOWN && !calledByRuntime(PFN_RETURN_ADDRESS())) d->Format = f; }
    return d;
}

// ---------------------------------------------------------------------------------------------
// Input while the menu is open

using GetRawInputDataFn = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
using GetRawInputBufferFn = UINT(WINAPI*)(PRAWINPUT, PUINT, UINT);
using SetCursorPosFn = BOOL(WINAPI*)(int, int);
using ClipCursorFn = BOOL(WINAPI*)(const RECT*);
GetRawInputDataFn g_getRawInputData = nullptr;
GetRawInputBufferFn g_getRawInputBuffer = nullptr;
SetCursorPosFn g_setCursorPos = nullptr;
ClipCursorFn g_clipCursor = nullptr;

// The game still gets its raw input packets (so nothing in it breaks), but empty: no movement,
// no buttons, no keys.
void emptyRaw(RAWINPUT* r) {
    if (r->header.dwType == RIM_TYPEMOUSE) {
        r->data.mouse.lLastX = 0;
        r->data.mouse.lLastY = 0;
        r->data.mouse.usButtonFlags = 0;
        r->data.mouse.usButtonData = 0;
        r->data.mouse.ulRawButtons = 0;
    } else if (r->header.dwType == RIM_TYPEKEYBOARD) {
        r->data.keyboard.Flags = RI_KEY_BREAK;
        r->data.keyboard.VKey = 0xFF;
        r->data.keyboard.MakeCode = 0;
        r->data.keyboard.Message = WM_KEYUP;
    }
}

UINT WINAPI hGetRawInputData(HRAWINPUT h, UINT cmd, LPVOID data, PUINT size, UINT header) {
    const UINT n = g_getRawInputData(h, cmd, data, size, header);
    if (g_menuOpen.load(std::memory_order_relaxed) && cmd == RID_INPUT && data && n != UINT(-1) && n >= sizeof(RAWINPUTHEADER))
        emptyRaw(static_cast<RAWINPUT*>(data));
    return n;
}

UINT WINAPI hGetRawInputBuffer(PRAWINPUT data, PUINT size, UINT header) {
    const UINT n = g_getRawInputBuffer(data, size, header);
    if (g_menuOpen.load(std::memory_order_relaxed) && data && n != UINT(-1) && n > 0) {
        RAWINPUT* r = data;
        for (UINT k = 0; k < n && r; ++k) {
            emptyRaw(r);
            // NEXTRAWINPUTBLOCK: the next packet starts at the next 8-byte boundary (64-bit).
            r = reinterpret_cast<RAWINPUT*>((reinterpret_cast<ULONG_PTR>(r) + r->header.dwSize + 7) & ~ULONG_PTR(7));
        }
    }
    return n;
}

BOOL WINAPI hSetCursorPos(int x, int y) {
    if (g_menuOpen.load(std::memory_order_relaxed)) return TRUE;
    return g_setCursorPos(x, y);
}

BOOL WINAPI hClipCursor(const RECT* r) {
    if (g_menuOpen.load(std::memory_order_relaxed) && r) return TRUE;
    return g_clipCursor(r);
}

// ---------------------------------------------------------------------------------------------

bool hookImpl(void* target, void* detour, void** original, const char* what) {
    if (!target) { PFN_LOG("hook %s: no target", what); return false; }
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK && s != MH_ERROR_ALREADY_CREATED) { PFN_LOG("hook %s: MinHook %d", what, int(s)); return false; }
    return true;
}


}  // namespace

bool antiCheatLoaded(std::string& which) {
    HMODULE mods[1024];
    DWORD needed = 0;
    if (K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &needed)) {
        const DWORD n = std::min<DWORD>(needed / sizeof(HMODULE), DWORD(1024));
        for (DWORD k = 0; k < n; ++k) {
            wchar_t name[MAX_PATH] = {};
            if (K32GetModuleBaseNameW(GetCurrentProcess(), mods[k], name, MAX_PATH)) {
                const auto m = anticheat::fromName(paths::narrow(name));
                if (m.found) { which = m.product; return true; }
            }
        }
    }
    return false;
}

void ownGraphicsLibraries(bool& dlss, bool& fsr, bool& xess, bool& frameGen) {
    dlss = fsr = xess = frameGen = false;
    HMODULE mods[1024];
    DWORD needed = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &needed)) return;
    const DWORD n = std::min<DWORD>(needed / sizeof(HMODULE), DWORD(1024));
    for (DWORD k = 0; k < n; ++k) {
        wchar_t name[MAX_PATH] = {};
        if (!K32GetModuleBaseNameW(GetCurrentProcess(), mods[k], name, MAX_PATH)) continue;
        const std::string lower = anticheat::lower(paths::narrow(name));
        dlss = dlss || session_report::isDlss(lower);
        fsr = fsr || session_report::isFsr(lower);
        xess = xess || session_report::isXess(lower);
        frameGen = frameGen || session_report::isFrameGen(lower);
    }
}

namespace {

// An anti-cheat beside the game (up to three folders up: many games keep the executable in a
// subfolder such as Binaries\Win64) or loaded in the process.
bool antiCheatPresent(std::string& which) {
    const std::wstring exe = paths::gameExeName();
    const auto byExe = anticheat::fromExe(paths::narrow(exe));
    if (byExe.found) { which = byExe.product; return true; }
    std::wstring folder = paths::gameFolder();
    for (int up = 0; up < 4 && !folder.empty(); ++up) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (h != INVALID_HANDLE_VALUE) {
            int count = 0;
            do {
                const auto m = anticheat::fromName(paths::narrow(fd.cFileName));
                if (m.found) { which = m.product; FindClose(h); return true; }
            } while (++count < 4000 && FindNextFileW(h, &fd));
            FindClose(h);
        }
        const size_t s = folder.find_last_of(L"\\/");
        if (s == std::wstring::npos || s < 3) break;
        folder = folder.substr(0, s);
    }
    return antiCheatLoaded(which);
}

std::wstring fileOfModule(HMODULE m) {
    std::wstring buf(32768, L'\0');
    buf.resize(GetModuleFileNameW(m, buf.data(), DWORD(buf.size())));
    return buf;
}

// Whether this copy of the DLL is the one the app installed for this very program (InstallIdentity.h).
// Anything that does not fit, and PushFPS Native does nothing: `record` is only filled when it does.
bool installedHere(install::Manifest& record) {
    identity::Running run;
    run.library = paths::narrow(proxy::groupFile());
    run.program = paths::narrow(paths::gameExeName());
    run.folder = paths::narrow(paths::shownPath(paths::gameFolder()));
    const std::wstring self = fileOfModule(proxy::self());
    if (self.empty() || !paths::sha256File(self, run.dllSha256)) run.dllSha256.clear();
    std::string note, text;
    const bool haveNote = paths::readFile(paths::gameFolder() + L"\\pushfps-native-target.txt", note, 1024);
    const bool haveRecord = paths::readFile(paths::gameFolder() + L"\\pushfps-native-install.ini", text, 8192);
    const identity::Answer answer = identity::check(haveNote, note, haveRecord, text, run);
    if (!answer.ok) {
        PFN_LOG("off: %s. PushFPS Native only works in the program its app installed it for: open the app and use Repair, or install it again.", answer.why.c_str());
        return false;
    }
    record = answer.record;
    return true;
}

// Whether PushFPS Native works in this program at all: the off switch, the program it was installed
// for, anti-cheat, Steam's record of the game, the game's own settings. Asked once, by whichever
// library's first call comes first.
bool allowed() {
    log::open(paths::logFile());
    PFN_LOG("PushFPS Native %s in %s, loaded as %s", PFN_VERSION_STRING, paths::narrow(paths::gameExeName()).c_str(),
            paths::narrow(proxy::groupFile()).c_str());
    if (proxy::chained()) {
        std::wstring chain = proxy::groupFile() ? proxy::groupFile() : L"";
        if (chain.size() > 4) chain.insert(chain.size() - 4, L".chain");          // dxgi.dll -> dxgi.chain.dll
        PFN_LOG("the calls go on to another mod: %ls beside the game", chain.c_str());
    }
    wchar_t env[8] = {};
    if (GetEnvironmentVariableW(L"PUSHFPS_NATIVE_DISABLE", env, 8) && env[0] == L'1') {
        PFN_LOG("off: PUSHFPS_NATIVE_DISABLE=1");
        return false;
    }
    if (GetFileAttributesW((paths::gameFolder() + L"\\pushfps-native.off").c_str()) != INVALID_FILE_ATTRIBUTES) {
        PFN_LOG("off: pushfps-native.off beside the game");
        return false;
    }
    // The app writes down, beside the DLL, which program in which folder it installed which file for. Other
    // programs in the same folder (a launcher, a crash reporter) load the same file too and get Windows'
    // own behaviour; so does a copy that somebody put there by hand, a game that was renamed, moved or
    // copied, and a file that was replaced. Missing, unreadable or not fitting all mean: nothing.
    install::Manifest record;
    if (!installedHere(record)) return false;
    std::string which;
    if (antiCheatPresent(which)) {
        PFN_LOG("off: %s found. PushFPS Native does nothing in games with anti-cheat or online protection.", which.c_str());
        return false;
    }
    // What Steam itself says about the game (its store categories, read from Steam's files here), asked
    // again at every start: a game can gain online play or an anti-cheat with an update. A record that
    // cannot be read at this moment (Steam may be writing it) is tried twice more before it counts as
    // unreadable, and an unreadable record is never taken for a good one.
    steam::Lookup st = steam::lookUp(paths::gameExePath());
    for (int again = 0; again < 2 && st.steamGame && !st.infoRead; ++again) {
        Sleep(150);
        st = steam::lookUp(paths::gameExePath());
    }
    if (st.steamGame)
        PFN_LOG("Steam game %u: %s", st.appid, st.infoRead ? ("\"" + st.facts.name + "\", record read").c_str() : "no record of it found");
    eligibility::Inputs in;
    in.steamGame = st.steamGame;
    in.appid = st.appid;
    in.recordRead = st.infoRead;
    in.facts = st.facts;
    const eligibility::Verdict verdict = eligibility::classify(in);
    eligibility::Words words;
    words.playsOffline = record.playsOffline;
    words.singlePlayer = record.singlePlayer;
    PFN_LOG("this game: %s (%s)", eligibility::name(verdict.cls), verdict.reason.c_str());
    if (verdict.cls == eligibility::Class::Blocked) {
        PFN_LOG("off: %s. PushFPS Native does nothing in games with anti-cheat or online play only.", verdict.reason.c_str());
        return false;
    }
    if (!eligibility::satisfied(verdict.cls, words)) {
        if (verdict.cls == eligibility::Class::OfflineOnly)
            PFN_LOG("off: %s, and the record of the installation does not hold your word that you play it offline. Open the PushFPS Native app, "
                    "select this game, tick the box and install again.",
                    verdict.reason.c_str());
        else
            PFN_LOG("off: %s. PushFPS Native stays off in a game nobody could check until you have said, in its app, that it is a single-player "
                    "game without anti-cheat that you play offline.",
                    verdict.reason.c_str());
        return false;
    }
    if (verdict.cls == eligibility::Class::OfflineOnly) {
        session::onlineToo.store(true);
        PFN_LOG("on your word that you play it offline: the start-up notice says so every time");
    } else if (verdict.cls == eligibility::Class::Unknown) {
        session::unchecked.store(true);
        PFN_LOG("on your word that it is a single-player game without anti-cheat: the start-up notice says so every time");
    }
    // This game's own settings: another game whose program has the same file name does not share them.
    const paths::GameFiles& files = paths::ownGameFiles();
    const size_t nameAt = files.settings.find_last_of(L'\\');
    PFN_LOG("settings: %s%s", paths::narrow(nameAt == std::wstring::npos ? files.settings : files.settings.substr(nameAt + 1)).c_str(),
            files.own ? " (a name of its own: another game with the same file name has the plain one)" : "");
    const Settings s = paths::loadGameSettings(files);
    if (!s.enabled) { PFN_LOG("off: switched off for this game in its settings"); return false; }
    if (MH_Initialize() != MH_OK) { PFN_LOG("off: MinHook did not start"); return false; }
    return true;
}

std::once_flag g_decideOnce;
std::atomic<bool> g_allowed{false};

void startDxgi() {
    if (!decide()) return;
    HMODULE sys = proxy::systemDxgi();
    auto create1 = sys ? reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(GetProcAddress(sys, "CreateDXGIFactory1")) : nullptr;
    ComPtr<IDXGIFactory1> factory;
    if (!create1 || FAILED(create1(IID_PPV_ARGS(&factory)))) { PFN_LOG("off: no DXGI factory"); return; }
    bool ok = hook(vtableEntry(factory.Get(), 10), reinterpret_cast<void*>(&hookCreateSwapChain), reinterpret_cast<void**>(&g_createSwapChain), "CreateSwapChain");
    ComPtr<IDXGIFactory2> f2;
    if (SUCCEEDED(factory.As(&f2)))
        ok = hook(vtableEntry(f2.Get(), 15), reinterpret_cast<void*>(&hookCreateSwapChainForHwnd), reinterpret_cast<void**>(&g_createSwapChainForHwnd), "CreateSwapChainForHwnd") && ok;
    if (!ok) { PFN_LOG("off: the swapchain functions could not be taken over"); return; }
    g_active.store(true);
    PFN_LOG("ready: swapchains made from now on go through PushFPS Native");
}

}  // namespace

bool hook(void* target, void* detour, void** original, const char* what) { return hookImpl(target, detour, original, what); }
void* vtableEntry(void* object, int index) { return (*reinterpret_cast<void***>(object))[index]; }
bool calledByDriver(void* returnAddress) { return calledByDriverImpl(returnAddress); }
bool internalCall() { return g_internal > 0; }

Internal::Internal() { ++g_internal; }
Internal::~Internal() { --g_internal; }

bool decide() {
    // A kept mod calling back into this file while Windows is still loading it: passed on, decided at the
    // game's own first call. The real library is found before the once-only part starts, so that part never
    // waits on a load that could call back into it.
    if (proxy::loading()) return false;
    proxy::ensureLoaded();
    std::call_once(g_decideOnce, [] {
        Internal guard;
        g_allowed.store(allowed());
    });
    return g_allowed.load();
}

void onFactory() {
    if (proxy::loading()) return;
    proxy::ensureLoaded();
    std::call_once(g_once, [] {
        Internal guard;            // the factory made while deciding goes nowhere
        startDxgi();
    });
}

bool active() { return g_active.load(); }
void setActive() { g_active.store(true); }

HRESULT createSwapChainForHwnd(IDXGIFactory2* factory, IUnknown* device, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* desc,
                               const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* output, IDXGISwapChain1** out) {
    Internal guard;
    if (g_createSwapChainForHwnd) return g_createSwapChainForHwnd(factory, device, hwnd, desc, fs, output, out);
    return factory->CreateSwapChainForHwnd(device, hwnd, desc, fs, output, out);
}

void hookD3D11Views(ID3D11Device* device) {
    static std::once_flag once;
    std::call_once(once, [device] {
        hook(vtableEntry(device, 7), reinterpret_cast<void*>(&hD11Srv), reinterpret_cast<void**>(&g_d11Srv), "D3D11 CreateShaderResourceView");
        hook(vtableEntry(device, 8), reinterpret_cast<void*>(&hD11Uav), reinterpret_cast<void**>(&g_d11Uav), "D3D11 CreateUnorderedAccessView");
        hook(vtableEntry(device, 9), reinterpret_cast<void*>(&hD11Rtv), reinterpret_cast<void**>(&g_d11Rtv), "D3D11 CreateRenderTargetView");
        ComPtr<ID3D11Device3> d3;
        if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&d3)))) {
            hook(vtableEntry(d3.Get(), 57), reinterpret_cast<void*>(&hD11Srv1), reinterpret_cast<void**>(&g_d11Srv1), "D3D11 CreateShaderResourceView1");
            hook(vtableEntry(d3.Get(), 58), reinterpret_cast<void*>(&hD11Uav1), reinterpret_cast<void**>(&g_d11Uav1), "D3D11 CreateUnorderedAccessView1");
            hook(vtableEntry(d3.Get(), 59), reinterpret_cast<void*>(&hD11Rtv1), reinterpret_cast<void**>(&g_d11Rtv1), "D3D11 CreateRenderTargetView1");
        }
        // GetDesc lives on the texture: a small one made only to find it.
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 4;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> t;
        Internal guard;
        if (SUCCEEDED(device->CreateTexture2D(&td, nullptr, &t))) {
            hook(vtableEntry(t.Get(), 10), reinterpret_cast<void*>(&hD11GetDesc), reinterpret_cast<void**>(&g_d11GetDesc), "D3D11 Texture2D::GetDesc");
            ComPtr<ID3D11Texture2D1> t1;
            if (SUCCEEDED(t.As(&t1)))
                hook(vtableEntry(t1.Get(), 11), reinterpret_cast<void*>(&hD11GetDesc1), reinterpret_cast<void**>(&g_d11GetDesc1), "D3D11 Texture2D1::GetDesc1");
        }
    });
}

void hookD3D12Views(ID3D12Device* device) {
    static std::once_flag once;
    std::call_once(once, [device] {
        hook(vtableEntry(device, 18), reinterpret_cast<void*>(&hD12Srv), reinterpret_cast<void**>(&g_d12Srv), "D3D12 CreateShaderResourceView");
        hook(vtableEntry(device, 19), reinterpret_cast<void*>(&hD12Uav), reinterpret_cast<void**>(&g_d12Uav), "D3D12 CreateUnorderedAccessView");
        hook(vtableEntry(device, 20), reinterpret_cast<void*>(&hD12Rtv), reinterpret_cast<void**>(&g_d12Rtv), "D3D12 CreateRenderTargetView");
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = 256;
        rd.Height = 1;
        rd.DepthOrArraySize = 1;
        rd.MipLevels = 1;
        rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> r;
        if (SUCCEEDED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&r)))) {
            hook(vtableEntry(r.Get(), 10), reinterpret_cast<void*>(&hD12GetDesc), reinterpret_cast<void**>(&g_d12GetDesc), "D3D12 Resource::GetDesc");
            ComPtr<ID3D12Resource2> r2;
            if (SUCCEEDED(r.As(&r2)))
                hook(vtableEntry(r2.Get(), 16), reinterpret_cast<void*>(&hD12GetDesc1), reinterpret_cast<void**>(&g_d12GetDesc1), "D3D12 Resource2::GetDesc1");
        }
    });
}

// Writers take a lock (a few times per swapchain); readers (every GetDesc) only load: an entry's
// format is written before its resource is published.
std::mutex g_typelessWrite;

void registerTypeless(const void* resource, DXGI_FORMAT typed) {
    std::lock_guard<std::mutex> lock(g_typelessWrite);
    for (auto& e : g_typeless) {
        if (e.resource.load(std::memory_order_relaxed) != nullptr) continue;
        e.format.store(int(typed), std::memory_order_relaxed);
        e.resource.store(resource, std::memory_order_release);
        return;
    }
    PFN_LOG("typeless table full");
}

void unregisterTypeless(const void* resource) {
    std::lock_guard<std::mutex> lock(g_typelessWrite);
    for (auto& e : g_typeless)
        if (e.resource.load(std::memory_order_relaxed) == resource) { e.resource.store(nullptr, std::memory_order_release); return; }
}

void hookInput() {
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE user = GetModuleHandleW(L"user32.dll");
        if (!user) return;
        hook(reinterpret_cast<void*>(GetProcAddress(user, "GetRawInputData")), reinterpret_cast<void*>(&hGetRawInputData), reinterpret_cast<void**>(&g_getRawInputData), "GetRawInputData");
        hook(reinterpret_cast<void*>(GetProcAddress(user, "GetRawInputBuffer")), reinterpret_cast<void*>(&hGetRawInputBuffer), reinterpret_cast<void**>(&g_getRawInputBuffer), "GetRawInputBuffer");
        hook(reinterpret_cast<void*>(GetProcAddress(user, "SetCursorPos")), reinterpret_cast<void*>(&hSetCursorPos), reinterpret_cast<void**>(&g_setCursorPos), "SetCursorPos");
        hook(reinterpret_cast<void*>(GetProcAddress(user, "ClipCursor")), reinterpret_cast<void*>(&hClipCursor), reinterpret_cast<void**>(&g_clipCursor), "ClipCursor");
    });
}

}  // namespace pfn::hooks
