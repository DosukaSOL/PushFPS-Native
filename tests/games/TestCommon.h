// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// What both test games share: a window, the arguments, and the frames (tests/unit/Scene.h, drawn on
// the CPU and stored as 8-bit RGBA, so tests/integration/CheckFrames.cpp can draw the same frames).
#pragma once
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <algorithm>
#include <cmath>
#include <vector>

#include "../unit/Scene.h"

namespace testgame {

struct Args {
    int frames = 60;
    int width = 320, height = 184;
    bool warp = true;
    bool bgra = false;
    bool waitable = false;
    int sync = 1;
    bool resize = true;          // ResizeBuffers half way, to the window's size, as a game does after alt-tab
    bool pretty = false;         // a calm landscape for screenshots instead of the test scene
    int depth = 0;               // Direct3D 11: also a depth buffer with the scene's depth, 1 standard (near 0), 2 reversed (near 1)
    std::string lateModule;      // Direct3D 11: a DLL loaded at the tenth frame, as some anti-cheats are loaded long after the start
    double seconds = 0;          // Direct3D 11: frames are shown for at least this long (after the --frames it asks for)
    bool expectLost = false;     // the test has PushFPS Native act out a lost graphics device: the game must be told (and then ends well)
    bool stress = false;         // Direct3D 11: a resize to another size every third frame, the window minimised and restored in between
    int parts = 0;               // Present1 with only parts of the picture: 1 dirty rectangles, 2 dirty rectangles and a scroll
    bool resizeMayFail = false;  // a ResizeBuffers that fails is not the end: the game goes on with the buffers it had, as a careful game does
    bool resizeAgain = false;    // told that its device is gone right after a failed resize, the game asks for the resize once more
};

inline Args parse(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        const std::string s = argv[i];
        if (s == "--frames" && i + 1 < argc) a.frames = std::atoi(argv[++i]);
        else if (s == "--size" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &a.width, &a.height);
        else if (s == "--hardware") a.warp = false;
        else if (s == "--bgra") a.bgra = true;
        else if (s == "--waitable") a.waitable = true;
        else if (s == "--sync" && i + 1 < argc) a.sync = std::atoi(argv[++i]);
        else if (s == "--no-resize") a.resize = false;
        else if (s == "--pretty") a.pretty = true;
        else if (s == "--depth") a.depth = 1;
        else if (s == "--depth-reversed") a.depth = 2;
        else if (s == "--late-module" && i + 1 < argc) a.lateModule = argv[++i];
        else if (s == "--seconds" && i + 1 < argc) a.seconds = std::atof(argv[++i]);
        else if (s == "--expect-lost") a.expectLost = true;
        else if (s == "--stress") a.stress = true;
        else if (s == "--dirty") a.parts = 1;
        else if (s == "--scroll") a.parts = 2;
        else if (s == "--resize-may-fail") a.resizeMayFail = true;
        else if (s == "--resize-again") a.resizeMayFail = a.resizeAgain = true;
    }
    return a;
}

// The scene the integration test expects: a pan, an object with its own motion, and a HUD.
inline scene::Spec spec() {
    scene::Spec s;
    s.panX = 9;
    s.panY = 3.3f;
    s.object = true;
    s.objX = 60;
    s.objY = 50;
    s.objVx = 7;
    s.objVy = 2;
    s.objW = 70;
    s.objH = 50;
    s.hud = true;
    return s;
}

// A night landscape: sky, moon, two ranges of hills moving at different speeds, a lake. Only for the
// screenshots of the menu; the frame checks use the test scene above.
inline pfn::fg::Image landscape(int w, int h, float t) {
    pfn::fg::Image im;
    im.w = w;
    im.h = h;
    im.rgb.resize(size_t(w) * h * 3);
    auto ridge = [](float x, float a, float b, float c) { return std::sin(x * a) * 0.5f + std::sin(x * b + 1.7f) * 0.3f + std::sin(x * c + 0.4f) * 0.2f; };
    const float horizon = 0.62f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float u = (float(x) + 0.5f) / float(w), v = (float(y) + 0.5f) / float(h);
            float c[3];
            const float sky = std::min(std::max(v / horizon, 0.0f), 1.0f);
            c[0] = 0.04f + 0.10f * sky * sky;
            c[1] = 0.07f + 0.30f * sky * sky;
            c[2] = 0.14f + 0.34f * sky * sky;
            const float dx = (u - 0.68f) * float(w) / float(h), dy = v - 0.50f;
            const float sun = std::sqrt(dx * dx + dy * dy);
            const float glow = std::exp(-sun * 7.0f) * 0.35f;
            c[0] += glow * 0.8f; c[1] += glow * 0.95f; c[2] += glow;
            if (sun < 0.06f) { c[0] = 0.92f; c[1] = 0.95f; c[2] = 0.97f; }
            const float farTop = horizon - 0.10f - 0.06f * ridge(u * 6.0f + t * 0.004f, 1.0f, 2.3f, 5.1f);
            if (v > farTop) { c[0] = 0.10f; c[1] = 0.19f; c[2] = 0.27f; }
            const float nearTop = horizon - 0.02f - 0.08f * ridge(u * 4.0f + t * 0.012f, 1.3f, 3.1f, 7.7f);
            if (v > nearTop) { c[0] = 0.05f; c[1] = 0.08f; c[2] = 0.11f; }
            if (v > horizon + 0.06f) {
                const float r = 1.0f - (v - horizon - 0.06f) * 1.6f;
                c[0] = 0.05f + 0.10f * r * r; c[1] = 0.08f + 0.26f * r * r; c[2] = 0.13f + 0.30f * r * r;
                const float ripple = std::sin((u * 40.0f + t * 0.05f) + v * 300.0f) * 0.02f;
                c[0] += ripple; c[1] += ripple; c[2] += ripple;
            }
            for (int k = 0; k < 3; ++k) im.rgb[(size_t(y) * w + x) * 3 + k] = std::min(std::max(c[k], 0.0f), 1.0f);
        }
    return im;
}

// Frame k's depth as the test game writes it into its depth buffer: the scene's nearness turned into
// the convention asked for (standard: near 0, far 1; reversed: near 1).
inline std::vector<float> depthValues(const Args& a, int k) {
    const pfn::fg::Plane n = scene::depth(a.width, a.height, spec(), float(k));
    std::vector<float> d(n.v.size());
    for (size_t p = 0; p < d.size(); ++p) d[p] = a.depth == 2 ? n.v[p] : 1.0f - n.v[p];
    return d;
}

// What the game draws for frame k, whole.
inline std::vector<unsigned char> drawn(const Args& a, int k) {
    const pfn::fg::Image im = a.pretty ? landscape(a.width, a.height, float(k)) : scene::draw(a.width, a.height, spec(), float(k));
    std::vector<unsigned char> px(size_t(a.width) * a.height * 4);
    for (size_t p = 0; p < size_t(a.width) * a.height; ++p) {
        for (int c = 0; c < 3; ++c) {
            const float v = std::min(std::max(im.rgb[p * 3 + c], 0.0f), 1.0f);
            px[p * 4 + (a.bgra ? 2 - c : c)] = (unsigned char)(v * 255.0f + 0.5f);
        }
        px[p * 4 + 3] = 255;
    }
    return px;
}

inline std::vector<unsigned char> frame(const Args& a, int k) { return drawn(a, k); }

// --dirty and --scroll: from the second frame on the game draws only parts of its picture and presents them
// with Present1. Frame k's parts: a band across the picture and a box, both wandering; with --scroll also
// the middle of the frame before, moved by a few pixels.
struct Parts {
    RECT dirty[2];
    UINT dirtyCount = 0;
    bool scroll = false;
    RECT scrollRect{};
    POINT offset{};
};
inline Parts partsFor(const Args& a, int k) {
    Parts p;
    if (!a.parts || k <= 0) return p;
    const LONG w = a.width, h = a.height;
    const LONG bandTop = LONG(k * 23) % (h - 40), boxLeft = LONG(k * 31) % (w - 64), boxTop = LONG(k * 17) % (h - 48);
    p.dirty[0] = RECT{0, bandTop, w, bandTop + 40};
    p.dirty[1] = RECT{boxLeft, boxTop, boxLeft + 64, boxTop + 48};
    p.dirtyCount = 2;
    // The scroll from the third frame on: the second is the first present of parts, which starts the keeping
    // of the frame shown that a scroll needs (Direct3D 11 has it exactly from the present after).
    if (a.parts == 2 && k >= 2) {
        p.scroll = true;
        p.scrollRect = RECT{16, 16, w - 16, h - 16};
        p.offset = POINT{(k % 2) ? 8 : -6, (k % 3) ? -4 : 6};
    }
    return p;
}

// The frames such a game shows, one after the other: what Windows shows for a present of parts is the frame
// before, its scrolled part moved, with the dirty rectangles as the game drew them over it. (Without --dirty
// or --scroll every frame is the frame drawn.)
struct Shown {
    std::vector<unsigned char> px;
    void next(const Args& a, int k) {
        const std::vector<unsigned char> full = drawn(a, k);
        const Parts p = partsFor(a, k);
        if (!p.dirtyCount || px.size() != full.size()) {
            px = full;
            return;
        }
        const LONG w = a.width, h = a.height;
        const std::vector<unsigned char> before = px;
        if (p.scroll) {
            const LONG left = std::max(p.scrollRect.left, std::max<LONG>(0, p.offset.x)), top = std::max(p.scrollRect.top, std::max<LONG>(0, p.offset.y));
            const LONG right = std::min(p.scrollRect.right, std::min(w, w + p.offset.x)), bottom = std::min(p.scrollRect.bottom, std::min(h, h + p.offset.y));
            for (LONG y = top; y < bottom; ++y)
                for (LONG x = left; x < right; ++x) std::memcpy(&px[(size_t(y) * w + x) * 4], &before[(size_t(y - p.offset.y) * w + (x - p.offset.x)) * 4], 4);
        }
        for (UINT i = 0; i < p.dirtyCount; ++i)
            for (LONG y = p.dirty[i].top; y < p.dirty[i].bottom; ++y)
                std::memcpy(&px[(size_t(y) * w + p.dirty[i].left) * 4], &full[(size_t(y) * w + p.dirty[i].left) * 4], size_t(p.dirty[i].right - p.dirty[i].left) * 4);
    }
};

inline LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, m, w, l);
}

inline HWND window(const Args& a, const wchar_t* title) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PushFPSNativeTestGame";
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    RegisterClassW(&wc);
    RECT r{0, 0, a.width, a.height};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND h = CreateWindowW(wc.lpszClassName, title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, r.right - r.left, r.bottom - r.top, nullptr, nullptr,
                           wc.hInstance, nullptr);
    return h;
}

inline void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

inline int fail(const char* what, long hr) {
    std::printf("FAIL %s (0x%08lx)\n", what, (unsigned long)hr);
    return 1;
}

// --expect-lost: the game was told by its own present call that its device is gone, which is what the
// test asked for. Showing every frame without ever being told is the failure.
inline int toldLost(int frame, long code) {
    std::printf("OK the game was told that its device is gone, at frame %d (0x%08lx)\n", frame, (unsigned long)code);
    return 0;
}

inline int neverTold() {
    std::printf("FAIL the game was never told that its device is gone\n");
    return 1;
}

}  // namespace testgame
