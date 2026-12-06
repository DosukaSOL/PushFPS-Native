// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The rules of the app's updates, without Windows (tested on its own). The app asks GitHub's API for
// this repository's latest release and takes it only when every rule holds: a stable version newer than
// its own, not a draft or a pre-release, every file it needs listed, each download address exactly this
// repository's release address for that tag and file, the checksum list signed with the key in the app
// (UpdateKey.h), the list naming the release's own version (an older signed list under a newer tag is
// refused), and each file's SHA-256 the one in the list. Nothing from anyone else is ever downloaded.
#pragma once
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pfn::update {

constexpr const char* kOwner = "DosukaSOL";
constexpr const char* kRepo = "PushFPS-Native";
constexpr const char* kLatestUrl = "https://api.github.com/repos/DosukaSOL/PushFPS-Native/releases/latest";
// The files an update replaces, as the release lists them (GitHub turns spaces in asset names into dots,
// so the app is published as PushFPS-Native.exe), and the name each has in the app's folder.
inline const std::vector<std::string>& files() {
    static const std::vector<std::string> f = {"PushFPS-Native.exe", "pushfps-native-dxgi.dll", "pushfps-native-x86.dll"};
    return f;
}
inline std::string installedName(const std::string& asset) { return asset == "PushFPS-Native.exe" ? std::string("PushFPS Native.exe") : asset; }

struct Version {
    int major = 0, minor = 0, patch = 0;
    bool ok = false;
};
// "1.2.3" or "v1.2.3", nothing before or after, each part at most 5 digits.
inline Version parseVersion(std::string_view s) {
    Version v;
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.remove_prefix(1);
    int* parts[3] = {&v.major, &v.minor, &v.patch};
    size_t i = 0;
    for (int k = 0; k < 3; ++k) {
        size_t digits = 0;
        int n = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) && digits < 6) { n = n * 10 + (s[i++] - '0'); ++digits; }
        if (digits == 0 || digits > 5) return Version{};
        *parts[k] = n;
        if (k < 2) {
            if (i >= s.size() || s[i] != '.') return Version{};
            ++i;
        }
    }
    if (i != s.size()) return Version{};
    v.ok = true;
    return v;
}
inline bool newer(const Version& a, const Version& b) {   // a newer than b
    if (!a.ok || !b.ok) return false;
    if (a.major != b.major) return a.major > b.major;
    if (a.minor != b.minor) return a.minor > b.minor;
    return a.patch > b.patch;
}
inline std::string text(const Version& v) { return std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch); }

// The SHA-256 a checksum list ("<64 hex>  <name>" or "<64 hex> *<name>" lines) gives for `name`, lower
// case; nothing when it is missing or listed twice.
inline std::optional<std::string> sumFor(const std::string& sums, const std::string& name) {
    if (sums.size() > 256 * 1024) return std::nullopt;
    std::optional<std::string> found;
    size_t pos = 0;
    while (pos < sums.size()) {
        size_t end = sums.find('\n', pos);
        if (end == std::string::npos) end = sums.size();
        std::string line = sums.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 66) continue;
        bool hex = true;
        for (size_t k = 0; k < 64; ++k) hex = hex && std::isxdigit(static_cast<unsigned char>(line[k]));
        if (!hex || line[64] != ' ' || (line[65] != ' ' && line[65] != '*')) continue;
        if (line.substr(66) != name) continue;
        if (found) return std::nullopt;
        std::string h = line.substr(0, 64);
        for (char& c : h) c = char(std::tolower(static_cast<unsigned char>(c)));
        found = h;
    }
    return found;
}

// The one address a file of release `tag` may come from (names hold only letters, digits, '-', '_' and '.').
inline std::string assetUrl(const std::string& tag, const std::string& name) {
    for (char c : tag + name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_' && c != '.') return {};
    return std::string("https://github.com/") + kOwner + "/" + kRepo + "/releases/download/" + tag + "/" + name;
}
// Where GitHub may send a download on (its own hosts only).
inline bool allowedRedirectHost(std::string host) {
    for (char& c : host) c = char(std::tolower(static_cast<unsigned char>(c)));
    return host == "github.com" || host == "objects.githubusercontent.com" || host == "release-assets.githubusercontent.com" || host == "api.github.com";
}

// ---- A small JSON reader for the release (GitHub's answer): strict, bounded, no recursion past 32 levels.
struct Asset {
    std::string name, url;
};
struct Release {
    std::string tag;
    bool draft = true, prerelease = true;
    std::vector<Asset> assets;
};

namespace json_detail {
struct Reader {
    std::string_view s;
    size_t i = 0;
    int depth = 0;
    bool bad = false;
    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
    }
    bool eat(char c) {
        ws();
        if (i < s.size() && s[i] == c) { ++i; return true; }
        return false;
    }
    bool string(std::string& out) {
        ws();
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        out.clear();
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c == '\\') {
                if (i >= s.size()) return false;
                const char e = s[i++];
                switch (e) {
                case '"': c = '"'; break;
                case '\\': c = '\\'; break;
                case '/': c = '/'; break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case 'u': {
                    if (i + 4 > s.size()) return false;
                    unsigned cp = 0;
                    for (int k = 0; k < 4; ++k) {
                        const char h = s[i++];
                        if (!std::isxdigit(static_cast<unsigned char>(h))) return false;
                        cp = cp * 16 + unsigned(std::isdigit(static_cast<unsigned char>(h)) ? h - '0' : (std::tolower(h) - 'a' + 10));
                    }
                    // Only what a name or an address can hold here; anything else marks the text odd.
                    if (cp < 0x80) c = char(cp);
                    else { out += '?'; continue; }
                    break;
                }
                default: return false;
                }
            }
            out += c;
            if (out.size() > 4096) return false;
        }
        if (i >= s.size()) return false;
        ++i;
        return true;
    }
    // Skips any value; `out` gets a string's text, `flag` a true/false.
    bool value(std::string* str = nullptr, int* flag = nullptr) {
        ws();
        if (i >= s.size() || ++depth > 32) return false;
        bool ok = true;
        const char c = s[i];
        if (c == '"') {
            std::string t;
            ok = string(t);
            if (str) *str = t;
        } else if (c == '{') {
            ++i;
            if (!eat('}')) {
                do {
                    std::string k;
                    ok = string(k) && eat(':') && value();
                } while (ok && eat(','));
                ok = ok && eat('}');
            }
        } else if (c == '[') {
            ++i;
            if (!eat(']')) {
                do ok = value();
                while (ok && eat(','));
                ok = ok && eat(']');
            }
        } else if (s.compare(i, 4, "true") == 0) {
            i += 4;
            if (flag) *flag = 1;
        } else if (s.compare(i, 5, "false") == 0) {
            i += 5;
            if (flag) *flag = 0;
        } else if (s.compare(i, 4, "null") == 0) {
            i += 4;
        } else if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            ++i;
            while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) ++i;
        } else {
            ok = false;
        }
        --depth;
        return ok;
    }
};
}  // namespace json_detail

inline bool parseRelease(const std::string& body, Release& out) {
    if (body.size() > 4 * 1024 * 1024) return false;
    json_detail::Reader r{body};
    out = Release{};
    bool sawTag = false, sawDraft = false, sawPre = false;
    if (!r.eat('{')) return false;
    if (!r.eat('}')) {
        do {
            std::string key;
            if (!r.string(key) || !r.eat(':')) return false;
            if (key == "tag_name") {
                if (!r.value(&out.tag)) return false;
                sawTag = true;
            } else if (key == "draft" || key == "prerelease") {
                int f = -1;
                if (!r.value(nullptr, &f) || f < 0) return false;
                (key == "draft" ? out.draft : out.prerelease) = f == 1;
                (key == "draft" ? sawDraft : sawPre) = true;
            } else if (key == "assets") {
                if (!r.eat('[')) return false;
                if (!r.eat(']')) {
                    do {
                        Asset a;
                        if (!r.eat('{')) return false;
                        if (!r.eat('}')) {
                            do {
                                std::string k;
                                if (!r.string(k) || !r.eat(':')) return false;
                                if (k == "name") { if (!r.value(&a.name)) return false; }
                                else if (k == "browser_download_url") { if (!r.value(&a.url)) return false; }
                                else if (!r.value()) return false;
                            } while (r.eat(','));
                            if (!r.eat('}')) return false;
                        }
                        if (out.assets.size() < 64) out.assets.push_back(a);
                    } while (r.eat(','));
                    if (!r.eat(']')) return false;
                }
            } else if (!r.value()) {
                return false;
            }
        } while (r.eat(','));
        if (!r.eat('}')) return false;
    }
    return sawTag && sawDraft && sawPre;
}

// What a release gives the app, or why it is refused.
struct Plan {
    bool ok = false;
    std::string why;
    Version version;
    std::string sumsUrl, signatureUrl;
    std::vector<Asset> files;       // files(), each with its one allowed address
};
inline Plan plan(const Release& r, const Version& mine) {
    Plan p;
    p.version = parseVersion(r.tag);
    if (!p.version.ok) { p.why = "the latest release has no plain version number"; return p; }
    if (r.draft || r.prerelease) { p.why = "the latest release is not a full release"; return p; }
    if (!newer(p.version, mine)) { p.why = "up to date"; return p; }
    auto find = [&](const std::string& name) -> const Asset* {
        const Asset* f = nullptr;
        for (const Asset& a : r.assets)
            if (a.name == name) {
                if (f) return nullptr;    // two of the same name: refused
                f = &a;
            }
        return f;
    };
    auto take = [&](const std::string& name, std::string& url) {
        const Asset* a = find(name);
        const std::string expected = assetUrl(r.tag, name);
        if (!a || expected.empty() || a->url != expected) return false;
        url = a->url;
        return true;
    };
    if (!take("SHA256SUMS.txt", p.sumsUrl)) { p.why = "the release has no checksum list from this repository"; return p; }
    if (!take("SHA256SUMS.txt.sig", p.signatureUrl)) { p.why = "the release is not signed"; return p; }
    for (const std::string& f : files()) {
        Asset a{f, {}};
        if (!take(f, a.url)) { p.why = "the release does not have " + f + " from this repository"; return p; }
        p.files.push_back(a);
    }
    p.ok = true;
    return p;
}
// The signed list must name this very release (its package's version), and every file.
inline std::string checkSums(const std::string& sums, const Version& v) {
    if (!sumFor(sums, "PushFPS-Native-" + text(v) + "-win64.zip")) return "the signed checksum list is not this release's";
    for (const std::string& f : files())
        if (!sumFor(sums, f)) return "the signed checksum list does not have " + f;
    return {};
}

}  // namespace pfn::update
