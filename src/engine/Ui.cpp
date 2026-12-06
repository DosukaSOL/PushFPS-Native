// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Ui.h"

#include "../core/Session.h"

#include <windows.h>

#include <imgui.h>

#include <cstdarg>

#include <algorithm>
#include <cstdio>
#include <string>

namespace pfn::ui {
namespace {

const ImVec4 kGreen(0.553f, 0.949f, 0.216f, 1.0f);       // PushFPS green, #8df237
const ImVec4 kMuted(0.62f, 0.65f, 0.68f, 1.0f);
const ImVec4 kWarn(1.0f, 0.74f, 0.33f, 1.0f);

// A coloured line that wraps at the window's edge (a long one was cut off).
void wrapColored(const ImVec4& colour, const char* format, ...) {
    va_list args;
    va_start(args, format);
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    ImGui::TextWrappedV(format, args);
    ImGui::PopStyleColor();
    va_end(args);
}

void hint(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void help(const char* text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

void heading(const char* text) {
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, kGreen);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::Separator();
}

std::string comboText(const Settings& s) {
    std::string t;
    if (s.menuCtrl) t += "Ctrl+";
    if (s.menuShift) t += "Shift+";
    if (s.menuAlt) t += "Alt+";
    return t + keyName(s.menuKey);
}

void tabFrameGeneration(const OverlayInfo& info, Settings& s, bool& changed) {
    heading("Frame generation");
    const char* modes[] = {"Off", "2X  (one made frame between two of the game's)", "3X", "4X", "Adaptive  (a steady frame rate)"};
    int m = s.fgMultiplier <= 1 ? 0 : (s.fgMode == 1 ? 4 : s.fgMultiplier - 1);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##fg", &m, modes, 5)) {
        if (m == 4) { s.fgMode = 1; s.fgMultiplier = 4; }
        else if (m == 0) s.fgMultiplier = 1;
        else { s.fgMode = 0; s.fgMultiplier = m + 1; }
        changed = true;
    }
    if (info.fgRunning && info.adaptive)
        ImGui::Text("Game %.0f FPS, shown %.0f FPS (%.1f frames per game frame)", info.gameFps, info.shownFps, info.ratio);
    else if (info.fgRunning)
        ImGui::Text("Game %.0f FPS, shown %.0f FPS", info.gameFps, info.shownFps);
    else if (s.fgMultiplier > 1 && info.fgWhyNot[0])
        wrapColored(kWarn, "%s", info.fgWhyNot);
    hint("PushFPS Native works out how everything on screen moves between two of the game's frames and "
         "draws the frames in between. The game feels a little later than without it (about one of its own "
         "frames), so it suits games that already run at 40 FPS or more.");
    if (s.fgMultiplier > 1 && s.fgMode == 1) {
        int target = s.fgTarget;
        ImGui::SetNextItemWidth(-90);
        if (ImGui::SliderInt("##target", &target, 0, 360, target < 30 ? "Screen's refresh" : "%d FPS")) {
            s.fgTarget = target < 30 ? 0 : target;
            changed = true;
        }
        help("Adaptive: every frame shown is made for the moment it is shown, so a game at 45 FPS on a 120 Hz screen "
             "shows 120 even frames a second (2.7 per game frame) instead of 90 or uneven ones. Up to four frames per "
             "game frame; none when the game already reaches the target.");
    }

    heading("Quality");
    if (ImGui::Checkbox("Use the game's depth (Direct3D 11)", &s.useDepth)) changed = true;
    help("PushFPS Native finds the game's depth buffer and uses it where two motions explain a place equally well: "
         "what is nearer stays in front, and an edge uncovered between two frames is filled from the frame that saw "
         "it. Only for Direct3D 11 games that draw their scene at the screen's size.");
    if (s.useDepth && info.fgRunning) {
        if (info.depth) wrapColored(kMuted, "The game's depth is in use.");
        else wrapColored(kMuted, "No depth buffer found for this game (frames are made without it).");
    }
    const char* fast[] = {"Make frames anyway", "Repeat the nearest real frame", "Blend the two frames"};
    int fm = s.fastMotion;
    ImGui::SetNextItemWidth(-1);
    ImGui::TextUnformatted("Motion too fast to follow");
    if (ImGui::Combo("##fast", &fm, fast, 3)) { s.fastMotion = fm; changed = true; }
    help("A turn so fast that nothing matches between two frames (or a cut to another scene). \"Make frames anyway\" "
         "shows the newer frame in between, as before; repeating keeps every frame sharp, blending looks softer but "
         "steadier.");

    heading("Delay");
    if (ImGui::Checkbox("Lower delay", &s.lowLatency)) changed = true;
    help("The game starts its next frame only once the graphics card has finished the one before, so frames never "
         "queue up inside the game. Less delay between your input and the picture; the game's own frame rate can "
         "drop a little when the card is the bottleneck.");

    heading("Pacing");
    int p = s.pacing;
    if (ImGui::RadioButton("V-Sync, no tearing", p == 0)) { s.pacing = 0; changed = true; }
    help("Every frame waits for the screen's refresh. With 2X on a 120 Hz screen the game runs at up to 60 FPS "
         "and 120 frames a second are shown. Smooth on every screen.");
    if (ImGui::RadioButton("VRR or tearing (G-SYNC, FreeSync)", p == 1)) { s.pacing = 1; changed = true; }
    help("Frames are shown as soon as they are ready, spread evenly over the game's frame time. Use it with a "
         "variable refresh rate screen; without one, tearing lines can show.");
    if (s.pacing == 1 && !info.tearing) wrapColored(kWarn, "This PC or screen mode does not allow tearing; frames wait for the refresh.");
    {
        std::string quick;
        if (s.menuCtrl) quick += "Ctrl+";
        if (s.menuShift) quick += "Shift+";
        if (s.menuAlt) quick += "Alt+";
        if (!quick.empty()) wrapColored(kMuted, "%sG switches frame generation off and back on, to compare.", quick.c_str());
    }

    heading("HUD and still pixels");
    if (ImGui::Checkbox("Keep pixels that stand still real", &s.holdStill)) changed = true;
    help("A HUD, a crosshair or a map that has not changed for a few frames is shown exactly as the game drew it "
         "in the made frames, instead of being moved with the world behind it.");

    heading("Frame rate limit");
    int fps = s.fpsLimit;
    ImGui::SetNextItemWidth(-90);
    if (ImGui::SliderInt("##fps", &fps, 0, 240, fps == 0 ? "Off" : "%d FPS")) { s.fpsLimit = fps < 20 && fps > 0 ? 20 : fps; changed = true; }
    if (info.refreshHz > 0 && s.fgMultiplier > 1) {
        ImGui::SameLine();
        const int target = int(info.refreshHz / float(s.fgMultiplier) + 0.5f);
        char label[32];
        std::snprintf(label, sizeof label, "%d FPS", target);
        if (ImGui::Button(label)) { s.fpsLimit = target < 20 ? 20 : target; changed = true; }
        if (ImGui::BeginItemTooltip()) { ImGui::Text("The screen's refresh rate divided by %dX", s.fgMultiplier); ImGui::EndTooltip(); }
    }
    hint("Holds the game's own frame rate. With frame generation, a limit at the refresh rate divided by the "
         "multiplier gives the steadiest picture.");
}

// A percentage slider over a whole-number setting. `neutral`: the value that changes nothing (shown as such).
bool percent(const char* label, int& value, int low, int high, int neutral, const char* neutralText) {
    ImGui::SetNextItemWidth(-170);
    return ImGui::SliderInt(label, &value, low, high, value == neutral && neutralText ? neutralText : "%d %%", ImGuiSliderFlags_AlwaysClamp);
}

void tabEnhance(const OverlayInfo& info, Settings& s, bool& changed) {
    using enhance::Why;
    const enhance::Status& e = info.enhance;
    heading("AI picture enhancement");
    const bool never = e.why == Why::Not64Bit;
    if (never) ImGui::BeginDisabled();
    if (ImGui::Checkbox("Re-light the game's picture with a neural model", &s.enhance)) changed = true;
    if (never) ImGui::EndDisabled();
    if (never) {
        wrapColored(kWarn, "%s", enhance::text(e.why));
    } else if (s.enhance && e.why == Why::Ok) {
        wrapColored(kGreen, "Running: the model works at %ux%u (%s).", e.modelW, e.modelH,
                    e.runtime == enhance::Runtime::Original ? "NVIDIA's own file" : "the copy for RTX 20, 30 and 40");
        // What it costs, and where the time goes: the wait for the model's answer holds the model's own work
        // on the graphics card and its turn there behind the game's.
        if (e.modelMs > 0)
            wrapColored(e.ms > 4.0f ? kWarn : kMuted, "It adds %.1f ms to every frame: %.1f ms of that waiting for the model, whose own work takes %.1f ms.", e.ms, e.waitMs,
                        e.modelMs);
        else
            wrapColored(e.ms > 4.0f ? kWarn : kMuted, "It adds %.1f ms to every frame, %.1f ms of that waiting for the model.", e.ms, e.waitMs);
        if (e.modelH > 1080 && info.height > 1080)
            wrapColored(kWarn, "At this size the model does %.1f times the work of \"Up to 1080p\".", double(e.modelW) * double(e.modelH) / (1080.0 * 1080.0 * double(info.width) / double(info.height)));
    } else if (s.enhance && e.why == Why::Starting) {
        wrapColored(kMuted, "%s", enhance::text(e.why));
    } else if (s.enhance && e.why != Why::Off) {
        wrapColored(kWarn, "%s", enhance::text(e.why));
    }
    hint("A neural model goes over every frame the game makes: light, materials and skin come out closer to a "
         "filmed picture. The model is NVIDIA's and runs on RTX graphics cards. PushFPS Native brings no copy of it "
         "and downloads none: it uses the one an installed PushFPS has. It costs frame rate, most at high resolutions.");

    heading("Look");
    const int look = enhance::lookOf(s.look.tone, s.look.detail);
    for (int k = 0; k < enhance::kLookCount; ++k) {
        if (k) ImGui::SameLine();
        if (ImGui::RadioButton(enhance::kLooks[k].label, look == k)) {
            s.look.tone = enhance::kLooks[k].tone;
            s.look.detail = enhance::kLooks[k].detail;
            changed = true;
        }
    }
    if (percent("Tone", s.look.tone, 0, 100, -1, nullptr)) changed = true;
    help("How far the model may change light and contrast from place to place.");
    if (percent("Detail", s.look.detail, 0, 100, -1, nullptr)) changed = true;
    help("How far the model may change fine structure: surfaces, skin, edges.");

    heading("Model");
    const char* sizes[] = {"Up to 1080p (fastest)", "Up to 1440p", "The game's own size"};
    ImGui::SetNextItemWidth(-170);
    if (ImGui::Combo("Works at", &s.enhanceSize, sizes, 3)) changed = true;
    help("The size the model sees the picture at. Its change is then laid over the full-size picture along the picture's own "
         "edges, so the game stays as sharp as it was. Larger sizes cost much more.");
    if (e.runtime != enhance::Runtime::Original) {
        const char* models[] = {"Faster", "Fuller"};
        ImGui::SetNextItemWidth(-170);
        if (ImGui::Combo("Model", &s.enhanceModel, models, 2)) changed = true;
        help("On RTX 20, 30 and 40 the model's file holds two: a faster one and a fuller one. Changing it takes a moment.");
    }

    heading("Fine-tuning");
    if (percent("Strength", s.look.total, 0, 200, 100, "As the model made it")) changed = true;
    help("How much of the model's change is kept. 0 shows the game's own picture.");
    if (percent("Brightening", s.look.brighten, 0, 200, 100, "100 %")) changed = true;
    if (percent("Darkening", s.look.darken, 0, 200, 100, "100 %")) changed = true;
    if (percent("Colour", s.look.color, 0, 200, 100, "100 %")) changed = true;
    help("How far the model may change how strong colours are. Above 100 % small changes are strengthened and large ones held back.");
    if (percent("Shadows", s.look.shadows, 0, 200, 100, "100 %")) changed = true;
    if (percent("Midtones", s.look.midtones, 0, 200, 100, "100 %")) changed = true;
    if (percent("Highlights", s.look.highlights, 0, 200, 100, "100 %")) changed = true;
    help("How much of the change is kept in the dark, middle and bright parts of the picture.");
    if (percent("Hue", s.look.hue, 0, 200, 100, "100 %")) changed = true;
    help("How far the model may turn a colour towards another (0 keeps every hue the game's).");
    if (percent("Brightening limit", s.look.maxBrighten, 0, 100, 0, "None")) changed = true;
    if (percent("Darkening limit", s.look.maxDarken, 0, 100, 0, "None")) changed = true;
    help("The most any place may be brightened or darkened, as a share of the way from black to white. The limit is soft.");
    if (ImGui::Button("Reset fine-tuning")) {
        const int tone = s.look.tone, detail = s.look.detail;
        s.look = enhance::Controls{};
        s.look.tone = tone;
        s.look.detail = detail;
        changed = true;
    }
    if (ImGui::Checkbox("Split view: the left half as the game made it", &s.compare)) changed = true;
    help("For comparing while you tune. Only for this session.");
}

std::string clock(double seconds) {
    const int t = int(std::max(seconds, 0.0));
    char b[24];
    std::snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60);
    return b;
}

void tabRecording(const OverlayInfo& info, Settings& s, bool& changed, UiState& state) {
    const rec::Status& r = info.record;
    heading("Record");
    if (!r.available) {
        wrapColored(kWarn, "Recording is not available: %s", r.unavailable.c_str());
        return;
    }
    const std::string combo = comboText(s);
    const size_t plus = combo.rfind('+');
    const std::string mods = plus == std::string::npos ? std::string() : combo.substr(0, plus + 1);
    if (r.recording) {
        if (ImGui::Button(("Stop recording  " + clock(r.recordingSeconds)).c_str())) state.action = int(rec::Recorder::Action::ToggleRecording);
        ImGui::SameLine();
        if (ImGui::Button("Marker")) state.action = int(rec::Recorder::Action::Marker);
    } else if (ImGui::Button("Start recording")) {
        state.action = int(rec::Recorder::Action::ToggleRecording);
    }
    ImGui::SameLine();
    if (r.comparing) {
        std::string t = "Stop the clip  " + clock(r.compareSeconds);
        if (r.compareLength > 0) t += " / " + clock(r.compareLength);
        if (ImGui::Button(t.c_str())) state.action = int(rec::Recorder::Action::ToggleCompare);
    } else if (ImGui::Button("Comparison clip")) {
        state.action = int(rec::Recorder::Action::ToggleCompare);
    }
    if (s.replay) {
        ImGui::SameLine();
        if (ImGui::Button("Save the replay")) state.action = int(rec::Recorder::Action::SaveReplay);
    }
    if (mods.empty())
        wrapColored(kMuted, "The recording keys use the menu key's Ctrl, Shift or Alt: give it one in the Overlay tab.");
    else
        wrapColored(kMuted, "%sR records, %sS saves the replay, %sC makes a comparison clip, %sM sets a marker.", mods.c_str(), mods.c_str(), mods.c_str(),
                           mods.c_str());
    if (!r.lastSaved.empty()) wrapColored(kGreen, "Saved: %s", r.lastSaved.c_str());
    if (!r.note.empty()) wrapColored(kWarn, "%s", r.note.c_str());
    if (r.dropped > 0) wrapColored(kWarn, "%u frames were left out: the encoder could not keep up (a smaller size or frame rate helps).", r.dropped);
    hint("Videos go to your Videos folder, in PushFPS Native (the app can choose another). They show the game as you see it, "
         "made frames, sharpening and colour included, without this menu.");

    heading("Picture");
    const char* sizes[] = {"The game's own", "2160p (4K)", "1440p", "1080p", "720p"};
    const int sizeValues[] = {0, 2160, 1440, 1080, 720};
    int si = 0;
    for (int k = 0; k < 5; ++k)
        if (s.recordSize == sizeValues[k]) si = k;
    ImGui::SetNextItemWidth(220);
    if (ImGui::Combo("Size", &si, sizes, 5)) { s.recordSize = sizeValues[si]; changed = true; }
    int shape = s.recordTall ? 1 : 0;
    const char* shapes[] = {"Wide, as the game", "Tall 9:16 (TikTok, Shorts, Reels)"};
    ImGui::SetNextItemWidth(220);
    if (ImGui::Combo("Shape", &shape, shapes, 2)) { s.recordTall = shape == 1; changed = true; }
    if (s.recordTall) {
        int fill = s.recordFill ? 0 : 1;
        const char* fills[] = {"Fill (the middle of the picture)", "Fit (the whole picture, with bars)"};
        ImGui::SetNextItemWidth(220);
        if (ImGui::Combo("Tall picture", &fill, fills, 2)) { s.recordFill = fill == 0; changed = true; }
    }
    const char* qualities[] = {"Best", "High", "Smaller files"};
    ImGui::SetNextItemWidth(220);
    if (ImGui::Combo("Quality", &s.recordQuality, qualities, 3)) changed = true;
    const char* rates[] = {"30 FPS", "60 FPS", "120 FPS", "Every frame shown"};
    const int rateValues[] = {30, 60, 120, 0};
    int ri = 1;
    for (int k = 0; k < 4; ++k)
        if (s.recordFps == rateValues[k]) ri = k;
    ImGui::SetNextItemWidth(220);
    if (ImGui::Combo("Frame rate", &ri, rates, 4)) { s.recordFps = rateValues[ri]; changed = true; }
    if (ImGui::Checkbox("HEVC (smaller files, where the graphics card encodes it)", &s.recordHevc)) changed = true;

    heading("Sound");
    if (ImGui::Checkbox("The game's sound", &s.recordGameSound)) changed = true;
    help("Only what this game plays, never other programs. Needs Windows 10 version 2004 or newer.");
    if (ImGui::Checkbox("Microphone (a second sound track)", &s.recordMic)) changed = true;

    heading("Instant replay");
    if (ImGui::Checkbox("Keep the last moments, to save with a key", &s.replay)) changed = true;
    if (s.replay) {
        int secs = s.replaySeconds;
        ImGui::SetNextItemWidth(-90);
        if (ImGui::SliderInt("##replay", &secs, 10, 600, "%d s")) { s.replaySeconds = secs; changed = true; }
        if (r.replay) ImGui::TextColored(kMuted, "Holds %s now.", clock(r.replaySeconds).c_str());
    }
    help("The game is recorded all the time into pieces on your drive (in PushFPS Native's own folder); saving joins the newest into "
         "one video. Turning it off deletes the pieces.");

    heading("Comparison clips");
    const char* layouts[] = {"Split (original left)", "Side by side", "Vertical 9:16", "Reveal (a line sweeps across)"};
    ImGui::SetNextItemWidth(260);
    if (ImGui::Combo("Layout", &s.compareLayout, layouts, 4)) changed = true;
    int len = s.compareSeconds;
    ImGui::SetNextItemWidth(-90);
    if (ImGui::SliderInt("##cmplen", &len, 0, 120, len < 10 ? "Until stopped" : "%d s")) { s.compareSeconds = len < 10 ? 0 : len; changed = true; }
    if (s.compareLayout == 0 || s.compareLayout == 3) {
        const char* heights[] = {"Automatic (up to 1440p)", "1080p", "1440p", "2160p"};
        const int hv[] = {0, 1080, 1440, 2160};
        int hi = 0;
        for (int k = 0; k < 4; ++k)
            if (s.compareHeight == hv[k]) hi = k;
        ImGui::SetNextItemWidth(220);
        if (ImGui::Combo("Clip size", &hi, heights, 4)) { s.compareHeight = hv[hi]; changed = true; }
    }
    const char* pictures[] = {"Standard", "High", "Near lossless (large files)"};
    ImGui::SetNextItemWidth(220);
    if (ImGui::Combo("Picture quality", &s.comparePicture, pictures, 3)) changed = true;
    if (s.compareLayout == 3) {
        ImGui::SetNextItemWidth(220);
        if (ImGui::SliderFloat("Sweep every", &s.compareRevealEvery, 1.0f, 30.0f, "%.0f s")) changed = true;
    }
    hint("The game's own frames (at its own frame rate) beside PushFPS Native's, with labels and the game's sound.");
}

void tabHdr(const OverlayInfo& info, Settings& s, bool& changed) {
    heading("Native HDR");
    const bool possible = info.displayHdr && !info.gameHdr;
    if (!possible) ImGui::BeginDisabled();
    if (ImGui::Checkbox("Show this SDR game in HDR", &s.hdr)) changed = true;
    if (!possible) ImGui::EndDisabled();
    if (info.gameHdr)
        hint("The game itself already sends HDR; PushFPS Native shows it as it is.");
    else if (!info.displayHdr)
        wrapColored(kWarn, "Turn on \"Use HDR\" in Windows' display settings for this screen first.");
    else
        hint("PushFPS Native's own SDR to HDR conversion: mid tones stay where the game put them, highlights get "
             "brighter, up to your screen's peak.");
    if (!possible || !s.hdr) ImGui::BeginDisabled();
    float peak = s.peakNits > 0 ? s.peakNits : (info.displayPeak > 0 ? info.displayPeak : 1000.0f);
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("Peak brightness", &peak, 200.0f, 4000.0f, "%.0f nits", ImGuiSliderFlags_Logarithmic)) { s.peakNits = peak; changed = true; }
    if (info.displayPeak > 0) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Screen's")) { s.peakNits = 0; changed = true; }
    }
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("Paper white", &s.paperNits, 80.0f, 500.0f, "%.0f nits")) changed = true;
    help("How bright the game's normal white parts (menus, the sky's mid tones) are. 200 is like a bright SDR screen.");
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("Highlights", &s.highlights, 0.0f, 1.0f, "%.2f")) changed = true;
    help("How much of the picture's top end gets brighter. Higher values make more of the picture brighter.");
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("Colour", &s.hdrSaturation, 0.5f, 1.5f, "%.2f")) changed = true;
    const char* gammas[] = {"sRGB", "2.2"};
    ImGui::SetNextItemWidth(-140);
    if (ImGui::Combo("Game's gamma", &s.gamma, gammas, 2)) changed = true;
    help("2.2 suits most games and keeps dark scenes dark; sRGB lifts the darkest shades a little.");
    if (ImGui::Checkbox("Split view: the left half as the game made it", &s.compare)) changed = true;
    if (!possible || !s.hdr) ImGui::EndDisabled();
}

void tabPicture(Settings& s, bool& changed) {
    heading("Sharpening");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##sharpen", &s.sharpen, 0.0f, 1.0f, s.sharpen <= 0.0f ? "Off" : "%.2f")) changed = true;
    hint("Brings back detail that the game's anti-aliasing softened; it never adds halos around edges.");
    heading("Colour");
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("Brightness", &s.brightness, 0.5f, 2.0f, "%.2f")) changed = true;
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("Contrast", &s.contrast, 0.5f, 1.5f, "%.2f")) changed = true;
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("Saturation", &s.saturation, 0.0f, 2.0f, "%.2f")) changed = true;
    if (ImGui::Checkbox("Split view: the left half as the game made it", &s.compare)) changed = true;
    help("For comparing while you tune: left of the green line the picture is as the game made it, right of it as PushFPS Native shows it. Only for this session.");
    if (ImGui::Button("Reset picture")) {
        s.sharpen = 0;
        s.brightness = s.contrast = s.saturation = 1;
        changed = true;
    }
}

void tabOverlay(Settings& s, bool& changed, UiState& state) {
    heading("Performance readout");
    if (ImGui::Checkbox("Show frame rates on screen", &s.perfOverlay)) changed = true;
    const char* corners[] = {"Top left", "Top right", "Bottom left", "Bottom right"};
    ImGui::SetNextItemWidth(160);
    if (ImGui::Combo("Corner", &s.perfCorner, corners, 4)) changed = true;
    heading("Menu");
    ImGui::Text("Opens with %s", comboText(s).c_str());
    ImGui::SameLine();
    if (state.capturingKey) wrapColored(kGreen, "Press the new key (with Ctrl, Shift or Alt if you like). Esc keeps the old one.");
    else if (ImGui::Button("Change")) state.capturingKey = true;
    ImGui::SetNextItemWidth(160);
    if (ImGui::SliderFloat("Menu size", &s.menuScale, 0.75f, 2.0f, "%.2f")) changed = true;
    if (ImGui::Checkbox("Say how to open the menu when the game starts", &s.startupNotice)) changed = true;
}

void tabAbout(const OverlayInfo& info, Settings& s, bool& changed) {
    heading("PushFPS Native " PFN_VERSION_STRING);
    ImGui::Text("%s, %ux%u, %s%s", info.api, info.width, info.height, info.format, info.fullscreen ? ", full screen" : "");
    if (info.refreshHz > 0) ImGui::Text("Screen: %.0f Hz%s", info.refreshHz, info.displayHdr ? ", HDR on" : "");
    heading("Single-player games only");
    ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
    ImGui::TextWrapped("Use PushFPS Native only in single-player games without anti-cheat.");
    ImGui::PopStyleColor();
    hint("It works from inside the game's own process and changes what the game draws. Anti-cheat software is "
         "made to find exactly that, and it cannot tell a frame rate tool from a cheat: an account can be "
         "banned for it, and some bans are permanent. PushFPS Native switches itself off where it finds an "
         "anti-cheat, but it cannot know every game, and it cannot keep a game offline. Switched off, its file "
         "is still loaded by the game, and an anti-cheat can notice a file it does not know: before you play a "
         "game online, remove PushFPS Native from it with its app.");
    hint("Steam games: it reads Steam's own record of the game on this PC, every time the game starts, and stays "
         "off where Steam lists Valve Anti-Cheat or online play only. A game nobody could check stays off "
         "until you have said in the app that it is a single-player game without anti-cheat.");
    if (session::onlineToo.load()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
        ImGui::TextWrapped("Steam lists online play for this game too. It is on because you said you play it offline. "
                           "Remove PushFPS Native from it before you go online: the game's servers can ban a changed game.");
        ImGui::PopStyleColor();
    } else if (session::unchecked.load()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
        ImGui::TextWrapped("Nobody could check this game for anti-cheat or online play (it is not a Steam game, or Steam's "
                           "record of it could not be read). It is on because you said it is a single-player game without "
                           "anti-cheat that you play offline.");
        ImGui::PopStyleColor();
    }
    heading("Turn off");
    if (ImGui::Button("Turn PushFPS Native off for this game")) {
        s.enabled = false;
        changed = true;
    }
    if (!s.enabled) wrapColored(kWarn, "Off: the game is shown untouched now, and PushFPS Native stays out from the next start.");
    else hint("Or remove it with the PushFPS Native app; nothing else in the game is changed.");
    heading("Licences");
    hint("PushFPS Native is free software under the GNU GPL 3.0, by DosukaSOL. It uses Dear ImGui (MIT) and "
         "MinHook (BSD 2-clause). Nothing in the game goes online and it needs no account; only the app looks for its own updates.");
}

}  // namespace

const char* keyName(int vk) {
    static char buf[32];
    switch (vk) {
    case VK_INSERT: return "Insert";
    case VK_DELETE: return "Delete";
    case VK_HOME: return "Home";
    case VK_END: return "End";
    case VK_PRIOR: return "Page Up";
    case VK_NEXT: return "Page Down";
    case VK_PAUSE: return "Pause";
    case VK_SCROLL: return "Scroll Lock";
    case VK_SNAPSHOT: return "Print Screen";
    default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F24) { std::snprintf(buf, sizeof buf, "F%d", vk - VK_F1 + 1); return buf; }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) { buf[0] = char(vk); buf[1] = 0; return buf; }
    const UINT scan = MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_VSC);
    wchar_t w[32] = {};
    if (scan && GetKeyNameTextW(LONG(scan << 16), w, 32) > 0) {
        WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, sizeof buf, nullptr, nullptr);
        return buf;
    }
    std::snprintf(buf, sizeof buf, "key %d", vk);
    return buf;
}

void applyStyle() {
    ImGuiStyle& st = ImGui::GetStyle();
    ImGui::StyleColorsDark(&st);
    st.WindowRounding = 10.0f;
    st.FrameRounding = 6.0f;
    st.GrabRounding = 6.0f;
    st.TabRounding = 6.0f;
    st.WindowPadding = ImVec2(16, 14);
    st.FramePadding = ImVec2(9, 6);
    st.ItemSpacing = ImVec2(10, 8);
    st.WindowBorderSize = 1.0f;
    ImVec4* c = st.Colors;
    const ImVec4 graphite(0.106f, 0.114f, 0.122f, 1.0f);   // opaque: a busy game picture behind text is hard to read
    const ImVec4 panel(0.16f, 0.17f, 0.18f, 1.0f);
    const ImVec4 panelHover(0.21f, 0.23f, 0.24f, 1.0f);
    c[ImGuiCol_WindowBg] = graphite;
    c[ImGuiCol_PopupBg] = graphite;
    c[ImGuiCol_Border] = ImVec4(0.30f, 0.32f, 0.34f, 1.0f);
    c[ImGuiCol_FrameBg] = panel;
    c[ImGuiCol_FrameBgHovered] = panelHover;
    c[ImGuiCol_FrameBgActive] = panelHover;
    c[ImGuiCol_TitleBg] = graphite;
    c[ImGuiCol_TitleBgActive] = graphite;
    c[ImGuiCol_Text] = ImVec4(0.93f, 0.94f, 0.94f, 1.0f);
    c[ImGuiCol_CheckMark] = kGreen;
    c[ImGuiCol_SliderGrab] = kGreen;
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.68f, 1.0f, 0.42f, 1.0f);
    c[ImGuiCol_Button] = panel;
    c[ImGuiCol_ButtonHovered] = panelHover;
    c[ImGuiCol_ButtonActive] = ImVec4(0.30f, 0.45f, 0.17f, 1.0f);
    c[ImGuiCol_Header] = panel;
    c[ImGuiCol_HeaderHovered] = panelHover;
    c[ImGuiCol_HeaderActive] = panelHover;
    c[ImGuiCol_Tab] = panel;
    c[ImGuiCol_TabHovered] = panelHover;
    c[ImGuiCol_TabSelected] = ImVec4(0.24f, 0.36f, 0.14f, 1.0f);
    c[ImGuiCol_TabSelectedOverline] = kGreen;
    c[ImGuiCol_Separator] = ImVec4(0.26f, 0.28f, 0.30f, 1.0f);
    c[ImGuiCol_NavCursor] = kGreen;
}

void drawNotice(const Settings& s, float seconds) {
    const float alpha = seconds < 7.5f ? 1.0f : std::max(0.0f, 1.0f - (seconds - 7.5f) / 1.5f);
    ImGui::SetNextWindowBgAlpha(0.9f * alpha);
    ImGui::SetNextWindowPos(ImVec2(24, 24));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::Begin("##notice", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::TextColored(kGreen, "PushFPS Native is on");
    ImGui::Text("%s opens its settings.", comboText(s).c_str());
    if (session::onlineToo.load())
        wrapColored(kWarn, "This game can be played online too: play it offline while PushFPS Native is on.");
    else if (session::unchecked.load())
        wrapColored(kWarn, "Nobody could check this game for anti-cheat or online play: it runs on your word. Play it offline.");
    else
        wrapColored(kMuted, "Single-player games without anti-cheat only.");
    ImGui::End();
    ImGui::PopStyleVar();
}

void drawToast(const char* text) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, 48), ImGuiCond_Always, ImVec2(0.5f, 0));
    ImGui::SetNextWindowBgAlpha(0.88f);
    ImGui::Begin("##toast", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::TextColored(kGreen, "%s", text);
    ImGui::End();
}

void drawRecording(const rec::Status& r) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(size.x - 16, 16), ImGuiCond_Always, ImVec2(1, 0));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##rec", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    const ImVec4 red(0.95f, 0.25f, 0.25f, 1.0f);
    // A red dot drawn, not typed: the menu's font has only Latin letters.
    auto line = [&](const std::string& text) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + h * 0.35f, p.y + h * 0.5f), h * 0.28f, ImGui::GetColorU32(red));
        ImGui::SetCursorScreenPos(ImVec2(p.x + h * 0.85f, p.y));
        ImGui::TextColored(red, "%s", text.c_str());
    };
    if (r.recording) line("REC " + clock(r.recordingSeconds));
    if (r.comparing) line("Comparison clip " + clock(r.compareSeconds) + (r.compareLength > 0 ? " / " + clock(r.compareLength) : std::string()));
    ImGui::End();
}

void drawPerformance(const OverlayInfo& info, const Settings& s) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float pad = 16.0f;
    const ImVec2 pivot(s.perfCorner & 1 ? 1.0f : 0.0f, s.perfCorner & 2 ? 1.0f : 0.0f);
    ImGui::SetNextWindowPos(ImVec2(s.perfCorner & 1 ? size.x - pad : pad, s.perfCorner & 2 ? size.y - pad : pad), ImGuiCond_Always, pivot);
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("##perf", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    if (info.fgRunning) {
        ImGui::TextColored(kGreen, "%.0f FPS", info.shownFps);
        ImGui::SameLine();
        ImGui::TextColored(kMuted, "shown, game %.0f, %dX", info.gameFps, info.multiplier);
        if (info.fgMs > 0) ImGui::TextColored(kMuted, "frame generation %.2f ms", info.fgMs);
    } else {
        ImGui::TextColored(kGreen, "%.0f FPS", info.gameFps);
    }
    if (info.enhance.why == enhance::Why::Ok && info.enhance.ms > 0) ImGui::TextColored(kMuted, "AI picture enhancement %.1f ms", info.enhance.ms);
    if (info.frameTimes && info.frameTimeCount > 8) {
        float top = 0;
        for (int k = 0; k < info.frameTimeCount; ++k) top = std::max(top, info.frameTimes[k]);
        ImGui::PushStyleColor(ImGuiCol_PlotLines, kGreen);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0.25f));
        ImGui::PlotLines("##frametimes", info.frameTimes, info.frameTimeCount, 0, nullptr, 0.0f, std::max(top * 1.15f, 20.0f), ImVec2(190, 42));
        ImGui::PopStyleColor(2);
        ImGui::TextColored(kMuted, "frame times, up to %.1f ms", top);
    }
    ImGui::End();
}

void drawMenu(const OverlayInfo& info, Settings& s, bool& changed, UiState& state, bool& open) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(660, 600), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(420, 300), ImVec2(size.x, size.y));
    if (!ImGui::Begin("PushFPS Native", &open, ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return; }
    if (ImGui::BeginTabBar("tabs")) {
        auto flags = [&](int tab) { return info.testTab == tab && !state.testTabSet ? ImGuiTabItemFlags_SetSelected : 0; };
        if (ImGui::BeginTabItem("Frame generation", nullptr, flags(0))) { tabFrameGeneration(info, s, changed); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("AI enhancement", nullptr, flags(6))) { tabEnhance(info, s, changed); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("HDR", nullptr, flags(1))) { tabHdr(info, s, changed); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Picture", nullptr, flags(2))) { tabPicture(s, changed); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Recording", nullptr, flags(5))) { tabRecording(info, s, changed, state); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Overlay", nullptr, flags(3))) { tabOverlay(s, changed, state); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("About", nullptr, flags(4))) { tabAbout(info, s, changed); ImGui::EndTabItem(); }
        if (info.testTab >= 0) state.testTabSet = true;
        ImGui::EndTabBar();
    }
    ImGui::Separator();
    wrapColored(kMuted, "Changes apply at once and are kept for this game. Esc closes.");
    ImGui::End();
}

}  // namespace pfn::ui
