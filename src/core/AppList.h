// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The app's two small files in %LOCALAPPDATA%\PushFPS Native, without Windows (tests/unit/FamilyTests.cpp).
//
//   app.ini        the safety notice and the list of games. PushFPS's Native mode reads and writes this
//                  file too (its include/veyra/ui/PushNativeFiles.h), and when it writes it keeps only
//                  those two things. So nothing else is kept here: a line PushFPS does not know would be
//                  gone the next time PushFPS saved the list.
//   app-view.ini   what is this app's alone: which cards are folded, whether games are found by
//                  themselves, the goal of "Optimise this game", the found games that were hidden.
//
// The shape of app.ini is part of what the PushFPS family agrees on (docs/FAMILY_CONTRACT.md): a comment
// line, "AcceptedSafetyNotice=1" when the notice was read, one "Game=<path>" a game. It only ever changes
// by lines that a reader which does not know them can lose without harm.
#pragma once
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace pfn::applist {

struct Shared {
    bool accepted = false;
    std::vector<std::string> games;      // UTF-8 paths, in the order they were added
};
struct View {
    int folded = 0x7FC;                  // one bit a card
    bool findGames = true;
    int goal = 1;                        // 0 lower delay, 1 balanced, 2 quality
    std::vector<std::string> hidden;     // found games the person hid
};

namespace detail {
template <class Each>
inline void lines(const std::string& text, Each each) {
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        each(line);
    }
}
inline bool oneLine(const std::string& s) { return s.find('\n') == std::string::npos && s.find('\r') == std::string::npos; }
}  // namespace detail

inline Shared parseShared(const std::string& text) {
    Shared a;
    detail::lines(text, [&](const std::string& line) {
        if (line == "AcceptedSafetyNotice=1") a.accepted = true;
        else if (line.rfind("Game=", 0) == 0 && line.size() > 5 && a.games.size() < 500) {
            const std::string g = line.substr(5);
            if (std::find(a.games.begin(), a.games.end(), g) == a.games.end()) a.games.push_back(g);
        }
    });
    return a;
}
inline std::string writeShared(const Shared& a) {
    std::string text = "; PushFPS Native app: the games you added.\n";
    if (a.accepted) text += "AcceptedSafetyNotice=1\n";
    for (const std::string& g : a.games)
        if (!g.empty() && detail::oneLine(g)) text += "Game=" + g + "\n";
    return text;
}

// The view's lines, from its own file; and from app.ini, where builds before this file existed kept them
// (`into` is changed only by the lines that are there).
inline void readView(const std::string& text, View& into) {
    detail::lines(text, [&](const std::string& line) {
        if (line.rfind("Folded=", 0) == 0) into.folded = std::atoi(line.c_str() + 7) & 0x7FF;
        else if (line == "FindGames=0") into.findGames = false;
        else if (line == "FindGames=1") into.findGames = true;
        else if (line.rfind("Goal=", 0) == 0) into.goal = std::clamp(std::atoi(line.c_str() + 5), 0, 2);
        else if (line.rfind("Hidden=", 0) == 0 && line.size() > 7 && into.hidden.size() < 2000) {
            const std::string g = line.substr(7);
            if (std::find(into.hidden.begin(), into.hidden.end(), g) == into.hidden.end()) into.hidden.push_back(g);
        }
    });
}
inline std::string writeView(const View& v) {
    std::string text = "; PushFPS Native app: how its window is set up, and the found games you hid.\n";
    text += "Folded=" + std::to_string(v.folded & 0x7FF) + "\n";
    text += std::string("FindGames=") + (v.findGames ? "1" : "0") + "\n";
    text += "Goal=" + std::to_string(std::clamp(v.goal, 0, 2)) + "\n";
    for (const std::string& g : v.hidden)
        if (!g.empty() && detail::oneLine(g)) text += "Hidden=" + g + "\n";
    return text;
}

}  // namespace pfn::applist
