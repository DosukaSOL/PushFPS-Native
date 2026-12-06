// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The rows the menu inside a game and the app both show, word for word: what a recording is, and what a
// comparison clip is. On src/ui/Kit.h. Header-only.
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
