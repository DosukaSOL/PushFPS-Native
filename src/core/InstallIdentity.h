// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Whether this copy of the DLL is the one the app installed for this very program: asked by the DLL every
// time a game starts, before it does anything. The app's note (pushfps-native-target.txt) and its record of
// the installation (pushfps-native-install.ini) have to be there, readable, and fit: the library name the
// DLL was loaded under, the program, the folder, and the DLL's own file by its hash. Anything else
// (a note that is missing, a record that cannot be read, a program that was renamed, a folder that was
// copied or moved, a file that was replaced) and PushFPS Native does nothing: the game runs as if it were
// not there. Pure, so every case is tested (tests/unit/EligibilityTests.cpp).
#pragma once
#include <string>

#include "InstallTransaction.h"

namespace pfn::identity {

// What the DLL finds about itself.
struct Running {
    std::string library;        // the name it was loaded under: dxgi.dll, d3d9.dll, ...
    std::string program;        // the running program's file name
    std::string folder;         // that program's folder (its true path); empty: it could not be read
    std::string dllSha256;      // this DLL's own file; empty: it could not be read
};

struct Answer {
    bool ok = false;
    std::string why;            // when not ok, for the log
    install::Manifest record;   // when ok
};

namespace detail {

// Windows compares file names without regard to case. For the letters a to z that is done here; any other
// character has to be the same (a name that differs only in the case of an accented letter is taken for
// another name, which errs on the side of doing nothing).
inline bool sameName(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const unsigned char x = static_cast<unsigned char>(a[i]), y = static_cast<unsigned char>(b[i]);
        const unsigned char lx = x >= 'A' && x <= 'Z' ? static_cast<unsigned char>(x + 32) : x;
        const unsigned char ly = y >= 'A' && y <= 'Z' ? static_cast<unsigned char>(y + 32) : y;
        if (lx != ly) return false;
    }
    return true;
}

inline std::string trimmed(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

}  // namespace detail

inline Answer check(bool haveNote, const std::string& note, bool haveRecord, const std::string& recordText, const Running& r) {
    using namespace detail;
    Answer a;
    if (!haveNote) {
        a.why = "there is no note of the program it was installed for (pushfps-native-target.txt)";
        return a;
    }
    const std::string target = trimmed(note);
    if (target.empty() || !sameName(target, r.program)) {
        a.why = target.empty() ? "the note of the program it was installed for is empty" : "installed for " + target + ", not for this program";
        return a;
    }
    if (!haveRecord || !install::parseManifest(recordText, a.record)) {
        a.why = haveRecord ? "the record of the installation (pushfps-native-install.ini) cannot be read" : "there is no record of the installation (pushfps-native-install.ini)";
        return a;
    }
    if (!sameName(a.record.library, r.library)) {
        a.why = "the record of the installation is for " + a.record.library + ", and this file was loaded as " + r.library;
        return a;
    }
    if (!sameName(a.record.target, r.program)) {
        a.why = "the record of the installation names another program (" + a.record.target + ")";
        return a;
    }
    if (r.folder.empty()) {
        a.why = "the game's folder could not be read";
        return a;
    }
    if (!sameName(a.record.folder, r.folder)) {
        a.why = "the record of the installation is of another folder (" + a.record.folder + "): the game was moved or copied since";
        return a;
    }
    if (r.dllSha256.empty()) {
        a.why = "PushFPS Native's own file could not be read";
        return a;
    }
    if (a.record.dllSha256 != r.dllSha256) {
        a.why = "this file is not the one the app installed (it was replaced or changed since)";
        return a;
    }
    a.ok = true;
    return a;
}

}  // namespace pfn::identity
