// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// Steam's files read offline: the app manifest, the game's place under steamapps, and appinfo.vdf in
// its three recent layouts, built here byte by byte. Damaged files must give "not found", never a crash.
#include "../../src/core/SteamInfo.h"

#include <cstdio>
#include <random>
#include <string>
#include <utility>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string& label) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label.c_str());
    if (!ok) ++failures;
}

namespace {

using Bytes = std::vector<uint8_t>;

void put32(Bytes& b, uint32_t v) {
    for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k)));
}
void put64(Bytes& b, uint64_t v) {
    put32(b, uint32_t(v));
    put32(b, uint32_t(v >> 32));
}
void putStr(Bytes& b, const std::string& s) {
    b.insert(b.end(), s.begin(), s.end());
    b.push_back(0);
}

// A KeyValues tree: a node is either a string value or a list of children.
struct Node {
    std::string key;
    std::string value;
    bool isInt = false;
    std::vector<Node> children;
    bool object = false;
};
Node str(std::string k, std::string v) { Node n; n.key = std::move(k); n.value = std::move(v); return n; }
Node num(std::string k, int v) { Node n; n.key = std::move(k); n.value = std::to_string(v); n.isInt = true; return n; }
Node obj(std::string k, std::vector<Node> c) { Node n; n.key = std::move(k); n.children = std::move(c); n.object = true; return n; }

struct Table {
    std::vector<std::string> strings;
    uint32_t index(const std::string& s) {
        for (size_t k = 0; k < strings.size(); ++k)
            if (strings[k] == s) return uint32_t(k);
        strings.push_back(s);
        return uint32_t(strings.size() - 1);
    }
};

void putKey(Bytes& b, const std::string& key, Table* t) {
    if (t) put32(b, t->index(key));
    else putStr(b, key);
}

void putNode(Bytes& b, const Node& n, Table* t) {
    if (n.object) {
        b.push_back(0);
        putKey(b, n.key, t);
        for (const Node& c : n.children) putNode(b, c, t);
        b.push_back(8);
    } else if (n.isInt) {
        b.push_back(2);
        putKey(b, n.key, t);
        put32(b, uint32_t(std::stoi(n.value)));
    } else {
        b.push_back(1);
        putKey(b, n.key, t);
        putStr(b, n.value);
    }
}

Node app(uint32_t id, const std::string& name, const std::vector<int>& categories, std::vector<Node> extra = {}) {
    std::vector<Node> cats;
    for (int c : categories) cats.push_back(str("category_" + std::to_string(c), "1"));
    std::vector<Node> common = {str("name", name), str("type", "Game"), obj("category", cats)};
    for (Node& e : extra) common.push_back(std::move(e));
    return obj("appinfo", {num("appid", int(id)), obj("common", common)});
}

Bytes appinfo(uint32_t magic, const std::vector<std::pair<uint32_t, Node>>& apps) {
    Bytes b;
    Table table;
    Table* t = magic == pfn::steam::kMagic41 ? &table : nullptr;
    put32(b, magic);
    put32(b, 1);
    size_t tableAt = 0;
    if (t) { tableAt = b.size(); put64(b, 0); }
    for (const auto& [id, node] : apps) {
        Bytes body;
        put32(body, 2);            // info state
        put32(body, 1700000000);   // last updated
        put64(body, 0);            // PICS token
        body.insert(body.end(), 20, 0xAB);   // SHA-1
        put32(body, 12345);        // change number
        if (magic != pfn::steam::kMagic39) body.insert(body.end(), 20, 0xCD);   // binary SHA-1
        putNode(body, node, t);
        body.push_back(8);         // the end of the root
        put32(b, id);
        put32(b, uint32_t(body.size()));
        b.insert(b.end(), body.begin(), body.end());
    }
    put32(b, 0);   // footer
    if (t) {
        const uint64_t at = b.size();
        for (int k = 0; k < 8; ++k) b[tableAt + k] = uint8_t(at >> (8 * k));
        put32(b, uint32_t(table.strings.size()));
        for (const std::string& s : table.strings) putStr(b, s);
    }
    return b;
}

// A version 42 shard: header, index (with a summary of varying size), string table, data.
Bytes shard(const std::vector<std::pair<uint32_t, Node>>& apps) {
    Table table;
    Bytes data, index;
    for (const auto& [id, node] : apps) {
        Bytes entry(20, 0xEF);   // binary SHA-1
        putNode(entry, node, &table);
        entry.push_back(8);
        put32(index, id);
        put32(index, uint32_t(data.size()));
        put32(index, uint32_t(entry.size()));
        Bytes summary;
        put32(summary, 777);           // change number
        put32(summary, 1700000000);    // last updated
        put64(summary, 0);             // PICS token
        summary.push_back(0);          // prerelease
        summary.insert(summary.end(), 20, 0x11);
        put32(summary, 1);             // type: game
        put32(summary, 0);             // parent
        summary.push_back(0);
        put32(summary, uint32_t(id % 3));   // additional content
        for (uint32_t k = 0; k < id % 3; ++k) put32(summary, 5000 + k);
        put32(summary, 4); put32(summary, 0); put32(summary, 0);
        summary.push_back(0);
        putStr(summary, id % 2 ? "US NL" : "");
        put32(index, uint32_t(summary.size()));
        index.insert(index.end(), summary.begin(), summary.end());
        data.insert(data.end(), entry.begin(), entry.end());
    }
    Bytes strings;
    for (const std::string& t : table.strings) putStr(strings, t);
    Bytes b;
    put32(b, pfn::steam::kMagic42);
    put32(b, 1);
    put32(b, 0);
    put32(b, 256);
    put32(b, uint32_t(apps.size()));
    put32(b, uint32_t(index.size()));
    put32(b, uint32_t(table.strings.size()));
    put32(b, uint32_t(strings.size()));
    put32(b, uint32_t(data.size()));
    put32(b, 0);
    put32(b, 0);
    b.insert(b.end(), index.begin(), index.end());
    b.insert(b.end(), strings.begin(), strings.end());
    b.insert(b.end(), data.begin(), data.end());
    return b;
}

pfn::steam::Facts read(const Bytes& b, uint32_t id) { return pfn::steam::fromAppinfo(b.data(), b.size(), id); }

}  // namespace

int main() {
    using namespace pfn::steam;

    // ---- app manifests ----
    {
        const std::string acf =
            "\"AppState\"\n{\n\t\"appid\"\t\t\"1091500\"\n\t\"Universe\"\t\t\"1\"\n\t\"name\"\t\t\"Cyberpunk 2077\"\n"
            "\t\"installdir\"\t\t\"Cyberpunk 2077\"\n\t\"InstalledDepots\"\n\t{\n\t\t\"1091501\"\n\t\t{\n\t\t\t\"manifest\"\t\t\"42\"\n\t\t}\n\t}\n}\n";
        check(acfValue(acf, "appid") == "1091500", "acf: the app ID");
        check(acfValue(acf, "InstallDir") == "Cyberpunk 2077", "acf: the install folder, any case");
        check(acfValue(acf, "missing").empty(), "acf: a missing key is empty");
        check(acfValue("\"a\" \"b\" \"appid\" \"7\"", "appid") == "7", "acf: pairs in a row");
        check(acfValue("\"appid\"", "appid").empty() && acfValue("", "appid").empty(), "acf: cut off");
        check(acfValue("\"name\" \"x \\\"y\\\" z\" \"appid\" \"9\"", "appid") == "9", "acf: escaped quotes");
    }
    // ---- where a game lives ----
    {
        const GamePath g = gamePathOf(L"D:\\SteamLibrary\\steamapps\\common\\Cyberpunk 2077\\bin\\x64\\Cyberpunk2077.exe");
        check(g.steam && g.steamapps == L"D:\\SteamLibrary\\steamapps" && g.installdir == L"Cyberpunk 2077", "path: a Steam library game");
        const GamePath h = gamePathOf(L"C:\\Program Files (x86)\\Steam\\SteamApps\\Common\\Hades\\x64\\Hades.exe");
        check(h.steam && h.installdir == L"Hades", "path: another case");
        check(!gamePathOf(L"C:\\Games\\GOG\\Witcher 3\\bin\\witcher3.exe").steam, "path: not a Steam game");
        check(!gamePathOf(L"C:\\steamapps\\common").steam, "path: no game folder");
    }
    // ---- appinfo.vdf ----
    for (uint32_t magic : {kMagic39, kMagic40, kMagic41}) {
        const std::string v = magic == kMagic39 ? "v39" : magic == kMagic40 ? "v40" : "v41";
        const Bytes b = appinfo(magic, {
            {10, app(10, "Old Shooter", {1, 8, 36})},
            {1091500, app(1091500, "Big Single-Player Game", {2, 22, 23})},
            {374320, app(374320, "Souls Game", {2, 1, 36, 38})},
            {578080, app(578080, "Battle Royale", {1, 36, 27})},
            {99001, app(99001, "MMO", {1, 20, 2})},
            {99002, app(99002, "Kernel Game", {2}, {str("anticheat_support", "Easy Anti-Cheat")})},
            {99003, app(99003, "Deck Game", {2}, {obj("steam_deck_compatibility", {obj("tests", {str("anticheat_note", "1")})})})},
            {99004, app(99004, "Zero Category", {2})},
            {99005, obj("appinfo", {num("appid", 99005), obj("common", {str("name", "Unreal Game"), obj("category", {str("category_2", "1")})}),
                                    obj("config", {str("installdir", "Unreal Game"),
                                                   obj("launch", {obj("1", {str("executable", "tools/Benchmark.exe"), obj("config", {str("oslist", "windows")})}),
                                                                  obj("0", {str("executable", "Game.exe"), str("type", "default"), obj("config", {str("oslist", "windows"), str("osarch", "64")})}),
                                                                  obj("2", {str("executable", "Game.sh"), obj("config", {str("oslist", "linux")})}),
                                                                  obj("x", {str("executable", "Odd.exe")})})})})},
        });
        {
            // What Steam starts for a game (config/launch): read in the record, given in its order.
            const Facts ue = read(b, 99005);
            const std::vector<std::string> programs = windowsPrograms(ue);
            check(ue.found && ue.launch.size() == 3 && programs.size() == 2 && programs[0] == "Game.exe" && programs[1] == "tools\\Benchmark.exe", v + ": the programs Steam starts are read");
            check(windowsPrograms(read(b, 10)).empty(), v + ": a record without them gives none");
        }
        const Facts vac = read(b, 10);
        check(vac.found && vac.name == "Old Shooter" && vac.has(8), v + ": categories read");
        check(vac.type == "game", v + ": Steam's word for what the app is (lower case)");
        check(judge(vac).verdict == Verdict::Blocked, v + ": Valve Anti-Cheat is refused");
        const Facts sp = read(b, 1091500);
        check(sp.found && judge(sp).verdict == Verdict::Fine, v + ": a single-player game is fine");
        check(judge(read(b, 374320)).verdict == Verdict::OfflineOnly, v + ": single-player with online play asks to play offline");
        check(judge(read(b, 578080)).verdict == Verdict::Blocked, v + ": multiplayer without single-player is refused");
        check(judge(read(b, 99001)).verdict == Verdict::Blocked, v + ": an MMO is refused");
        const Facts kernel = read(b, 99002);
        check(judge(kernel).verdict == Verdict::Blocked && kernel.antiCheat == "Easy Anti-Cheat", v + ": an anti-cheat named in the record is refused");
        check(judge(read(b, 99003)).verdict == Verdict::Fine, v + ": the Steam Deck test notes are not an anti-cheat");
        check(!read(b, 424242).found && judge(read(b, 424242)).verdict == Verdict::Fine, v + ": an app not in the file is not found");
        // Every cut-off length: never a crash, and never a wrong "found" for the last app.
        bool safe = true;
        for (size_t cut = 0; cut < b.size(); ++cut) {
            const Facts f = fromAppinfo(b.data(), cut, 99005);
            if (f.found && magic != kMagic41 && cut < b.size() - 4) safe = false;   // v41 needs the table at the end
        }
        check(safe, v + ": every cut-off file reads safely");
    }
    {
        // Version 42: one shard file per group of apps.
        const Bytes b = shard({
            {10, app(10, "Old Shooter", {1, 8, 36})},
            {1091500, app(1091500, "Big Single-Player Game", {2, 22})},
            {374320, app(374320, "Souls Game", {2, 1, 36, 38})},
            {99002, app(99002, "Kernel Game", {2}, {str("anticheat_support", "BattlEye")})},
        });
        auto sr = [&](uint32_t id) { return fromShard(b.data(), b.size(), id); };
        check(judge(sr(10)).verdict == Verdict::Blocked && sr(10).name == "Old Shooter", "v42: Valve Anti-Cheat is refused");
        check(sr(1091500).found && judge(sr(1091500)).verdict == Verdict::Fine, "v42: a single-player game is fine");
        check(judge(sr(374320)).verdict == Verdict::OfflineOnly, "v42: online play as well asks to play offline");
        check(judge(sr(99002)).verdict == Verdict::Blocked, "v42: an anti-cheat in the record is refused");
        check(!sr(5).found, "v42: an app not in the shard");
        check(!fromAppinfo(b.data(), b.size(), 10).found && !fromShard(appinfo(kMagic41, {{10, app(10, "x", {8})}}).data(), 100, 10).found,
              "v42 and v41 files are not mistaken for each other");
        bool safe = true;
        for (size_t cut = 0; cut < b.size(); ++cut)
            if (fromShard(b.data(), cut, 99002).found) safe = false;
        check(safe, "v42: every cut-off shard reads safely");
        std::mt19937 rng(11);
        for (int k = 0; k < 20000; ++k) {
            Bytes d = b;
            for (int j = 0; j < 1 + int(rng() % 6); ++j) d[rng() % d.size()] = uint8_t(rng());
            (void)fromShard(d.data(), d.size(), 374320);
        }
        check(true, "v42: 20000 damaged shards read without a crash");
        // The shard of an app: MurmurHash3's finalizer, low byte; spread over all 256 files.
        int seen[256] = {};
        for (uint32_t id = 1; id <= 100000; ++id) ++seen[shardOf(id)];
        int empty = 0;
        for (int k = 0; k < 256; ++k) empty += seen[k] == 0;
        check(empty == 0 && shardOf(0) == 0, "v42: app IDs spread over all 256 shards");
    }
    {
        // A category set to "0" does not count.
        Bytes b = appinfo(kMagic40, {{5, obj("appinfo", {obj("common", {str("name", "x"), obj("category", {str("category_8", "0"), str("category_2", "1")})})})}});
        const Facts f = read(b, 5);
        check(f.found && !f.has(8) && f.has(2), "a category set to 0 does not count");
        check(!fromAppinfo(nullptr, 0, 5).found, "no data");
        Bytes wrong = b;
        wrong[0] = 0x26;
        check(!read(wrong, 5).found, "an unknown version is not read");
    }
    {
        // Random damage: flipped bytes in a valid file, and pure noise.
        std::mt19937 rng(7);
        const Bytes base = appinfo(kMagic41, {{1, app(1, "a", {2, 1})}, {2, app(2, "b", {8})}, {3, app(3, "c", {2})}});
        int runs = 0;
        for (int k = 0; k < 20000; ++k) {
            Bytes b = base;
            const int flips = 1 + int(rng() % 6);
            for (int j = 0; j < flips; ++j) b[rng() % b.size()] = uint8_t(rng());
            (void)read(b, 3);
            ++runs;
        }
        for (int k = 0; k < 5000; ++k) {
            Bytes b(16 + rng() % 400);
            for (auto& x : b) x = uint8_t(rng());
            b[0] = 0x29; b[1] = 0x44; b[2] = 0x56; b[3] = 0x07;
            (void)read(b, 3);
            ++runs;
        }
        check(runs == 25000, "25000 damaged files read without a crash");
    }
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
