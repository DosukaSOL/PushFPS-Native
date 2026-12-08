// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The in-game menu, the performance readout and the start-up notice, drawn with Dear ImGui on
// PushFPS Native's own device into a texture of their own that the present pass lays over every
// frame shown (so the menu never goes through frame generation and never smears).
#pragma once
#include <d3d11_4.h>
#include <wrl/client.h>

#include <string>

#include "../core/Settings.h"
#include "../enhance/Enhancer.h"
#include "../record/Recorder.h"

struct ImGuiContext;

namespace pfn {

struct OverlayInfo {
    float gameFps = 0, shownFps = 0, fgMs = 0;
    int multiplier = 1;              // in use now
    bool fgRunning = false;
    bool adaptive = false;           // adaptive mode in use: `ratio` frames shown per game frame
    float ratio = 0;
    bool depth = false;              // the game's depth buffer is used for this pair
    float evenWaitMs = -1;           // Even frame timing: how long a pair's first frame waits after its arrival; -1 not in use
    rec::Status record;              // recording, replay and comparison clips
    enhance::Status enhance;         // AI picture enhancement: running or why not, its cost
    const char* fgWhyNot = "";
    bool displayHdr = false;
    float displayPeak = 0;
    float refreshHz = 0;
    bool gameHdr = false;
    const char* api = "";
    const char* format = "";
    unsigned width = 0, height = 0;
    bool tearing = false;
    bool fullscreen = false;
    bool testMenu = false;           // tests: menu open from the first frame
    int testTab = -1;                // tests: the tab it opens on
    const float* frameTimes = nullptr;   // the last frames shown, milliseconds apart, oldest first
    int frameTimeCount = 0;
};

class Overlay {
public:
    bool init(ID3D11Device* device, ID3D11DeviceContext* ctx, HWND hwnd, std::string& why);
    ~Overlay();
    bool resize(UINT w, UINT h);
    // Reads the menu key and the pointer, builds this frame's windows and draws them into the overlay
    // texture. Returns whether anything is to be laid over the frame. `settings` may be changed by the
    // menu (then `changed` is set).
    bool frame(const OverlayInfo& info, Settings& settings, bool& changed);
    ID3D11ShaderResourceView* srv() const { return srv_.Get(); }
    bool menuOpen() const { return menuOpen_; }
    // A recording action asked for by its key or the menu since the last call (rec::Recorder::Action), or -1.
    int takeAction() {
        const int a = action_;
        action_ = -1;
        return a;
    }
    void toast(const std::string& text, unsigned ms = 2500);

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    void pollInput(const Settings& s);
    Com<ID3D11Device> device_;
    Com<ID3D11DeviceContext> ctx_;
    Com<ID3D11Texture2D> tex_;
    Com<ID3D11RenderTargetView> rtv_;
    Com<ID3D11ShaderResourceView> srv_;
    ImGuiContext* imgui_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT w_ = 0, h_ = 0;
    bool menuOpen_ = false;
    bool shutOffTold_ = false;
    bool keyWasDown_ = false;
    bool escWasDown_ = false;
    unsigned long long startTick_ = 0;
    unsigned long long lastTick_ = 0;
    bool keysDown_[256] = {};
    bool toggleWasDown_ = false;
    int lastMultiplier_ = 2;
    unsigned long long toastUntil_ = 0;
    char toast_[160] = {};
    int action_ = -1;
    bool actionKeyDown_[4] = {};
    struct UiState* ui_ = nullptr;
};

}  // namespace pfn
