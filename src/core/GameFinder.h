// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Finding a game's own program, without Windows (tested on its own: tests/unit/FinderTests.cpp).
//
// PushFPS Native has to sit beside the program that draws the game. Many games are started by a small
// program in their top folder that only starts the real one deeper down (every Unreal Engine game:
// <Project>\Binaries\Win64\<Game>.exe). Beside the starter, PushFPS Native is never loaded and nothing
// happens: the first person to try a Steam game with it chose exactly that.
//
// And the list of the Steam games on this PC, from Steam's own files (no network): libraryfolders.vdf
// names the libraries, each appmanifest_<id>.acf a game.
#pragma once
#include <string>
#include <vector>

#include "SteamInfo.h"

namespace pfn::finder {

inline std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

// ---- Steam's libraries and games

// The "path" values of libraryfolders.vdf (and of the older layout, whose keys are "1", "2", ...).
inline std::vector<std::string> libraryPaths(const std::string& text) {
    std::vector<std::string> out;
    std::vector<std::string> words;
    // Every quoted word, with \\ and \" undone.
    for (size_t i = 0; i < text.size() && words.size() < 100000; ++i) {
        if (text[i] != '"') continue;
        std::string w;
        size_t j = i + 1;
        for (; j < text.size() && text[j] != '"'; ++j) {
            if (text[j] == '\\' && j + 1 < text.size()) ++j;
            w += text[j];
        }
        if (j >= text.size()) break;
        words.push_back(w);
        i = j;
    }
    auto add = [&](const std::string& p) {
        if (p.size() < 3 || p.size() > 1024) return;
        for (const std::string& o : out)
            if (lower(o) == lower(p)) return;
        out.push_back(p);
    };
    for (size_t k = 0; k + 1 < words.size(); ++k) {
        const std::string key = lower(words[k]);
        const bool numbered = !key.empty() && key.size() < 4 && key.find_first_not_of("0123456789") == std::string::npos;
        // New layout: "path" "D:\\SteamLibrary". Old layout: "1" "D:\\SteamLibrary" (a number followed by a path, not by a section).
        if (key == "path") add(words[k + 1]);
        else if (numbered && words[k + 1].size() > 2 && words[k + 1][1] == ':') add(words[k + 1]);
    }
    return out;
}

struct Manifest {
    unsigned appid = 0;
    std::string name, installdir;
    bool installed = false;        // StateFlags says fully installed
};

inline Manifest manifestOf(const std::string& acf) {
    Manifest m;
    const std::string id = steam::acfValue(acf, "appid");
    if (id.empty() || id.size() > 10 || id.find_first_not_of("0123456789") != std::string::npos) return m;
    unsigned long long v = 0;
    for (char c : id) v = v * 10 + unsigned(c - '0');
    if (v == 0 || v > 0xFFFFFFFFull) return m;
    m.appid = unsigned(v);
    m.name = steam::acfValue(acf, "name");
    m.installdir = steam::acfValue(acf, "installdir");
    const std::string flags = steam::acfValue(acf, "StateFlags");
    unsigned f = 0;
    for (char c : flags)
        if (c >= '0' && c <= '9' && f < 100000000u) f = f * 10 + unsigned(c - '0');
    m.installed = flags.empty() || (f & 4u) != 0;
    return m;
}

// Things Steam installs that are not games: its runtimes and redistributables.
inline bool notAGame(const Manifest& m) {
    const std::string n = lower(m.name);
    return m.appid == 228980 || n.find("steamworks common") == 0 || n.find("steam linux runtime") == 0 || n.find("proton ") == 0 || n == "steamvr" || m.installdir.empty() ||
           m.installdir.find_first_of("\\/:") != std::string::npos || m.installdir == "." || m.installdir == "..";
}

// ---- The game's own program behind a starter

// File names of programs that come with games and are not the game.
inline bool helperName(const std::string& fileName) {
    const std::string n = lower(fileName);
    static const char* kHelpers[] = {"crashreport", "crashhandler", "crashpad", "crashsender", "unrealcefsubprocess", "epicwebhelper", "prereq", "vc_redist", "vcredist",
                                     "dxsetup", "dotnet", "unins", "setup", "redist", "notification_helper", "cefprocess", "subprocess", "webhelper", "easyanticheat",
                                     "battleye", "beservice", "launcher", "updater", "bootstrap", "shadercompile", "unrealpak", "editor"};
    for (const char* h : kHelpers)
        if (n.find(h) != std::string::npos) return true;
    return false;
}

// A program in a folder below the chosen one.
struct Candidate {
    std::string rel;                   // relative to the chosen program's folder, with backslashes
    unsigned long long size = 0;
    bool graphics = false;             // it links a graphics library
};

constexpr unsigned long long kStarterAtMost = 8ull * 1024 * 1024;        // a starter is small
constexpr unsigned long long kGameAtLeast = 8ull * 1024 * 1024;          // a game's program that links no graphics library by name is large

// The game's own program when `chosen` only starts it: a small program that links no graphics library,
// with exactly one program that can be the game in an Unreal Engine folder below it
// (<anything but Engine>\Binaries\Win64|Win32|WinGDK\<name>.exe). Its relative path; empty when the chosen
// program is the game as far as can be told, or when there is doubt (then nothing is changed).
inline std::string realProgram(const std::string& chosenName, unsigned long long chosenSize, bool chosenLinksGraphics, const std::vector<Candidate>& below) {
    if (chosenLinksGraphics || chosenSize > kStarterAtMost) return {};
    std::string stem = lower(chosenName);
    if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".exe") == 0) stem.resize(stem.size() - 4);
    struct Fit {
        const Candidate* c;
        bool named, win64, shipping;
    };
    std::vector<Fit> fits;
    for (const Candidate& c : below) {
        const std::string rel = lower(c.rel);
        // <project>\binaries\<platform>\<file>.exe, four parts.
        const size_t a = rel.find('\\'), b = a == std::string::npos ? a : rel.find('\\', a + 1), d = b == std::string::npos ? b : rel.find('\\', b + 1);
        if (d == std::string::npos || rel.find('\\', d + 1) != std::string::npos) continue;
        const std::string project = rel.substr(0, a), binaries = rel.substr(a + 1, b - a - 1), platform = rel.substr(b + 1, d - b - 1), file = rel.substr(d + 1);
        if (project == "engine" || binaries != "binaries" || (platform != "win64" && platform != "win32" && platform != "wingdk")) continue;
        if (file.size() < 5 || file.compare(file.size() - 4, 4, ".exe") != 0 || helperName(file)) continue;
        if (!c.graphics && c.size < kGameAtLeast) continue;
        const std::string name = file.substr(0, file.size() - 4);
        Fit f;
        f.c = &c;
        f.named = !stem.empty() && (name == stem || name.compare(0, stem.size() + 1, stem + "-") == 0);
        f.win64 = platform != "win32";
        f.shipping = name.find("shipping") != std::string::npos || name == stem;
        fits.push_back(f);
    }
    // Narrowed step by step, each step only when it leaves something: named like the starter, 64-bit, the
    // shipping build. Then there has to be exactly one.
    auto narrow = [&](bool Fit::*what) {
        std::vector<Fit> kept;
        for (const Fit& f : fits)
            if (f.*what) kept.push_back(f);
        if (!kept.empty()) fits = kept;
    };
    narrow(&Fit::named);
    narrow(&Fit::win64);
    narrow(&Fit::shipping);
    return fits.size() == 1 ? fits[0].c->rel : std::string();
}

}  // namespace pfn::finder
