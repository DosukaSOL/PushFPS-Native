// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// What the in-game menu shows and changes.
#pragma once
#include "../core/Settings.h"
#include "Overlay.h"

namespace pfn {

struct UiState {
    bool capturingKey = false;
    bool testTabSet = false;
    int action = -1;                  // a recording button pressed (rec::Recorder::Action)
};

namespace ui {

void applyStyle();
void drawNotice(const Settings& s, float seconds);
void drawToast(const char* text);
void drawRecording(const rec::Status& r);
void drawPerformance(const OverlayInfo& info, const Settings& s);
void drawMenu(const OverlayInfo& info, Settings& s, bool& changed, UiState& state, bool& open);
const char* keyName(int vk);

}  // namespace ui
}  // namespace pfn
