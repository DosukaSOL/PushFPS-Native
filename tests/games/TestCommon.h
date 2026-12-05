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

inline std::vector<unsigned char> frame(const Args& a, int k) {
    const pfn::fg::Image im = scene::draw(a.width, a.height, spec(), float(k));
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

}  // namespace testgame
