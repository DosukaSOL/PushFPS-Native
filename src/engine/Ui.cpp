// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The menu inside a game: one page of cards that fold by their titles (frame generation, AI picture
// enhancement, HDR, picture, recording, readout and keys, about), a list of them at the left, and a strip
// at the foot with what is happening now. A card's title line says its state and what it costs, so a
// folded card still tells. The parts are src/ui/Kit.h's, shared with the app.
#include "Ui.h"

#include "../core/Session.h"
#include "../record/RecordPlan.h"
#include "../ui/Kit.h"

#include <windows.h>

#include <imgui.h>

#include <cstdarg>

#include <algorithm>
#include <cstdio>
#include <string>

namespace pfn::ui {
namespace {

using namespace kit;

enum Card { kFg = 0, kAi, kHdr, kPicture, kRecording, kReadout, kAbout, kCards };
const char* const kCardNames[kCards] = {"Frame generation", "AI picture enhancement", "Native HDR", "Picture", "Recording", "Readout and keys", "About and safety"};
// The numbers tests open the menu on (PUSHFPS_NATIVE_TEST_TAB), from when the menu had tabs.
const int kTestTabCard[] = {kFg, kHdr, kPicture, kReadout, kAbout, kRecording, kAi};

std::string comboText(const Settings& s) {
    std::string t;
    if (s.menuCtrl) t += "Ctrl+";
    if (s.menuShift) t += "Shift+";
    if (s.menuAlt) t += "Alt+";
    return t + keyName(s.menuKey);
}
// The menu key's Ctrl, Shift and Alt, which the other keys share ("Ctrl+Shift+"); empty when it has none.
std::string modifiers(const Settings& s) {
    std::string t;
    if (s.menuCtrl) t += "Ctrl+";
    if (s.menuShift) t += "Shift+";
    if (s.menuAlt) t += "Alt+";
    return t;
}

std::string clock(double seconds) {
    const int t = int(std::max(seconds, 0.0));
    char b[24];
    std::snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60);
    return b;
}

// A card of the page. Opens and comes to the top when the list at the left (or a test) asked for it, and
// says when it is the one at the top.
struct Page {
    Settings& s;
    bool& changed;
    UiState& state;
    float top = 0;      // the page's top edge on screen
    bool begin(int card, const char* summary, bool* on = nullptr, bool* onChanged = nullptr, bool canSwitch = true, const ImVec4& summaryColour = kMuted) {
        if (state.scrollTo == card) {
            if (s.menuFolded & (1 << card)) {
                s.menuFolded &= ~(1 << card);
                changed = true;
            }
            ImGui::SetScrollHereY(0.0f);
            state.scrollTo = -1;
        }
        if (ImGui::GetCursorScreenPos().y <= top + px(60)) state.current = card;
        bool open = (s.menuFolded & (1 << card)) == 0;
        const bool was = open;
        const bool draw = beginCard(kCardNames[card], kCardNames[card], summary, &open, on, onChanged, canSwitch, summaryColour);
        if (open != was) {
            s.menuFolded = open ? (s.menuFolded & ~(1 << card)) : (s.menuFolded | (1 << card));
            changed = true;
        }
        return draw;
    }
};

// A whole-number setting as a percentage. `neutral`: the value that changes nothing, shown in words.
bool percentRow(const char* label, int& value, int low, int high, int neutral, const char* neutralText, const char* help = nullptr) {
    return sliderRow(label, &value, low, high, value == neutral && neutralText ? neutralText : "%d %%", help);
}

void cardFrameGeneration(Page& page, const OverlayInfo& info) {
    Settings& s = page.s;
    bool& changed = page.changed;
    char summary[160];
    ImVec4 summaryColour = kMuted;
    if (s.fgMultiplier <= 1) std::snprintf(summary, sizeof summary, "Off");
    else if (info.fgRunning && info.adaptive)
        std::snprintf(summary, sizeof summary, "Adaptive  \xc2\xb7  %.0f \xe2\x86\x92 %.0f FPS  \xc2\xb7  adds %.1f ms a frame", info.gameFps, info.shownFps, info.fgMs);
    else if (info.fgRunning)
        std::snprintf(summary, sizeof summary, "%dX  \xc2\xb7  %.0f \xe2\x86\x92 %.0f FPS  \xc2\xb7  adds %.1f ms a frame", info.multiplier, info.gameFps, info.shownFps, info.fgMs);
    else if (info.fgWhyNot[0]) {
        std::snprintf(summary, sizeof summary, "%s", info.fgWhyNot);
        summaryColour = kAmber;
    } else
        std::snprintf(summary, sizeof summary, s.fgMode == 1 ? "Adaptive" : "%dX", s.fgMultiplier);
    bool on = s.fgMultiplier > 1, pressed = false;
    const bool draw = page.begin(kFg, summary, &on, &pressed, true, summaryColour);
    if (pressed) {
        if (on) s.fgMultiplier = page.state.lastMultiplier > 1 ? page.state.lastMultiplier : 2;
        else {
            page.state.lastMultiplier = s.fgMultiplier;
            s.fgMultiplier = 1;
        }
        changed = true;
    }
    if (draw) {
        const char* modes[] = {"Off", "2X", "3X", "4X", "Adaptive"};
        int m = s.fgMultiplier <= 1 ? 0 : (s.fgMode == 1 ? 4 : s.fgMultiplier - 1);
        if (segRow("Frames shown for each of the game's", &m, modes, 5,
                   "PushFPS Native works out how everything on screen moves between two of the game's frames and draws the frames in "
                   "between. The game feels a little later than without it (about one of its own frames), so it suits games that already "
                   "run at 40 FPS or more. Adaptive makes every shown frame for the moment it is shown, for a steady frame rate.")) {
            if (m == 4) { s.fgMode = 1; s.fgMultiplier = 4; }
            else if (m == 0) { if (s.fgMultiplier > 1) page.state.lastMultiplier = s.fgMultiplier; s.fgMultiplier = 1; }
            else { s.fgMode = 0; s.fgMultiplier = m + 1; }
            changed = true;
        }
        if (s.fgMultiplier > 1 && s.fgMode == 1) {
            int target = s.fgTarget;
            if (sliderRow("Aim for", &target, 0, 360, target < 30 ? "The screen's refresh rate" : "%d FPS",
                          "Adaptive: a game at 45 FPS on a 120 Hz screen shows 120 even frames a second (2.7 per game frame) instead of 90 or "
                          "uneven ones. Up to four frames per game frame; none when the game already reaches the target.")) {
                s.fgTarget = target < 30 ? 0 : target;
                changed = true;
            }
        }
        if (s.fgMultiplier > 1 && !info.fgRunning && info.fgWhyNot[0]) noteRow(kAmber, "%s", info.fgWhyNot);
        const char* fast[] = {"Make frames anyway", "Repeat", "Blend"};
        if (segRow("When motion is too fast to follow", &s.fastMotion, fast, 3,
                   "A turn so fast that nothing matches between two frames (or a cut to another scene). \"Make frames anyway\" shows the "
                   "newer frame in between; repeating the nearest real frame keeps every frame sharp; blending the two looks softer but "
                   "steadier."))
            changed = true;
        if (toggleRow("Keep the HUD and still pixels real", &s.holdStill,
                      "A HUD, a crosshair or a map that has not changed for a few frames is shown exactly as the game drew it in the made "
                      "frames, instead of being moved with the world behind it."))
            changed = true;
        {
            const char* state = !s.useDepth ? "Direct3D 11 games" : !info.fgRunning ? "Direct3D 11 games" : info.depth ? "In use" : "None found in this game";
            if (toggleRow("Use the game's depth", &s.useDepth,
                          "PushFPS Native finds the game's depth buffer and uses it where two motions explain a place equally well: what is "
                          "nearer stays in front, and an edge uncovered between two frames is filled from the frame that saw it. Only for "
                          "Direct3D 11 games that draw their scene at the screen's size.",
                          state))
                changed = true;
        }
        if (toggleRow("Lower delay", &s.lowLatency,
                      "The game starts its next frame only once the graphics card has finished the one before, so frames never queue up "
                      "inside the game. Less delay between your input and the picture; the game's own frame rate can drop a little when the "
                      "card is the bottleneck."))
            changed = true;
        const char* pacing[] = {"V-Sync", "VRR or tearing"};
        if (segRow("Pacing", &s.pacing, pacing, 2,
                   "V-Sync: every frame waits for the screen's refresh; smooth on every screen. VRR or tearing (G-SYNC, FreeSync): frames "
                   "are shown as soon as they are ready, spread evenly over the game's frame time; without a variable refresh rate screen, "
                   "tearing lines can show.",
                   s.pacing == 1 && !info.tearing ? "Not allowed here: frames wait for the refresh" : nullptr, kAmber))
            changed = true;
        {
            // The game's own frame rate, held. With frame generation, the refresh rate divided by the multiplier is the steadiest.
            const Row r = beginRow("Frame rate limit for the game",
                                   "Holds the game's own frame rate. With frame generation, a limit at the screen's refresh rate divided by the "
                                   "multiplier gives the steadiest picture.");
            char quick[32] = "";
            int target = 0;
            if (info.refreshHz > 0 && s.fgMultiplier > 1) {
                target = int(info.refreshHz / float(s.fgMultiplier) + 0.5f);
                std::snprintf(quick, sizeof quick, "%d FPS", target);
            }
            const float bw = quick[0] ? buttonWidth(quick) + px(8) : 0.0f;
            const float w = std::min(px(kSliderW), std::max(r.right - r.labelEnd - px(16) - bw, px(120)));
            place(r, w + bw, ImGui::GetFrameHeight());
            if (quick[0]) {
                if (button(quick, Button::Plain)) { s.fpsLimit = target < 20 ? 20 : target; changed = true; }
                if (ImGui::BeginItemTooltip()) { ImGui::Text("The screen's refresh rate divided by %dX", s.fgMultiplier); ImGui::EndTooltip(); }
                ImGui::SameLine(0, px(8));
            }
            int fps = s.fpsLimit;
            ImGui::SetNextItemWidth(w);
            if (ImGui::SliderInt("##fps", &fps, 0, 240, fps == 0 ? "Off" : "%d FPS")) { s.fpsLimit = fps < 20 && fps > 0 ? 20 : fps; changed = true; }
            endRow(r);
        }
        const std::string mods = modifiers(s);
        if (!mods.empty()) noteRow(kMuted, "%sG switches frame generation off and back on, to compare.", mods.c_str());
    }
    endCard();
}

void cardEnhance(Page& page, const OverlayInfo& info) {
    using enhance::Why;
    Settings& s = page.s;
    bool& changed = page.changed;
    const enhance::Status& e = info.enhance;
    const bool never = e.why == Why::Not64Bit;
    const int look = enhance::lookOf(s.look.tone, s.look.detail);
    char summary[200];
    ImVec4 summaryColour = kMuted;
    if (never) {
        std::snprintf(summary, sizeof summary, "%s", enhance::text(e.why));
        summaryColour = kAmber;
    } else if (!s.enhance) {
        std::snprintf(summary, sizeof summary, "Off");
    } else if (e.why == Why::Ok) {
        std::snprintf(summary, sizeof summary, "%s  \xc2\xb7  model at %u \xc3\x97 %u  \xc2\xb7  adds %.1f ms a frame", look >= 0 ? enhance::kLooks[look].label : "Your own look", e.modelW,
                      e.modelH, e.ms);
        if (e.ms > 4.0f) summaryColour = kAmber;
    } else if (e.why == Why::Starting || e.why == Why::Off) {
        std::snprintf(summary, sizeof summary, "%s", e.why == Why::Off ? "Starting" : enhance::text(e.why));
    } else {
        std::snprintf(summary, sizeof summary, "%s", enhance::text(e.why));
        summaryColour = kAmber;
    }
    bool pressed = false;
    const bool draw = page.begin(kAi, summary, &s.enhance, &pressed, !never, summaryColour);
    if (pressed) changed = true;
    if (draw) {
        if (s.enhance && e.why == Why::Ok) {
            // What it costs, and where the time goes: the wait for the model's answer holds the model's own
            // work on the graphics card and its turn there behind the game's.
            const char* file = e.runtime == enhance::Runtime::Original ? "NVIDIA's own file" : "the copy for RTX 20, 30 and 40";
            if (e.modelMs > 0)
                noteRow(e.ms > 4.0f ? kAmber : kMuted, "Running (%s). It adds %.1f ms to every frame: %.1f ms of that is waiting for the model, whose own work takes %.1f ms.", file,
                        e.ms, e.waitMs, e.modelMs);
            else
                noteRow(e.ms > 4.0f ? kAmber : kMuted, "Running (%s). It adds %.1f ms to every frame, %.1f ms of that waiting for the model.", file, e.ms, e.waitMs);
        } else if (s.enhance && e.why != Why::Off && e.why != Why::Starting && !never) {
            noteRow(kAmber, "%s", enhance::text(e.why));
        }
        if (never) ImGui::BeginDisabled();
        {
            const char* looks[enhance::kLookCount];
            for (int k = 0; k < enhance::kLookCount; ++k) looks[k] = enhance::kLooks[k].label;
            int chosen = look;
            if (segRow("Look", &chosen, looks, enhance::kLookCount) && chosen >= 0) {
                s.look.tone = enhance::kLooks[chosen].tone;
                s.look.detail = enhance::kLooks[chosen].detail;
                changed = true;
            }
        }
        if (percentRow("Tone", s.look.tone, 0, 100, -1, nullptr, "How far the model may change light and contrast from place to place.")) changed = true;
        if (percentRow("Detail", s.look.detail, 0, 100, -1, nullptr, "How far the model may change fine structure: surfaces, skin, edges.")) changed = true;
        {
            const char* sizes[] = {"Up to 1080p", "Up to 1440p", "The game's size"};
            // How many times the work of the smallest size the chosen one is, for this game's picture.
            char cost[64] = "";
            const unsigned lines = s.enhanceSize == 0 ? 1080u : s.enhanceSize == 1 ? 1440u : info.height;
            const unsigned used = std::min(lines, info.height);
            if (info.height > 1080 && used > 1080) std::snprintf(cost, sizeof cost, "%.1f times the work of 1080p", double(used) * double(used) / (1080.0 * 1080.0));
            if (segRow("The model works at", &s.enhanceSize, sizes, 3,
                       "The size the model sees the picture at. Its change is then laid over the full-size picture along the picture's own "
                       "edges, so the game stays as sharp as it was. The model's work grows with the size: at a 4K game's own size it is "
                       "four times that of \"Up to 1080p\".",
                       cost, kAmber))
                changed = true;
        }
        if (e.runtime != enhance::Runtime::Original) {
            const char* models[] = {"Faster", "Fuller"};
            if (segRow("Model", &s.enhanceModel, models, 2, "On RTX 20, 30 and 40 the model's file holds two: a faster one and a fuller one. Changing it takes a moment."))
                changed = true;
        }
        if (toggleRow("Compare: the left half as the game made it", &s.compare, "For comparing while you tune. Only for this session.")) changed = true;
        {
            // The fine-tuning folds on its own: ten controls most people never touch.
            const Row r = beginRow(page.state.fineTune ? "Fine-tune  \xe2\x80\x93" : "Fine-tune  +");
            ImGui::SetCursorScreenPos(r.min);
            if (ImGui::InvisibleButton("##fine", ImVec2(r.right - r.min.x, r.h))) page.state.fineTune = !page.state.fineTune;
            rowNote(r, 0, "Strength, brightening, darkening, colour, shadows, midtones, highlights, hue, limits");
            endRow(r);
        }
        if (page.state.fineTune) {
            if (percentRow("Strength", s.look.total, 0, 200, 100, "As the model made it", "How much of the model's change is kept. 0 shows the game's own picture.")) changed = true;
            if (percentRow("Brightening", s.look.brighten, 0, 200, 100, "100 %")) changed = true;
            if (percentRow("Darkening", s.look.darken, 0, 200, 100, "100 %")) changed = true;
            if (percentRow("Colour", s.look.color, 0, 200, 100, "100 %",
                           "How far the model may change how strong colours are. Above 100 % small changes are strengthened and large ones held back."))
                changed = true;
            if (percentRow("Shadows", s.look.shadows, 0, 200, 100, "100 %")) changed = true;
            if (percentRow("Midtones", s.look.midtones, 0, 200, 100, "100 %")) changed = true;
            if (percentRow("Highlights", s.look.highlights, 0, 200, 100, "100 %", "How much of the change is kept in the dark, middle and bright parts of the picture.")) changed = true;
            if (percentRow("Hue", s.look.hue, 0, 200, 100, "100 %", "How far the model may turn a colour towards another (0 keeps every hue the game's).")) changed = true;
            if (percentRow("Brightening limit", s.look.maxBrighten, 0, 100, 0, "None")) changed = true;
            if (percentRow("Darkening limit", s.look.maxDarken, 0, 100, 0, "None",
                           "The most any place may be brightened or darkened, as a share of the way from black to white. The limit is soft."))
                changed = true;
            buttonsRow("Back to the model's own", buttonWidth("Reset fine-tuning"), [&] {
                if (button("Reset fine-tuning")) {
                    const int tone = s.look.tone, detail = s.look.detail;
                    s.look = enhance::Controls{};
                    s.look.tone = tone;
                    s.look.detail = detail;
                    changed = true;
                }
            });
        }
        if (never) ImGui::EndDisabled();
        noteRow(kMuted, "A neural model goes over every frame the game makes: light, materials and skin come out closer to a filmed picture. The model is "
                        "NVIDIA's and runs on RTX graphics cards. PushFPS Native brings no copy of it and downloads none: it uses the one an installed "
                        "PushFPS has. It costs frame rate, most at high resolutions.");
    }
    endCard();
}

void cardHdr(Page& page, const OverlayInfo& info) {
    Settings& s = page.s;
    bool& changed = page.changed;
    const bool possible = info.displayHdr && !info.gameHdr;
    const float shownPeak = s.peakNits > 0 ? s.peakNits : (info.displayPeak > 0 ? info.displayPeak : 1000.0f);
    char summary[160];
    ImVec4 summaryColour = kMuted;
    if (info.gameHdr) std::snprintf(summary, sizeof summary, "The game sends HDR itself: shown as it is");
    else if (!info.displayHdr) {
        std::snprintf(summary, sizeof summary, "Windows' HDR is off for this screen");
        if (s.hdr) summaryColour = kAmber;
    } else if (s.hdr)
        std::snprintf(summary, sizeof summary, "On  \xc2\xb7  paper white %.0f nits  \xc2\xb7  peak %.0f nits", s.paperNits, shownPeak);
    else
        std::snprintf(summary, sizeof summary, "Off");
    bool pressed = false;
    const bool draw = page.begin(kHdr, summary, &s.hdr, &pressed, possible, summaryColour);
    if (pressed) changed = true;
    if (draw) {
        if (info.gameHdr) noteRow(kMuted, "The game itself already sends HDR; PushFPS Native shows it as it is.");
        else if (!info.displayHdr) noteRow(kAmber, "Turn on \"Use HDR\" in Windows' display settings for this screen first.");
        else
            noteRow(kMuted, "PushFPS Native's own SDR to HDR conversion: mid tones stay where the game put them, highlights get brighter, up to your screen's peak.");
        if (!possible || !s.hdr) ImGui::BeginDisabled();
        {
            const Row r = beginRow("Peak brightness");
            const float bw = info.displayPeak > 0 ? buttonWidth("The screen's") + px(8) : 0.0f;
            const float w = std::min(px(kSliderW), std::max(r.right - r.labelEnd - px(16) - bw, px(120)));
            place(r, w + bw, ImGui::GetFrameHeight());
            if (bw > 0) {
                if (button("The screen's")) { s.peakNits = 0; changed = true; }
                ImGui::SameLine(0, px(8));
            }
            float peak = shownPeak;
            ImGui::SetNextItemWidth(w);
            if (ImGui::SliderFloat("##peak", &peak, 200.0f, 4000.0f, "%.0f nits", ImGuiSliderFlags_Logarithmic)) { s.peakNits = peak; changed = true; }
            endRow(r);
        }
        if (sliderRow("Paper white", &s.paperNits, 80.0f, 500.0f, "%.0f nits",
                      "How bright the game's normal white parts (menus, the sky's mid tones) are. 200 is like a bright SDR screen."))
            changed = true;
        if (sliderRow("Highlights", &s.highlights, 0.0f, 1.0f, "%.2f", "How much of the picture's top end gets brighter. Higher values make more of the picture brighter.")) changed = true;
        if (sliderRow("Colour", &s.hdrSaturation, 0.5f, 1.5f, "%.2f")) changed = true;
        const char* gammas[] = {"sRGB", "2.2"};
        if (segRow("The game's gamma", &s.gamma, gammas, 2, "2.2 suits most games and keeps dark scenes dark; sRGB lifts the darkest shades a little.")) changed = true;
        if (toggleRow("Compare: the left half as the game made it", &s.compare, "For comparing while you tune. Only for this session.")) changed = true;
        if (!possible || !s.hdr) ImGui::EndDisabled();
    }
    endCard();
}

void cardPicture(Page& page) {
    Settings& s = page.s;
    bool& changed = page.changed;
    char summary[160];
    const bool colour = s.brightness != 1.0f || s.contrast != 1.0f || s.saturation != 1.0f;
    if (s.sharpen > 0.0f) std::snprintf(summary, sizeof summary, "Sharpening %.0f %%%s", s.sharpen * 100.0f, colour ? "  \xc2\xb7  colour changed" : "");
    else std::snprintf(summary, sizeof summary, colour ? "Colour changed" : "As the game made it");
    if (page.begin(kPicture, summary)) {
        if (sliderRow("Sharpening", &s.sharpen, 0.0f, 1.0f, s.sharpen <= 0.0f ? "Off" : "%.2f",
                      "Brings back detail that the game's anti-aliasing softened; it never adds halos around edges."))
            changed = true;
        if (sliderRow("Brightness", &s.brightness, 0.5f, 2.0f, "%.2f")) changed = true;
        if (sliderRow("Contrast", &s.contrast, 0.5f, 1.5f, "%.2f")) changed = true;
        if (sliderRow("Saturation", &s.saturation, 0.0f, 2.0f, "%.2f")) changed = true;
        if (toggleRow("Compare: the left half as the game made it", &s.compare,
                      "For comparing while you tune: left of the green line the picture is as the game made it, right of it as PushFPS Native "
                      "shows it. Only for this session."))
            changed = true;
        buttonsRow("Back to the game's own", buttonWidth("Reset the picture"), [&] {
            if (button("Reset the picture")) {
                s.sharpen = 0;
                s.brightness = s.contrast = s.saturation = 1;
                changed = true;
            }
        });
    }
    endCard();
}

const char* sizeName(int recordSize) {
    return recordSize <= 0 ? "The game's size" : recordSize >= 2160 ? "4K" : recordSize >= 1440 ? "1440p" : recordSize >= 1080 ? "1080p" : "720p";
}
const char* const kQualityNames[] = {"Best", "High", "Smaller files"};
const char* const kLayoutNames[] = {"Split", "Side by side", "Top and bottom", "Swipe"};
const char* const kPictureNames[] = {"Standard", "High", "Near lossless"};

// The rows that say what a recording is: shared by the card and by the sheet that comes up before one starts.
void recordingRows(Settings& s, bool& changed) {
    {
        const char* sizes[] = {"The game's", "4K", "1440p", "1080p", "720p"};
        const int values[] = {0, 2160, 1440, 1080, 720};
        int at = 0;
        for (int k = 0; k < 5; ++k)
            if (s.recordSize == values[k]) at = k;
        if (segRow("Size", &at, sizes, 5, "The video's short side. A game smaller than this is recorded at its own size.")) { s.recordSize = values[at]; changed = true; }
    }
    {
        const char* shapes[] = {"Wide, as the game", "Tall 9:16"};
        int shape = s.recordTall ? 1 : 0;
        if (segRow("Shape", &shape, shapes, 2, "Tall is for TikTok, Shorts and Reels.")) { s.recordTall = shape == 1; changed = true; }
    }
    if (s.recordTall) {
        const char* fills[] = {"Fill", "Fit"};
        int fill = s.recordFill ? 0 : 1;
        if (segRow("A tall picture", &fill, fills, 2, "Fill takes the middle of the picture; fit shows the whole picture, with bars above and below.")) {
            s.recordFill = fill == 0;
            changed = true;
        }
    }
    if (segRow("Picture quality", &s.recordQuality, kQualityNames, 3)) changed = true;
    {
        const char* rates[] = {"30", "60", "120", "Every frame"};
        const int values[] = {30, 60, 120, 0};
        int at = 1;
        for (int k = 0; k < 4; ++k)
            if (s.recordFps == values[k]) at = k;
        if (segRow("Frames a second", &at, rates, 4)) { s.recordFps = values[at]; changed = true; }
    }
    if (toggleRow("HEVC", &s.recordHevc, "Smaller files, where the graphics card encodes it. H.264 plays everywhere.")) changed = true;
    if (toggleRow("The game's sound", &s.recordGameSound, "Only what this game plays, never other programs. Needs Windows 10 version 2004 or newer.")) changed = true;
    if (toggleRow("Microphone, as a second sound track", &s.recordMic)) changed = true;
}

void cardRecording(Page& page, const OverlayInfo& info) {
    Settings& s = page.s;
    bool& changed = page.changed;
    UiState& state = page.state;
    const rec::Status& r = info.record;
    char summary[200];
    ImVec4 summaryColour = kMuted;
    if (!r.available) {
        std::snprintf(summary, sizeof summary, "Not available: %s", r.unavailable.c_str());
        summaryColour = kAmber;
    } else if (r.recording) {
        std::snprintf(summary, sizeof summary, "Recording  %s", clock(r.recordingSeconds).c_str());
        summaryColour = kRed;
    } else if (r.comparing) {
        std::snprintf(summary, sizeof summary, "Comparison clip  %s", clock(r.compareSeconds).c_str());
        summaryColour = kRed;
    } else if (s.replay) {
        std::snprintf(summary, sizeof summary, "%s  \xc2\xb7  %s  \xc2\xb7  instant replay keeps %d s", sizeName(s.recordSize), kQualityNames[s.recordQuality], s.replaySeconds);
    } else {
        std::snprintf(summary, sizeof summary, "%s  \xc2\xb7  %s", sizeName(s.recordSize), kQualityNames[s.recordQuality]);
    }
    if (page.begin(kRecording, summary, nullptr, nullptr, true, summaryColour)) {
        if (!r.available) {
            noteRow(kAmber, "Recording is not available: %s", r.unavailable.c_str());
        } else {
            if (!r.lastSaved.empty()) noteRow(kGreen, "Saved: %s", r.lastSaved.c_str());
            if (!r.note.empty()) noteRow(kAmber, "%s", r.note.c_str());
            if (r.dropped > 0) noteRow(kAmber, "%u frames were left out: the encoder could not keep up (a smaller size or frame rate helps).", r.dropped);
            {
                std::string record = r.recording ? "Stop recording  " + clock(r.recordingSeconds) : std::string("Record");
                std::string clip = "Comparison clip\xe2\x80\xa6";
                if (r.comparing) {
                    clip = "Stop the clip  " + clock(r.compareSeconds);
                    if (r.compareLength > 0) clip += " / " + clock(r.compareLength);
                }
                char replay[48];
                std::snprintf(replay, sizeof replay, "Save the last %d s", s.replaySeconds);
                float w = buttonWidth(record.c_str()) + px(8) + buttonWidth(clip.c_str());
                if (r.recording) w += px(8) + buttonWidth("Marker");
                if (s.replay) w += px(8) + buttonWidth(replay);
                buttonsRow("Start", w, [&] {
                    if (button(record.c_str(), r.recording ? Button::Primary : Button::Plain)) {
                        if (!r.recording && s.recordAsk) state.sheet = 2;
                        else state.action = int(rec::Recorder::Action::ToggleRecording);
                    }
                    if (r.recording) {
                        ImGui::SameLine(0, px(8));
                        if (button("Marker")) state.action = int(rec::Recorder::Action::Marker);
                    }
                    if (s.replay) {
                        ImGui::SameLine(0, px(8));
                        if (button(replay)) state.action = int(rec::Recorder::Action::SaveReplay);
                    }
                    ImGui::SameLine(0, px(8));
                    if (button(clip.c_str(), r.comparing ? Button::Plain : Button::Primary)) {
                        if (r.comparing) state.action = int(rec::Recorder::Action::ToggleCompare);
                        else state.sheet = 1;
                    }
                });
            }
            recordingRows(s, changed);
            if (toggleRow("Instant replay", &s.replay,
                          "The game is recorded all the time into pieces on your drive (in PushFPS Native's own folder); saving joins the newest "
                          "into one video. Turning it off deletes the pieces.",
                          s.replay && r.replay ? ("Holds " + clock(r.replaySeconds) + " now").c_str() : nullptr))
                changed = true;
            if (s.replay && sliderRow("Keep the last", &s.replaySeconds, 10, 600, "%d s")) changed = true;
            {
                char clip[96];
                if (s.compareSeconds > 0) std::snprintf(clip, sizeof clip, "%s  \xc2\xb7  %d s  \xc2\xb7  %s", kLayoutNames[s.compareLayout], s.compareSeconds, kPictureNames[s.comparePicture]);
                else std::snprintf(clip, sizeof clip, "%s  \xc2\xb7  until stopped  \xc2\xb7  %s", kLayoutNames[s.compareLayout], kPictureNames[s.comparePicture]);
                const Row row = beginRow("Comparison clips", "The game's own frames (at its own frame rate) beside PushFPS Native's, with labels and the game's sound.");
                const float bw = buttonWidth("Settings\xe2\x80\xa6");
                rowNote(row, bw, clip);
                place(row, bw, ImGui::GetFrameHeight());
                if (button("Settings\xe2\x80\xa6") && !r.comparing) state.sheet = 1;
                endRow(row);
            }
            if (toggleRow("Show a recording's settings before it starts", &s.recordAsk,
                          "The Record button here shows the recording's settings first. The key always starts at once, with what was chosen last."))
                changed = true;
            const std::string mods = modifiers(s);
            if (mods.empty()) noteRow(kMuted, "The recording keys use the menu key's Ctrl, Shift or Alt: give it one under Readout and keys.");
            else
                noteRow(kMuted, "%sR records, %sS saves the replay, %sC makes a comparison clip, %sM sets a marker. Videos go to your Videos folder, in PushFPS Native "
                                "(the app can choose another). They show the game as you see it, made frames, sharpening and colour included, without this menu.",
                        mods.c_str(), mods.c_str(), mods.c_str(), mods.c_str());
        }
    }
    endCard();
}

void cardReadout(Page& page) {
    Settings& s = page.s;
    bool& changed = page.changed;
    UiState& state = page.state;
    char summary[160];
    std::snprintf(summary, sizeof summary, "Readout %s  \xc2\xb7  the menu opens with %s", s.perfOverlay ? "on" : "off", comboText(s).c_str());
    if (page.begin(kReadout, summary)) {
        if (toggleRow("Show frame rates on screen", &s.perfOverlay)) changed = true;
        const char* corners[] = {"Top left", "Top right", "Bottom left", "Bottom right"};
        if (segRow("Corner", &s.perfCorner, corners, 4)) changed = true;
        {
            const Row r = beginRow("The menu opens with");
            if (state.capturingKey) {
                rowNote(r, 0, "Press the new key, with Ctrl, Shift or Alt if you like. Esc keeps the old one.", kGreen);
            } else {
                const float bw = buttonWidth("Change");
                rowNote(r, bw, comboText(s).c_str(), kText);
                place(r, bw, ImGui::GetFrameHeight());
                if (button("Change")) state.capturingKey = true;
            }
            endRow(r);
        }
        if (sliderRow("Menu size", &s.menuScale, 0.75f, 2.0f, "%.2f", "The menu already grows with the game's resolution; this is on top of that.")) changed = true;
        if (toggleRow("Say how to open the menu when the game starts", &s.startupNotice)) changed = true;
    }
    endCard();
}

void cardAbout(Page& page, const OverlayInfo& info) {
    Settings& s = page.s;
    bool& changed = page.changed;
    char summary[160];
    std::snprintf(summary, sizeof summary, "PushFPS Native " PFN_VERSION_STRING "  \xc2\xb7  single-player games without anti-cheat only");
    if (page.begin(kAbout, summary)) {
        char line[160];
        std::snprintf(line, sizeof line, "%s, %u \xc3\x97 %u, %s%s", info.api, info.width, info.height, info.format, info.fullscreen ? ", full screen" : "");
        textRow("This game", line);
        if (info.refreshHz > 0) {
            std::snprintf(line, sizeof line, "%.0f Hz%s", info.refreshHz, info.displayHdr ? ", HDR on" : "");
            textRow("Screen", line);
        }
        noteRow(kAmber, "Use PushFPS Native only in single-player games without anti-cheat.");
        noteRow(kMuted, "It works from inside the game's own process and changes what the game draws. Anti-cheat software is made to find exactly that, and it cannot "
                        "tell a frame rate tool from a cheat: an account can be banned for it, and some bans are permanent. PushFPS Native switches itself off where "
                        "it finds an anti-cheat, but it cannot know every game, and it cannot keep a game offline. Switched off, its file is still loaded by the "
                        "game, and an anti-cheat can notice a file it does not know: before you play a game online, remove PushFPS Native from it with its app.");
        noteRow(kMuted, "Steam games: it reads Steam's own record of the game on this PC, every time the game starts, and stays off where Steam lists Valve Anti-Cheat "
                        "or online play only. A game nobody could check stays off until you have said in the app that it is a single-player game without "
                        "anti-cheat.");
        if (session::onlineToo.load())
            noteRow(kAmber, "Steam lists online play for this game too. It is on because you said you play it offline. Remove PushFPS Native from it before you go "
                            "online: the game's servers can ban a changed game.");
        else if (session::unchecked.load())
            noteRow(kAmber, "Nobody could check this game for anti-cheat or online play (it is not a Steam game, or Steam's record of it could not be read). It is on "
                            "because you said it is a single-player game without anti-cheat that you play offline.");
        buttonsRow("Turn off", buttonWidth("Turn PushFPS Native off for this game"), [&] {
            if (button("Turn PushFPS Native off for this game")) {
                s.enabled = false;
                changed = true;
            }
        });
        if (!s.enabled) noteRow(kAmber, "Off: the game is shown untouched now, and PushFPS Native stays out from the next start.");
        else noteRow(kMuted, "Or remove it with the PushFPS Native app; nothing else in the game is changed.");
        noteRow(kMuted, "PushFPS Native is free software under the GNU GPL 3.0, by DosukaSOL. It uses Dear ImGui (MIT) and MinHook (BSD 2-clause). Nothing in the game "
                        "goes online and it needs no account; only the app looks for its own updates.");
    }
    endCard();
}

// ---- The sheets: a clip's or a recording's settings, shown before it starts --------------------------

// One of the four layouts as a small picture: the game's own frames in grey, PushFPS Native's in green.
bool layoutTile(int layout, bool chosen, float w) {
    const float h = px(118);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(layout);
    const bool pressed = ImGui::InvisibleButton("##layout", ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + w, p.y + h);
    dl->AddRectFilled(p, q, col(kInk), px(10));
    dl->AddRect(p, q, col(chosen ? kGreen : hovered ? kLineStrong : kLine), px(10), chosen ? 2.0f : 1.0f);
    focusRing(p, q, px(10));
    const ImU32 theirs = col(ImVec4(0.165f, 0.204f, 0.259f, 1.0f)), ours = col(ImVec4(0.239f, 0.353f, 0.165f, 1.0f));
    const ImVec2 a(p.x + px(10), p.y + px(10)), b(q.x - px(10), p.y + px(10) + px(70));
    const float mx = (a.x + b.x) * 0.5f, my = (a.y + b.y) * 0.5f;
    if (layout == 0) {
        dl->AddRectFilled(a, ImVec2(mx, b.y), theirs, px(5), ImDrawFlags_RoundCornersLeft);
        dl->AddRectFilled(ImVec2(mx, a.y), b, ours, px(5), ImDrawFlags_RoundCornersRight);
        dl->AddLine(ImVec2(mx, a.y), ImVec2(mx, b.y), col(kText), 2.0f);
    } else if (layout == 1) {
        const float g = px(4), ph = (b.x - a.x - g) * 0.5f * 9.0f / 16.0f;
        dl->AddRectFilled(ImVec2(a.x, my - ph * 0.5f), ImVec2(mx - g * 0.5f, my + ph * 0.5f), theirs, px(3));
        dl->AddRectFilled(ImVec2(mx + g * 0.5f, my - ph * 0.5f), ImVec2(b.x, my + ph * 0.5f), ours, px(3));
    } else if (layout == 2) {
        const float pw = (b.y - a.y) * 9.0f / 16.0f;
        dl->AddRectFilled(ImVec2(mx - pw * 0.5f, a.y), ImVec2(mx + pw * 0.5f, my), theirs, px(3), ImDrawFlags_RoundCornersTop);
        dl->AddRectFilled(ImVec2(mx - pw * 0.5f, my), ImVec2(mx + pw * 0.5f, b.y), ours, px(3), ImDrawFlags_RoundCornersBottom);
        dl->AddLine(ImVec2(mx - pw * 0.5f, my), ImVec2(mx + pw * 0.5f, my), col(kText), 2.0f);
    } else {
        const float sx = a.x + (b.x - a.x) * 0.4f;
        dl->AddRectFilled(a, ImVec2(sx, b.y), ours, px(5), ImDrawFlags_RoundCornersLeft);
        dl->AddRectFilled(ImVec2(sx, a.y), b, theirs, px(5), ImDrawFlags_RoundCornersRight);
        dl->AddLine(ImVec2(sx, a.y), ImVec2(sx, b.y), col(kGreen), 3.0f);
        // An arrow: the line travels.
        dl->AddLine(ImVec2(sx + px(8), my), ImVec2(sx + px(26), my), col(kText), 1.6f);
        dl->AddLine(ImVec2(sx + px(20), my - px(5)), ImVec2(sx + px(26), my), col(kText), 1.6f);
        dl->AddLine(ImVec2(sx + px(20), my + px(5)), ImVec2(sx + px(26), my), col(kText), 1.6f);
    }
    const char* names[] = {"Split", "Side by side", "Top and bottom, 9:16", "Swipe from left to right"};
    SmallFont small(15.0f);
    const ImVec2 ts = ImGui::CalcTextSize(names[layout]);
    dl->PushClipRect(ImVec2(p.x + px(6), p.y), ImVec2(q.x - px(6), q.y), true);
    dl->AddText(ImVec2(p.x + (w - ts.x) * 0.5f, q.y - px(12) - ts.y), col(chosen || hovered ? kText : kTextSoft), names[layout]);
    dl->PopClipRect();
    return pressed;
}

// Megabytes a minute of a video at this size and rate (the recorder's own estimate of its bitrate).
int megabytesAMinute(int w, int h, int fps, bool hevc, int percent) { return rec::autoMbps(w, h, fps > 0 ? fps : 60, hevc, percent) * 60 / 8; }

void sheetTitle(const char* title, const char* about) {
    {
        TitleFont heavy(24.0f);
        ImGui::TextUnformatted(title);
    }
    ImGui::SameLine(0, px(14));
    {
        SmallFont small(15.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(8));
        ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
        ImGui::TextUnformatted(about);
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0, px(6)));
}

// Returns 1 to start, -1 to leave without starting, 0 while it stays.
int sheetFoot(const char* summary, const char* start) {
    ImGui::Dummy(ImVec2(0, px(6)));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddLine(p, ImVec2(p.x + w, p.y), col(kLine), 1.0f);
    ImGui::Dummy(ImVec2(0, px(10)));
    const float buttons = buttonWidth("Cancel") + px(10) + buttonWidth(start) + px(6);
    {
        SmallFont small(15.0f);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - buttons - px(16));
        ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
        ImGui::TextWrapped("%s", summary);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    }
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(ImGui::GetContentRegionAvail().x - buttons + px(6), 0.0f));
    int result = 0;
    if (button("Cancel")) result = -1;
    ImGui::SameLine(0, px(10));
    if (button(start, Button::Primary)) result = 1;
    return result;
}

int sheetCompare(const OverlayInfo& info, Settings& s, bool& changed) {
    sheetTitle("Comparison clip", "The game's own frames beside what PushFPS Native shows");
    {
        const float gap = px(10), w = (ImGui::GetContentRegionAvail().x - 3 * gap) / 4.0f;
        for (int k = 0; k < 4; ++k) {
            if (k) ImGui::SameLine(0, gap);
            if (layoutTile(k, s.compareLayout == k, w) && s.compareLayout != k) { s.compareLayout = k; changed = true; }
        }
    }
    ImGui::Dummy(ImVec2(0, px(8)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    {
        const char* lengths[] = {"10 s", "30 s", "60 s", "120 s", "Until I stop"};
        const int values[] = {10, 30, 60, 120, 0};
        int at = -1;
        for (int k = 0; k < 5; ++k)
            if (s.compareSeconds == values[k]) at = k;
        if (segRow("Length", &at, lengths, 5) && at >= 0) { s.compareSeconds = values[at]; changed = true; }
    }
    const bool sized = s.compareLayout == 0 || s.compareLayout == 3;
    {
        const char* heights[] = {"Automatic", "1080p", "1440p", "4K"};
        const int values[] = {0, 1080, 1440, 2160};
        int at = 0;
        for (int k = 0; k < 4; ++k)
            if (s.compareHeight == values[k]) at = k;
        if (!sized) ImGui::BeginDisabled();
        if (segRow("Clip size", &at, heights, 4, "Automatic: the game's size, at most 1440 lines. Side by side and top and bottom have sizes of their own.")) {
            s.compareHeight = values[at];
            changed = true;
        }
        if (!sized) ImGui::EndDisabled();
    }
    if (segRow("Picture quality", &s.comparePicture, kPictureNames, 3, "Near lossless makes large files; it is for clips that will be cut and encoded again.")) changed = true;
    if (s.compareLayout == 3) {
        const char* every[] = {"2 s", "3 s", "5 s", "8 s"};
        const float values[] = {2, 3, 5, 8};
        int at = -1;
        for (int k = 0; k < 4; ++k)
            if (std::abs(s.compareRevealEvery - values[k]) < 0.05f) at = k;
        if (segRow("The swipe starts every", &at, every, 4) && at >= 0) { s.compareRevealEvery = values[at]; changed = true; }
    }
    if (toggleRow("Show these settings when the key is pressed too", &s.compareAsk,
                  "The button in the menu always shows them. With this off, the comparison key starts a clip at once with what was chosen last."))
        changed = true;
    ImGui::PopStyleVar();
    const rec::Size size = rec::compareSize(int(info.width), int(info.height), s.compareLayout, s.compareHeight);
    char summary[220];
    const std::string mods = modifiers(s);
    std::snprintf(summary, sizeof summary, "%d \xc3\x97 %d  \xc2\xb7  %s, with labels and the game's sound.%s%s%s", size.w, size.h,
                  s.compareSeconds > 0 ? (std::to_string(s.compareSeconds) + " s").c_str() : "until you stop it", mods.empty() ? "" : "  The key is ", mods.c_str(),
                  mods.empty() ? "" : "C.");
    return sheetFoot(summary, "Start the clip");
}

int sheetRecord(const OverlayInfo& info, Settings& s, bool& changed) {
    sheetTitle("Recording", "The game as you see it, without this menu");
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    recordingRows(s, changed);
    if (toggleRow("Show these settings before a recording starts", &s.recordAsk, "With this off, the Record button starts at once. The key always does.")) changed = true;
    ImGui::PopStyleVar();
    const rec::Size size = rec::outputSize(int(info.width), int(info.height), s.recordSize, s.recordTall);
    const int fps = s.recordFps > 0 ? s.recordFps : 60;
    char summary[220];
    const std::string mods = modifiers(s);
    std::snprintf(summary, sizeof summary, "%d \xc3\x97 %d  \xc2\xb7  %s  \xc2\xb7  %s  \xc2\xb7  about %d MB a minute.%s%s%s", size.w, size.h,
                  s.recordFps > 0 ? (std::to_string(s.recordFps) + " frames a second").c_str() : "every frame shown", s.recordHevc ? "HEVC" : "H.264",
                  megabytesAMinute(size.w, size.h, fps, s.recordHevc, rec::qualityPercent(s.recordQuality)), mods.empty() ? "" : "  The key is ", mods.c_str(),
                  mods.empty() ? "" : "R.");
    return sheetFoot(summary, "Start recording");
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

void applyStyle(float menuScale, float dpi) {
    kit::applyStyle();
    ImGuiStyle& st = ImGui::GetStyle();
    st.FontScaleMain = menuScale;
    st.FontScaleDpi = dpi;
    st.ScaleAllSizes(menuScale * dpi);
}

void closed(UiState& state) {
    state.sheet = 0;
    state.sheetShown = false;
    state.sheetOnly = false;
    state.closeSheet = false;
    state.capturingKey = false;
}

void drawNotice(const Settings& s, float seconds) {
    const float alpha = seconds < 7.5f ? 1.0f : std::max(0.0f, 1.0f - (seconds - 7.5f) / 1.5f);
    ImGui::SetNextWindowBgAlpha(0.92f * alpha);
    ImGui::SetNextWindowPos(ImVec2(px(24), px(24)));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::Begin("##notice", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float size = px(20);
        mark(p, size);
        ImGui::Dummy(ImVec2(size, size));
        ImGui::SameLine(0, px(8));
        TitleFont heavy;
        ImGui::TextUnformatted("PushFPS Native is on");
    }
    ImGui::Text("%s opens its settings.", comboText(s).c_str());
    if (session::onlineToo.load())
        wrapped(kAmber, "This game can be played online too: play it offline while PushFPS Native is on.");
    else if (session::unchecked.load())
        wrapped(kAmber, "Nobody could check this game for anti-cheat or online play: it runs on your word. Play it offline.");
    else
        wrapped(kMuted, "Single-player games without anti-cheat only.");
    ImGui::End();
    ImGui::PopStyleVar();
}

void drawToast(const char* text) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, px(48)), ImGuiCond_Always, ImVec2(0.5f, 0));
    ImGui::SetNextWindowBgAlpha(0.9f);
    ImGui::Begin("##toast", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::TextColored(kGreen, "%s", text);
    ImGui::End();
}

void drawRecording(const rec::Status& r) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(size.x - px(16), px(16)), ImGuiCond_Always, ImVec2(1, 0));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##rec", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    // A red dot drawn, not typed: the menu's font has only Latin letters.
    auto line = [&](const std::string& text) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + h * 0.35f, p.y + h * 0.5f), h * 0.28f, col(kRed));
        ImGui::SetCursorScreenPos(ImVec2(p.x + h * 0.85f, p.y));
        ImGui::TextColored(kRed, "%s", text.c_str());
    };
    if (r.recording) line("REC " + clock(r.recordingSeconds));
    if (r.comparing) line("Comparison clip " + clock(r.compareSeconds) + (r.compareLength > 0 ? " / " + clock(r.compareLength) : std::string()));
    ImGui::End();
}

void drawPerformance(const OverlayInfo& info, const Settings& s) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float pad = px(16);
    const ImVec2 pivot(s.perfCorner & 1 ? 1.0f : 0.0f, s.perfCorner & 2 ? 1.0f : 0.0f);
    ImGui::SetNextWindowPos(ImVec2(s.perfCorner & 1 ? size.x - pad : pad, s.perfCorner & 2 ? size.y - pad : pad), ImGuiCond_Always, pivot);
    ImGui::SetNextWindowBgAlpha(0.78f);
    ImGui::Begin("##perf", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    if (info.fgRunning) {
        {
            TitleFont heavy(22.0f);
            ImGui::TextColored(kGreen, "%.0f FPS", info.shownFps);
        }
        ImGui::SameLine();
        ImGui::TextColored(kMuted, "shown, game %.0f, %dX", info.gameFps, info.multiplier);
        if (info.fgMs > 0) ImGui::TextColored(kMuted, "frame generation %.2f ms", info.fgMs);
    } else {
        TitleFont heavy(22.0f);
        ImGui::TextColored(kGreen, "%.0f FPS", info.gameFps);
    }
    if (info.enhance.why == enhance::Why::Ok && info.enhance.ms > 0) ImGui::TextColored(kMuted, "AI picture enhancement %.1f ms", info.enhance.ms);
    if (info.frameTimes && info.frameTimeCount > 8) {
        float top = 0;
        for (int k = 0; k < info.frameTimeCount; ++k) top = std::max(top, info.frameTimes[k]);
        ImGui::PushStyleColor(ImGuiCol_PlotLines, kGreen);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0.25f));
        ImGui::PlotLines("##frametimes", info.frameTimes, info.frameTimeCount, 0, nullptr, 0.0f, std::max(top * 1.15f, 20.0f), ImVec2(px(190), px(42)));
        ImGui::PopStyleColor(2);
        ImGui::TextColored(kMuted, "frame times, up to %.1f ms", top);
    }
    ImGui::End();
}

void drawMenu(const OverlayInfo& info, Settings& s, bool& changed, UiState& state, bool& open) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    // Tests open the menu on one card (the others folded), or on a sheet.
    if (info.testTab >= 0 && !state.testTabSet) {
        state.testTabSet = true;
        if (info.testTab < int(sizeof kTestTabCard / sizeof kTestTabCard[0])) {
            const int card = kTestTabCard[info.testTab];
            s.menuFolded = 0x7F & ~(1 << card);
            state.scrollTo = card;
            if (card == kAi) state.fineTune = true;
        } else if (info.testTab == 7) {
            s.menuFolded = 0x7F;
        } else if (info.testTab == 8) {
            state.sheet = 1;
        } else if (info.testTab == 9) {
            state.sheet = 2;
        }
    }
    if (!state.sheetOnly) {
        const ImVec2 size(std::min(px(1040), display.x - px(32)), std::min(px(700), display.y - px(32)));
        ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
        ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(px(620), display.x), std::min(px(360), display.y)), display);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const bool shown = ImGui::Begin("PushFPS Native##menu", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                                                                             ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        if (shown) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 w0 = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
            const float headH = px(52), footH = px(36), railW = ws.x >= px(820) ? px(216) : 0.0f, pad = px(16);
            // ---- The head: the mark, the name, the game, and the two things that act on the whole page.
            {
                mark(ImVec2(w0.x + pad, w0.y + (headH - px(22)) * 0.5f), px(22));
                float x = w0.x + pad + px(30);
                {
                    TitleFont heavy(20.0f);
                    const ImVec2 ts = ImGui::CalcTextSize("PushFPS Native");
                    dl->AddText(ImVec2(x, w0.y + (headH - ts.y) * 0.5f), col(kText), "PushFPS Native");
                    x += ts.x + px(16);
                }
                const bool allFolded = (s.menuFolded & 0x7F) == 0x7F;
                const char* fold = allFolded ? "Expand all" : "Collapse all";
                const float foldW = buttonWidth(fold), closeW = px(36);
                const float right = w0.x + ws.x - pad - closeW - px(8) - foldW;
                char size[48];
                std::snprintf(size, sizeof size, "%u \xc3\x97 %u", info.width, info.height);
                ImGui::SetCursorScreenPos(ImVec2(x, w0.y + (headH - px(26)) * 0.5f));
                if (x + px(260) < right) {
                    chip(info.api);
                    ImGui::SameLine(0, px(8));
                    chip(size);
                }
                ImGui::SetCursorScreenPos(ImVec2(right, w0.y + (headH - ImGui::GetFrameHeight() - px(2)) * 0.5f));
                if (button(fold, Button::Plain)) {
                    s.menuFolded = allFolded ? 0 : 0x7F;
                    changed = true;
                }
                // The cross that closes the menu.
                const ImVec2 c(w0.x + ws.x - pad - closeW, w0.y + (headH - closeW) * 0.5f);
                ImGui::SetCursorScreenPos(c);
                if (ImGui::InvisibleButton("##close", ImVec2(closeW, closeW))) open = false;
                const bool hovered = ImGui::IsItemHovered();
                if (hovered) dl->AddRectFilled(c, ImVec2(c.x + closeW, c.y + closeW), col(kPanelHover), px(8));
                focusRing(c, ImVec2(c.x + closeW, c.y + closeW), px(8));
                const float m = closeW * 0.5f, a = px(6);
                dl->AddLine(ImVec2(c.x + m - a, c.y + m - a), ImVec2(c.x + m + a, c.y + m + a), col(hovered ? kText : kMuted), 1.6f);
                dl->AddLine(ImVec2(c.x + m + a, c.y + m - a), ImVec2(c.x + m - a, c.y + m + a), col(hovered ? kText : kMuted), 1.6f);
                dl->AddLine(ImVec2(w0.x, w0.y + headH), ImVec2(w0.x + ws.x, w0.y + headH), col(kLine), 1.0f);
            }
            const float bodyH = std::max(ws.y - headH - footH, px(60));
            // ---- The list at the left: the page's cards by name. A press opens the card and brings it up.
            if (railW > 0) {
                ImGui::SetCursorScreenPos(ImVec2(w0.x, w0.y + headH + 1));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, px(10)));
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
                if (ImGui::BeginChild("##rail", ImVec2(railW, bodyH - 1), ImGuiChildFlags_AlwaysUseWindowPadding)) {
                    for (int k = 0; k < kCards; ++k)
                        if (navItem(kCardNames[k], state.current == k, railW)) state.scrollTo = k;
                    const float left = ImGui::GetContentRegionAvail().y;
                    {
                        SmallFont small(13.5f);
                        const float need = ImGui::CalcTextSize("Single-player games without anti-cheat only.", nullptr, false, railW - px(40)).y;
                        if (left > need + px(8)) {
                            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + left - need - px(4));
                            ImGui::SetCursorPosX(px(20));
                            ImGui::PushTextWrapPos(railW - px(20));
                            wrapped(kMuted, "Single-player games without anti-cheat only.");
                            ImGui::PopTextWrapPos();
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleVar(2);
                dl->AddLine(ImVec2(w0.x + railW, w0.y + headH), ImVec2(w0.x + railW, w0.y + headH + bodyH), col(kLine), 1.0f);
            }
            // ---- The page.
            ImGui::SetCursorScreenPos(ImVec2(w0.x + railW + 1, w0.y + headH + 1));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
            if (ImGui::BeginChild("##page", ImVec2(ws.x - railW - 1, bodyH - 1), ImGuiChildFlags_AlwaysUseWindowPadding)) {
                Page page{s, changed, state, ImGui::GetWindowPos().y};
                state.current = kFg;
                cardFrameGeneration(page, info);
                cardEnhance(page, info);
                cardHdr(page, info);
                cardPicture(page);
                cardRecording(page, info);
                cardReadout(page);
                cardAbout(page, info);
                // Room under the last card, so any card can be brought to the top.
                ImGui::Dummy(ImVec2(0, std::max(ImGui::GetWindowHeight() - px(120), 0.0f)));
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            // ---- The strip at the foot: what is happening now.
            {
                const float y = w0.y + ws.y - footH;
                dl->AddLine(ImVec2(w0.x, y), ImVec2(w0.x + ws.x, y), col(kLine), 1.0f);
                SmallFont small;
                ImGui::SetCursorScreenPos(ImVec2(w0.x + pad, y + (footH - ImGui::GetTextLineHeight()) * 0.5f));
                char v[48];
                std::snprintf(v, sizeof v, "%.0f FPS", info.gameFps);
                statusItem("Game", v);
                if (info.fgRunning) {
                    std::snprintf(v, sizeof v, "%.0f FPS", info.shownFps);
                    statusItem("Shown", v, kGreen);
                    std::snprintf(v, sizeof v, "%.1f ms", info.fgMs);
                    statusItem("Frame generation", v);
                }
                if (info.enhance.why == enhance::Why::Ok && s.enhance) {
                    std::snprintf(v, sizeof v, "%.1f ms", info.enhance.ms);
                    statusItem("AI picture enhancement", v, info.enhance.ms > 4.0f ? kAmber : kText);
                }
                if (s.hdr && info.displayHdr && !info.gameHdr) statusItem("HDR", "on");
                if (info.record.recording) statusItem("Recording", clock(info.record.recordingSeconds).c_str(), kRed);
                if (info.record.comparing) statusItem("Clip", clock(info.record.compareSeconds).c_str(), kRed);
                const char* hint = "Changes apply at once and are kept for this game. Esc closes.";
                const float hw = ImGui::CalcTextSize(hint).x;
                if (ImGui::GetCursorScreenPos().x + hw + pad < w0.x + ws.x) {
                    ImGui::SetCursorScreenPos(ImVec2(w0.x + ws.x - pad - hw, y + (footH - ImGui::GetTextLineHeight()) * 0.5f));
                    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
                    ImGui::TextUnformatted(hint);
                    ImGui::PopStyleColor();
                } else {
                    ImGui::NewLine();
                }
            }
        }
        ImGui::End();
    }
    // ---- A sheet over it: a clip's or a recording's settings, before it starts.
    if (state.sheet != 0) {
        if (!state.sheetShown) {
            ImGui::OpenPopup("##sheet");
            state.sheetShown = true;
        }
        ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(std::min(px(820), display.x - px(32)), 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(24), px(20)));
        int result = -1;
        if (ImGui::BeginPopupModal("##sheet", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            result = state.sheet == 1 ? sheetCompare(info, s, changed) : sheetRecord(info, s, changed);
            if (state.closeSheet) result = -1;
            if (result != 0) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        if (result != 0) {
            if (result > 0) state.action = int(state.sheet == 1 ? rec::Recorder::Action::ToggleCompare : rec::Recorder::Action::ToggleRecording);
            // A sheet that came up by its key, with the menu closed, takes the menu's place: both go.
            if (state.sheetOnly || result > 0) open = false;
            state.sheet = 0;
            state.sheetShown = false;
            state.sheetOnly = false;
            state.closeSheet = false;
        }
    }
}

}  // namespace pfn::ui
