// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The look PushFPS Native's two interfaces share: the menu inside a game (src/engine/Ui.cpp) and the app
// (launcher/Main.cpp). The family's colours, two weights of one font, and the few parts both are made of:
// a card that folds by its title and says its state in that line, a row with its label at the left and
// its control at the right, a switch, a choice of a few, buttons, a help mark. Header-only; needs Dear
// ImGui and nothing else, so it draws the same in a game and in a window.
//
// Sizes are given in pixels at 100 % and scaled by the style's two factors (the menu's own size setting,
// the screen's DPI): px().
#pragma once
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace pfn::kit {

// Where a label's shown part ends: Dear ImGui's "##" starts the part that only names the item.
inline const char* shownEnd(const char* label) {
    const char* hidden = std::strstr(label, "##");
    return hidden ? hidden : label + std::strlen(label);
}

// ---- Colours: graphite, white, the logo's green --------------------------------------------------------
inline const ImVec4 kInk(0.055f, 0.063f, 0.075f, 1.0f);         // #0e1013: wells (a choice's ground, a field)
inline const ImVec4 kWindow(0.067f, 0.078f, 0.098f, 1.0f);      // #111419
inline const ImVec4 kPanel(0.086f, 0.102f, 0.125f, 1.0f);       // #161a20: a card
inline const ImVec4 kPanelHover(0.110f, 0.129f, 0.161f, 1.0f);  // #1c2129
inline const ImVec4 kLineSoft(0.122f, 0.141f, 0.173f, 1.0f);    // #1f242c: between rows
inline const ImVec4 kLine(0.149f, 0.169f, 0.200f, 1.0f);        // #262b33
inline const ImVec4 kLineStrong(0.224f, 0.251f, 0.290f, 1.0f);  // #39404a: an outline that is a control's
inline const ImVec4 kText(0.925f, 0.937f, 0.953f, 1.0f);        // #eceff3
inline const ImVec4 kTextSoft(0.788f, 0.816f, 0.847f, 1.0f);    // #c9d0d8
inline const ImVec4 kMuted(0.604f, 0.639f, 0.682f, 1.0f);       // #9aa3ae
inline const ImVec4 kGreen(0.553f, 0.949f, 0.216f, 1.0f);       // #8df237: on, chosen, live. Nothing else is green.
inline const ImVec4 kGreenHi(0.698f, 0.969f, 0.322f, 1.0f);     // #b2f752
inline const ImVec4 kGreenInk(0.043f, 0.078f, 0.0f, 1.0f);      // #0b1400: text on green
inline const ImVec4 kAmber(1.0f, 0.741f, 0.329f, 1.0f);         // #ffbd54: a cost, a caution
inline const ImVec4 kRed(1.0f, 0.42f, 0.369f, 1.0f);            // #ff6b5e: recording, refused

inline ImU32 col(const ImVec4& c, float alpha = 1.0f) {
    ImVec4 v = c;
    v.w *= alpha;
    return ImGui::GetColorU32(v);       // carries the style's alpha: a disabled part fades with the rest
}
inline float unit() {
    const ImGuiStyle& st = ImGui::GetStyle();
    return st.FontScaleMain * st.FontScaleDpi;
}
inline float px(float v) { return std::floor(v * unit() + 0.5f); }

// ---- Fonts: the first font of the atlas is the text's, the second (when there is one) the titles' -------
inline constexpr float kBodySize = 17.0f, kTitleSize = 19.0f, kSmallSize = 14.5f;
inline ImFont* titleFont() {
    ImFontAtlas* a = ImGui::GetIO().Fonts;
    return a->Fonts.Size > 1 ? a->Fonts[1] : nullptr;
}
struct TitleFont {
    explicit TitleFont(float size = kTitleSize) { ImGui::PushFont(titleFont(), size); }
    ~TitleFont() { ImGui::PopFont(); }
};
struct SmallFont {
    explicit SmallFont(float size = kSmallSize) { ImGui::PushFont(nullptr, size); }
    ~SmallFont() { ImGui::PopFont(); }
};

// The style both interfaces start from, at 100 % (the app then scales it for the screen).
inline void applyStyle() {
    ImGuiStyle& st = ImGui::GetStyle();
    // From nothing every time, so that scaling it again never adds to an earlier scaling.
    const float base = st.FontSizeBase;
    st = ImGuiStyle();
    st.FontSizeBase = base;
    ImGui::StyleColorsDark(&st);
    st.WindowRounding = 12.0f;
    st.ChildRounding = 0.0f;
    st.PopupRounding = 10.0f;
    st.FrameRounding = 7.0f;
    st.GrabRounding = 6.0f;
    st.ScrollbarRounding = 6.0f;
    st.ScrollbarSize = 12.0f;
    st.WindowPadding = ImVec2(16, 14);
    st.FramePadding = ImVec2(10, 6);
    st.ItemSpacing = ImVec2(10, 8);
    st.WindowBorderSize = 1.0f;
    st.PopupBorderSize = 1.0f;
    st.FrameBorderSize = 0.0f;
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kMuted;
    c[ImGuiCol_WindowBg] = kWindow;        // opaque: a busy game picture behind text is hard to read
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = kPanel;
    c[ImGuiCol_Border] = kLine;
    c[ImGuiCol_FrameBg] = kInk;
    c[ImGuiCol_FrameBgHovered] = kPanelHover;
    c[ImGuiCol_FrameBgActive] = kPanelHover;
    c[ImGuiCol_TitleBg] = kWindow;
    c[ImGuiCol_TitleBgActive] = kWindow;
    c[ImGuiCol_CheckMark] = kGreen;
    c[ImGuiCol_SliderGrab] = kGreen;
    c[ImGuiCol_SliderGrabActive] = kGreenHi;
    c[ImGuiCol_Button] = kPanel;
    c[ImGuiCol_ButtonHovered] = kPanelHover;
    c[ImGuiCol_ButtonActive] = kLine;
    c[ImGuiCol_Header] = kPanelHover;
    c[ImGuiCol_HeaderHovered] = kLine;
    c[ImGuiCol_HeaderActive] = kLine;
    c[ImGuiCol_Separator] = kLine;
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = kLine;
    c[ImGuiCol_ScrollbarGrabHovered] = kLineStrong;
    c[ImGuiCol_ScrollbarGrabActive] = kLineStrong;
    c[ImGuiCol_NavCursor] = kGreen;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.62f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(kGreen.x, kGreen.y, kGreen.z, 0.35f);
}

// ---- Text ------------------------------------------------------------------------------------------------
inline void text(const ImVec4& colour, const char* format, ...) IM_FMTARGS(2);
inline void text(const ImVec4& colour, const char* format, ...) {
    va_list args;
    va_start(args, format);
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    ImGui::TextV(format, args);
    ImGui::PopStyleColor();
    va_end(args);
}
// A line that wraps at the window's edge.
inline void wrapped(const ImVec4& colour, const char* format, ...) IM_FMTARGS(2);
inline void wrapped(const ImVec4& colour, const char* format, ...) {
    va_list args;
    va_start(args, format);
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    ImGui::TextWrappedV(format, args);
    ImGui::PopStyleColor();
    va_end(args);
}

// A ring round whatever the keyboard or a controller is on.
inline void focusRing(const ImVec2& a, const ImVec2& b, float rounding) {
    if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible)
        ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), col(kGreen), rounding + 2, 2.0f);
}

// The help mark: a small "?" in a ring, centred on `at`; its text shows while the pointer rests on it.
inline void helpAt(const ImVec2& at, const char* help) {
    const float r = px(8.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                      ImGui::IsMouseHoveringRect(ImVec2(at.x - r - 2, at.y - r - 2), ImVec2(at.x + r + 2, at.y + r + 2));
    dl->AddCircle(at, r, col(over ? kText : kLineStrong), 20, 1.0f);
    {
        SmallFont lesser(13.0f);
        const ImVec2 s = ImGui::CalcTextSize("?");
        dl->AddText(ImVec2(at.x - s.x * 0.5f, at.y - s.y * 0.5f), col(over ? kText : kMuted), "?");
    }
    if (over && ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(px(400));
        ImGui::TextUnformatted(help);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// ---- Controls --------------------------------------------------------------------------------------------
inline constexpr float kSwitchW = 40.0f, kSwitchH = 22.0f;

// A switch, drawn at the cursor. Returns whether it was pressed (and has then changed *v).
inline bool toggle(const char* id, bool* v) {
    const float w = px(kSwitchW), h = px(kSwitchH);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h));
    if (pressed) *v = !*v;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + w, p.y + h);
    if (*v) {
        dl->AddRectFilled(p, q, col(hovered ? kGreenHi : kGreen), h * 0.5f);
        dl->AddCircleFilled(ImVec2(q.x - h * 0.5f, p.y + h * 0.5f), h * 0.5f - px(3), col(kGreenInk), 20);
    } else {
        dl->AddRectFilled(p, q, col(kInk), h * 0.5f);
        dl->AddRect(p, q, col(hovered ? kMuted : kLineStrong), h * 0.5f);
        dl->AddCircleFilled(ImVec2(p.x + h * 0.5f, p.y + h * 0.5f), h * 0.5f - px(4), col(kMuted), 20);
    }
    focusRing(p, q, h * 0.5f);
    return pressed;
}

inline constexpr float kSegH = 30.0f;
inline float segWidth(const char* const* items, int n) {
    float w = px(3);
    for (int k = 0; k < n; ++k) w += ImGui::CalcTextSize(items[k]).x + px(24) + px(3);
    return w;
}
// A choice of a few, side by side; the chosen one is green. Drawn at the cursor.
inline bool segmented(const char* id, int* v, const char* const* items, int n) {
    const float h = px(kSegH), pad = px(3);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float total = segWidth(items, n);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + total, p.y + h), col(kInk), px(8));
    dl->AddRect(p, ImVec2(p.x + total, p.y + h), col(kLine), px(8));
    bool changed = false;
    float x = p.x + pad;
    ImGui::PushID(id);
    for (int k = 0; k < n; ++k) {
        const ImVec2 ts = ImGui::CalcTextSize(items[k]);
        const float w = ts.x + px(24);
        const ImVec2 a(x, p.y + pad), b(x + w, p.y + h - pad);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(k);
        if (ImGui::InvisibleButton("##s", ImVec2(w, h - 2 * pad)) && *v != k) {
            *v = k;
            changed = true;
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        if (*v == k) dl->AddRectFilled(a, b, col(kGreen), px(6));
        else if (hovered) dl->AddRectFilled(a, b, col(kPanelHover), px(6));
        focusRing(a, b, px(6));
        {
            // The chosen one in the heavier face, without changing its width (it is measured in the lighter).
            const ImVec4& c = *v == k ? kGreenInk : hovered ? kText : kMuted;
            dl->AddText(ImVec2(x + (w - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), col(c), items[k]);
        }
        x += w + pad;
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(total, h));
    return changed;
}

enum class Button { Plain, Primary, Quiet };
// A button. Plain: an outline. Primary: green, the one thing a place is for. Quiet: text alone.
inline bool button(const char* label, Button kind = Button::Plain, float width = 0.0f) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, px(8));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(px(14), px(7)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, kind == Button::Plain ? 1.0f : 0.0f);
    if (kind == Button::Primary) {
        ImGui::PushStyleColor(ImGuiCol_Button, kGreen);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kGreenHi);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kGreen);
        ImGui::PushStyleColor(ImGuiCol_Text, kGreenInk);
        ImGui::PushStyleColor(ImGuiCol_Border, kGreen);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kPanelHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kLine);
        ImGui::PushStyleColor(ImGuiCol_Text, kind == Button::Quiet ? kMuted : kText);
        ImGui::PushStyleColor(ImGuiCol_Border, kLineStrong);
    }
    bool pressed;
    if (kind == Button::Primary) {
        TitleFont heavy(kBodySize);
        pressed = ImGui::Button(label, ImVec2(width, 0));
    } else {
        pressed = ImGui::Button(label, ImVec2(width, 0));
    }
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(3);
    return pressed;
}
inline float buttonWidth(const char* label) { return ImGui::CalcTextSize(label, nullptr, true).x + px(28); }

// A small label in an outline (the game's API, its size), at the cursor; the next thing follows on the line.
inline void chip(const char* label, const ImVec4& colour = kMuted) {
    SmallFont lesser;
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 size(ts.x + px(16), ts.y + px(6));
    ImGui::Dummy(size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), col(kLine), px(6));
    dl->AddText(ImVec2(p.x + px(8), p.y + px(3)), col(colour), label);
}

// ---- A card that folds ---------------------------------------------------------------------------------
struct CardState {
    ImVec2 min;
    float w = 0;
    bool active = false;
    ImDrawListSplitter layers;
};
inline CardState& cardState() {
    static thread_local CardState s;
    return s;
}
inline constexpr float kCardHead = 50.0f, kCardIndent = 44.0f, kCardPad = 16.0f;

// A card: its title line (chevron, title, a summary of its state, and a switch when it is a feature that
// can be on or off), then its rows while it is open. A press on the title line folds or opens it; the
// switch is its own target. Returns whether the rows are to be drawn; endCard() in either case.
//   open      the fold, kept by the caller
//   on        the feature's switch, or null for a card without one; `onChanged` is set when it was pressed
//   canSwitch false greys the switch (the feature cannot be here)
inline bool beginCard(const char* id, const char* title, const char* summary, bool* open, bool* on = nullptr, bool* onChanged = nullptr, bool canSwitch = true,
                      const ImVec4& summaryColour = kMuted) {
    ImGui::PushID(id);
    CardState& c = cardState();
    c.min = ImGui::GetCursorScreenPos();
    c.w = ImGui::GetContentRegionAvail().x;
    c.active = true;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    c.layers.Split(dl, 3);              // 0 the card's ground, 1 what lights up under the pointer, 2 everything else
    c.layers.SetCurrentChannel(dl, 2);
    const float hh = px(kCardHead), pad = px(kCardPad);
    const float switchSpace = on ? px(kSwitchW) + pad + px(8) : pad;
    if (ImGui::InvisibleButton("##head", ImVec2(std::max(c.w - switchSpace, 1.0f), hh))) *open = !*open;
    const bool hovered = ImGui::IsItemHovered();
    focusRing(c.min, ImVec2(c.min.x + c.w - switchSpace, c.min.y + hh), px(10));
    if (hovered) {
        c.layers.SetCurrentChannel(dl, 1);
        dl->AddRectFilled(c.min, ImVec2(c.min.x + c.w, c.min.y + hh), col(kPanelHover), px(10), *open ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll);
        c.layers.SetCurrentChannel(dl, 2);
    }
    {
        // The chevron: down while open, right while folded.
        const ImVec2 m(c.min.x + px(22), c.min.y + hh * 0.5f);
        const float a = px(4.5f);
        const ImU32 chevron = col(hovered ? kText : kMuted);
        if (*open) {
            dl->AddLine(ImVec2(m.x - a, m.y - a * 0.5f), ImVec2(m.x, m.y + a * 0.5f), chevron, 1.6f);
            dl->AddLine(ImVec2(m.x, m.y + a * 0.5f), ImVec2(m.x + a, m.y - a * 0.5f), chevron, 1.6f);
        } else {
            dl->AddLine(ImVec2(m.x - a * 0.5f, m.y - a), ImVec2(m.x + a * 0.5f, m.y), chevron, 1.6f);
            dl->AddLine(ImVec2(m.x + a * 0.5f, m.y), ImVec2(m.x - a * 0.5f, m.y + a), chevron, 1.6f);
        }
    }
    float x = c.min.x + px(kCardIndent);
    const float right = c.min.x + c.w - switchSpace;
    {
        TitleFont heavy;
        const ImVec2 ts = ImGui::CalcTextSize(title);
        dl->AddText(ImVec2(x, c.min.y + (hh - ts.y) * 0.5f), col(kText), title);
        x += ts.x + px(14);
    }
    if (summary && summary[0] && x < right - px(40)) {
        SmallFont lesser(15.0f);
        const ImVec2 ts = ImGui::CalcTextSize(summary);
        dl->PushClipRect(ImVec2(x, c.min.y), ImVec2(right - px(4), c.min.y + hh), true);
        dl->AddText(ImVec2(x, c.min.y + (hh - ts.y) * 0.5f + px(1)), col(summaryColour), summary);
        dl->PopClipRect();
    }
    if (on) {
        ImGui::SetCursorScreenPos(ImVec2(c.min.x + c.w - pad - px(kSwitchW), c.min.y + (hh - px(kSwitchH)) * 0.5f));
        if (!canSwitch) ImGui::BeginDisabled();
        const bool pressed = toggle("##on", on);
        if (!canSwitch) ImGui::EndDisabled();
        if (pressed && onChanged) *onChanged = true;
    }
    ImGui::SetCursorScreenPos(ImVec2(c.min.x, c.min.y + hh));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    return *open;
}
inline void endCard() {
    CardState& c = cardState();
    ImGui::Dummy(ImVec2(0, 0));         // the card ends where its last row ended
    const ImVec2 max(c.min.x + c.w, std::max(ImGui::GetCursorScreenPos().y, c.min.y + px(kCardHead)));
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    c.layers.SetCurrentChannel(dl, 0);
    dl->AddRectFilled(c.min, max, col(kPanel), px(10));
    dl->AddRect(c.min, max, col(kLine), px(10));
    c.layers.Merge(dl);
    c.active = false;
    ImGui::PopID();
    ImGui::SetCursorScreenPos(ImVec2(c.min.x, max.y));
    ImGui::Dummy(ImVec2(c.w, px(12)));
}

// ---- Rows ------------------------------------------------------------------------------------------------
struct Row {
    ImVec2 min, after;
    float h = 0, left = 0, right = 0, labelEnd = 0;
};
// A row: a hairline, the label at the left with its help mark, and room at the right for a control placed
// with place(). In a card it is indented under the card's title; outside one it spans what is there.
inline Row beginRow(const char* label, const char* help = nullptr, float height = 0.0f, const ImVec4& labelColour = kText) {
    const CardState& c = cardState();
    Row r;
    const float w = ImGui::GetContentRegionAvail().x;
    r.h = height > 0 ? height : px(42);
    r.min = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, r.h));
    r.after = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddLine(r.min, ImVec2(r.min.x + w, r.min.y), col(kLineSoft), 1.0f);
    r.left = r.min.x + (c.active ? px(kCardIndent) : 0.0f);
    r.right = r.min.x + w - (c.active ? px(kCardPad) : 0.0f);
    const char* end = shownEnd(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, end);
    dl->AddText(ImVec2(r.left, r.min.y + (r.h - ts.y) * 0.5f), col(labelColour), label, end);
    r.labelEnd = r.left + ts.x;
    if (help && help[0]) {
        helpAt(ImVec2(r.labelEnd + px(17), r.min.y + r.h * 0.5f), help);
        r.labelEnd += px(28);
    }
    return r;
}
// The cursor where a control w x h sits: at the row's right, centred on it.
inline void place(const Row& r, float w, float h) { ImGui::SetCursorScreenPos(ImVec2(r.right - w, r.min.y + (r.h - h) * 0.5f)); }
inline void endRow(const Row& r) { ImGui::SetCursorScreenPos(r.after); }
// A few small words left of the control (what something costs, why it is greyed), when there is room.
inline void rowNote(const Row& r, float controlWidth, const char* words, const ImVec4& colour = kMuted) {
    if (!words || !words[0]) return;
    SmallFont lesser;
    const ImVec2 ts = ImGui::CalcTextSize(words);
    const float x = r.right - controlWidth - px(12) - ts.x;
    if (x < r.labelEnd + px(12)) return;
    ImGui::GetWindowDrawList()->AddText(ImVec2(x, r.min.y + (r.h - ts.y) * 0.5f), col(colour), words);
}

inline bool toggleRow(const char* label, bool* v, const char* help = nullptr, const char* note = nullptr, const ImVec4& noteColour = kMuted) {
    const Row r = beginRow(label, help);
    rowNote(r, px(kSwitchW), note, noteColour);
    place(r, px(kSwitchW), px(kSwitchH));
    ImGui::PushID(label);
    const bool pressed = toggle("##t", v);
    ImGui::PopID();
    endRow(r);
    return pressed;
}

inline bool comboRow(const char* label, int* v, const char* const* items, int n, const char* help = nullptr, float width = 260.0f) {
    const Row r = beginRow(label, help);
    const float w = std::min(px(width), std::max(r.right - r.labelEnd - px(16), px(120)));
    place(r, w, ImGui::GetFrameHeight());
    ImGui::SetNextItemWidth(w);
    ImGui::PushID(label);
    // The field with a chevron of its own inside it (Dear ImGui's arrow is a button beside the field).
    bool changed = false;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const char* shown = *v >= 0 && *v < n ? items[*v] : "";
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(px(12), ImGui::GetStyle().FramePadding.y));
    if (ImGui::BeginCombo("##c", "", ImGuiComboFlags_NoArrowButton)) {
        for (int k = 0; k < n; ++k) {
            const bool chosen = k == *v;
            if (ImGui::Selectable(items[k], chosen) && !chosen) {
                *v = k;
                changed = true;
            }
            if (chosen) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::PopStyleVar();
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float h = ImGui::GetFrameHeight(), mid = p.y + h * 0.5f, cx = p.x + w - px(16), s = px(4);
        dl->PushClipRect(p, ImVec2(p.x + w - px(30), p.y + h), true);
        dl->AddText(ImVec2(p.x + px(12), p.y + (h - ImGui::GetTextLineHeight()) * 0.5f), col(kText), shown);
        dl->PopClipRect();
        const ImVec2 pts[3] = {ImVec2(cx - s, mid - s * 0.5f), ImVec2(cx, mid + s * 0.5f), ImVec2(cx + s, mid - s * 0.5f)};
        dl->AddPolyline(pts, 3, col(kMuted), std::max(1.0f, px(1.5f)), 0);
    }
    ImGui::PopID();
    endRow(r);
    return changed;
}

// A choice of a few; where the row is too narrow for them side by side, the same choice as a list.
inline bool segRow(const char* label, int* v, const char* const* items, int n, const char* help = nullptr, const char* note = nullptr, const ImVec4& noteColour = kMuted) {
    const Row r = beginRow(label, help);
    const float w = segWidth(items, n);
    bool changed = false;
    ImGui::PushID(label);
    if (w <= r.right - r.labelEnd - px(16)) {
        rowNote(r, w, note, noteColour);
        place(r, w, px(kSegH));
        changed = segmented("##s", v, items, n);
    } else {
        const float cw = std::max(r.right - r.labelEnd - px(16), px(120));
        place(r, cw, ImGui::GetFrameHeight());
        ImGui::SetNextItemWidth(cw);
        changed = ImGui::Combo("##c", v, items, n);
    }
    ImGui::PopID();
    endRow(r);
    return changed;
}

inline constexpr float kSliderW = 280.0f;
inline bool sliderRow(const char* label, float* v, float low, float high, const char* format, const char* help = nullptr, ImGuiSliderFlags flags = 0) {
    const Row r = beginRow(label, help);
    const float w = std::min(px(kSliderW), std::max(r.right - r.labelEnd - px(16), px(120)));
    place(r, w, ImGui::GetFrameHeight());
    ImGui::SetNextItemWidth(w);
    ImGui::PushID(label);
    const bool changed = ImGui::SliderFloat("##v", v, low, high, format, flags | ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopID();
    endRow(r);
    return changed;
}
inline bool sliderRow(const char* label, int* v, int low, int high, const char* format, const char* help = nullptr) {
    const Row r = beginRow(label, help);
    const float w = std::min(px(kSliderW), std::max(r.right - r.labelEnd - px(16), px(120)));
    place(r, w, ImGui::GetFrameHeight());
    ImGui::SetNextItemWidth(w);
    ImGui::PushID(label);
    const bool changed = ImGui::SliderInt("##v", v, low, high, format, ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopID();
    endRow(r);
    return changed;
}

// A row that only says something: the label at the left, the words at the right.
inline void textRow(const char* label, const char* value, const char* help = nullptr, const ImVec4& colour = kTextSoft) {
    const Row r = beginRow(label, help);
    const ImVec2 ts = ImGui::CalcTextSize(value);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float x = std::max(r.right - ts.x, r.labelEnd + px(16));
    dl->PushClipRect(ImVec2(x, r.min.y), ImVec2(r.right, r.min.y + r.h), true);
    dl->AddText(ImVec2(x, r.min.y + (r.h - ts.y) * 0.5f), col(colour), value);
    dl->PopClipRect();
    endRow(r);
}

// A paragraph inside a card, under a hairline: what a feature is doing, or why it cannot be here.
inline void noteRow(const ImVec4& colour, const char* format, ...) IM_FMTARGS(2);
inline void noteRow(const ImVec4& colour, const char* format, ...) {
    const CardState& c = cardState();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddLine(p, ImVec2(p.x + w, p.y), col(kLineSoft), 1.0f);
    const float left = c.active ? px(kCardIndent) : 0.0f, right = c.active ? px(kCardPad) : 0.0f;
    ImGui::SetCursorScreenPos(ImVec2(p.x + left, p.y + px(10)));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - left - right);
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    {
        SmallFont lesser(15.0f);
        va_list args;
        va_start(args, format);
        ImGui::TextWrappedV(format, args);
        va_end(args);
    }
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    ImGui::SetCursorScreenPos(ImVec2(p.x, ImGui::GetCursorScreenPos().y));
    ImGui::Dummy(ImVec2(w, px(10)));
}

// A row of buttons at the right, under a label. `draw` draws them (button(), SameLine()); `width` is what
// they take together.
template <class Draw> inline void buttonsRow(const char* label, float width, Draw draw, const char* help = nullptr) {
    const Row r = beginRow(label, help, px(48));
    place(r, std::min(width, std::max(r.right - r.labelEnd - px(16), px(80))), ImGui::GetFrameHeight() + px(2));
    ImGui::PushID(label);
    draw();
    ImGui::PopID();
    endRow(r);
}

// An entry of the list at the left: the page's parts by name. Chosen: brighter, with the green bar.
inline bool navItem(const char* label, bool chosen, float width) {
    const float h = px(38);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(width, h));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + width, p.y + h);
    if (chosen) {
        dl->AddRectFilled(p, q, col(kPanel));
        dl->AddRectFilled(p, ImVec2(p.x + px(3), q.y), col(kGreen));
    } else if (hovered) {
        dl->AddRectFilled(p, q, col(kPanel, 0.6f));
    }
    focusRing(p, q, 0);
    const char* end = shownEnd(label);
    dl->PushClipRect(p, ImVec2(q.x - px(6), q.y), true);
    dl->AddText(ImVec2(p.x + px(20), p.y + (h - ImGui::GetTextLineHeight()) * 0.5f), col(chosen || hovered ? kText : kMuted), label, end);
    dl->PopClipRect();
    return pressed;
}

// The mark: the family's two chevrons, drawn (no picture file), `size` high with its top left at `p`.
inline void mark(const ImVec2& p, float size) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float t = size * 0.13f, h = size * 0.56f, w = size * 0.32f, y = p.y + size * 0.5f;
    for (int k = 0; k < 2; ++k) {
        const float x = p.x + size * (0.12f + 0.38f * float(k));
        const ImVec2 pts[3] = {ImVec2(x, y - h * 0.5f), ImVec2(x + w, y), ImVec2(x, y + h * 0.5f)};
        dl->AddPolyline(pts, 3, col(kGreen), t);
    }
}

// One value of the strip at a window's foot: a quiet name and its figure, then a gap.
inline void statusItem(const char* name, const char* value, const ImVec4& valueColour = kText) {
    SmallFont lesser;
    ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
    ImGui::TextUnformatted(name);
    ImGui::PopStyleColor();
    ImGui::SameLine(0, px(6));
    ImGui::PushStyleColor(ImGuiCol_Text, valueColour);
    ImGui::TextUnformatted(value);
    ImGui::PopStyleColor();
    ImGui::SameLine(0, px(22));
}

}  // namespace pfn::kit
