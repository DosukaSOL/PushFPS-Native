// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The rows the menu inside a game and the app both show, word for word: what a recording is, what a
// comparison clip is, the fine-tuning of AI picture enhancement. On src/ui/Kit.h. Header-only.
#pragma once
#include "../core/Settings.h"
#include "Kit.h"

#include <cmath>

namespace pfn::rows {

using namespace kit;

inline const char* sizeName(int recordSize) {
    return recordSize <= 0 ? "The game's size" : recordSize >= 2160 ? "4K" : recordSize >= 1440 ? "1440p" : recordSize >= 1080 ? "1080p" : "720p";
}
inline const char* const kQualityNames[] = {"Best", "High", "Smaller files"};
inline const char* const kLayoutNames[] = {"Split", "Side by side", "Top and bottom", "Swipe"};
inline const char* const kPictureNames[] = {"Standard", "High", "Near lossless"};

// A whole percentage; at its neutral value it says so in words.
inline bool percentRow(const char* label, int& value, int low, int high, int neutral, const char* neutralText, const char* help = nullptr) {
    return sliderRow(label, &value, low, high, value == neutral && neutralText ? neutralText : "%d %%", help);
}

// AI picture enhancement's fine-tuning: ten controls most people never touch, and the way back.
inline void fineTuneRows(Settings& s, bool& changed) {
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

// ---- The key that opens the menu, chosen from a list (the app; inside the game the menu takes the key pressed) ----
struct KeyChoice {
    int vk;
    const char* name;
};
inline const KeyChoice kMenuKeys[] = {
    {0x41, "A"}, {0x42, "B"}, {0x43, "C"}, {0x44, "D"}, {0x45, "E"}, {0x46, "F"}, {0x47, "G"}, {0x48, "H"}, {0x49, "I"}, {0x4A, "J"}, {0x4B, "K"}, {0x4C, "L"}, {0x4D, "M"},
    {0x4E, "N"}, {0x4F, "O"}, {0x50, "P"}, {0x51, "Q"}, {0x52, "R"}, {0x53, "S"}, {0x54, "T"}, {0x55, "U"}, {0x56, "V"}, {0x57, "W"}, {0x58, "X"}, {0x59, "Y"}, {0x5A, "Z"},
    {0x30, "0"}, {0x31, "1"}, {0x32, "2"}, {0x33, "3"}, {0x34, "4"}, {0x35, "5"}, {0x36, "6"}, {0x37, "7"}, {0x38, "8"}, {0x39, "9"},
    {0x70, "F1"}, {0x71, "F2"}, {0x72, "F3"}, {0x73, "F4"}, {0x74, "F5"}, {0x75, "F6"}, {0x76, "F7"}, {0x77, "F8"}, {0x78, "F9"}, {0x79, "F10"}, {0x7A, "F11"}, {0x7B, "F12"},
    {0x2D, "Insert"}, {0x2E, "Delete"}, {0x24, "Home"}, {0x23, "End"}, {0x21, "Page Up"}, {0x22, "Page Down"}, {0x13, "Pause"}, {0x91, "Scroll Lock"},
};
inline constexpr int kMenuKeyCount = int(sizeof kMenuKeys / sizeof kMenuKeys[0]);

// The key's name where it is one of the list's; null for another key (one taken inside the game).
inline const char* menuKeyName(int vk) {
    for (const KeyChoice& k : kMenuKeys)
        if (k.vk == vk) return k.name;
    return nullptr;
}

// "Ctrl+Shift+N", as the menu inside the game says it.
inline std::string menuKeyText(const Settings& s) {
    std::string t;
    if (s.menuCtrl) t += "Ctrl+";
    if (s.menuShift) t += "Shift+";
    if (s.menuAlt) t += "Alt+";
    const char* name = menuKeyName(s.menuKey);
    return t + (name ? name : "another key");
}

// The two rows the app chooses the menu's key with.
inline void menuKeyRows(Settings& s, bool& changed) {
    {
        const char* names[kMenuKeyCount + 1];
        int at = kMenuKeyCount;      // a key that is not in the list: it stays until another is chosen
        for (int k = 0; k < kMenuKeyCount; ++k) {
            names[k] = kMenuKeys[k].name;
            if (kMenuKeys[k].vk == s.menuKey) at = k;
        }
        names[kMenuKeyCount] = "Another key (chosen in the game)";
        const int was = at;
        if (comboRow("The menu's key", &at, names, at == kMenuKeyCount ? kMenuKeyCount + 1 : kMenuKeyCount,
                     "The key that opens PushFPS Native's menu inside the game, with the keys held below. Inside the game the menu can take any key you press.", 220.0f) &&
            at != was && at < kMenuKeyCount) {
            s.menuKey = kMenuKeys[at].vk;
            changed = true;
        }
    }
    {
        // Held with it: three keys, each on or off.
        const float bw = px(64), gap = px(6);
        const Row r = beginRow("Held with", "Recording, the replay, comparison clips and markers use the same held keys with R, S, C and M.");
        place(r, bw * 3 + gap * 2, ImGui::GetFrameHeight());
        bool* held[3] = {&s.menuCtrl, &s.menuShift, &s.menuAlt};
        const char* labels[3] = {"Ctrl", "Shift", "Alt"};
        for (int k = 0; k < 3; ++k) {
            if (k) ImGui::SameLine(0, gap);
            if (button(labels[k], *held[k] ? Button::Primary : Button::Plain, bw)) {
                *held[k] = !*held[k];
                changed = true;
            }
        }
        endRow(r);
    }
}

// Whether any of the fine-tuning is away from the model's own.
inline bool fineTuned(const Settings& s) {
    enhance::Controls plain;
    plain.tone = s.look.tone;
    plain.detail = s.look.detail;
    const enhance::Controls& a = s.look;
    return a.total != plain.total || a.brighten != plain.brighten || a.darken != plain.darken || a.color != plain.color || a.shadows != plain.shadows ||
           a.midtones != plain.midtones || a.highlights != plain.highlights || a.hue != plain.hue || a.maxBrighten != plain.maxBrighten || a.maxDarken != plain.maxDarken;
}

// The rows that say what a recording is: shared by the card and by the sheet that comes up before one starts.
inline void recordingRows(Settings& s, bool& changed) {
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

// One of the four layouts as a small picture: the game's own frames in grey, PushFPS Native's in green.
inline bool layoutTile(int layout, bool chosen, float w) {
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
    SmallFont lesser(15.0f);
    const ImVec2 ts = ImGui::CalcTextSize(names[layout]);
    dl->PushClipRect(ImVec2(p.x + px(6), p.y), ImVec2(q.x - px(6), q.y), true);
    dl->AddText(ImVec2(p.x + (w - ts.x) * 0.5f, q.y - px(12) - ts.y), col(chosen || hovered ? kText : kTextSoft), names[layout]);
    dl->PopClipRect();
    return pressed;
}

// What a comparison clip is: the four layouts as small pictures, then its length, size, picture quality and
// (for the swipe) how often the line starts across. In a card the pictures are indented with the rows.
inline void compareRows(Settings& s, bool& changed) {
    {
        const CardState& c = cardState();
        const float left = c.active ? px(kCardIndent) : 0.0f, right = c.active ? px(kCardPad) : 0.0f;
        ImGui::Dummy(ImVec2(0, px(10)));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + left);
        const float gap = px(10), w = (ImGui::GetContentRegionAvail().x - right - 3 * gap) / 4.0f;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, px(8)));
        for (int k = 0; k < 4; ++k) {
            if (k) ImGui::SameLine(0, gap);
            if (layoutTile(k, s.compareLayout == k, w) && s.compareLayout != k) { s.compareLayout = k; changed = true; }
        }
        ImGui::Dummy(ImVec2(0, px(2)));
        ImGui::PopStyleVar();
    }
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
    ImGui::PopStyleVar();
}

}  // namespace pfn::rows
