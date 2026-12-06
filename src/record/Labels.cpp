// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Labels.h"

#include <algorithm>
#include <cmath>

namespace pfn::rec {

// The text is drawn by Windows (GDI, Segoe UI Semibold, grey-scale smoothing) white on black, so its
// coverage is the red channel; the badge is a dark rounded pill with the text over it.
Badge paintBadge(const std::wstring& text, int height, bool accent) {
    Badge b;
    height = std::clamp(height, 16, 160);
    const int px = int(std::lround(height * 0.52)), pad = int(std::lround(height * 0.42)), dot = accent ? int(std::lround(height * 0.36)) : 0;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return b;
    HFONT font = CreateFontW(-px, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, L"Segoe UI Semibold");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SIZE ext{};
    GetTextExtentPoint32W(dc, text.c_str(), int(text.size()), &ext);
    const int w = (pad * 2 + dot + int(ext.cx) + 3) & ~3;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        HGDIOBJ oldBmp = SelectObject(dc, bmp);
        std::fill_n(static_cast<uint32_t*>(bits), size_t(w) * height, 0u);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        TextOutW(dc, pad + dot, (height - int(ext.cy)) / 2, text.c_str(), int(text.size()));
        GdiFlush();
        b.w = w;
        b.h = height;
        b.rgba.resize(size_t(w) * height * 4);
        const uint32_t* src = static_cast<const uint32_t*>(bits);
        const float r = height * 0.5f;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < w; ++x) {
                // The pill: inside a rectangle with half-circle ends, edges smoothed over a pixel.
                const float cx = std::clamp(float(x) + 0.5f, r, float(w) - r), cy = r;
                const float d = std::hypot(float(x) + 0.5f - cx, float(y) + 0.5f - cy);
                const float pill = std::clamp(r - d, 0.0f, 1.0f);
                const float cover = float(src[size_t(y) * w + x] >> 16 & 0xFF) / 255.0f;
                float red = 0.051f, green = 0.051f, blue = 0.063f, alpha = 0.80f * pill;
                if (accent) {
                    // A green dot before the text: PushFPS Native's side.
                    const float dd = std::hypot(float(x) + 0.5f - float(pad + dot / 3), float(y) + 0.5f - r);
                    const float g = std::clamp(dot * 0.28f - dd, 0.0f, 1.0f);
                    red += (0.537f - red) * g;
                    green += (0.961f - green) * g;
                    blue += (0.165f - blue) * g;
                    alpha = std::max(alpha, g);
                }
                red += (1.0f - red) * cover;
                green += (1.0f - green) * cover;
                blue += (1.0f - blue) * cover;
                alpha = std::max(alpha, cover);
                unsigned char* o = &b.rgba[(size_t(y) * w + x) * 4];
                o[0] = static_cast<unsigned char>(std::lround(red * 255));
                o[1] = static_cast<unsigned char>(std::lround(green * 255));
                o[2] = static_cast<unsigned char>(std::lround(blue * 255));
                o[3] = static_cast<unsigned char>(std::lround(alpha * 255));
            }
        SelectObject(dc, oldBmp);
    }
    if (bmp) DeleteObject(bmp);
    SelectObject(dc, oldFont);
    if (font) DeleteObject(font);
    DeleteDC(dc);
    return b;
}

}  // namespace pfn::rec
