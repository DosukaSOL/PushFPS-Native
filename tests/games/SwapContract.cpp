// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What a window's swapchain answers to a fixed list of calls: one line a call. The build runs it twice,
// alone (Windows' own swapchain answers) and with PushFPS Native installed for it (PushFPS Native's
// swapchain answers), and compares the two line by line. A line that differs is an answer PushFPS Native
// gives differently from Windows; each one that is allowed to is listed, with its reason, in
// tests/ci/swap-contract-allowed.txt and in docs/DXGI_CONTRACT.md.
//
//   SwapContract [--d3d12] [--waitable] [--sequential]
//
// Values that differ from run to run (pointers, counts since Windows started) are never printed; what is
// printed about them is what a game could rely on (the same object or not, grows by one or not).
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

using Microsoft::WRL::ComPtr;

static void line(const char* name, const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    std::printf("%-58s = %s\n", name, text);
}
static const char* code(HRESULT hr) {
    static char b[8][24];
    static int at = 0;
    char* o = b[at = (at + 1) % 8];
    switch (hr) {
    case S_OK: return "S_OK";
    case S_FALSE: return "S_FALSE";
    case E_NOINTERFACE: return "E_NOINTERFACE";
    case E_INVALIDARG: return "E_INVALIDARG";
    case E_POINTER: return "E_POINTER";
    case E_FAIL: return "E_FAIL";
    case E_NOTIMPL: return "E_NOTIMPL";
    case E_OUTOFMEMORY: return "E_OUTOFMEMORY";
    case DXGI_ERROR_INVALID_CALL: return "DXGI_ERROR_INVALID_CALL";
    case DXGI_ERROR_NOT_FOUND: return "DXGI_ERROR_NOT_FOUND";
    case DXGI_ERROR_UNSUPPORTED: return "DXGI_ERROR_UNSUPPORTED";
    case DXGI_ERROR_WAS_STILL_DRAWING: return "DXGI_ERROR_WAS_STILL_DRAWING";
    case DXGI_ERROR_FRAME_STATISTICS_DISJOINT: return "DXGI_ERROR_FRAME_STATISTICS_DISJOINT";
    case DXGI_STATUS_OCCLUDED: return "DXGI_STATUS_OCCLUDED";
    case DXGI_ERROR_NOT_CURRENTLY_AVAILABLE: return "DXGI_ERROR_NOT_CURRENTLY_AVAILABLE";
    case DXGI_ERROR_MORE_DATA: return "DXGI_ERROR_MORE_DATA";
    default: break;
    }
    std::snprintf(o, 24, "0x%08lx", static_cast<unsigned long>(hr));
    return o;
}
static const char* yes(bool b) { return b ? "yes" : "no"; }

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }
static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

// A fault anywhere (in Windows' own code as well) is said, so the build's log shows after which line.
static LONG WINAPI died(EXCEPTION_POINTERS* e) {
    std::printf("THE PROGRAM FAULTED (0x%08lx) after the line above\n", static_cast<unsigned long>(e->ExceptionRecord->ExceptionCode));
    std::fflush(stdout);
    return EXCEPTION_EXECUTE_HANDLER;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);      // every line is out before the next call is made
    SetUnhandledExceptionFilter(died);
    bool d3d12 = false, waitable = false, sequential = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        d3d12 = d3d12 || a == "--d3d12";
        waitable = waitable || a == "--waitable";
        sequential = sequential || a == "--sequential";
    }
    const UINT width = 640, height = 360;
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PushFPSNativeSwapContract";
    RegisterClassW(&wc);
    RECT rc{0, 0, LONG(width), LONG(height)};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"PushFPS Native: the swapchain's answers", WS_OVERLAPPEDWINDOW, 40, 40, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr,
                              wc.hInstance, nullptr);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    pump();

    ComPtr<IDXGIFactory4> factory;
    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) { std::printf("FAIL CreateDXGIFactory2 %s\n", code(hr)); return 1; }
    ComPtr<IDXGIAdapter> warp;
    factory->EnumWarpAdapter(IID_PPV_ARGS(&warp));
    ComPtr<ID3D11Device> d11;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D12Device> d12;
    ComPtr<ID3D12CommandQueue> queue;
    IUnknown* presenter = nullptr;
    if (d3d12) {
        hr = D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d12));
        if (FAILED(hr)) { std::printf("FAIL D3D12CreateDevice %s\n", code(hr)); return 1; }
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        d12->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue));
        presenter = queue.Get();
    } else {
        hr = D3D11CreateDevice(warp.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d11, nullptr, &ctx);
        if (FAILED(hr)) { std::printf("FAIL D3D11CreateDevice %s\n", code(hr)); return 1; }
        presenter = d11.Get();
    }

    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = width;
    d.Height = height;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = d3d12 ? 3 : 2;
    d.SwapEffect = sequential ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL : DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.Flags = waitable ? UINT(DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) : 0u;
    ComPtr<IDXGISwapChain1> s1;
    hr = factory->CreateSwapChainForHwnd(presenter, hwnd, &d, nullptr, nullptr, &s1);
    line("CreateSwapChainForHwnd", "%s", code(hr));
    if (FAILED(hr) || !s1) return 1;

    // ---- The interfaces
    ComPtr<IDXGISwapChain> s0;
    ComPtr<IDXGISwapChain2> s2;
    ComPtr<IDXGISwapChain3> s3;
    ComPtr<IDXGISwapChain4> s4;
    line("QueryInterface IDXGISwapChain", "%s", code(s1.As(&s0)));
    line("QueryInterface IDXGISwapChain2", "%s", code(s1.As(&s2)));
    line("QueryInterface IDXGISwapChain3", "%s", code(s1.As(&s3)));
    line("QueryInterface IDXGISwapChain4", "%s", code(s1.As(&s4)));
    {
        ComPtr<IDXGIObject> o;
        ComPtr<IDXGIDeviceSubObject> sub;
        ComPtr<IDXGIFactory> f;
        ComPtr<IDXGIOutput> out;
        line("QueryInterface IDXGIObject", "%s", code(s1.As(&o)));
        line("QueryInterface IDXGIDeviceSubObject", "%s", code(s1.As(&sub)));
        line("QueryInterface IDXGIFactory (it is none)", "%s", code(s1.As(&f)));
        line("QueryInterface IDXGIOutput (it is none)", "%s", code(s1.As(&out)));
        line("QueryInterface with no place for the answer", "%s", code(s1->QueryInterface(__uuidof(IUnknown), nullptr)));
    }
    if (!s0 || !s2 || !s3 || !s4) { std::printf("FAIL the swapchain does not answer for every interface\n"); return 1; }

    // ---- What it says it is
    {
        DXGI_SWAP_CHAIN_DESC1 g{};
        hr = s1->GetDesc1(&g);
        line("GetDesc1", "%s: %ux%u format %u stereo %d samples %u usage 0x%x buffers %u scaling %u effect %u alpha %u flags 0x%x", code(hr), g.Width, g.Height, unsigned(g.Format),
             int(g.Stereo), g.SampleDesc.Count, unsigned(g.BufferUsage), g.BufferCount, unsigned(g.Scaling), unsigned(g.SwapEffect), unsigned(g.AlphaMode), g.Flags);
        DXGI_SWAP_CHAIN_DESC g0{};
        hr = s0->GetDesc(&g0);
        line("GetDesc", "%s: %ux%u format %u samples %u usage 0x%x buffers %u effect %u flags 0x%x windowed %d, its window %s", code(hr), g0.BufferDesc.Width, g0.BufferDesc.Height,
             unsigned(g0.BufferDesc.Format), g0.SampleDesc.Count, unsigned(g0.BufferUsage), g0.BufferCount, unsigned(g0.SwapEffect), g0.Flags, int(g0.Windowed), yes(g0.OutputWindow == hwnd));
        line("GetDesc with no place for the answer", "%s", code(s0->GetDesc(nullptr)));
        DXGI_SWAP_CHAIN_FULLSCREEN_DESC fd{};
        hr = s1->GetFullscreenDesc(&fd);
        line("GetFullscreenDesc", "%s: refresh %u/%u scanline %u scaling %u windowed %d", code(hr), fd.RefreshRate.Numerator, fd.RefreshRate.Denominator, unsigned(fd.ScanlineOrdering),
             unsigned(fd.Scaling), int(fd.Windowed));
        HWND h = nullptr;
        hr = s1->GetHwnd(&h);
        line("GetHwnd", "%s, its window %s", code(hr), yes(h == hwnd));
        IUnknown* core = reinterpret_cast<IUnknown*>(uintptr_t(1));
        hr = s1->GetCoreWindow(__uuidof(IUnknown), reinterpret_cast<void**>(&core));
        line("GetCoreWindow (it has a window, not a CoreWindow)", "%s, answer left empty %s", code(hr), yes(core == nullptr));
        BOOL fs = TRUE;
        ComPtr<IDXGIOutput> target;
        hr = s0->GetFullscreenState(&fs, &target);
        line("GetFullscreenState", "%s: full screen %d, an output named %s", code(hr), int(fs), yes(target != nullptr));
        line("IsTemporaryMonoSupported", "%d", int(s1->IsTemporaryMonoSupported()));
        ComPtr<IDXGIOutput> restricted;
        hr = s1->GetRestrictToOutput(&restricted);
        line("GetRestrictToOutput", "%s, an output named %s", code(hr), yes(restricted != nullptr));
        ComPtr<IDXGIOutput> containing;
        hr = s0->GetContainingOutput(&containing);
        line("GetContainingOutput", "%s, an output named %s", code(hr), yes(containing != nullptr));
    }

    // ---- Where it came from
    {
        ComPtr<IDXGIFactory2> f2;
        ComPtr<IDXGIAdapter> ad;
        line("GetParent IDXGIFactory2", "%s", code(s1->GetParent(IID_PPV_ARGS(&f2))));
        line("GetParent IDXGIAdapter (its parent is the factory)", "%s", code(s1->GetParent(IID_PPV_ARGS(&ad))));
        ComPtr<ID3D11Device> g11;
        ComPtr<ID3D12Device> g12;
        ComPtr<ID3D12CommandQueue> gq;
        ComPtr<IDXGIDevice> gd;
        hr = s1->GetDevice(IID_PPV_ARGS(&g11));
        line("GetDevice ID3D11Device", "%s, the game's own %s", code(hr), yes(g11 && g11.Get() == d11.Get()));
        hr = s1->GetDevice(IID_PPV_ARGS(&gd));
        line("GetDevice IDXGIDevice", "%s", code(hr));
        hr = s1->GetDevice(IID_PPV_ARGS(&gq));
        line("GetDevice ID3D12CommandQueue", "%s, the game's own %s", code(hr), yes(gq && gq.Get() == queue.Get()));
        hr = s1->GetDevice(IID_PPV_ARGS(&g12));
        line("GetDevice ID3D12Device", "%s, the game's own %s", code(hr), yes(g12 && g12.Get() == d12.Get()));
    }

    // ---- Small settings
    {
        DXGI_RGBA c{9, 9, 9, 9};
        hr = s1->GetBackgroundColor(&c);
        line("GetBackgroundColor", "%s: %.2f %.2f %.2f %.2f", code(hr), c.r, c.g, c.b, c.a);
        const DXGI_RGBA want{0.25f, 0.5f, 0.75f, 1.0f};
        line("SetBackgroundColor", "%s", code(s1->SetBackgroundColor(&want)));
        hr = s1->GetBackgroundColor(&c);
        line("GetBackgroundColor afterwards", "%s: %.2f %.2f %.2f %.2f", code(hr), c.r, c.g, c.b, c.a);
        DXGI_MODE_ROTATION r = DXGI_MODE_ROTATION_UNSPECIFIED;
        hr = s1->GetRotation(&r);
        line("GetRotation", "%s: %u", code(hr), unsigned(r));
        line("SetRotation to none", "%s", code(s1->SetRotation(DXGI_MODE_ROTATION_IDENTITY)));
        UINT w = 0, h = 0;
        hr = s2->GetSourceSize(&w, &h);
        line("GetSourceSize", "%s: %ux%u", code(hr), w, h);
        line("SetSourceSize to the whole buffer", "%s", code(s2->SetSourceSize(width, height)));
        line("SetSourceSize to nothing", "%s", code(s2->SetSourceSize(0, 0)));
        line("SetSourceSize to more than the buffer", "%s", code(s2->SetSourceSize(width + 16, height + 16)));
        hr = s2->GetSourceSize(&w, &h);
        line("GetSourceSize afterwards", "%s: %ux%u", code(hr), w, h);
        UINT latency = 99;
        hr = s2->GetMaximumFrameLatency(&latency);
        line("GetMaximumFrameLatency", "%s: %u", code(hr), SUCCEEDED(hr) ? latency : 0u);
        line("SetMaximumFrameLatency 3", "%s", code(s2->SetMaximumFrameLatency(3)));
        latency = 99;
        hr = s2->GetMaximumFrameLatency(&latency);
        line("GetMaximumFrameLatency afterwards", "%s: %u", code(hr), SUCCEEDED(hr) ? latency : 0u);
        line("SetMaximumFrameLatency 0", "%s", code(s2->SetMaximumFrameLatency(0)));
        line("SetMaximumFrameLatency 17", "%s", code(s2->SetMaximumFrameLatency(17)));
        line("SetMaximumFrameLatency 1", "%s", code(s2->SetMaximumFrameLatency(1)));
        HANDLE object = s2->GetFrameLatencyWaitableObject();
        line("GetFrameLatencyWaitableObject", "a handle %s", yes(object != nullptr));
        if (object) CloseHandle(object);
        DXGI_MATRIX_3X2_F m{};
        line("GetMatrixTransform (it is not a composition swapchain)", "%s", code(s2->GetMatrixTransform(&m)));
        m._11 = m._22 = 1.0f;
        line("SetMatrixTransform (it is not a composition swapchain)", "%s", code(s2->SetMatrixTransform(&m)));
    }

    // ---- Colour
    {
        const DXGI_COLOR_SPACE_TYPE spaces[] = {DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020,
                                                DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709};
        const char* names[] = {"CheckColorSpaceSupport sRGB", "CheckColorSpaceSupport scRGB (an 8-bit swapchain)", "CheckColorSpaceSupport HDR10 (an 8-bit swapchain)",
                               "CheckColorSpaceSupport a video colour space"};
        for (int k = 0; k < 4; ++k) {
            UINT support = 99;
            hr = s3->CheckColorSpaceSupport(spaces[k], &support);
            line(names[k], "%s: can be presented %s", code(hr), yes(SUCCEEDED(hr) && (support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)));
        }
        line("SetColorSpace1 sRGB", "%s", code(s3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)));
        line("SetHDRMetaData none", "%s", code(s4->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_NONE, 0, nullptr)));
    }

    // ---- A program's own notes on the object
    {
        const GUID note = {0x7c1f2f3a, 0x55aa, 0x4b0e, {0x91, 0x13, 0x60, 0x0d, 0xf0, 0x0d, 0x12, 0x34}};
        const UINT value = 0x600df00d;
        line("SetPrivateData", "%s", code(s1->SetPrivateData(note, sizeof value, &value)));
        UINT got = 0, size = sizeof got;
        hr = s1->GetPrivateData(note, &size, &got);
        line("GetPrivateData", "%s: %u bytes, the value set %s", code(hr), size, yes(got == value));
        const GUID other = {0x7c1f2f3b, 0x55aa, 0x4b0e, {0x91, 0x13, 0x60, 0x0d, 0xf0, 0x0d, 0x12, 0x34}};
        size = sizeof got;
        line("GetPrivateData of a note never set", "%s", code(s1->GetPrivateData(other, &size, &got)));
    }

    // ---- The buffers
    {
        if (d3d12) {
            ComPtr<ID3D12Resource> b;
            hr = s1->GetBuffer(0, IID_PPV_ARGS(&b));
            const D3D12_RESOURCE_DESC rd = b ? b->GetDesc() : D3D12_RESOURCE_DESC{};
            line("GetBuffer 0", "%s: %llux%u format %u", code(hr), static_cast<unsigned long long>(rd.Width), rd.Height, unsigned(rd.Format));
            ComPtr<ID3D12Resource> last;
            line("GetBuffer of the last buffer", "%s", code(s1->GetBuffer(d.BufferCount - 1, IID_PPV_ARGS(&last))));
            ComPtr<ID3D12Resource> none;
            line("GetBuffer past the last buffer", "%s", code(s1->GetBuffer(d.BufferCount, IID_PPV_ARGS(&none))));
            ComPtr<ID3D11Texture2D> wrong;
            line("GetBuffer as another library's texture", "%s", code(s1->GetBuffer(0, IID_PPV_ARGS(&wrong))));
        } else {
            ComPtr<ID3D11Texture2D> b;
            hr = s1->GetBuffer(0, IID_PPV_ARGS(&b));
            D3D11_TEXTURE2D_DESC td{};
            if (b) b->GetDesc(&td);
            line("GetBuffer 0", "%s: %ux%u format %u", code(hr), td.Width, td.Height, unsigned(td.Format));
            ComPtr<IDXGISurface> surface;
            line("GetBuffer 0 as a surface", "%s", code(s1->GetBuffer(0, IID_PPV_ARGS(&surface))));
            ComPtr<ID3D11Texture2D> none;
            line("GetBuffer past the last buffer", "%s", code(s1->GetBuffer(d.BufferCount, IID_PPV_ARGS(&none))));
            ComPtr<ID3D12Resource> wrong;
            line("GetBuffer as another library's texture", "%s", code(s1->GetBuffer(0, IID_PPV_ARGS(&wrong))));
        }
        line("GetBuffer with no place for the answer", "%s", code(s1->GetBuffer(0, __uuidof(IUnknown), nullptr)));
    }

    // ---- Presents
    HANDLE latencyObject = waitable ? s2->GetFrameLatencyWaitableObject() : nullptr;
    {
        UINT before = 0;
        hr = s0->GetLastPresentCount(&before);
        line("GetLastPresentCount", "%s", code(hr));
        std::string indices, results;
        bool byOne = true;
        for (int k = 0; k < 7; ++k) {
            pump();
            if (latencyObject) WaitForSingleObjectEx(latencyObject, 1000, FALSE);
            indices += std::to_string(s3->GetCurrentBackBufferIndex()) + " ";
            hr = s1->Present(1, 0);
            if (hr != S_OK) results += std::string(code(hr)) + " ";
            UINT now = 0;
            s0->GetLastPresentCount(&now);
            byOne = byOne && now == before + 1;
            before = now;
        }
        line("Present, seven times", "%s", results.empty() ? "S_OK each time" : results.c_str());
        line("GetCurrentBackBufferIndex before each", "%s", indices.c_str());
        line("GetLastPresentCount grows by one a present", "%s", yes(byOne));
        const UINT index = s3->GetCurrentBackBufferIndex();
        hr = s1->Present(0, DXGI_PRESENT_TEST);
        UINT after = 0;
        s0->GetLastPresentCount(&after);
        line("Present as a test only", "%s, counted as a present %s, the buffer moved on %s", code(hr), yes(after != before), yes(s3->GetCurrentBackBufferIndex() != index));
        // (Not asked of a flip-sequential swapchain: that kind reads the rectangles it is told of, and
        // Windows' own then reads from nowhere and the program ends. Found in the build's first run.)
        if (!sequential) {
            DXGI_PRESENT_PARAMETERS parts{};
            parts.DirtyRectsCount = 1;
            line("Present1 with dirty rectangles announced and none given", "%s", code(s1->Present1(1, 0, &parts)));
        }
        s0->GetLastPresentCount(&before);
        const DXGI_PRESENT_PARAMETERS whole{};
        hr = s1->Present1(1, 0, &whole);
        s0->GetLastPresentCount(&after);
        line("Present1 of the whole picture", "%s, counted as a present %s", code(hr), yes(after == before + 1));
        // What reached the screen, in the same numbers as the presents counted: never ahead of them, and
        // not far behind once the screen has had time.
        Sleep(250);
        pump();
        DXGI_FRAME_STATISTICS st{};
        hr = s0->GetFrameStatistics(&st);
        UINT last = 0;
        s0->GetLastPresentCount(&last);
        if (hr == S_OK) line("GetFrameStatistics", "S_OK: shown is never ahead of presented %s, and at most three behind %s", yes(st.PresentCount <= last), yes(last - st.PresentCount <= 3));
        else line("GetFrameStatistics", "%s", code(hr));
        line("GetFrameStatistics with no place for the answer", "%s", code(s0->GetFrameStatistics(nullptr)));
    }

    // ---- Other sizes
    {
        UINT flags = d.Flags;
        {
            // With a buffer still held by the program: refused.
            ComPtr<IUnknown> held;
            if (d3d12) s1->GetBuffer(0, __uuidof(ID3D12Resource), reinterpret_cast<void**>(held.GetAddressOf()));
            else s1->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(held.GetAddressOf()));
            line("ResizeBuffers while the program holds a buffer", "%s", code(s1->ResizeBuffers(0, 800, 450, DXGI_FORMAT_UNKNOWN, flags)));
        }
        if (ctx) { ctx->ClearState(); ctx->Flush(); }
        hr = s1->ResizeBuffers(0, 800, 450, DXGI_FORMAT_UNKNOWN, flags);
        DXGI_SWAP_CHAIN_DESC1 g{};
        s1->GetDesc1(&g);
        line("ResizeBuffers to 800x450", "%s: now %ux%u, %u buffers, format %u, buffer index %u", code(hr), g.Width, g.Height, g.BufferCount, unsigned(g.Format), s3->GetCurrentBackBufferIndex());
        hr = s1->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, flags);
        s1->GetDesc1(&g);
        RECT client{};
        GetClientRect(hwnd, &client);
        line("ResizeBuffers to the window's own size", "%s: the window's size %s", code(hr), yes(g.Width == UINT(client.right) && g.Height == UINT(client.bottom)));
        line("ResizeBuffers to a depth format", "%s", code(s1->ResizeBuffers(0, 0, 0, DXGI_FORMAT_D32_FLOAT, flags)));
        line("ResizeBuffers to seventeen buffers", "%s", code(s1->ResizeBuffers(17, 0, 0, DXGI_FORMAT_UNKNOWN, flags)));
        s1->GetDesc1(&g);
        line("after the two that were refused", "%ux%u, %u buffers, format %u", g.Width, g.Height, g.BufferCount, unsigned(g.Format));
        if (d3d12) {
            const UINT nodes[3] = {0, 0, 0};
            IUnknown* queues[3] = {queue.Get(), queue.Get(), queue.Get()};
            hr = s3->ResizeBuffers1(3, width, height, DXGI_FORMAT_UNKNOWN, flags, nodes, queues);
            s1->GetDesc1(&g);
            line("ResizeBuffers1 with its own queue for every buffer", "%s: now %ux%u", code(hr), g.Width, g.Height);
        }
        hr = s1->Present(1, 0);
        line("Present after the resizes", "%s", code(hr));
    }
    if (latencyObject) CloseHandle(latencyObject);
    std::printf("END\n");
    return 0;
}
