// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Whether PushFPS Native may work in a game (src/core/Eligibility.h), and whether a copy of the DLL is the
// one the app installed for this program (src/core/InstallIdentity.h). The rule under test: what could not
// be checked is not taken for safe, and what does not fit does nothing.
#include <cstdio>
#include <string>

#include "../../src/core/Eligibility.h"
#include "../../src/core/InstallIdentity.h"

using namespace pfn;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

static steam::Facts facts(std::initializer_list<int> categories, const char* antiCheat = "") {
    steam::Facts f;
    f.found = true;
    f.name = "A Game";
    f.categories = categories;
    f.antiCheat = antiCheat;
    return f;
}

static eligibility::Inputs steamGame(const steam::Facts& f) {
    eligibility::Inputs in;
    in.steamGame = true;
    in.appid = 4242;
    in.recordRead = f.found;
    in.facts = f;
    return in;
}

int main() {
    using eligibility::Class;
    using eligibility::classify;
    using eligibility::satisfied;
    using eligibility::Words;

    // ---- The four classes ----
    check(classify(steamGame(facts({steam::kSinglePlayer}))).cls == Class::Verified, "Steam: single-player and nothing else is verified");
    check(classify(steamGame(facts({steam::kSinglePlayer, 22, 23, 28}))).cls == Class::Verified, "Steam: achievements, cloud saves and controller support change nothing");
    check(classify(steamGame(facts({steam::kSinglePlayer, steam::kOnlineCoop}))).cls == Class::OfflineOnly, "Steam: online co-op beside single-player needs the player's word");
    check(classify(steamGame(facts({steam::kSinglePlayer, steam::kMultiPlayer}))).cls == Class::OfflineOnly, "Steam: multiplayer beside single-player needs the player's word");
    check(classify(steamGame(facts({steam::kSinglePlayer, steam::kOnlinePvp}))).cls == Class::OfflineOnly, "Steam: online player-versus-player beside single-player needs the player's word");
    check(classify(steamGame(facts({steam::kSinglePlayer, steam::kCrossPlatform}))).cls == Class::OfflineOnly, "Steam: cross-platform multiplayer beside single-player needs the player's word");
    check(classify(steamGame(facts({steam::kSinglePlayer, steam::kVac}))).cls == Class::Blocked, "Steam: Valve Anti-Cheat is blocked");
    check(classify(steamGame(facts({steam::kSinglePlayer}, "EasyAntiCheat"))).cls == Class::Blocked, "Steam: an anti-cheat named in the record is blocked");
    check(classify(steamGame(facts({steam::kSinglePlayer, steam::kMmo}))).cls == Class::Blocked, "Steam: an MMO is blocked");
    check(classify(steamGame(facts({steam::kMultiPlayer, steam::kOnlinePvp}))).cls == Class::Blocked, "Steam: multiplayer without single-player is blocked");
    check(classify(steamGame(facts({}))).cls == Class::Unknown, "Steam: a record that says nothing about how the game is played is unknown");
    check(classify(steamGame(facts({22, 23}))).cls == Class::Unknown, "Steam: achievements alone do not make a game single-player");

    // ---- What nobody could check is not taken for safe ----
    eligibility::Inputs none;
    check(classify(none).cls == Class::Unknown && !classify(none).reason.empty(), "not a Steam game: unknown, with the reason");
    eligibility::Inputs unread;
    unread.steamGame = true;
    unread.appid = 4242;
    check(classify(unread).cls == Class::Unknown, "a Steam game whose record could not be read: unknown");
    eligibility::Inputs noApp;
    noApp.steamGame = true;
    check(classify(noApp).cls == Class::Unknown, "a Steam game whose app number could not be told: unknown");
    eligibility::Inputs half = steamGame(facts({steam::kSinglePlayer}));
    half.recordRead = false;        // facts that were not really read count for nothing
    check(classify(half).cls == Class::Unknown, "facts without a record that was read count for nothing");
    half = steamGame(steam::Facts{});
    half.recordRead = true;
    check(classify(half).cls == Class::Unknown, "a record read in which the game was not found: unknown");

    // ---- An anti-cheat found beats everything ----
    for (auto in : {steamGame(facts({steam::kSinglePlayer})), steamGame(facts({steam::kSinglePlayer, steam::kOnlineCoop})), none, unread}) {
        in.antiCheat = "BattlEye";
        const auto v = classify(in);
        check(v.cls == Class::Blocked && v.reason.find("BattlEye") != std::string::npos, "an anti-cheat that was found is blocked, whatever Steam says");
    }

    // ---- The reviewed list: only from unknown to verified, never past a block or a readable record ----
    const trusted::Game list[] = {{4242, "A Game", "reviewed for this test"}};
    check(trusted::kCount == 0 && trusted::find(4242) == nullptr && trusted::find(0) == nullptr, "the shipped list is empty");
    check(classify(unread, list, 1).cls == Class::Verified, "the list lifts a Steam game whose record could not be read");
    check(classify(none, list, 1).cls == Class::Unknown, "the list says nothing about a game that is not Steam's");
    check(classify(noApp, list, 1).cls == Class::Unknown, "the list says nothing without an app number");
    check(classify(steamGame(facts({steam::kSinglePlayer, steam::kOnlineCoop})), list, 1).cls == Class::OfflineOnly, "the list does not overrule a record that could be read");
    check(classify(steamGame(facts({steam::kSinglePlayer, steam::kVac})), list, 1).cls == Class::Blocked, "the list never lifts a block");
    eligibility::Inputs listedWithCheat = unread;
    listedWithCheat.antiCheat = "EasyAntiCheat";
    check(classify(listedWithCheat, list, 1).cls == Class::Blocked, "the list never lifts an anti-cheat that was found");
    const trusted::Game zero[] = {{0, "", ""}};
    check(classify(noApp, zero, 1).cls == Class::Unknown && trusted::find(0, zero, 1) == nullptr, "app number 0 is never on a list");

    // ---- The player's word ----
    Words nothing, offline, single;
    offline.playsOffline = true;
    single.singlePlayer = true;
    check(satisfied(Class::Verified, nothing), "verified needs no word");
    check(!satisfied(Class::OfflineOnly, nothing) && satisfied(Class::OfflineOnly, offline) && satisfied(Class::OfflineOnly, single), "online play too: the offline word, or the stronger one");
    check(!satisfied(Class::Unknown, nothing) && !satisfied(Class::Unknown, offline) && satisfied(Class::Unknown, single), "unknown: only the word that it is single-player without anti-cheat");
    Words both = offline;
    both.singlePlayer = true;
    check(!satisfied(Class::Blocked, nothing) && !satisfied(Class::Blocked, offline) && !satisfied(Class::Blocked, single) && !satisfied(Class::Blocked, both), "blocked: no word lifts it");
    check(std::string(eligibility::needs(Class::Verified)).empty() && std::string(eligibility::needs(Class::OfflineOnly)) == "offline" &&
              std::string(eligibility::needs(Class::Unknown)) == "single-player" && std::string(eligibility::needs(Class::Blocked)).empty(),
          "the word each class asks for");
    check(std::string(eligibility::name(Class::Verified)) == "verified" && std::string(eligibility::name(Class::OfflineOnly)) == "offline-only" &&
              std::string(eligibility::name(Class::Unknown)) == "unknown" && std::string(eligibility::name(Class::Blocked)) == "blocked",
          "the names of the classes, as the app's --check --json gives them");
    for (const char* n : {"verified", "offline-only", "unknown"}) check(install::detail::isClass(n), std::string("a record can hold the class ") + n);
    check(!install::detail::isClass("blocked") && !install::detail::isClass(""), "a record never holds a blocked game");

    // ---- Is this the copy the app installed, for this program? ----
    install::Manifest m;
    m.library = "dxgi.dll";
    m.target = "Game.exe";
    m.folder = "C:\\Games\\A Game";
    m.version = "1.2.0";
    m.architecture = "x64";
    m.dllSha256 = std::string(64, 'a');
    m.gameClass = "verified";
    const std::string record = install::writeManifest(m);
    identity::Running run;
    run.library = "dxgi.dll";
    run.program = "Game.exe";
    run.folder = "C:\\Games\\A Game";
    run.dllSha256 = std::string(64, 'a');
    auto ask = [&](const identity::Running& r, bool haveNote = true, const std::string& note = "Game.exe\n", bool haveRecord = true, const std::string* text = nullptr) {
        return identity::check(haveNote, note, haveRecord, text ? *text : record, r);
    };
    check(ask(run).ok && ask(run).record.dllSha256 == m.dllSha256, "the note and the record fit: it is the app's installation");
    check(ask(run, true, "Game.exe\r\n").ok && ask(run, true, "game.EXE").ok, "the note: line ends and the case of a to z do not matter");
    identity::Running other = run;
    other.program = "GAME.EXE";
    other.folder = "c:\\games\\a game";
    other.library = "DXGI.dll";
    check(ask(other).ok, "Windows' own way with upper and lower case is followed");
    check(!ask(run, false).ok && ask(run, false).why.find("pushfps-native-target.txt") != std::string::npos, "no note: nothing");
    check(!ask(run, true, "").ok && !ask(run, true, "\n").ok, "an empty note: nothing");
    check(!ask(run, true, "Launcher.exe\n").ok && ask(run, true, "Launcher.exe\n").why.find("Launcher.exe") != std::string::npos, "a note for another program: nothing");
    check(!ask(run, true, "Game.exe\n", false).ok, "no record: nothing");
    const std::string garbage = "not a record";
    check(!ask(run, true, "Game.exe\n", true, &garbage).ok, "a record that cannot be read: nothing");
    const std::string cut = record.substr(0, record.size() / 2);
    check(!ask(run, true, "Game.exe\n", true, &cut).ok, "half a record: nothing");
    other = run;
    other.program = "Renamed.exe";
    check(!ask(other).ok && !ask(other, true, "Renamed.exe\n").ok, "a program that was renamed: nothing, even with the note changed by hand to follow it");
    other = run;
    other.library = "d3d9.dll";
    check(!ask(other).ok, "loaded under another library's name than the record says: nothing");
    other = run;
    other.folder = "D:\\Copy\\A Game";
    check(!ask(other).ok && ask(other).why.find("moved or copied") != std::string::npos, "a folder that was copied or moved: nothing");
    other = run;
    other.folder.clear();
    check(!ask(other).ok, "a folder that could not be read: nothing");
    other = run;
    other.dllSha256 = std::string(64, 'b');
    check(!ask(other).ok && ask(other).why.find("replaced or changed") != std::string::npos, "a DLL that is not the one the app installed: nothing");
    other = run;
    other.dllSha256.clear();
    check(!ask(other).ok, "a DLL that could not read itself: nothing");
    other = run;
    other.program = "Gam\xC3\xA9.exe";
    install::Manifest accented = m;
    accented.target = "Gam\xC3\xA9.exe";
    const std::string accentedRecord = install::writeManifest(accented);
    check(identity::check(true, "Gam\xC3\xA9.exe\n", true, accentedRecord, other).ok, "a name with an accent fits itself");
    check(!identity::check(true, "Gam\xC3\x89.exe\n", true, accentedRecord, other).ok, "an accented letter in another case is taken for another name (and so nothing is done)");
    // Every field of the record that the answer rests on: one changed character and it no longer fits.
    for (const char* key : {"Library=", "Target=", "Folder=", "DllSha256="}) {
        std::string changed = record;
        const size_t at = changed.find(key) + std::string(key).size();
        changed[at] = changed[at] == 'd' ? 'e' : changed[at] == 'a' ? 'b' : changed[at] == 'G' ? 'H' : changed[at] == 'C' ? 'D' : '0';
        check(!ask(run, true, "Game.exe\n", true, &changed).ok, std::string("a record whose ") + key + " differs: nothing");
    }

    std::printf(failures ? "%d FAILED of %d checks\n" : "all passed (%d checks)\n", failures ? failures : checks, checks);
    return failures ? 1 : 0;
}
