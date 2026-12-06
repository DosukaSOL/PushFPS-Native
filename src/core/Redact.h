// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A log line without the Windows user's name. The user's own folder (C:\Users\<name>) is in most paths a
// log holds, its name is the user's name (often a real one), and a log is what people send or post when
// something goes wrong. Every line of every log goes through here: the folder is written as %USERPROFILE%.
// Pure.
#pragma once
#include <string>

namespace pfn::redact {

inline char lowered(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
inline bool partOfName(char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return (u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u == '_' || u == '-' || u == '.' || u >= 0x80;
}

// `line` with every `profile` (the user's folder, UTF-8, no trailing separator) replaced by %USERPROFILE%.
// Letters compare without case, a separator as either slash; a match counts only where the folder's name
// ends there (C:\Users\Ann does not match inside C:\Users\Anna). A profile too short to be a user's folder
// (a drive's root) changes nothing.
inline std::string withoutUserFolder(const std::string& line, const std::string& profile) {
    std::string folder = profile;
    while (!folder.empty() && (folder.back() == '\\' || folder.back() == '/')) folder.pop_back();
    if (folder.size() < 4 || line.size() < folder.size()) return line;
    const auto same = [](char a, char b) {
        if ((a == '\\' || a == '/') && (b == '\\' || b == '/')) return true;
        return lowered(a) == lowered(b);
    };
    std::string out;
    out.reserve(line.size());
    size_t i = 0;
    while (i < line.size()) {
        bool match = i + folder.size() <= line.size();
        for (size_t k = 0; match && k < folder.size(); ++k) match = same(line[i + k], folder[k]);
        if (match && i + folder.size() < line.size() && partOfName(line[i + folder.size()])) match = false;
        if (match) {
            out += "%USERPROFILE%";
            i += folder.size();
        } else {
            out += line[i++];
        }
    }
    return out;
}

}  // namespace pfn::redact
