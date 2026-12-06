// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The badges of a comparison clip ("Original · 45 FPS", "PushFPS Native · 120 FPS"), drawn once a
// clip on the processor: straight-alpha RGBA, `height` pixels high.
#pragma once
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace pfn::rec {

struct Badge {
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;
};
Badge paintBadge(const std::wstring& text, int height, bool accent);

}  // namespace pfn::rec
