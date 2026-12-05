// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Input.h"

#include <mutex>

#include "../core/Log.h"
#include "../hooks/Hooks.h"

namespace pfn::input {
namespace {

std::mutex g_mutex;
HWND g_hwnd = nullptr;
WNDPROC g_previous = nullptr;
int g_users = 0;                     // swapchains on the window (a game may make a second one for a while)
int g_wheel = 0;
std::vector<unsigned> g_chars;

bool blocked(UINT m, WPARAM w) {
    switch (m) {
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK: case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK: case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: case WM_DEADCHAR: case WM_UNICHAR:
    case WM_INPUT: case WM_SETCURSOR:
        return true;
    case WM_SYSKEYDOWN: case WM_SYSKEYUP: case WM_SYSCHAR:
        return w != VK_F4;            // Alt+F4 still closes the game
    default:
        return false;
    }
}

LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC previous;
    bool swallow = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        previous = g_previous;
        if (hooks::g_menuOpen.load(std::memory_order_relaxed) && h == g_hwnd && blocked(m, w)) {
            swallow = true;
            if (m == WM_MOUSEWHEEL) g_wheel += GET_WHEEL_DELTA_WPARAM(w);
            if (m == WM_CHAR && w >= 32 && g_chars.size() < 64) g_chars.push_back(unsigned(w));
        }
    }
    // Nothing below runs under the lock: Windows may call this procedure again from inside these calls.
    if (swallow) {
        if (m == WM_SETCURSOR) { SetCursor(nullptr); return TRUE; }    // the menu draws its own pointer
        if (m == WM_INPUT) return DefWindowProcW(h, m, w, l);            // Windows frees the packet
        return 0;
    }
    return previous ? CallWindowProcW(previous, h, m, w, l) : DefWindowProcW(h, m, w, l);
}

}  // namespace

bool attach(HWND hwnd) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_hwnd) {
        if (g_hwnd != hwnd) return false;
        ++g_users;
        return true;
    }
    SetLastError(0);
    const LONG_PTR previous = SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&proc));
    if (!previous && GetLastError() != 0) { PFN_LOG("input: the window could not be wrapped (%lu)", GetLastError()); return false; }
    g_previous = reinterpret_cast<WNDPROC>(previous);
    g_hwnd = hwnd;
    g_users = 1;
    return true;
}

void detach(HWND hwnd) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_hwnd != hwnd || --g_users > 0) return;
    // Put the game's own procedure back only when nobody wrapped the window after PushFPS Native;
    // otherwise this one stays in the chain and passes everything on (the module is never unloaded).
    if (GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&proc)) {
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_previous));
        g_previous = nullptr;
        g_hwnd = nullptr;
    }
}

void take(float& wheel, std::vector<unsigned>& chars) {
    std::lock_guard<std::mutex> lock(g_mutex);
    wheel = float(g_wheel) / float(WHEEL_DELTA);
    g_wheel = 0;
    chars.swap(g_chars);
    g_chars.clear();
}

}  // namespace pfn::input
