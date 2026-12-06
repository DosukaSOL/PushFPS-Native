// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Which programs on a PC are games, without Windows (tested on its own: tests/unit/SourcesTests.cpp).
//
// The app lists the games that are installed by itself. It must never list a program that is not a game,
// so nothing here guesses from a program's looks: a game is what a games store's own record on this PC
// says is an installed game (Steam, the Epic Games Launcher, GOG, Ubisoft Connect, the EA app), or a
// program Windows lists as installed whose folder is laid out the way a game engine lays a game out
// (Unity, Unreal Engine, Godot, GameMaker). Everything is read from files and registry values that are
// already on the PC; nothing is sent anywhere and nothing is changed.
//
// What is found is only listed. Whether PushFPS Native may go into a game is decided as it always was
// (src/core/Eligibility.h): a store's name never makes a game safe.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "GameFinder.h"

namespace pfn::sources {

inline std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

inline bool endsWith(const std::string& s, const char* tail) {
    const std::string t = tail;
    return s.size() >= t.size() && lower(s).compare(s.size() - t.size(), t.size(), t) == 0;
}

// ---- A small JSON reader (the Epic Games Launcher's records are JSON) --------------------------------------
// Objects, arrays, strings, numbers, true, false, null; at most 32 levels and 200 000 values. Anything
// else is "not read", never a guess.
namespace json {

struct Value {
    enum class Kind { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
    bool truth = false;
    double number = 0;
    std::string text;
    std::vector<Value> items;                               // an array's
    std::vector<std::pair<std::string, Value>> members;     // an object's, in the order they stand

    const Value* get(const char* key) const {
        if (kind != Kind::Object) return nullptr;
        for (const auto& m : members)
            if (m.first == key) return &m.second;
        return nullptr;
    }
    // A member's text; empty when it is missing or not text.
    std::string str(const char* key) const {
        const Value* v = get(key);
        return v && v->kind == Kind::String ? v->text : std::string();
    }
    // A member that is true (a missing one, or one of another kind, is not).
    bool yes(const char* key) const {
        const Value* v = get(key);
        return v && v->kind == Kind::Bool && v->truth;
    }
};

namespace detail {

struct Parser {
    const std::string& s;
    size_t i = 0;
    int values = 0;
    bool ok = true;

    void blanks() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    }
    bool word(const char* w) {
        size_t n = 0;
        while (w[n]) ++n;
        if (s.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    static int hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    bool four(uint32_t& out) {
        if (i + 4 > s.size()) return false;
        out = 0;
        for (int k = 0; k < 4; ++k) {
            const int h = hex(s[i + size_t(k)]);
            if (h < 0) return false;
            out = out * 16 + uint32_t(h);
        }
        i += 4;
        return true;
    }
    static void utf8(std::string& out, uint32_t c) {
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
        else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3F)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    }
    bool string(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        while (i < s.size()) {
            const char c = s[i++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) return false;
            const char e = s[i++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                uint32_t c1 = 0;
                if (!four(c1)) return false;
                if (c1 >= 0xD800 && c1 <= 0xDBFF) {
                    // The first half of a pair: the second has to follow.
                    uint32_t c2 = 0;
                    if (i + 2 > s.size() || s[i] != '\\' || s[i + 1] != 'u') return false;
                    i += 2;
                    if (!four(c2) || c2 < 0xDC00 || c2 > 0xDFFF) return false;
                    c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                } else if (c1 >= 0xDC00 && c1 <= 0xDFFF) {
                    return false;
                }
                if (c1 == 0) return false;      // no text of ours holds a zero
                utf8(out, c1);
                break;
            }
            default: return false;
            }
            if (out.size() > 1024 * 1024) return false;
        }
        return false;
    }
    bool number(double& out) {
        const size_t start = i;
        if (i < s.size() && s[i] == '-') ++i;
        size_t digits = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ++i; ++digits; }
        if (digits == 0) return false;
        if (i < s.size() && s[i] == '.') {
            ++i;
            size_t more = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ++i; ++more; }
            if (more == 0) return false;
        }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
            ++i;
            if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
            size_t more = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ++i; ++more; }
            if (more == 0) return false;
        }
        if (i - start > 64) return false;
        // By hand: no locale decides what a point is. Good enough for the whole numbers these records hold.
        double v = 0, scale = 1;
        bool negative = false, afterPoint = false;
        int exponent = 0, expSign = 1;
        bool inExp = false;
        for (size_t k = start; k < i; ++k) {
            const char c = s[k];
            if (c == '-' && !inExp) negative = true;
            else if (c == '-' && inExp) expSign = -1;
            else if (c == '+') {}
            else if (c == '.') afterPoint = true;
            else if (c == 'e' || c == 'E') inExp = true;
            else if (inExp) { if (exponent < 400) exponent = exponent * 10 + (c - '0'); }
            else if (afterPoint) { scale /= 10; v += (c - '0') * scale; }
            else v = v * 10 + (c - '0');
        }
        for (int k = 0; k < exponent && k < 400; ++k) v = expSign > 0 ? v * 10 : v / 10;
        out = negative ? -v : v;
        return true;
    }
    bool value(Value& v, int depth) {
        if (depth > 32 || ++values > 200000) return false;
        blanks();
        if (i >= s.size()) return false;
        const char c = s[i];
        if (c == '{') {
            ++i;
            v.kind = Value::Kind::Object;
            blanks();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            for (;;) {
                blanks();
                std::string key;
                if (!string(key)) return false;
                blanks();
                if (i >= s.size() || s[i] != ':') return false;
                ++i;
                v.members.emplace_back(std::move(key), Value{});
                if (!value(v.members.back().second, depth + 1)) return false;
                blanks();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++i;
            v.kind = Value::Kind::Array;
            blanks();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            for (;;) {
                v.items.emplace_back();
                if (!value(v.items.back(), depth + 1)) return false;
                blanks();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return true; }
                return false;
            }
        }
        if (c == '"') {
            v.kind = Value::Kind::String;
            return string(v.text);
        }
        if (word("true")) { v.kind = Value::Kind::Bool; v.truth = true; return true; }
        if (word("false")) { v.kind = Value::Kind::Bool; v.truth = false; return true; }
        if (word("null")) { v.kind = Value::Kind::Null; return true; }
        v.kind = Value::Kind::Number;
        return number(v.number);
    }
};

}  // namespace detail

// The whole text as one value; false when it is not JSON (then `out` is not to be used).
inline bool parse(const std::string& text, Value& out) {
    size_t start = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) start = 3;
    detail::Parser p{text};
    p.i = start;
    Value v;
    if (!p.value(v, 0)) return false;
    p.blanks();
    if (p.i != text.size()) return false;
    out = std::move(v);
    return true;
}

}  // namespace json

// ---- Paths as the records hold them ---------------------------------------------------------------------------

// A path on one of this PC's own drives, "X:\..." or "X:/...": never a network path, never a device path.
inline bool driveFolder(const std::string& p) {
    if (p.size() < 4 || p.size() > 1024) return false;
    const char d = p[0];
    if (!((d >= 'A' && d <= 'Z') || (d >= 'a' && d <= 'z')) || p[1] != ':' || (p[2] != '\\' && p[2] != '/')) return false;
    for (unsigned char c : p)
        if (c < 0x20 || c == '"' || c == '<' || c == '>' || c == '|' || c == '?' || c == '*') return false;
    return p.find(':', 2) == std::string::npos;
}

// Backslashes throughout and none at the end.
inline std::string tidy(std::string p) {
    for (char& c : p)
        if (c == '/') c = '\\';
    std::string out;
    for (size_t k = 0; k < p.size(); ++k) {
        if (p[k] == '\\' && k > 2 && !out.empty() && out.back() == '\\') continue;      // a doubled one
        out += p[k];
    }
    while (out.size() > 3 && out.back() == '\\') out.pop_back();
    return out;
}

// A program named relative to a game's folder, as a record does: "game.exe", "bin\x64\game.exe". Nothing
// that leaves the folder, nothing that is not a program.
inline bool programInside(const std::string& rel) {
    if (rel.size() < 5 || rel.size() > 512 || !endsWith(rel, ".exe")) return false;
    if (rel[0] == '\\' || rel[0] == '/' || rel.find(':') != std::string::npos) return false;
    for (unsigned char c : rel)
        if (c < 0x20 || c == '"' || c == '<' || c == '>' || c == '|' || c == '?' || c == '*') return false;
    // No part is "..".
    size_t start = 0;
    for (size_t k = 0; k <= rel.size(); ++k) {
        if (k == rel.size() || rel[k] == '\\' || rel[k] == '/') {
            const std::string part = rel.substr(start, k - start);
            if (part == ".." || part == "." || part.empty()) return false;
            start = k + 1;
        }
    }
    return true;
}

// Whether `inner` is `folder` itself or lies below it (both tidy, case ignored).
inline bool below(const std::string& inner, const std::string& folder) {
    const std::string a = lower(tidy(inner)), b = lower(tidy(folder));
    if (b.empty() || a.size() <= b.size()) return false;
    return a.compare(0, b.size(), b) == 0 && (b.back() == '\\' || a[b.size()] == '\\');
}

// A name for people: one line, no control characters, at most 120 bytes (cut at a character's start).
inline std::string cleanName(const std::string& n) {
    std::string out;
    for (unsigned char c : n) {
        if (c < 0x20 || c == 0x7F) { if (!out.empty() && out.back() != ' ') out += ' '; }
        else out += char(c);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    size_t first = 0;
    while (first < out.size() && out[first] == ' ') ++first;
    out = out.substr(first);
    if (out.size() > 120) {
        size_t cut = 120;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out.resize(cut);
    }
    return out;
}

// ---- What a source found ----------------------------------------------------------------------------------------

struct Found {
    bool ok = false;
    std::string store;      // "steam", "epic", "gog", "ubisoft", "ea", or "installed" (found by its engine)
    std::string id;         // the store's own name for it (an app id, a product id); may be empty
    std::string name;       // for people
    std::string folder;     // the game's folder, tidy
    std::string program;    // the program the record names, a full path; empty: the record names none
    std::string engine;     // for "installed": the engine whose layout showed that it is a game
    std::string why;        // when !ok: why this record is not a game to list (for the app's own list of reasons)
};

inline Found refused(const char* store, const char* why) {
    Found f;
    f.store = store;
    f.why = why;
    return f;
}

// ---- Steam: what kind of thing an app is --------------------------------------------------------------------------

// Steam's own word for an app (appinfo: common/type). A game, or a game's demo or test version, is listed;
// a tool, an application, a video, music, a server or anything else is not. An app whose kind Steam's
// record does not say is left to the older rule (GameFinder.h notAGame).
inline bool steamKindIsGame(const std::string& type) {
    const std::string t = lower(type);
    return t == "game" || t == "demo" || t == "beta";
}

// ---- The Epic Games Launcher ----------------------------------------------------------------------------------------
// One .item file of %ProgramData%\Epic\EpicGamesLauncher\Data\Manifests, as text.
inline Found epicGame(const std::string& item) {
    json::Value v;
    if (!json::parse(item, v) || v.kind != json::Value::Kind::Object) return refused("epic", "not a record the launcher writes");
    if (v.yes("bIsIncompleteInstall")) return refused("epic", "not installed completely");
    // The launcher's own word for what it is: games carry "games". Unreal Engine and its tools do not.
    bool games = false;
    if (const json::Value* c = v.get("AppCategories"); c && c->kind == json::Value::Kind::Array)
        for (const json::Value& e : c->items) games = games || (e.kind == json::Value::Kind::String && lower(e.text) == "games");
    if (!games) return refused("epic", "the launcher does not call it a game");
    // An add-on has its own record that names the game it belongs to.
    const std::string app = v.str("AppName"), main = v.str("MainGameAppName");
    if (!main.empty() && lower(main) != lower(app)) return refused("epic", "an add-on of another game");
    const std::string folder = v.str("InstallLocation"), rel = v.str("LaunchExecutable");
    if (!driveFolder(folder)) return refused("epic", "no folder on this PC's own drives");
    Found f;
    f.store = "epic";
    f.id = app.size() <= 128 ? app : std::string();
    f.name = cleanName(v.str("DisplayName"));
    f.folder = tidy(folder);
    if (f.name.empty()) return refused("epic", "no name");
    if (programInside(rel)) f.program = f.folder + "\\" + tidy(rel);
    f.ok = true;
    return f;
}

// ---- GOG -------------------------------------------------------------------------------------------------------------------
// The values of one key under GOG.com\Games (the registry): gameName, path, exe, dependsOn.
inline Found gogGame(const std::string& id, const std::string& gameName, const std::string& path, const std::string& exe, const std::string& dependsOn) {
    if (!dependsOn.empty()) return refused("gog", "an add-on of another game");
    if (!driveFolder(path)) return refused("gog", "no folder on this PC's own drives");
    Found f;
    f.store = "gog";
    f.id = id.size() <= 32 ? id : std::string();
    f.name = cleanName(gameName);
    f.folder = tidy(path);
    if (f.name.empty()) return refused("gog", "no name");
    // The program as a full path below the game's folder; anything else is not taken from the record.
    if (driveFolder(exe) && endsWith(exe, ".exe") && below(exe, f.folder)) f.program = tidy(exe);
    f.ok = true;
    return f;
}

// ---- Ubisoft Connect ---------------------------------------------------------------------------------------------------
// One key under Ubisoft\Launcher\Installs (InstallDir) and the name Windows lists it under.
inline Found ubisoftGame(const std::string& id, const std::string& installDir, const std::string& displayName) {
    if (!driveFolder(installDir)) return refused("ubisoft", "no folder on this PC's own drives");
    Found f;
    f.store = "ubisoft";
    f.id = id.size() <= 32 ? id : std::string();
    f.folder = tidy(installDir);
    f.name = cleanName(displayName);
    if (f.name.empty()) {
        // The folder's own name.
        const size_t cut = f.folder.find_last_of('\\');
        f.name = cleanName(cut == std::string::npos ? f.folder : f.folder.substr(cut + 1));
    }
    if (f.name.empty()) return refused("ubisoft", "no name");
    f.ok = true;
    return f;
}

// ---- The EA app -----------------------------------------------------------------------------------------------------------
// A game the EA app installed has __Installer\installerdata.xml in its folder. What is read from it: the
// game's name (<gameTitle locale="en_US">) and the program it starts (<filePath>[...]rel\game.exe</filePath>,
// the part after the bracket). Not an XML reader: the two things are looked for where the EA app writes them.
namespace detail {

inline std::string unescaped(std::string s) {
    static const std::pair<const char*, char> kEntities[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
    std::string out;
    for (size_t i = 0; i < s.size();) {
        bool done = false;
        if (s[i] == '&') {
            for (const auto& e : kEntities) {
                const std::string name = e.first;
                if (s.compare(i, name.size(), name) == 0) { out += e.second; i += name.size(); done = true; break; }
            }
        }
        if (!done) out += s[i++];
    }
    return out;
}

// The text of the first <tag ...>text</tag> at or after `from` (no tags inside); npos when there is none.
inline size_t element(const std::string& xml, const std::string& tag, size_t from, std::string& text, std::string* attributes = nullptr) {
    const std::string lowerXml = lower(xml), open = "<" + lower(tag);
    for (size_t at = lowerXml.find(open, from); at != std::string::npos; at = lowerXml.find(open, at + 1)) {
        const size_t afterName = at + open.size();
        if (afterName >= xml.size() || (xml[afterName] != '>' && xml[afterName] != ' ' && xml[afterName] != '\t' && xml[afterName] != '\r' && xml[afterName] != '\n')) continue;
        const size_t close = xml.find('>', afterName);
        if (close == std::string::npos) return std::string::npos;
        if (xml[close - 1] == '/') continue;      // <tag/>: empty
        const size_t end = lowerXml.find("</" + lower(tag), close);
        if (end == std::string::npos) return std::string::npos;
        text = xml.substr(close + 1, end - close - 1);
        if (text.find('<') != std::string::npos) continue;
        if (attributes) *attributes = xml.substr(afterName, close - afterName);
        return end;
    }
    return std::string::npos;
}

}  // namespace detail

struct EaFacts {
    std::string title;      // may be empty
    std::string program;    // relative to the game's folder; may be empty
};

inline EaFacts eaInstallerData(const std::string& xml) {
    EaFacts f;
    if (xml.size() > 4 * 1024 * 1024) return f;
    // The English title when there is one, else the first.
    std::string text, attributes, first;
    for (size_t at = 0; (at = detail::element(xml, "gameTitle", at, text, &attributes)) != std::string::npos;) {
        const std::string t = cleanName(detail::unescaped(text));
        if (first.empty()) first = t;
        if (lower(attributes).find("en_us") != std::string::npos && !t.empty()) { f.title = t; break; }
    }
    if (f.title.empty()) f.title = first;
    // The first program a <launcher> names that is not a trial's and stays inside the folder.
    for (size_t at = 0; (at = detail::element(xml, "filePath", at, text)) != std::string::npos;) {
        std::string p = detail::unescaped(text);
        const size_t bracket = p.rfind(']');
        if (bracket != std::string::npos) p = p.substr(bracket + 1);
        while (!p.empty() && (p[0] == '\\' || p[0] == '/' || p[0] == ' ')) p.erase(p.begin());
        while (!p.empty() && p.back() == ' ') p.pop_back();
        if (programInside(p)) { f.program = tidy(p); break; }
    }
    return f;
}

inline Found eaGame(const std::string& installLocation, const std::string& displayName, const EaFacts& facts) {
    if (!driveFolder(installLocation)) return refused("ea", "no folder on this PC's own drives");
    Found f;
    f.store = "ea";
    f.folder = tidy(installLocation);
    f.name = !facts.title.empty() ? facts.title : cleanName(displayName);
    if (f.name.empty()) return refused("ea", "no name");
    if (!facts.program.empty()) f.program = f.folder + "\\" + facts.program;
    f.ok = true;
    return f;
}

// ---- A program Windows lists as installed: is its folder a game's? ------------------------------------------------
// What stands in the folder itself (not below it).
struct FolderView {
    std::vector<std::string> files, folders;
    bool hasFile(const char* name) const {
        for (const std::string& f : files)
            if (lower(f) == lower(name)) return true;
        return false;
    }
    bool hasFolder(const std::string& name) const {
        for (const std::string& f : folders)
            if (lower(f) == lower(name)) return true;
        return false;
    }
};

struct EngineGame {
    std::string engine;     // "Unity", "Unreal Engine", "Godot", "GameMaker"; empty: not laid out as any of them
    std::string program;    // the file name of the game's program in that folder (for Unreal Engine its starter)
};

// File names of programs that come with games and are not the game: GameFinder.h's list.
inline bool helperProgram(const std::string& fileName) { return finder::helperName(fileName); }

inline EngineGame engineGame(const FolderView& v) {
    EngineGame g;
    std::vector<std::string> programs;
    for (const std::string& f : v.files)
        if (endsWith(f, ".exe") && f.size() > 4 && !helperProgram(f)) programs.push_back(f);
    if (programs.empty() || programs.size() > 8) return g;
    auto stem = [](const std::string& f) { return f.substr(0, f.size() - 4); };
    // Unity: <Game>.exe beside the folder <Game>_Data (every Unity game, of every version).
    {
        std::vector<std::string> fits;
        for (const std::string& p : programs)
            if (v.hasFolder(stem(p) + "_Data")) fits.push_back(p);
        if (fits.size() == 1) { g.engine = "Unity"; g.program = fits[0]; return g; }
        if (fits.size() > 1) return g;      // two games in one folder: the person chooses
    }
    // Unreal Engine: the folder Engine beside the game's own folder, and one starter in the top folder.
    if (v.hasFolder("Engine") && programs.size() == 1 && v.folders.size() >= 2) {
        g.engine = "Unreal Engine";
        g.program = programs[0];
        return g;
    }
    // Godot: <Game>.exe beside <Game>.pck.
    {
        std::vector<std::string> fits;
        for (const std::string& p : programs)
            if (v.hasFile((stem(p) + ".pck").c_str())) fits.push_back(p);
        if (fits.size() == 1) { g.engine = "Godot"; g.program = fits[0]; return g; }
        if (fits.size() > 1) return g;
    }
    // GameMaker: data.win beside the one program.
    if (v.hasFile("data.win") && programs.size() == 1) {
        g.engine = "GameMaker";
        g.program = programs[0];
        return g;
    }
    return g;
}

// An installed program's folder as Windows' list of installed programs names it. Never a place that is
// not one program's own folder: a drive, Windows' folders, the folders all programs share.
inline bool ownFolder(const std::string& installLocation) {
    if (!driveFolder(installLocation)) return false;
    const std::string p = lower(tidy(installLocation));
    // At least one folder below the drive, and not one of the shared ones themselves.
    const std::string rest = p.substr(3);
    if (rest.empty()) return false;
    static const char* kShared[] = {"windows", "program files", "program files (x86)", "programdata", "users", "games"};
    for (const char* s : kShared)
        if (rest == s) return false;
    if (rest.compare(0, 8, "windows\\") == 0) return false;
    return true;
}

// ---- One list out of many ----------------------------------------------------------------------------------------------

// Two records of the same game (Steam's and Windows' list of installed programs both name a Steam game):
// the same program, or the same folder when one of them names no program.
inline bool sameGame(const Found& a, const Found& b) {
    if (!a.program.empty() && !b.program.empty()) return lower(a.program) == lower(b.program);
    return lower(a.folder) == lower(b.folder);
}

// A program Windows lists as installed that is one of a store's games anyway (Steam and GOG put their games
// into that list too): its folder is the store record's, or lies below or above it. It is not listed twice.
inline bool coveredBy(const Found& installed, const Found& store) {
    if (store.store == "installed") return false;
    const std::string a = lower(tidy(installed.folder)), b = lower(tidy(store.folder));
    return a == b || below(a, b) || below(b, a);
}

// Which of two records of one game is kept: a store's own before "installed", and one that names a program
// before one that does not.
inline bool better(const Found& a, const Found& b) {
    const bool aStore = a.store != "installed", bStore = b.store != "installed";
    if (aStore != bStore) return aStore;
    return !a.program.empty() && b.program.empty();
}

// Adds `f` to `list` unless the game is in it already (then the better record stays).
inline void addOnce(std::vector<Found>& list, const Found& f) {
    if (!f.ok) return;
    for (Found& have : list) {
        if (!sameGame(have, f)) continue;
        if (better(f, have)) have = f;
        return;
    }
    list.push_back(f);
}

// A store's name for people.
inline const char* storeName(const std::string& store) {
    if (store == "steam") return "Steam";
    if (store == "epic") return "Epic Games";
    if (store == "gog") return "GOG";
    if (store == "ubisoft") return "Ubisoft Connect";
    if (store == "ea") return "EA app";
    if (store == "installed") return "Installed on this PC";
    return "";
}

}  // namespace pfn::sources
