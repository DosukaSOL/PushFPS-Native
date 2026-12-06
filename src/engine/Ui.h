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
    int testFolded = -1;             // tests: which cards are folded (-1: as the settings say)
    int action = -1;                  // a recording button pressed (rec::Recorder::Action)
    int scrollTo = -1;                // a card asked for by the list at the left: it opens and comes to the top
    int current = 0;                  // the card at the top of the page
    int lastMultiplier = 2;           // what the frame generation switch goes back to
    bool fineTune = false;            // AI picture enhancement's fine-tuning rows are shown
    bool recordAdvanced = false;      // the recording's files-and-encoder rows are shown
    int sheet = 0;                    // the settings shown before something starts: 0 none, 1 a comparison clip, 2 a recording
    bool sheetShown = false;
    bool sheetOnly = false;           // the sheet came up by its key with the menu closed: the menu is not drawn behind it
    bool closeSheet = false;          // Esc: the sheet goes (and with it the menu, when the sheet came alone)
};

namespace ui {

// The style for this frame: the menu's own size setting and the factor for the game's resolution.
void applyStyle(float menuScale, float dpi);
// The menu was closed: nothing of a sheet or a key being chosen is left over.
void closed(UiState& state);
void drawNotice(const Settings& s, float seconds);
void drawToast(const char* text);
void drawRecording(const rec::Status& r);
void drawPerformance(const OverlayInfo& info, const Settings& s);
void drawMenu(const OverlayInfo& info, Settings& s, bool& changed, UiState& state, bool& open);
const char* keyName(int vk);

}  // namespace ui
}  // namespace pfn
