// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A mistake in how the interface is put together is Dear ImGui's to notice (its "recoverable errors": a
// cursor moved past what was drawn and left there, a Begin without its End). Out of the box it shows a red
// box over the interface. A person never gets that box: each mistake is handed to `said` instead, to be
// written into the log. In a test run the box stays, so that a picture shows it, and `said` writes the
// note the build fails on. (The first one was found in a picture of the app, a day after it was made.)
#pragma once
#include <imgui.h>
#include <imgui_internal.h>

namespace pfn::kit {

// For the context that is current. `said` is called for every error of every frame: it keeps count itself.
inline void ownErrors(ImGuiErrorCallback said, bool showBox) {
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigErrorRecoveryEnableTooltip = showBox;
    io.ConfigErrorRecoveryEnableAssert = false;      // a layout mistake never stops a game or the app
    ImGuiContext* g = ImGui::GetCurrentContext();
    g->ErrorCallback = said;
    g->ErrorCallbackUserData = nullptr;
}

// Whether `msg` is new: each message once, eight at most (a mistake repeats every frame).
inline bool newError(const char* msg) {
    static char seen[8][160];
    static int count = 0;
    if (!msg) return false;
    for (int k = 0; k < count; ++k)
        if (std::strncmp(seen[k], msg, sizeof seen[k] - 1) == 0) return false;
    if (count >= 8) return false;
    std::snprintf(seen[count++], sizeof seen[0], "%s", msg);
    return true;
}

}  // namespace pfn::kit
