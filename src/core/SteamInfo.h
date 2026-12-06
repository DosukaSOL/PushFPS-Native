// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What Steam itself says about a game, read from the files Steam keeps on this PC, offline:
//   - steamapps\appmanifest_<id>.acf (text) gives the game's app ID from its install folder;
//   - appcache\appinfo.vdf (binary; since November 2026 split into 256 files named
//     appcache\appinfo\appinfo_XX.vdf) holds the store facts Steam downloaded for each app, among them
//     the store categories: 8 is "Valve Anti-Cheat enabled", 20 MMO, 1 multi-player, 2 single-player,
//     36 online PvP, 38 online co-op, 49 PvP, 27 cross-platform multiplayer.
// VAC bans an account from a game's secured servers when it finds a changed game there, so a game
// Steam marks with Valve Anti-Cheat is refused like any other anti-cheat. A game that can also be
// played online is allowed only once the player says they will play it offline.
//
// Pure: the caller hands over the bytes. Everything read from the files is bounds-checked: a damaged
// or unknown file gives "not found", never a crash.
#pragma once
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace pfn::steam {

// ---- appmanifest_<id>.acf: text KeyValues ("key" "value" pairs and { } blocks) ----

// The value of the first `"key" "value"` pair with that key (case-insensitive), at any depth.
inline std::string acfValue(const std::string& text, const std::string& key) {
    auto lowered = [](std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const std::string want = lowered(key);
    std::vector<std::string> tokens;
    size_t i = 0;
    while (i < text.size() && tokens.size() < 100000) {
        const char c = text[i];
        if (c == '"') {
            std::string tok;
            ++i;
            while (i < text.size() && text[i] != '"') {
                if (text[i] == '\\' && i + 1 < text.size()) {
                    const char e = text[i + 1];
                    tok += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                    i += 2;
                } else {
                    tok += text[i++];
                }
            }
            ++i;
            tokens.push_back(tok);
        } else if (c == '{' || c == '}') {
            tokens.push_back(std::string(1, c) + "\x01");   // a brace, never equal to a quoted value
            ++i;
        } else if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            while (i < text.size() && text[i] != '\n') ++i;
        } else {
            ++i;
        }
    }
    for (size_t k = 0; k + 1 < tokens.size(); ++k) {
        const bool braceK = tokens[k].size() == 2 && tokens[k][1] == '\x01';
        const bool braceNext = tokens[k + 1].size() == 2 && tokens[k + 1][1] == '\x01';
        if (!braceK && !braceNext && lowered(tokens[k]) == want) return tokens[k + 1];
        if (!braceK && !braceNext) ++k;   // skip the value of a pair
    }
    return {};
}

// ---- Where a game lives: ...\steamapps\common\<installdir>\...\game.exe ----

struct GamePath {
    bool steam = false;
    std::wstring steamapps;    // ...\steamapps
    std::wstring installdir;   // the folder name under common
};

inline GamePath gamePathOf(const std::wstring& exe) {
    auto lowered = [](std::wstring s) {
        for (wchar_t& c : s)
            if (c >= L'A' && c <= L'Z') c = wchar_t(c - L'A' + L'a');
        return s;
    };
    std::vector<std::wstring> parts;
    std::wstring cur;
    for (wchar_t c : exe) {
        if (c == L'\\' || c == L'/') { parts.push_back(cur); cur.clear(); }
        else cur += c;
    }
    parts.push_back(cur);
    GamePath g;
    // The last "steamapps\common\<dir>" in the path, with at least the game's file after it.
    for (size_t k = parts.size(); k-- > 2;) {
        if (k + 1 >= parts.size()) continue;
        if (lowered(parts[k - 1]) == L"common" && lowered(parts[k - 2]) == L"steamapps" && !parts[k].empty()) {
            std::wstring apps;
            for (size_t j = 0; j <= k - 2; ++j) {
                if (j) apps += L'\\';
                apps += parts[j];
            }
            g.steam = true;
            g.steamapps = apps;
            g.installdir = parts[k];
            return g;
        }
    }
    return g;
}

// ---- appinfo.vdf ----

// One way Steam starts the game (the app's record, config/launch/<n>).
struct Launch {
    int index = 0;
    std::string executable;        // relative to the game's folder, as Steam writes it
    std::string oslist;            // "windows", "linux", "macos", several with commas, or empty (any)
};

struct Facts {
    bool found = false;
    std::string name;
    std::string type;              // Steam's own word for what the app is: game, demo, tool, application, ... (lower case; empty: not said)
    std::vector<int> categories;   // store category IDs with a value other than "0"
    std::string antiCheat;         // an anti-cheat named in the app's own record, if any
    std::vector<Launch> launch;    // the programs Steam starts for it, as they stand in the record
    bool has(int category) const {
        for (int c : categories)
            if (c == category) return true;
        return false;
    }
};

namespace detail {

struct Reader {
    const uint8_t* data;
    size_t size;
    size_t pos;
    bool ok = true;
    bool need(size_t n) {
        if (!ok || n > size || pos > size - n) ok = false;
        return ok;
    }
    uint8_t u8() { return need(1) ? data[pos++] : 0; }
    uint32_t u32() {
        if (!need(4)) return 0;
        uint32_t v = uint32_t(data[pos]) | uint32_t(data[pos + 1]) << 8 | uint32_t(data[pos + 2]) << 16 | uint32_t(data[pos + 3]) << 24;
        pos += 4;
        return v;
    }
    uint64_t u64() {
        const uint64_t lo = u32();
        const uint64_t hi = u32();
        return lo | hi << 32;
    }
    void skip(size_t n) {
        if (need(n)) pos += n;
    }
    std::string cstr(size_t limit = 64 * 1024) {
        std::string s;
        while (ok) {
            if (!need(1)) break;
            const char c = char(data[pos++]);
            if (c == 0) return s;
            if (s.size() < limit) s += c;
        }
        return s;
    }
    void wstr() {   // a UTF-16 string: skipped
        while (ok) {
            if (!need(2)) return;
            const bool end = data[pos] == 0 && data[pos + 1] == 0;
            pos += 2;
            if (end) return;
        }
    }
};

inline std::string lowered(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline bool truthy(const std::string& v) {
    return !v.empty() && v != "0" && lowered(v) != "false" && lowered(v) != "none";
}

// Walks one binary KeyValues object (the type bytes are Valve's: 0 object, 1 string, 2 int32,
// 3 float, 4 pointer, 5 wide string, 6 colour, 7 uint64, 8 end, 10 int64, 11 end). `path` is the
// keys above, lower-case.
inline void walk(Reader& r, const std::vector<std::string>* table, std::vector<std::string>& path, Facts& f, int depth) {
    if (depth > 24) { r.ok = false; return; }
    for (int count = 0; r.ok && count < 200000; ++count) {
        const uint8_t type = r.u8();
        if (!r.ok || type == 8 || type == 11) return;
        std::string key;
        if (table) {
            const uint32_t index = r.u32();
            if (!r.ok || index >= table->size()) { r.ok = false; return; }
            key = (*table)[index];
        } else {
            key = r.cstr(1024);
        }
        const std::string k = lowered(key);
        const bool inCommon = path.size() == 2 && path[0] == "appinfo" && path[1] == "common";
        const bool inCategory = path.size() == 3 && path[0] == "appinfo" && path[1] == "common" && path[2] == "category";
        const bool antiCheatKey = k.find("anticheat") != std::string::npos || k.find("anti_cheat") != std::string::npos ||
                                  k.find("anti-cheat") != std::string::npos;
        // config/launch/<n>/executable and config/launch/<n>/config/oslist: what Steam starts, and where.
        const bool inLaunch = path.size() >= 4 && path[0] == "appinfo" && path[1] == "config" && path[2] == "launch";
        auto value = [&](const std::string& v) {
            if (inCommon && k == "name") f.name = v;
            if (inCommon && k == "type" && v.size() <= 32) f.type = lowered(v);
            if (inLaunch && ((path.size() == 4 && k == "executable") || (path.size() == 5 && path[4] == "config" && k == "oslist"))) {
                int index = 0;
                bool digits = !path[3].empty() && path[3].size() < 6;
                for (char c : path[3]) {
                    if (c < '0' || c > '9') digits = false;
                    else index = index * 10 + (c - '0');
                }
                if (digits && f.launch.size() < 64) {
                    Launch* l = nullptr;
                    for (Launch& have : f.launch)
                        if (have.index == index) l = &have;
                    if (!l) {
                        f.launch.push_back(Launch{});
                        l = &f.launch.back();
                        l->index = index;
                    }
                    if (k == "executable") l->executable = v.size() <= 1024 ? v : std::string();
                    else l->oslist = lowered(v);
                }
            }
            if (inCategory && k.compare(0, 9, "category_") == 0 && truthy(v)) {
                int id = 0;
                bool digits = k.size() > 9 && k.size() < 16;
                for (size_t j = 9; digits && j < k.size(); ++j) {
                    if (k[j] < '0' || k[j] > '9') digits = false;
                    else id = id * 10 + (k[j] - '0');
                }
                if (digits) f.categories.push_back(id);
            }
            // An anti-cheat named anywhere in the app's own record ("anticheat" keys), apart from the
            // Steam Deck test notes, which say whether an anti-cheat runs on the Deck.
            const bool deckNotes = path.size() > 2 && path[2].find("steam_deck") != std::string::npos;
            if (antiCheatKey && truthy(v) && !deckNotes && f.antiCheat.empty()) f.antiCheat = v.size() > 2 ? v : "an anti-cheat";
        };
        switch (type) {
            case 0: {
                path.push_back(k);
                walk(r, table, path, f, depth + 1);
                path.pop_back();
                break;
            }
            case 1: value(r.cstr()); break;
            case 2: { const uint32_t v = r.u32(); value(std::to_string(int32_t(v))); break; }
            case 3: r.skip(4); break;
            case 4: r.skip(4); break;
            case 5: r.wstr(); break;
            case 6: r.skip(4); break;
            case 7: { const uint64_t v = r.u64(); value(std::to_string(v)); break; }
            case 10: { const uint64_t v = r.u64(); value(std::to_string(int64_t(v))); break; }
            default: r.ok = false; return;
        }
    }
}

}  // namespace detail

constexpr uint32_t kMagic39 = 0x07564427, kMagic40 = 0x07564428, kMagic41 = 0x07564429, kMagic42 = 0x0756442A;

// Finds `appid` in appinfo.vdf (versions 39, 40 and 41) and reads its name, categories and any
// anti-cheat its record names.
inline Facts fromAppinfo(const uint8_t* data, size_t size, uint32_t appid) {
    Facts f;
    detail::Reader r{data, size, 0};
    const uint32_t magic = r.u32();
    r.u32();   // universe
    if (!r.ok || (magic != kMagic39 && magic != kMagic40 && magic != kMagic41) || appid == 0) return f;
    std::vector<std::string> table;
    if (magic == kMagic41) {
        const uint64_t at = r.u64();
        if (!r.ok || at >= size) return f;
        detail::Reader t{data, size, size_t(at)};
        const uint32_t count = t.u32();
        if (!t.ok || count > 4000000) return f;
        table.reserve(count);
        for (uint32_t k = 0; k < count && t.ok; ++k) table.push_back(t.cstr(1024));
        if (!t.ok) return f;
    }
    for (int entries = 0; r.ok && entries < 4000000; ++entries) {
        const uint32_t id = r.u32();
        if (!r.ok || id == 0) return f;
        const uint32_t length = r.u32();
        if (!r.ok) return f;
        const size_t start = r.pos;
        if (length > size - start) return f;
        if (id != appid) { r.pos = start + length; continue; }
        detail::Reader e{data, start + length, start};
        e.skip(4 + 4 + 8 + 20 + 4);   // info state, last updated, PICS token, SHA-1, change number
        if (magic != kMagic39) e.skip(20);   // binary SHA-1
        if (!e.ok) return f;
        std::vector<std::string> path;
        Facts got;
        detail::walk(e, magic == kMagic41 ? &table : nullptr, path, got, 0);
        if (!e.ok) return f;
        got.found = true;
        return got;
    }
    return f;
}

// Version 42 (November 2026): 256 files appcache\appinfo\appinfo_XX.vdf; an app's file is the low
// byte of the MurmurHash3 finalizer of its ID. (The layout is SteamDB's description in
// ValveResourceFormat/SteamAppInfo, MIT.)
inline uint32_t shardOf(uint32_t appid) {
    uint32_t h = appid;
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h & 0xFF;
}

// One shard: a header of eleven numbers, the index, the string table and the data, in that order.
inline Facts fromShard(const uint8_t* data, size_t size, uint32_t appid) {
    Facts f;
    detail::Reader r{data, size, 0};
    const uint32_t magic = r.u32();
    r.u32();                                   // universe
    r.u32();                                   // shard index
    r.u32();                                   // shard count
    const uint32_t apps = r.u32();
    const uint32_t indexSize = r.u32();
    const uint32_t strings = r.u32();
    const uint32_t tableSize = r.u32();
    const uint32_t dataSize = r.u32();
    r.u32();                                   // CRC of the index and the string table
    r.u32();                                   // CRC of the header
    if (!r.ok || magic != kMagic42 || appid == 0 || apps > 4000000 || strings > 4000000) return f;
    const size_t indexAt = r.pos;
    if (indexSize > size - indexAt) return f;
    const size_t tableAt = indexAt + indexSize;
    if (tableSize > size - tableAt) return f;
    const size_t dataAt = tableAt + tableSize;
    if (dataSize > size - dataAt) return f;
    std::vector<std::string> table;
    {
        detail::Reader t{data, tableAt + tableSize, tableAt};
        table.reserve(strings);
        for (uint32_t k = 0; k < strings && t.ok; ++k) table.push_back(t.cstr(1024));
        if (!t.ok) return f;
    }
    detail::Reader idx{data, tableAt, indexAt};
    for (uint32_t k = 0; k < apps && idx.ok; ++k) {
        const uint32_t id = idx.u32();
        const uint32_t offset = idx.u32();
        const uint32_t length = idx.u32();
        const uint32_t summary = idx.u32();
        if (!idx.ok) return f;
        const size_t next = idx.pos;
        if (summary > tableAt - next) return f;
        idx.pos = next + summary;
        if (id != appid) continue;
        if (offset > dataSize || length > dataSize - offset || length < 20) return f;
        detail::Reader e{data, dataAt + offset + length, dataAt + offset};
        e.skip(20);                            // binary SHA-1
        std::vector<std::string> path;
        Facts got;
        detail::walk(e, &table, path, got, 0);
        if (!e.ok) return f;
        got.found = true;
        return got;
    }
    return f;
}

// ---- What PushFPS Native does with it ----

// The Windows programs Steam starts for a game, in the record's order (the first is what Play starts):
// paths relative to the game's folder with backslashes. A path that leaves the folder (a drive, a share,
// "..") is left out, and so is anything that is not an .exe.
inline std::vector<std::string> windowsPrograms(const Facts& f) {
    std::vector<Launch> order = f.launch;
    for (size_t a = 1; a < order.size(); ++a)
        for (size_t b = a; b > 0 && order[b].index < order[b - 1].index; --b) std::swap(order[b], order[b - 1]);
    std::vector<std::string> out;
    for (const Launch& l : order) {
        if (!l.oslist.empty() && l.oslist.find("windows") == std::string::npos) continue;
        std::string p = l.executable;
        for (char& c : p)
            if (c == '/') c = '\\';
        while (p.size() > 2 && p[0] == '.' && p[1] == '\\') p.erase(0, 2);
        if (p.size() < 5 || detail::lowered(p.substr(p.size() - 4)) != ".exe") continue;
        if (p[0] == '\\' || p.find(':') != std::string::npos) continue;
        bool leaves = false;
        for (size_t at = 0; at < p.size();) {
            size_t end = p.find('\\', at);
            if (end == std::string::npos) end = p.size();
            const std::string part = p.substr(at, end - at);
            leaves = leaves || part == ".." || part.empty();
            at = end + 1;
        }
        if (leaves) continue;
        bool have = false;
        for (const std::string& o : out) have = have || detail::lowered(o) == detail::lowered(p);
        if (!have) out.push_back(p);
    }
    return out;
}

enum class Verdict { Fine, OfflineOnly, Blocked };

struct Judgement {
    Verdict verdict = Verdict::Fine;
    std::string reason;   // for people
};

constexpr int kMultiPlayer = 1, kSinglePlayer = 2, kVac = 8, kMmo = 20, kCrossPlatform = 27, kOnlinePvp = 36,
              kOnlineCoop = 38, kPvp = 49;

inline Judgement judge(const Facts& f) {
    Judgement j;
    if (!f.found) return j;
    if (f.has(kVac)) {
        j.verdict = Verdict::Blocked;
        j.reason = "Steam lists Valve Anti-Cheat (VAC) for this game";
        return j;
    }
    if (!f.antiCheat.empty()) {
        j.verdict = Verdict::Blocked;
        j.reason = "Steam's record of this game names an anti-cheat (" + f.antiCheat + ")";
        return j;
    }
    if (f.has(kMmo)) {
        j.verdict = Verdict::Blocked;
        j.reason = "Steam lists this game as an online game (MMO)";
        return j;
    }
    const bool online = f.has(kOnlinePvp) || f.has(kOnlineCoop) || f.has(kPvp) || f.has(kCrossPlatform) || f.has(kMultiPlayer);
    if (online && !f.has(kSinglePlayer)) {
        j.verdict = Verdict::Blocked;
        j.reason = "Steam lists this game as multiplayer without a single-player mode";
        return j;
    }
    if (online) {
        j.verdict = Verdict::OfflineOnly;
        j.reason = "Steam lists online play for this game as well as single-player";
    }
    return j;
}

}  // namespace pfn::steam
