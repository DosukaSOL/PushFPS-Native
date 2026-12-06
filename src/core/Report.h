// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A report about one game, for the person to read and then send themselves to whoever helps them
// (tests/unit/ReportTests.cpp). The app writes it to a text file and opens it; nothing is ever sent.
//
// What is in it: the app's version, the PC in a few words, what the app finds about the game, the game's
// PushFPS Native settings, what the game last ran at, and the last lines of the game's log and of the
// app's log. What is not: the Windows user's name, the PC's name, the folder a game is in (a path is
// written as its last folder and file), the folder recordings go to.
#pragma once
#include <algorithm>
#include <string>
#include <vector>

#include "Redact.h"

namespace pfn::report {

namespace detail {
inline bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool alnum(char c) { return letter(c) || (c >= '0' && c <= '9'); }
// Where a path that begins at `from` ("X:\...") ends: at a character no path holds, or after a file
// name's ending (".exe", ".dll", a dot and two to four letters or digits) that is followed by something
// that is not part of a name. Paths hold spaces, so a space alone does not end one.
inline size_t pathEnd(const std::string& s, size_t from) {
    size_t limit = std::min(s.size(), from + 400);
    for (size_t i = from + 3; i < limit; ++i) {
        const char c = s[i];
        if (c == '"' || c == '<' || c == '>' || c == '|' || c == '*' || c == '?' || c == '\n' || c == '\r' || c == '\t') return i;
        if (c == ':' ) return i;                                  // a second drive, or "path: words"
        if (c == '.') {
            size_t e = i + 1;
            while (e < limit && alnum(s[e]) && e - i <= 5) ++e;
            const size_t len = e - i - 1;
            // (A full stop after the ending is a sentence's, when nothing of a name follows it.)
            const bool sentence = e < s.size() && s[e] == '.' && (e + 1 >= s.size() || s[e + 1] == ' ' || s[e + 1] == '\n' || s[e + 1] == '\r');
            const bool ends = e >= s.size() || sentence || !(alnum(s[e]) || s[e] == '\\' || s[e] == '/' || s[e] == '.' || s[e] == '_' || s[e] == '-');
            if (len >= 2 && len <= 4 && ends) return e;
        }
        if ((c == ',' || c == ';' || c == ')') && (i + 1 >= s.size() || s[i + 1] == ' ')) return i;
        if (c == ' ' && i + 1 < s.size() && s[i + 1] == ' ') return i;
    }
    return limit;
}
}  // namespace detail

// `line` with every path written as its last folder and file ("…\Binaries\game.exe"), and one that is only
// a folder as its last folder: a path on a drive ("C:\Games\Some Game\Binaries\game.exe"), one on another
// computer ("\\server\share\game.exe": the server's name goes too) and one in the user's own folder
// ("%USERPROFILE%\Videos\Mine\clip.mp4"). PushFPS Native's own files in the user's folder stay as they
// are: where its settings, logs and app are is the same on every PC and says nothing about anyone.
inline std::string withShortPaths(const std::string& line) {
    static const char* const kProfile = "%USERPROFILE%\\";
    static const char* const kOwn[] = {"AppData\\Local\\PushFPS Native", "AppData\\Local\\Programs\\PushFPS Native"};
    const size_t profileLen = std::char_traits<char>::length(kProfile);
    std::string out;
    size_t i = 0;
    while (i < line.size()) {
        const bool drive = i + 2 < line.size() && detail::letter(line[i]) && line[i + 1] == ':' && (line[i + 2] == '\\' || line[i + 2] == '/') && (i == 0 || !detail::alnum(line[i - 1]));
        const bool share = !drive && i + 2 < line.size() && line[i] == '\\' && line[i + 1] == '\\' && detail::alnum(line[i + 2]) && (i == 0 || (line[i - 1] != '\\' && !detail::alnum(line[i - 1])));
        const bool profile = !drive && !share && line.compare(i, profileLen, kProfile) == 0;
        if (!drive && !share && !profile) { out += line[i++]; continue; }
        const size_t end = detail::pathEnd(line, i);
        if (profile) {
            bool own = false;
            for (const char* o : kOwn) {
                const size_t n = std::char_traits<char>::length(o), at = i + profileLen;
                own = own || (line.compare(at, n, o) == 0 && (at + n >= end || line[at + n] == '\\'));
            }
            if (own) {
                out += line.substr(i, end - i);
                i = end;
                continue;
            }
        }
        std::string path = line.substr(i, end - i);
        while (!path.empty() && (path.back() == ' ' || path.back() == '\\' || path.back() == '/')) path.pop_back();
        size_t cut = path.find_last_of("\\/");
        // A file keeps the folder it is in as well; a folder is its own name alone.
        const size_t dot = path.find_last_of('.');
        const bool file = cut != std::string::npos && dot != std::string::npos && dot > cut && path.size() - dot - 1 >= 2 && path.size() - dot - 1 <= 4;
        if (file && cut > 2) {
            const size_t before = path.find_last_of("\\/", cut - 1);
            if (before != std::string::npos && before >= 2) cut = before;
        }
        out += "\xe2\x80\xa6" + (cut == std::string::npos ? path : path.substr(cut));
        i = end;
    }
    return out;
}

// `text` with `word` (a user's or a PC's name) replaced wherever it stands as a whole word, without
// regard to case. A name shorter than three letters is left alone (it would match everywhere).
inline std::string withoutWord(const std::string& text, const std::string& word, const char* instead) {
    if (word.size() < 3) return text;
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        bool same = i + word.size() <= text.size();
        for (size_t k = 0; same && k < word.size(); ++k) same = redact::lowered(text[i + k]) == redact::lowered(word[k]);
        const bool whole = same && (i == 0 || !redact::partOfName(text[i - 1])) && (i + word.size() >= text.size() || !redact::partOfName(text[i + word.size()]));
        if (whole) {
            out += instead;
            i += word.size();
        } else {
            out += text[i++];
        }
    }
    return out;
}

// The last `count` lines of a text.
inline std::string tail(const std::string& text, size_t count) {
    if (count == 0 || text.empty()) return {};
    size_t at = text.size();
    if (text.back() == '\n') --at;                 // the last line's own end is not a line before it
    for (size_t lines = 0; lines < count; ++lines) {
        const size_t nl = at == 0 ? std::string::npos : text.rfind('\n', at - 1);
        if (nl == std::string::npos) return text;
        at = nl;
    }
    return text.substr(at + 1);
}

struct Parts {
    std::string version, when;       // the app's version; the date and time, as the person's clock has them
    std::string pc;                  // the PC in a few lines
    std::string game;                // the game's file name
    std::string found;               // what the app finds about the game, a line a fact
    std::string settings;            // the game's settings file
    std::string session;             // what the game last ran at (its file's text); empty: none
    std::string gameLog, appLog;     // the logs' text
    std::string profile, user, computer;     // the user's folder, the user's name, the PC's name: none of them gets into the report
};

// One line made safe: the user's folder, every other path shortened, the two names.
inline std::string safe(const std::string& line, const Parts& p) {
    std::string s = redact::withoutUserFolder(line, p.profile);
    s = withShortPaths(s);
    s = withoutWord(s, p.user, "(user)");
    return withoutWord(s, p.computer, "(this PC)");
}
inline std::string safeText(const std::string& text, const Parts& p) {
    std::string out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out += safe(line, p) + "\r\n";
    }
    return out;
}
// The settings without the two lines that are folders.
inline std::string settingsForReport(const std::string& text) {
    std::string out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (line.rfind("GamePath=", 0) == 0 || line.rfind("RecordFolder=", 0) == 0) continue;
        out += line + "\n";
    }
    return out;
}

inline std::string compose(const Parts& p) {
    std::string t = "PushFPS Native: a report about one game\r\n";
    t += "Written by the app on this PC. Nothing was sent to anyone: read it, and send it yourself to whoever helps you.\r\n";
    t += "It holds no user name and no PC name, and folders are written as their last part only.\r\n\r\n";
    auto section = [&](const char* title, const std::string& body) {
        t += std::string("== ") + title + "\r\n" + (body.empty() ? std::string("(nothing)\r\n") : safeText(body, p)) + "\r\n";
    };
    section("The app", "PushFPS Native " + p.version + "\n" + p.when);
    section("This PC", p.pc);
    section(("The game: " + p.game).c_str(), p.found);
    section("Its PushFPS Native settings", settingsForReport(p.settings));
    section("What it last ran at (measured inside the game)", p.session);
    section("The end of the game's log", tail(p.gameLog, 200));
    section("The end of the app's log", tail(p.appLog, 60));
    return t;
}

}  // namespace pfn::report
