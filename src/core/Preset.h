// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A preset: how one game is set to look and run, as a few lines of text a person can give to another
// (tests/unit/PresetTests.cpp). The app copies one to the clipboard and reads one from it.
//
// A preset is text from somebody else, so reading one is strict:
//   - it is a list of names and numbers and nothing else: no path, no program, nothing that is run;
//   - only the names below are taken, each a number, each put in its range by Settings::clamp();
//   - anything else in it changes nothing and is told to the person;
//   - nothing changes until the person has seen every change and says so (the app; here: Import).
//
// What a preset never holds or changes, because it is about the person's PC, screen or habits and not
// about the game: whether PushFPS Native is on, the pacing (V-Sync or VRR), the adaptive target and the
// frame rate limit (the screen's), the screen's peak brightness, whether AI picture enhancement is on (it
// needs NVIDIA's files and costs frames: the person's own decision), the menu's keys and size, the
// readout, everything about recording, and both folders.
#pragma once
#include <string>
#include <vector>

#include "Settings.h"

namespace pfn::preset {

struct Key {
    const char* key;     // the settings file's name for it
    char type;           // 'b' a switch (0 or 1), 'i' a whole number, 'f' a number
    const char* label;   // what the app calls it
};
inline constexpr Key kKeys[] = {
    {"FrameGeneration", 'i', "Frame generation (frames shown for each of the game's)"},
    {"FrameGenerationMode", 'i', "Frame generation mode (0 fixed, 1 adaptive)"},
    {"FastMotion", 'i', "Motion too fast to follow (0 make frames, 1 repeat, 2 blend)"},
    {"HoldStillPixels", 'b', "Keep still pixels real"},
    {"UseDepth", 'b', "Use the game's depth"},
    {"LowerDelay", 'b', "Lower delay"},
    {"NativeHDR", 'b', "Native HDR"},
    {"PaperWhite", 'f', "Native HDR: paper white (nits)"},
    {"Highlights", 'f', "Native HDR: highlights"},
    {"HDRSaturation", 'f', "Native HDR: saturation"},
    {"GameGamma", 'i', "The game's gamma (0 sRGB, 1 gamma 2.2)"},
    {"Sharpen", 'f', "Sharpen"},
    {"Brightness", 'f', "Brightness"},
    {"Contrast", 'f', "Contrast"},
    {"Saturation", 'f', "Saturation"},
    {"EnhanceSize", 'i', "AI picture enhancement: works at"},
    {"EnhanceModel", 'i', "AI picture enhancement: model"},
    {"EnhanceTone", 'i', "AI picture enhancement: tone"},
    {"EnhanceDetail", 'i', "AI picture enhancement: detail"},
    {"EnhanceStrength", 'i', "AI picture enhancement: strength"},
    {"EnhanceBrighten", 'i', "AI picture enhancement: brightening"},
    {"EnhanceDarken", 'i', "AI picture enhancement: darkening"},
    {"EnhanceColor", 'i', "AI picture enhancement: colour"},
    {"EnhanceShadows", 'i', "AI picture enhancement: shadows"},
    {"EnhanceMidtones", 'i', "AI picture enhancement: midtones"},
    {"EnhanceHighlights", 'i', "AI picture enhancement: highlights"},
    {"EnhanceHue", 'i', "AI picture enhancement: hue"},
    {"EnhanceMaxBrighten", 'i', "AI picture enhancement: most brightening"},
    {"EnhanceMaxDarken", 'i', "AI picture enhancement: most darkening"},
};
inline constexpr const char* kHeader = "PushFPS Native preset 1";
inline constexpr size_t kMostBytes = 8192, kMostLines = 200;

inline const Key* keyOf(const std::string& name) {
    for (const Key& k : kKeys)
        if (name == k.key) return &k;
    return nullptr;
}

namespace detail {
// A preset's numbers are written the plain way and no other: a switch is 0 or 1; a whole number is up to
// seven digits with or without a minus; a number may have one point. No exponent, no hexadecimal, no
// "inf": the settings file's own reader takes more than that, and a preset is somebody else's text.
// `plain` is the number as the settings file's reader takes it without doubt ("010" is ten, not eight).
inline bool plainNumber(const std::string& v, char type, std::string& plain) {
    if (v.empty() || v.size() > 12) return false;
    if (type == 'b') {
        plain = v;
        return v == "0" || v == "1";
    }
    size_t i = v[0] == '-' ? 1 : 0, digits = 0, points = 0, after = 0;
    for (size_t k = i; k < v.size(); ++k) {
        if (v[k] >= '0' && v[k] <= '9') {
            ++digits;
            after += points;
        } else if (v[k] == '.' && type == 'f' && points == 0) {
            ++points;
        } else {
            return false;
        }
    }
    if (digits == 0 || digits > 9 || (type == 'i' && digits > 7) || (points && (after == 0 || v[i] == '.'))) return false;
    // Without leading zeros (the settings file's reader takes a leading zero for an octal number).
    size_t first = i;
    while (first + 1 < v.size() && v[first] == '0' && v[first + 1] != '.') ++first;
    plain = (i ? "-" : "") + v.substr(first);
    return true;
}
// The lines of a settings file as name and value, in the file's order.
inline std::vector<std::pair<std::string, std::string>> pairs(const std::string& text) {
    std::vector<std::pair<std::string, std::string>> out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string line = settings_file::trim(text.substr(pos, end - pos));
        pos = end + 1;
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        out.emplace_back(settings_file::trim(line.substr(0, eq)), settings_file::trim(line.substr(eq + 1)));
    }
    return out;
}
inline std::string valueOf(const std::vector<std::pair<std::string, std::string>>& p, const std::string& key) {
    for (const auto& kv : p)
        if (kv.first == key) return kv.second;
    return {};
}
// A name for display, from text somebody else wrote: letters, digits and a few signs, 64 at most.
inline std::string plainName(const std::string& s) {
    std::string out;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == '-' || c == '_' || c == '\'' || c == '(' || c == ')';
        if (ok && out.size() < 64) out += c;
    }
    return settings_file::trim(out);
}
}  // namespace detail

// The preset of these settings. `game` is the game's file name, written as a note for the reader.
inline std::string exportText(const Settings& s, const std::string& game) {
    std::string t = std::string(kHeader) + "\n";
    t += "; How one game is set in PushFPS Native. To use it: copy all of this, then \"Read a preset\" on the game's page in the PushFPS Native app.\n";
    t += "; The app shows every change first. A preset holds names and numbers only.\n";
    const std::string name = detail::plainName(game);
    if (!name.empty()) t += "; Game: " + name + "\n";
    const auto all = detail::pairs(settings_file::write(s));
    for (const Key& k : kKeys) t += std::string(k.key) + "=" + detail::valueOf(all, k.key) + "\n";
    return t;
}

struct Change {
    std::string key, label, before, after;
};
struct Import {
    bool ok = false;
    std::string why;                    // when not ok
    Settings next;                      // the settings with the preset taken; equal to the ones given when nothing changes
    std::vector<Change> changes;        // what would change, in the order of kKeys
    std::vector<std::string> ignored;   // lines of the preset that change nothing, each with why
    std::string madeFor;                // the game the preset says it was made for (a note; not checked)
};

// What `text` would change in `current`. Nothing is changed here.
inline Import read(const std::string& textIn, const Settings& current) {
    Import r;
    r.next = current;
    std::string text = textIn;
    if (text.rfind("\xef\xbb\xbf", 0) == 0) text.erase(0, 3);
    if (text.size() > kMostBytes) {
        r.why = "this is too long to be a preset";
        return r;
    }
    for (char c : text) {
        const unsigned char u = static_cast<unsigned char>(c);
        if ((u < 0x20 && c != '\n' && c != '\r' && c != '\t') || u >= 0x7F) {
            r.why = "this holds signs a preset does not have";
            return r;
        }
    }
    // The first line that is not empty says what this is.
    size_t pos = 0, lines = 0;
    bool headed = false;
    std::vector<std::pair<std::string, std::string>> wanted;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string line = settings_file::trim(text.substr(pos, end - pos));
        pos = end + 1;
        if (line.empty()) continue;
        if (++lines > kMostLines) {
            r.why = "this has more lines than a preset has";
            return r;
        }
        if (!headed) {
            if (line != kHeader) {
                r.why = line.rfind("PushFPS Native preset ", 0) == 0 ? "this preset is of a kind this version does not know: update PushFPS Native to read it" : "this is not a PushFPS Native preset";
                return r;
            }
            headed = true;
            continue;
        }
        if (line[0] == ';') {
            if (line.rfind("; Game:", 0) == 0) r.madeFor = detail::plainName(line.substr(7));
            continue;
        }
        const size_t eq = line.find('=');
        const std::string shown = line.size() > 60 ? line.substr(0, 60) + "..." : line;
        if (eq == std::string::npos) {
            r.ignored.push_back(shown + "  (not a setting)");
            continue;
        }
        const std::string k = settings_file::trim(line.substr(0, eq)), v = settings_file::trim(line.substr(eq + 1));
        const Key* key = keyOf(k);
        if (!key) {
            r.ignored.push_back(shown + "  (a preset does not set this)");
            continue;
        }
        std::string plain;
        if (!detail::plainNumber(v, key->type, plain)) {
            r.ignored.push_back(shown + (key->type == 'b' ? "  (a switch is 0 or 1)" : "  (not a plain number)"));
            continue;
        }
        bool again = false;
        for (auto& w : wanted)
            if (w.first == k) {
                w.second = plain;
                again = true;
            }
        if (!again) wanted.emplace_back(k, plain);
    }
    if (!headed) {
        r.why = "this is not a PushFPS Native preset";
        return r;
    }
    // The settings as they are, written out; the preset's lines in place of theirs; read back and put in range.
    const std::string before = settings_file::write(current);
    std::string merged;
    for (const auto& kv : detail::pairs(before)) {
        std::string v = kv.second;
        if (keyOf(kv.first)) {
            for (const auto& w : wanted)
                if (w.first == kv.first) v = w.second;
        }
        merged += kv.first + "=" + v + "\n";
    }
    r.next = settings_file::parse(merged);
    const auto was = detail::pairs(before), now = detail::pairs(settings_file::write(r.next));
    for (const Key& k : kKeys) {
        const std::string a = detail::valueOf(was, k.key), b = detail::valueOf(now, k.key);
        if (a != b) r.changes.push_back({k.key, k.label, a, b});
    }
    // Whatever a preset does not set is exactly as it was (the folders, the keys, the switches named above).
    for (size_t n = 0; n < was.size() && n < now.size(); ++n) {
        if (keyOf(was[n].first)) continue;
        if (was[n] != now[n]) {
            r = Import{};
            r.next = current;
            r.why = "this preset could not be read without changing a setting that is not its own";
            return r;
        }
    }
    r.ok = true;
    return r;
}

}  // namespace pfn::preset
