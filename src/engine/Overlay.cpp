// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Overlay.h"

#include "../core/Session.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <mutex>
#include <vector>

#include "../core/Log.h"
#include "../hooks/Hooks.h"
#include "Input.h"
#include "../ui/UiErrors.h"
#include "Ui.h"

namespace pfn {
namespace {

// Dear ImGui keeps its current context in one variable of this module: two swapchains in one game
// (rare: launchers, editors) take turns.
std::mutex g_imguiMutex;

struct KeyMap { int vk; ImGuiKey key; };
const KeyMap kKeys[] = {
    {VK_TAB, ImGuiKey_Tab}, {VK_LEFT, ImGuiKey_LeftArrow}, {VK_RIGHT, ImGuiKey_RightArrow}, {VK_UP, ImGuiKey_UpArrow},
    {VK_DOWN, ImGuiKey_DownArrow}, {VK_PRIOR, ImGuiKey_PageUp}, {VK_NEXT, ImGuiKey_PageDown}, {VK_HOME, ImGuiKey_Home},
    {VK_END, ImGuiKey_End}, {VK_DELETE, ImGuiKey_Delete}, {VK_BACK, ImGuiKey_Backspace}, {VK_RETURN, ImGuiKey_Enter},
    {VK_SPACE, ImGuiKey_Space}, {VK_LCONTROL, ImGuiKey_LeftCtrl}, {VK_RCONTROL, ImGuiKey_RightCtrl},
    {VK_LSHIFT, ImGuiKey_LeftShift}, {VK_RSHIFT, ImGuiKey_RightShift}, {VK_LMENU, ImGuiKey_LeftAlt}, {VK_RMENU, ImGuiKey_RightAlt},
    {'A', ImGuiKey_A}, {'C', ImGuiKey_C}, {'V', ImGuiKey_V}, {'X', ImGuiKey_X}, {'Z', ImGuiKey_Z},
};

bool down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool isForeground(HWND hwnd) {
    HWND fg = GetForegroundWindow();
    return fg && (fg == hwnd || GetAncestor(fg, GA_ROOT) == GetAncestor(hwnd, GA_ROOT));
}

}  // namespace

bool Overlay::init(ID3D11Device* device, ID3D11DeviceContext* ctx, HWND hwnd, std::string& why) {
    device_ = device;
    ctx_ = ctx;
    hwnd_ = hwnd;
    std::lock_guard<std::mutex> lock(g_imguiMutex);
    imgui_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(imgui_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;            // nothing is written into the game's folder
    io.LogFilename = nullptr;
    // A mistake in the menu's own drawing goes to the game's log, never as ImGui's red box over a game
    // (src/ui/UiErrors.h); the build looks for the line in the logs of the runs it photographs.
    kit::ownErrors([](ImGuiContext*, void*, const char* msg) {
        if (kit::newError(msg)) PFN_LOG("interface: a mistake in the menu's own drawing: %s", msg);
    }, GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_DIR", nullptr, 0) > 0);
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    wchar_t windows[MAX_PATH] = {};
    if (GetWindowsDirectoryW(windows, MAX_PATH)) {
        char path[MAX_PATH * 3] = {};
        WideCharToMultiByte(CP_UTF8, 0, (std::wstring(windows) + L"\\Fonts\\segoeui.ttf").c_str(), -1, path, sizeof path, nullptr, nullptr);
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
            io.Fonts->AddFontFromFileTTF(path, 17.0f);
            // The titles' heavier face, when Windows has it (the second font: src/ui/Kit.h).
            char heavy[MAX_PATH * 3] = {};
            WideCharToMultiByte(CP_UTF8, 0, (std::wstring(windows) + L"\\Fonts\\seguisb.ttf").c_str(), -1, heavy, sizeof heavy, nullptr, nullptr);
            if (GetFileAttributesA(heavy) != INVALID_FILE_ATTRIBUTES) io.Fonts->AddFontFromFileTTF(heavy, 17.0f);
        }
    }
    ui::applyStyle(1.0f, 1.0f);
    if (!ImGui_ImplDX11_Init(device, ctx)) { why = "Dear ImGui"; return false; }
    ui_ = new UiState();
    startTick_ = lastTick_ = GetTickCount64();
    input::attach(hwnd);
    hooks::hookInput();
    return true;
}

Overlay::~Overlay() {
    hooks::g_menuOpen.store(false);
    input::detach(hwnd_);
    std::lock_guard<std::mutex> lock(g_imguiMutex);
    if (imgui_) {
        ImGui::SetCurrentContext(imgui_);
        ImGui_ImplDX11_Shutdown();
        ImGui::DestroyContext(imgui_);
    }
    delete ui_;
}

bool Overlay::resize(UINT w, UINT h) {
    tex_.Reset();
    rtv_.Reset();
    srv_.Reset();
    w_ = w;
    h_ = h;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    return SUCCEEDED(device_->CreateTexture2D(&d, nullptr, &tex_)) && SUCCEEDED(device_->CreateRenderTargetView(tex_.Get(), nullptr, &rtv_)) &&
           SUCCEEDED(device_->CreateShaderResourceView(tex_.Get(), nullptr, &srv_));
}

void Overlay::toast(const std::string& text, unsigned ms) {
    if (text.empty()) return;
    std::snprintf(toast_, sizeof toast_, "%s", text.c_str());
    toastUntil_ = GetTickCount64() + ms;
}

void Overlay::pollInput(const Settings& s) {
    const bool fg = isForeground(hwnd_);
    const bool combo = fg && down(s.menuKey) && down(VK_CONTROL) == s.menuCtrl && down(VK_SHIFT) == s.menuShift && down(VK_MENU) == s.menuAlt;
    if (combo && !keyWasDown_ && !ui_->capturingKey) {
        // With a sheet up alone (it came by its key), the menu key brings the menu itself.
        if (menuOpen_ && ui_->sheetOnly) {
            ui::closed(*ui_);
        } else {
            menuOpen_ = !menuOpen_;
            hooks::g_menuOpen.store(menuOpen_);
            if (menuOpen_) ClipCursor(nullptr);
            else ui::closed(*ui_);
            PFN_LOG("menu %s", menuOpen_ ? "opened" : "closed");
        }
    }
    keyWasDown_ = combo;
    const bool esc = fg && down(VK_ESCAPE);
    if (menuOpen_ && esc && !escWasDown_ && !ui_->capturingKey) {
        // Esc closes what is on top: a sheet first, then the menu.
        if (ui_->sheet != 0) ui_->closeSheet = true;
        else { menuOpen_ = false; hooks::g_menuOpen.store(false); ui::closed(*ui_); }
    }
    escWasDown_ = esc;
}

bool Overlay::frame(const OverlayInfo& info, Settings& settings, bool& changed) {
    changed = false;
    // Shut off (an anti-cheat was loaded into the game): the menu closes and no key opens it again; one
    // line says why, for a few seconds, and after that nothing of PushFPS Native's is drawn.
    const bool off = session::shutOff.load();
    if (off) {
        if (menuOpen_) { menuOpen_ = false; hooks::g_menuOpen.store(false); }
        if (!shutOffTold_) {
            shutOffTold_ = true;
            toast("PushFPS Native has switched itself off: an anti-cheat was loaded.", 10000);
        }
        if (GetTickCount64() >= toastUntil_) return false;
    } else {
        if (info.testMenu && !menuOpen_ && GetTickCount64() - startTick_ < 1000) { menuOpen_ = true; hooks::g_menuOpen.store(true); }
        pollInput(settings);
    }
    const unsigned long long now = GetTickCount64();
    // The quick key: the menu's modifiers with G switch frame generation off and back on.
    {
        const bool fg = isForeground(hwnd_);
        const bool combo = !off && fg && down('G') && down(VK_CONTROL) == settings.menuCtrl && down(VK_SHIFT) == settings.menuShift &&
                           down(VK_MENU) == settings.menuAlt && (settings.menuCtrl || settings.menuShift || settings.menuAlt) && !ui_->capturingKey;
        if (combo && !toggleWasDown_) {
            if (settings.fgMultiplier > 1) { lastMultiplier_ = settings.fgMultiplier; settings.fgMultiplier = 1; }
            else settings.fgMultiplier = lastMultiplier_ > 1 ? lastMultiplier_ : 2;
            changed = true;
            if (settings.fgMultiplier > 1) std::snprintf(toast_, sizeof toast_, "Frame generation %dX", settings.fgMultiplier);
            else std::snprintf(toast_, sizeof toast_, "Frame generation off");
            toastUntil_ = now + 1500;
        }
        toggleWasDown_ = combo;
    }
    // The recording keys: the menu's modifiers with R (record), S (save the replay), C (comparison clip)
    // and M (marker), as the G above.
    {
        const bool fg = isForeground(hwnd_);
        const bool mods = !off && fg && down(VK_CONTROL) == settings.menuCtrl && down(VK_SHIFT) == settings.menuShift && down(VK_MENU) == settings.menuAlt &&
                          (settings.menuCtrl || settings.menuShift || settings.menuAlt) && !ui_->capturingKey;
        const int keys[4] = {'R', 'S', 'C', 'M'};
        for (int k = 0; k < 4; ++k) {
            const bool d = mods && down(keys[k]);
            if (d && !actionKeyDown_[k]) {
                // The comparison key shows the clip's settings first (unless that was switched off, or a clip
                // is running: then it stops it). With the menu closed the settings come up alone.
                if (k == int(rec::Recorder::Action::ToggleCompare) && settings.compareAsk && !info.record.comparing && info.record.available) {
                    if (ui_->sheet == 0) {
                        ui_->sheet = 1;
                        if (!menuOpen_) {
                            ui_->sheetOnly = true;
                            menuOpen_ = true;
                            hooks::g_menuOpen.store(true);
                            ClipCursor(nullptr);
                        }
                    }
                } else {
                    action_ = k;
                }
            }
            actionKeyDown_[k] = d;
        }
        if (ui_->action >= 0) {
            action_ = ui_->action;
            ui_->action = -1;
        }
    }
    const bool recIndicator = info.record.recording || info.record.comparing;
    // The start-up notice is always shown where the game runs on the player's own word.
    const bool notice = !off && (settings.startupNotice || session::onlineToo.load() || session::unchecked.load()) && now - startTick_ < 9000;
    const bool toast = now < toastUntil_;
    if (!menuOpen_ && !settings.perfOverlay && !notice && !toast && !recIndicator) { lastTick_ = now; return false; }
    if (!rtv_) return false;

    std::lock_guard<std::mutex> lock(g_imguiMutex);
    ImGui::SetCurrentContext(imgui_);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(float(w_), float(h_));
    io.DeltaTime = std::max(float(now - lastTick_) / 1000.0f, 1.0f / 1000.0f);
    lastTick_ = now;
    io.MouseDrawCursor = menuOpen_;
    // The menu grows with the game's picture (a 4K game gets a menu twice the size of a 1080p one's), and
    // the player's own size setting is on top of that.
    ui::applyStyle(settings.menuScale, std::clamp(float(h_) / 1080.0f, 0.8f, 2.5f));
    float wheel = 0;
    std::vector<unsigned> chars;
    input::take(wheel, chars);
    if (menuOpen_ && isForeground(hwnd_)) {
        POINT p{};
        RECT rc{};
        if (GetCursorPos(&p) && ScreenToClient(hwnd_, &p) && GetClientRect(hwnd_, &rc) && rc.right > 0 && rc.bottom > 0)
            io.AddMousePosEvent(float(p.x) * float(w_) / float(rc.right), float(p.y) * float(h_) / float(rc.bottom));
        const bool swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
        io.AddMouseButtonEvent(0, down(swap ? VK_RBUTTON : VK_LBUTTON));
        io.AddMouseButtonEvent(1, down(swap ? VK_LBUTTON : VK_RBUTTON));
        io.AddMouseButtonEvent(2, down(VK_MBUTTON));
        if (wheel != 0) io.AddMouseWheelEvent(0, wheel);
        for (unsigned c : chars) io.AddInputCharacter(c);
        for (const KeyMap& k : kKeys) {
            const bool d = down(k.vk);
            if (d != keysDown_[k.vk & 0xFF]) { io.AddKeyEvent(k.key, d); keysDown_[k.vk & 0xFF] = d; }
        }
        io.AddKeyEvent(ImGuiMod_Ctrl, down(VK_CONTROL));
        io.AddKeyEvent(ImGuiMod_Shift, down(VK_SHIFT));
        io.AddKeyEvent(ImGuiMod_Alt, down(VK_MENU));
    } else {
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        io.AddMouseButtonEvent(0, false);
    }

    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    if (notice && !menuOpen_) ui::drawNotice(settings, float(now - startTick_) / 1000.0f);
    if (toast) ui::drawToast(toast_);
    if (recIndicator) ui::drawRecording(info.record);
    if (settings.perfOverlay) ui::drawPerformance(info, settings);
    if (menuOpen_) {
        bool open = true;
        ui::drawMenu(info, settings, changed, *ui_, open);
        if (!open) {
            menuOpen_ = false;
            hooks::g_menuOpen.store(false);
            ui::closed(*ui_);
        }
    }
    if (ui_->capturingKey) {
        for (int vk = 0x08; vk <= 0xFE; ++vk) {
            if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_LBUTTON ||
                vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_ESCAPE)
                continue;
            if (down(vk)) {
                settings.menuKey = vk;
                settings.menuCtrl = down(VK_CONTROL);
                settings.menuShift = down(VK_SHIFT);
                settings.menuAlt = down(VK_MENU);
                ui_->capturingKey = false;
                keyWasDown_ = true;            // the key that was just pressed does not also close the menu
                changed = true;
                break;
            }
        }
        if (down(VK_ESCAPE)) { ui_->capturingKey = false; escWasDown_ = true; }
    }
    ImGui::Render();
    const float clear[4] = {0, 0, 0, 0};
    ctx_->ClearRenderTargetView(rtv_.Get(), clear);
    ID3D11RenderTargetView* rtv = rtv_.Get();
    ctx_->OMSetRenderTargets(1, &rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    ID3D11RenderTargetView* none = nullptr;
    ctx_->OMSetRenderTargets(1, &none, nullptr);
    return true;
}

}  // namespace pfn
