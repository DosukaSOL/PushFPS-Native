// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// As opengl32.dll: the game's SwapBuffers is where its frame is finished. PushFPS Native copies the
// back buffer into its shared texture and shows it on its own swapchain on the game's window; OpenGL
// itself presents nothing. The copy goes through WGL_NV_DX_interop2 (NVIDIA, AMD and Intel drivers:
// the back buffer is blitted into a Direct3D 11 texture OpenGL can draw into) or, where that is
// missing, through the processor (glReadPixels). Windows' own software OpenGL 1.1 takes the second.
// A window PushFPS Native cannot handle gets OpenGL's own SwapBuffers, untouched.
#include <windows.h>
#include <d3d11_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../core/Log.h"
#include "../engine/Engine.h"
#include "../hooks/Hooks.h"
#include "../proxy/ExportList.h"
#include "../proxy/Proxy.h"
#include "Common.h"
#include "Deliver.h"

using Microsoft::WRL::ComPtr;

namespace pfn::gl {
namespace {

using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;

constexpr GLenum kVersion = 0x1F02, kExtensions = 0x1F03, kScissorTest = 0x0C11, kReadBuffer = 0x0C02, kBack = 0x0405, kBgra = 0x80E1;
constexpr GLenum kUnsignedByte = 0x1401, kPackAlignment = 0x0D05, kPackRowLength = 0x0D02, kPackSkipRows = 0x0D03, kPackSkipPixels = 0x0D04;
constexpr GLenum kReadFramebuffer = 0x8CA8, kDrawFramebuffer = 0x8CA9, kReadFramebufferBinding = 0x8CAA, kDrawFramebufferBinding = 0x8CA6;
constexpr GLenum kRenderbuffer = 0x8D41, kColorAttachment0 = 0x8CE0, kFramebufferComplete = 0x8CD5, kFramebufferSrgb = 0x8DB9;
constexpr GLenum kColorBufferBit = 0x4000, kNearest = 0x2600, kPixelPackBuffer = 0x88EB, kPixelPackBufferBinding = 0x88ED;
constexpr GLenum kDeviceLuid = 0x9599;
constexpr GLenum kAccessWriteDiscard = 0x0002;

#define PFN_GL(ret, name, args) ret(WINAPI* name) args = nullptr
struct Functions {
    // OpenGL 1.1 (from the real opengl32.dll)
    PFN_GL(void, GetIntegerv, (GLenum, GLint*));
    PFN_GL(const unsigned char*, GetString, (GLenum));
    PFN_GL(GLboolean, IsEnabled, (GLenum));
    PFN_GL(void, Enable, (GLenum));
    PFN_GL(void, Disable, (GLenum));
    PFN_GL(void, ReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*));
    PFN_GL(void, PixelStorei, (GLenum, GLint));
    PFN_GL(void, ReadBuffer, (GLenum));
    PFN_GL(HGLRC, GetCurrentContext, ());
    PFN_GL(PROC, GetProcAddress, (LPCSTR));
    PFN_GL(BOOL, SwapBuffers, (HDC));
    PFN_GL(BOOL, SwapLayerBuffers, (HDC, UINT));
    PFN_GL(BOOL, DeleteContext, (HGLRC));
    PFN_GL(HGLRC, CreateContext, (HDC));
    // Later OpenGL, per context (wglGetProcAddress)
    PFN_GL(void, GenFramebuffers, (GLsizei, GLuint*));
    PFN_GL(void, DeleteFramebuffers, (GLsizei, const GLuint*));
    PFN_GL(void, BindFramebuffer, (GLenum, GLuint));
    PFN_GL(void, FramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint));
    PFN_GL(GLenum, CheckFramebufferStatus, (GLenum));
    PFN_GL(void, BlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum));
    PFN_GL(void, GenRenderbuffers, (GLsizei, GLuint*));
    PFN_GL(void, DeleteRenderbuffers, (GLsizei, const GLuint*));
    PFN_GL(void, BindBuffer, (GLenum, GLuint));
    PFN_GL(void, GetUnsignedBytevEXT, (GLenum, unsigned char*));
    PFN_GL(const char*, GetExtensionsStringARB, (HDC));
    PFN_GL(HANDLE, DXOpenDeviceNV, (void*));
    PFN_GL(BOOL, DXCloseDeviceNV, (HANDLE));
    PFN_GL(HANDLE, DXRegisterObjectNV, (HANDLE, void*, GLuint, GLenum, GLenum));
    PFN_GL(BOOL, DXUnregisterObjectNV, (HANDLE, HANDLE));
    PFN_GL(BOOL, DXLockObjectsNV, (HANDLE, GLint, HANDLE*));
    PFN_GL(BOOL, DXUnlockObjectsNV, (HANDLE, GLint, HANDLE*));
};
#undef PFN_GL
Functions g;
std::once_flag g_loaded, g_gdiHooked;
thread_local bool g_inSwap = false;
using SwapIntervalFn = BOOL(WINAPI*)(int);
using GetSwapIntervalFn = int(WINAPI*)();
SwapIntervalFn g_swapInterval = nullptr;
std::atomic<int> g_interval{1};
using GdiSwapFn = BOOL(WINAPI*)(HDC);
GdiSwapFn g_gdiSwap = nullptr;

template <class T> void load(T& fn, const char* name) {
    HMODULE m = proxy::realModule();
    fn = m ? reinterpret_cast<T>(GetProcAddress(m, name)) : nullptr;
}
template <class T> void ext(T& fn, const char* name) {
    PROC p = g.GetProcAddress ? g.GetProcAddress(name) : nullptr;
    // Some drivers answer 1, 2, 3 or -1 for a function they lack.
    const intptr_t v = reinterpret_cast<intptr_t>(p);
    fn = (v == 0 || v == 1 || v == 2 || v == 3 || v == -1) ? nullptr : reinterpret_cast<T>(p);
}

void loadBase() {
    std::call_once(g_loaded, [] {
        load(g.GetIntegerv, "glGetIntegerv");
        load(g.GetString, "glGetString");
        load(g.IsEnabled, "glIsEnabled");
        load(g.Enable, "glEnable");
        load(g.Disable, "glDisable");
        load(g.ReadPixels, "glReadPixels");
        load(g.PixelStorei, "glPixelStorei");
        load(g.ReadBuffer, "glReadBuffer");
        load(g.GetCurrentContext, "wglGetCurrentContext");
        load(g.GetProcAddress, "wglGetProcAddress");
        load(g.SwapBuffers, "wglSwapBuffers");
        load(g.SwapLayerBuffers, "wglSwapLayerBuffers");
        load(g.DeleteContext, "wglDeleteContext");
        load(g.CreateContext, "wglCreateContext");
    });
}

// The functions of the context current now (they may differ between contexts).
void loadForContext() {
    ext(g.GenFramebuffers, "glGenFramebuffers");
    ext(g.DeleteFramebuffers, "glDeleteFramebuffers");
    ext(g.BindFramebuffer, "glBindFramebuffer");
    ext(g.FramebufferRenderbuffer, "glFramebufferRenderbuffer");
    ext(g.CheckFramebufferStatus, "glCheckFramebufferStatus");
    ext(g.BlitFramebuffer, "glBlitFramebuffer");
    ext(g.GenRenderbuffers, "glGenRenderbuffers");
    ext(g.DeleteRenderbuffers, "glDeleteRenderbuffers");
    ext(g.BindBuffer, "glBindBuffer");
    ext(g.GetUnsignedBytevEXT, "glGetUnsignedBytevEXT");
    ext(g.GetExtensionsStringARB, "wglGetExtensionsStringARB");
    ext(g.DXOpenDeviceNV, "wglDXOpenDeviceNV");
    ext(g.DXCloseDeviceNV, "wglDXCloseDeviceNV");
    ext(g.DXRegisterObjectNV, "wglDXRegisterObjectNV");
    ext(g.DXUnregisterObjectNV, "wglDXUnregisterObjectNV");
    ext(g.DXLockObjectsNV, "wglDXLockObjectsNV");
    ext(g.DXUnlockObjectsNV, "wglDXUnlockObjectsNV");
}

struct Front {
    HWND hwnd = nullptr;
    HGLRC context = nullptr;              // the context the OpenGL objects below belong to
    std::unique_ptr<Engine> engine;
    Deliverer deliverer;
    UINT width = 0, height = 0;
    ULONGLONG resizeTriedAt = 0;      // when the engine was last asked for the window's size
    bool interop = false;
    front::Copier11 copier;
    ComPtr<ID3D11Texture2D> target;       // what OpenGL blits into (WGL_NV_DX_interop2)
    HANDLE interopDevice = nullptr, interopObject = nullptr;
    GLuint fbo = 0, rbo = 0;
    std::vector<unsigned char> rows;      // the processor's copy, bottom row first
};

std::mutex g_mutex;
std::vector<std::unique_ptr<Front>> g_fronts;
std::vector<HWND> g_refused;              // windows PushFPS Native has given up on (logged once)

void dropInterop(Front& f, bool contextCurrent) {
    if (contextCurrent) {
        if (f.interopObject && g.DXUnregisterObjectNV) g.DXUnregisterObjectNV(f.interopDevice, f.interopObject);
        if (f.interopDevice && g.DXCloseDeviceNV) g.DXCloseDeviceNV(f.interopDevice);
        if (f.fbo && g.DeleteFramebuffers) g.DeleteFramebuffers(1, &f.fbo);
        if (f.rbo && g.DeleteRenderbuffers) g.DeleteRenderbuffers(1, &f.rbo);
    }
    f.interopObject = f.interopDevice = nullptr;
    f.fbo = f.rbo = 0;
    f.target.Reset();
}

// The blit target in the current context, at the frame's size. False: the processor copies instead.
bool makeInterop(Front& f, HDC dc) {
    if (!f.interop) return false;
    dropInterop(f, true);
    if (!g.DXOpenDeviceNV || !g.DXRegisterObjectNV || !g.DXLockObjectsNV || !g.BlitFramebuffer || !g.GenFramebuffers || !g.GenRenderbuffers)
        return false;
    const char* wext = g.GetExtensionsStringARB ? g.GetExtensionsStringARB(dc) : nullptr;
    if (!wext || !std::strstr(wext, "WGL_NV_DX_interop2")) return false;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = f.width;
    d.Height = f.height;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(f.copier.device()->CreateTexture2D(&d, nullptr, &f.target))) return false;
    f.interopDevice = g.DXOpenDeviceNV(f.copier.device());
    if (!f.interopDevice) return false;
    g.GenRenderbuffers(1, &f.rbo);
    f.interopObject = g.DXRegisterObjectNV(f.interopDevice, f.target.Get(), f.rbo, kRenderbuffer, kAccessWriteDiscard);
    if (!f.interopObject) { dropInterop(f, true); return false; }
    GLint draw = 0;
    g.GetIntegerv(kDrawFramebufferBinding, &draw);
    g.GenFramebuffers(1, &f.fbo);
    g.BindFramebuffer(kDrawFramebuffer, f.fbo);
    g.FramebufferRenderbuffer(kDrawFramebuffer, kColorAttachment0, kRenderbuffer, f.rbo);
    const bool complete = g.CheckFramebufferStatus(kDrawFramebuffer) == kFramebufferComplete;
    g.BindFramebuffer(kDrawFramebuffer, GLuint(draw));
    if (!complete) { dropInterop(f, true); return false; }
    return true;
}

LUID luidOfContext(HWND hwnd) {
    if (g.GetUnsignedBytevEXT && g.GetString) {
        const char* e = reinterpret_cast<const char*>(g.GetString(kExtensions));
        if (e && std::strstr(e, "GL_EXT_memory_object_win32")) {
            LUID luid{};
            g.GetUnsignedBytevEXT(kDeviceLuid, reinterpret_cast<unsigned char*>(&luid));
            if (front::adapterExists(luid)) return luid;
        }
    }
    return front::adapterForWindow(hwnd);
}

void clientSize(HWND hwnd, UINT& w, UINT& h) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    w = UINT(std::max<LONG>(rc.right - rc.left, 1));
    h = UINT(std::max<LONG>(rc.bottom - rc.top, 1));
}

Front* create(HWND hwnd, HDC dc, HGLRC context) {
    loadForContext();
    auto f = std::make_unique<Front>();
    f->hwnd = hwnd;
    f->context = context;
    clientSize(hwnd, f->width, f->height);
    const LUID luid = luidOfContext(hwnd);
    std::string why;
    // Interop wants its own Direct3D 11 device on the same card; without it, the processor copies.
    f->interop = g.DXOpenDeviceNV != nullptr && g.BlitFramebuffer != nullptr;
    Engine::Init init;
    init.luid = luid;
    init.hwnd = hwnd;
    init.width = f->width;
    init.height = f->height;
    init.storage = f->interop ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
    init.fullscreen.Windowed = TRUE;
    init.api = "OpenGL";
    {
        hooks::Internal guard;
        f->engine = Engine::create(init, why);
    }
    if (!f->engine) { PFN_LOG("OpenGL not handled: %s. The game's own SwapBuffers is used.", why.c_str()); return nullptr; }
    if (f->interop && (!f->copier.init(luid, *f->engine, why) || !makeInterop(*f, dc))) {
        PFN_LOG("OpenGL: no WGL_NV_DX_interop2 copy (%s); frames are copied through the processor", why.empty() ? "not offered" : why.c_str());
        f->interop = false;
        dropInterop(*f, true);
        hooks::Internal guard;
        init.storage = DXGI_FORMAT_B8G8R8A8_UNORM;
        f->engine.reset();
        f->engine = Engine::create(init, why);
        if (!f->engine) return nullptr;
    }
    const char* version = g.GetString ? reinterpret_cast<const char*>(g.GetString(kVersion)) : nullptr;
    PFN_LOG("OpenGL window: %ux%u, %s, OpenGL %s", f->width, f->height, f->interop ? "WGL_NV_DX_interop2 copy" : "copy through the processor",
            version ? version : "?");
    hooks::setActive();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_fronts.push_back(std::move(f));
    return g_fronts.back().get();
}

Front* find(HWND hwnd) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& f : g_fronts)
        if (f->hwnd == hwnd) return f.get();
    return nullptr;
}

Deliverer::Copied copyInterop(Front& f, int slot, UINT64 waitFree, UINT64 signalReady) {
    GLint readFb = 0, drawFb = 0, readBuf = 0;
    g.GetIntegerv(kReadFramebufferBinding, &readFb);
    g.GetIntegerv(kDrawFramebufferBinding, &drawFb);
    const GLboolean scissor = g.IsEnabled(kScissorTest), srgb = g.IsEnabled(kFramebufferSrgb);
    if (!g.DXLockObjectsNV(f.interopDevice, 1, &f.interopObject)) return Deliverer::Copied::Failed;
    g.BindFramebuffer(kReadFramebuffer, 0);
    g.GetIntegerv(kReadBuffer, &readBuf);
    g.ReadBuffer(kBack);
    g.BindFramebuffer(kDrawFramebuffer, f.fbo);
    if (scissor) g.Disable(kScissorTest);
    if (srgb) g.Disable(kFramebufferSrgb);
    // OpenGL's first row is the bottom one, Direct3D's the top one: the blit turns it over.
    g.BlitFramebuffer(0, 0, GLint(f.width), GLint(f.height), 0, GLint(f.height), GLint(f.width), 0, kColorBufferBit, kNearest);
    if (scissor) g.Enable(kScissorTest);
    if (srgb) g.Enable(kFramebufferSrgb);
    g.ReadBuffer(GLenum(readBuf));
    g.BindFramebuffer(kReadFramebuffer, GLuint(readFb));
    g.BindFramebuffer(kDrawFramebuffer, GLuint(drawFb));
    g.DXUnlockObjectsNV(f.interopDevice, 1, &f.interopObject);
    return f.copier.copy(*f.engine, f.target.Get(), slot, waitFree, signalReady) ? Deliverer::Copied::Gpu : Deliverer::Copied::Failed;
}

Deliverer::Copied copyThroughProcessor(Front& f, int slot) {
    const size_t pitch = size_t(f.width) * 4;
    f.rows.resize(pitch * f.height);
    GLint align = 4, rowLength = 0, skipRows = 0, skipPixels = 0, packBuffer = 0, readFb = 0, readBuf = 0;
    g.GetIntegerv(kPackAlignment, &align);
    g.GetIntegerv(kPackRowLength, &rowLength);
    g.GetIntegerv(kPackSkipRows, &skipRows);
    g.GetIntegerv(kPackSkipPixels, &skipPixels);
    g.PixelStorei(kPackAlignment, 4);
    g.PixelStorei(kPackRowLength, 0);
    g.PixelStorei(kPackSkipRows, 0);
    g.PixelStorei(kPackSkipPixels, 0);
    if (g.BindBuffer) {
        g.GetIntegerv(kPixelPackBufferBinding, &packBuffer);
        if (packBuffer) g.BindBuffer(kPixelPackBuffer, 0);
    }
    if (g.BindFramebuffer) {
        g.GetIntegerv(kReadFramebufferBinding, &readFb);
        if (readFb) g.BindFramebuffer(kReadFramebuffer, 0);
    }
    g.GetIntegerv(kReadBuffer, &readBuf);
    g.ReadBuffer(kBack);
    g.ReadPixels(0, 0, GLsizei(f.width), GLsizei(f.height), kBgra, kUnsignedByte, f.rows.data());
    g.ReadBuffer(GLenum(readBuf));
    if (readFb) g.BindFramebuffer(kReadFramebuffer, GLuint(readFb));
    if (packBuffer) g.BindBuffer(kPixelPackBuffer, GLuint(packBuffer));
    g.PixelStorei(kPackAlignment, align);
    g.PixelStorei(kPackRowLength, rowLength);
    g.PixelStorei(kPackSkipRows, skipRows);
    g.PixelStorei(kPackSkipPixels, skipPixels);
    auto pixels = std::make_shared<std::vector<unsigned char>>(f.rows.size());
    for (UINT y = 0; y < f.height; ++y)
        std::memcpy(pixels->data() + size_t(y) * pitch, f.rows.data() + size_t(f.height - 1 - y) * pitch, pitch);
    const int interval = g_interval.load();
    f.engine->submitPixels(slot, std::move(pixels), UINT(pitch), UINT(interval < 0 ? 1 : interval), interval == 0 ? DXGI_PRESENT_ALLOW_TEARING : 0);
    return Deliverer::Copied::Cpu;
}

// The game's frame is finished: true when PushFPS Native took it (OpenGL then presents nothing).
bool swap(HDC dc) {
    if (g_inSwap || hooks::internalCall() || !dc) return false;
    loadBase();
    if (!hooks::decide() || proxy::group() != proxy::kOpenGL || proxy::chained()) return false;
    const HGLRC context = g.GetCurrentContext ? g.GetCurrentContext() : nullptr;
    const HWND hwnd = WindowFromDC(dc);
    if (!context || !hwnd || !g.ReadPixels) return false;
    g_inSwap = true;
    struct Reset { ~Reset() { g_inSwap = false; } } reset;
    Front* f = find(hwnd);
    if (!f) {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            for (HWND r : g_refused)
                if (r == hwnd) return false;
        }
        f = create(hwnd, dc, context);
        if (!f) {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_refused.push_back(hwnd);
            return false;
        }
    }
    UINT w = 0, h = 0;
    clientSize(hwnd, w, h);
    const bool resized = w != f->width || h != f->height;
    // The window has its new size already: the old one is of no use, so nothing is put back. An engine that
    // could not make its frame textures for it is asked again, at most once a second; until then no frame
    // is taken.
    const bool again = !resized && f->engine->unusable() && GetTickCount64() - f->resizeTriedAt > 1000;
    if (resized || again) {
        f->width = w;
        f->height = h;
        f->resizeTriedAt = GetTickCount64();
        f->engine->resize(w, h, f->engine->storage(), false);
    }
    if (f->engine->unusable()) return true;
    if (f->context != context || resized || again) {
        if (f->context != context) loadForContext();
        f->context = context;
        if (f->interop && !makeInterop(*f, dc)) {
            PFN_LOG("OpenGL: the copy could not be made again for a new context or size");
            return false;
        }
    }
    const int interval = g_interval.load();
    const UINT sync = UINT(interval < 0 ? 1 : interval);
    f->deliverer.deliver(*f->engine, sync, sync == 0 ? DXGI_PRESENT_ALLOW_TEARING : 0, false, [&](int slot, UINT64 waitFree, UINT64 signalReady) {
        return f->interop ? copyInterop(*f, slot, waitFree, signalReady) : copyThroughProcessor(*f, slot);
    });
    return true;
}

BOOL WINAPI swapIntervalHook(int interval) {
    g_interval.store(interval);
    return g_swapInterval ? g_swapInterval(interval) : TRUE;
}

int WINAPI getSwapIntervalHook() { return g_interval.load(); }

BOOL WINAPI gdiSwapHook(HDC dc) {
    if (swap(dc)) return TRUE;
    return g_gdiSwap(dc);
}

// gdi32's SwapBuffers may reach the real opengl32.dll without passing through this file.
void hookGdi() {
    std::call_once(g_gdiHooked, [] {
        if (!hooks::decide() || proxy::group() != proxy::kOpenGL) return;
        HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
        void* target = gdi ? reinterpret_cast<void*>(GetProcAddress(gdi, "SwapBuffers")) : nullptr;
        if (target) hooks::hook(target, reinterpret_cast<void*>(&gdiSwapHook), reinterpret_cast<void**>(&g_gdiSwap), "gdi32 SwapBuffers");
    });
}

}  // namespace
}  // namespace pfn::gl

extern "C" {

// A kept mod that calls back into this file while Windows is still loading it gets System32's own function
// (PFN_PASS_ON_WHILE_LOADING): nothing of PushFPS Native's is set up from inside that load.
#define PFN_PASS_ON_WHILE_LOADING(type, name, ...) \
    if (pfn::proxy::loading()) return reinterpret_cast<type>(pfn::proxy::realProc(pfn::proxy::index::name))(__VA_ARGS__)

BOOL WINAPI pfn_wglSwapBuffers(HDC dc) {
    PFN_PASS_ON_WHILE_LOADING(BOOL(WINAPI*)(HDC), wglSwapBuffers, dc);
    if (pfn::gl::swap(dc)) return TRUE;
    pfn::gl::loadBase();
    return pfn::gl::g.SwapBuffers ? pfn::gl::g.SwapBuffers(dc) : FALSE;
}

BOOL WINAPI pfn_wglSwapLayerBuffers(HDC dc, UINT planes) {
    PFN_PASS_ON_WHILE_LOADING(BOOL(WINAPI*)(HDC, UINT), wglSwapLayerBuffers, dc, planes);
    if ((planes & WGL_SWAP_MAIN_PLANE) && pfn::gl::swap(dc)) return TRUE;
    pfn::gl::loadBase();
    return pfn::gl::g.SwapLayerBuffers ? pfn::gl::g.SwapLayerBuffers(dc, planes) : FALSE;
}

BOOL WINAPI pfn_wglDeleteContext(HGLRC context) {
    PFN_PASS_ON_WHILE_LOADING(BOOL(WINAPI*)(HGLRC), wglDeleteContext, context);
    using namespace pfn::gl;
    loadBase();
    std::unique_ptr<Front> gone;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (auto it = g_fronts.begin(); it != g_fronts.end(); ++it)
            if ((*it)->context == context) { gone = std::move(*it); g_fronts.erase(it); break; }
    }
    if (gone) {
        dropInterop(*gone, g.GetCurrentContext && g.GetCurrentContext() == context);
        gone.reset();
        PFN_LOG("OpenGL context deleted: its window's frames stop going through PushFPS Native");
    }
    return g.DeleteContext ? g.DeleteContext(context) : FALSE;
}

HGLRC WINAPI pfn_wglCreateContext(HDC dc) {
    PFN_PASS_ON_WHILE_LOADING(HGLRC(WINAPI*)(HDC), wglCreateContext, dc);
    pfn::gl::loadBase();
    pfn::gl::hookGdi();
    return pfn::gl::g.CreateContext ? pfn::gl::g.CreateContext(dc) : nullptr;
}

// The game's vsync choice (wglSwapIntervalEXT) is followed by PushFPS Native's own swapchain.
PROC WINAPI pfn_wglGetProcAddress(LPCSTR name) {
    PFN_PASS_ON_WHILE_LOADING(PROC(WINAPI*)(LPCSTR), wglGetProcAddress, name);
    using namespace pfn::gl;
    loadBase();
    PROC p = g.GetProcAddress ? g.GetProcAddress(name) : nullptr;
    if (name && reinterpret_cast<uintptr_t>(name) > 0xFFFF) {
        if (std::strcmp(name, "wglSwapIntervalEXT") == 0 && p) {
            g_swapInterval = reinterpret_cast<SwapIntervalFn>(p);
            return reinterpret_cast<PROC>(reinterpret_cast<void*>(&swapIntervalHook));
        }
        if (std::strcmp(name, "wglGetSwapIntervalEXT") == 0 && p) return reinterpret_cast<PROC>(reinterpret_cast<void*>(&getSwapIntervalHook));
    }
    return p;
}

}  // extern "C"
