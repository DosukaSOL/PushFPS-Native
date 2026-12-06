// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The transaction that puts PushFPS Native beside a game and takes it away (src/core/InstallTransaction.h),
// on a folder in memory. Every scenario is run with every single file operation failing in turn, with the
// program "dying" after every single operation (and recover() run afterwards), and with every pair of
// failures. What must hold:
//  - another mod's file is in the folder, byte for byte, under its own name or as <name>.chain.dll, always;
//  - one failure: the folder is exactly as it was before, or the job is done;
//  - a death at any point, then recover(): exactly as before, or done;
//  - two failures: either of those, or the journal is still there and recover() gets to one of them.
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "../../src/core/InstallTransaction.h"

using namespace pfn::install;

static int failures = 0;
static int checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

struct Died {};

// A folder in memory. Operations are counted; the ones in `failAt` return false and change nothing, and
// after operation `dieAfter` the program is gone (Died is thrown: nothing after it runs).
struct Folder : Fs {
    std::map<std::string, std::string> files;
    std::string source = "PushFPS Native's DLL, version new";
    int count = 0;
    std::vector<int> failAt;
    int dieAfter = -1;
    unsigned failRandomly = 0;        // out of 1000: each operation fails with this chance (the generator below)
    unsigned long long seed = 1;
    const std::string* watched = nullptr;     // the other mod's bytes: looked for after every operation
    int lost = 0;                             // how often they were under neither of their two names

    static std::string sum(const std::string& bytes) {       // 64 hex digits that depend on every byte: enough for a folder in memory
        unsigned long long h[4] = {1469598103934665603ull, 1099511628211ull, 7809847782465536322ull, 9650029242287828579ull};
        for (unsigned char c : bytes)
            for (int k = 0; k < 4; ++k) h[k] = (h[k] ^ (c + k * 131)) * 1099511628211ull + k;
        char out[65];
        std::snprintf(out, sizeof out, "%016llx%016llx%016llx%016llx", h[0], h[1], h[2], h[3]);
        return out;
    }
    bool step() {         // true: do it; false: this one fails
        const int me = count++;
        for (int f : failAt)
            if (f == me) return false;
        if (failRandomly) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            if ((seed >> 33) % 1000 < failRandomly) return false;
        }
        return true;
    }
    void done() {
        if (watched) {
            const auto a = files.find("dxgi.dll"), b = files.find("dxgi.chain.dll");
            if (!((a != files.end() && a->second == *watched) || (b != files.end() && b->second == *watched))) ++lost;
        }
        if (dieAfter >= 0 && count - 1 == dieAfter) throw Died{};
    }
    bool exists(const std::string& name) override { return files.count(name) != 0; }
    bool hash(const std::string& name, std::string& sha) override {
        if (!step()) return false;
        const auto it = files.find(name);
        if (it == files.end()) return false;
        sha = sum(it->second);
        done();
        return true;
    }
    bool sourceHash(std::string& sha) override {
        if (!step()) return false;
        sha = sum(source);
        done();
        return true;
    }
    bool copySource(const std::string& name) override {
        if (!step()) return false;
        files[name] = source;
        done();
        return true;
    }
    bool move(const std::string& from, const std::string& to) override {
        if (!step()) return false;
        if (!files.count(from) || files.count(to)) return false;
        files[to] = files[from];
        files.erase(from);
        done();
        return true;
    }
    bool remove(const std::string& name) override {
        if (!files.count(name)) return true;         // nothing to do is not an operation that can fail
        if (!step()) return false;
        files.erase(name);
        done();
        return true;
    }
    bool write(const std::string& name, const std::string& text) override {
        if (!step()) return false;
        files[name] = text;
        done();
        return true;
    }
    bool read(const std::string& name, std::string& text) override {
        const auto it = files.find(name);
        if (it == files.end()) return false;
        text = it->second;
        return true;
    }
};

static const std::string kMod = "another mod's dxgi.dll, every byte of it";
static const std::string kOldOurs = "PushFPS Native's DLL, version old";

static Request request(Existing e) {
    Request q;
    q.library = "dxgi.dll";
    q.target = "Game.exe";
    q.folder = "C:\\Games\\Spiel \xC3\xA4";
    q.version = "1.2.0";
    q.architecture = "x64";
    q.steamAppId = 123456;
    q.gameClass = "offline-only";
    q.playsOffline = true;
    q.existing = e;
    return q;
}

// The other mod's bytes are under the library's name or the kept name.
static bool modSafe(const Folder& f) {
    const auto a = f.files.find("dxgi.dll"), b = f.files.find("dxgi.chain.dll");
    return (a != f.files.end() && a->second == kMod) || (b != f.files.end() && b->second == kMod);
}

struct Scenario {
    std::string name;
    std::map<std::string, std::string> before;
    bool hasMod;
    bool removal;
    Existing existing;
};

static Report run(Folder& f, const Scenario& s) {
    if (s.hasMod) f.watched = &kMod;
    return s.removal ? remove(f, "dxgi.dll") : install(f, request(s.existing));
}

// After a job that worked: what the folder must hold.
static void checkDone(const Folder& f, const Scenario& s, const std::string& label) {
    if (s.removal) {
        check(!f.files.count(kTarget) && !f.files.count(kManifest), label + ": the two notes are gone");
        if (s.hasMod) check(f.files.count("dxgi.dll") && f.files.at("dxgi.dll") == kMod && !f.files.count("dxgi.chain.dll"), label + ": the mod has its name back");
        else check(!f.files.count("dxgi.dll"), label + ": nothing is under the library's name");
    } else {
        Folder probe;
        Manifest m;
        check(f.files.count("dxgi.dll") && f.files.at("dxgi.dll") == probe.source, label + ": PushFPS Native's new file has the library's name");
        check(f.files.count(kTarget) && f.files.at(kTarget) == "Game.exe\n", label + ": the note names the program");
        check(f.files.count(kManifest) && parseManifest(f.files.at(kManifest), m) && m.dllSha256 == Folder::sum(probe.source) && m.keptMod == s.hasMod &&
                  (!s.hasMod || m.keptModSha256 == Folder::sum(kMod)),
              label + ": the record names the file and the kept mod");
        check(m.folder == "C:\\Games\\Spiel \xC3\xA4" && m.steamAppId == 123456 && m.gameClass == "offline-only" && m.playsOffline && !m.singlePlayer,
              label + ": the record holds the folder, the game's class and the player's word");
        if (s.hasMod) check(f.files.count("dxgi.chain.dll") && f.files.at("dxgi.chain.dll") == kMod, label + ": the mod is kept under its .chain.dll name");
    }
}

static bool noTemporaries(const Folder& f) {
    for (const auto& [name, bytes] : f.files)
        if (name.find(".tmp") != std::string::npos || name == kJournal) return false;
    return true;
}

static void scenario(const Scenario& s) {
    // How many operations the job has, and that it works with none failing.
    Folder clean;
    clean.files = s.before;
    const Report done = run(clean, s);
    const int operations = clean.count;
    check(done.ok && done.leftovers.empty(), s.name + ": works when nothing fails");
    checkDone(clean, s, s.name);
    check(noTemporaries(clean), s.name + ": no temporary file and no journal is left");
    const std::map<std::string, std::string> after = clean.files;
    check(operations >= 4, s.name + ": the job has several operations");

    // One failure, at every operation in turn.
    for (int k = 0; k < operations; ++k) {
        Folder f;
        f.files = s.before;
        f.failAt = {k};
        const Report r = run(f, s);
        const std::string label = s.name + ", operation " + std::to_string(k) + " fails";
        if (s.hasMod) check(modSafe(f) && f.lost == 0, label + ": the mod's file was there after every single operation");
        if (r.ok) {
            // The failed one was tidying after the job was done: recover() finishes what is left.
            Folder g;
            g.files = f.files;
            recover(g);
            tidy(g);
            check(g.files == after, label + ": the job is done all the same, once tidied");
        } else {
            check(r.asBefore && r.leftovers.empty(), label + ": says the folder is as before, with nothing left over");
            check(f.files == s.before, label + ": the folder is exactly as before");
            check(!r.failedAt.empty(), label + ": says what failed");
        }
    }

    // The program dies after every operation in turn; recover() runs at the next start.
    for (int k = 0; k < operations; ++k) {
        Folder f;
        f.files = s.before;
        f.dieAfter = k;
        bool died = false;
        try {
            run(f, s);
        } catch (const Died&) {
            died = true;
        }
        const std::string label = s.name + ", the program dies after operation " + std::to_string(k);
        check(died, label + ": (the test's own death happened)");
        if (s.hasMod) check(modSafe(f), label + ": the mod's file is still there");
        f.dieAfter = -1;
        const Report r = recover(f);
        tidy(f);
        check(r.ok, label + ": recover() succeeds");
        check(f.files == s.before || f.files == after, label + ": after recover() the folder is as before or the job is done");
        if (s.hasMod) check(modSafe(f) && f.lost == 0, label + ": the mod's file was there after every single operation, recover()'s included");
        const Report again = recover(f);
        check(again.ok && again.nothingToDo, label + ": a second recover() finds nothing to do");
    }

    // Two failures: the second one hits the undoing of the first.
    for (int k = 0; k < operations; ++k)
        for (int m = k + 1; m < operations + 12; ++m) {
            Folder f;
            f.files = s.before;
            f.failAt = {k, m};
            const Report r = run(f, s);
            const std::string label = s.name + ", operations " + std::to_string(k) + " and " + std::to_string(m) + " fail";
            if (s.hasMod) check(modSafe(f), label + ": the mod's file is still there");
            if (!r.ok && r.asBefore) {
                // As before, but for the temporary files of PushFPS Native's own that it names as left over.
                auto rest = f.files;
                for (const std::string& name : r.leftovers) {
                    check(temporary(name), label + ": only a temporary file of PushFPS Native's own is ever left over (" + name + ")");
                    rest.erase(name);
                }
                check(rest == s.before, label + ": says as before, and it is");
            }
            if (!r.ok && !r.asBefore) check(f.files.count(kJournal) != 0 || f.files == s.before || f.files == after, label + ": not as before, and the journal is kept for another try");
            f.failAt.clear();
            const Report fix = recover(f);
            tidy(f);
            check(fix.ok, label + ": recover() succeeds afterwards");
            check(f.files == s.before || f.files == after, label + ": after recover() the folder is as before or the job is done");
            if (s.hasMod) check(modSafe(f) && f.lost == 0, label + ": the mod's file was there after every single operation");
        }

    // The program dies during the job, and dies again during every operation of the recovery.
    for (int k = 0; k < operations; ++k)
        for (int m = 0; m < 14; ++m) {
            Folder f;
            f.files = s.before;
            f.dieAfter = k;
            try {
                run(f, s);
            } catch (const Died&) {
            }
            f.count = 0;
            f.dieAfter = m;
            try {
                recover(f);
            } catch (const Died&) {
            }
            f.dieAfter = -1;
            const Report r = recover(f);
            tidy(f);
            const std::string label = s.name + ", dies after operation " + std::to_string(k) + " and again after operation " + std::to_string(m) + " of the recovery";
            check(r.ok && (f.files == s.before || f.files == after), label + ": the next recovery ends as before or done");
            if (s.hasMod) check(f.lost == 0, label + ": the mod's file was there after every single operation");
        }

    // Anything at all: every operation of the job and of three recoveries after it fails with a chance of
    // 5 to 60 in a hundred; then one recovery in which nothing fails.
    for (unsigned round = 0; round < 6000; ++round) {
        Folder f;
        f.files = s.before;
        f.failRandomly = 50 + (round % 12) * 50;
        f.seed = 0x9E3779B97F4A7C15ull * (round + 1);
        const Report first = run(f, s);
        const std::string label = s.name + ", random failures, round " + std::to_string(round);
        if (!first.ok && first.asBefore) {
            auto rest = f.files;
            for (const std::string& name : first.leftovers) rest.erase(name);
            check(rest == s.before, label + ": says as before, and it is");
        }
        for (int again = 0; again < 3; ++again) recover(f);
        f.failRandomly = 0;
        const Report last = recover(f);
        tidy(f);
        check(last.ok && (f.files == s.before || f.files == after), label + ": ends as before or done");
        if (s.hasMod) check(f.lost == 0, label + ": the mod's file was there after every single operation");
    }
}

int main() {
    Folder probe;
    Manifest installed;
    installed.library = "dxgi.dll";
    installed.target = "Game.exe";
    installed.folder = "C:\\Games\\Spiel \xC3\xA4";
    installed.version = "1.1.0";
    installed.architecture = "x64";
    installed.dllSha256 = Folder::sum(kOldOurs);
    Manifest installedWithMod = installed;
    installedWithMod.keptMod = true;
    installedWithMod.keptModSha256 = Folder::sum(kMod);

    scenario({"a first install", {{"Game.exe", "the game"}}, false, false, Existing::None});
    scenario({"an install that keeps another mod", {{"Game.exe", "the game"}, {"dxgi.dll", kMod}}, true, false, Existing::Other});
    scenario({"a newer PushFPS Native over an older one",
              {{"Game.exe", "the game"}, {"dxgi.dll", kOldOurs}, {kTarget, "Game.exe\n"}, {kManifest, writeManifest(installed)}}, false, false, Existing::Ours});
    scenario({"a newer PushFPS Native over an older one that keeps a mod",
              {{"Game.exe", "the game"}, {"dxgi.dll", kOldOurs}, {"dxgi.chain.dll", kMod}, {kTarget, "Game.exe\n"}, {kManifest, writeManifest(installedWithMod)}},
              true, false, Existing::Ours});
    scenario({"over a PushFPS Native of before the record existed, with a kept mod",
              {{"Game.exe", "the game"}, {"dxgi.dll", kOldOurs}, {"dxgi.chain.dll", kMod}, {kTarget, "Game.exe\n"}}, true, false, Existing::Ours});
    scenario({"the same version again", {{"Game.exe", "the game"}, {"dxgi.dll", probe.source}, {kTarget, "Game.exe\n"}}, false, false, Existing::Ours});
    scenario({"a removal", {{"Game.exe", "the game"}, {"dxgi.dll", kOldOurs}, {kTarget, "Game.exe\n"}, {kManifest, writeManifest(installed)}}, false, true, Existing::Ours});
    scenario({"a removal that gives a kept mod its name back",
              {{"Game.exe", "the game"}, {"dxgi.dll", kOldOurs}, {"dxgi.chain.dll", kMod}, {kTarget, "Game.exe\n"}, {kManifest, writeManifest(installedWithMod)}},
              true, true, Existing::Ours});
    scenario({"a removal of a PushFPS Native of before the record existed, with a kept mod",
              {{"Game.exe", "the game"}, {"dxgi.dll", kOldOurs}, {"dxgi.chain.dll", kMod}, {kTarget, "Game.exe\n"}}, true, true, Existing::Ours});

    scenario({"an install beside a mod that was kept before and has no PushFPS Native any more",
              {{"Game.exe", "the game"}, {"dxgi.chain.dll", kMod}}, true, false, Existing::None});

    // A file somebody put under the library's name between a death and the recovery is not PushFPS Native's
    // to delete or to write over: the recovery stops, says so, and keeps its journal.
    {
        Folder f;
        f.files = {{"dxgi.dll", kOldOurs}, {kTarget, "Game.exe\n"}, {kManifest, writeManifest(installed)}};
        bool found = false;
        for (int k = 0; k < 12 && !found; ++k) {
            Folder g;
            g.files = f.files;
            g.dieAfter = k;
            try {
                install(g, request(Existing::Ours));
            } catch (const Died&) {
            }
            if (g.files.count("dxgi.pushfps-native-old.tmp") && !g.files.count("dxgi.dll")) {
                found = true;
                g.dieAfter = -1;
                g.files["dxgi.dll"] = "a mod the user installed in between";
                const Report r = recover(g);
                check(!r.ok && !r.asBefore, "an unknown file under the library's name: the recovery says it could not finish");
                check(g.files.at("dxgi.dll") == "a mod the user installed in between", "... and that file is untouched");
                check(g.files.count(kJournal) && g.files.count("dxgi.pushfps-native-old.tmp"), "... and the journal and PushFPS Native's own file wait");
                g.files.erase("dxgi.dll");            // the user moves it away
                const Report again = recover(g);
                check(again.ok && g.files.at("dxgi.dll") == kOldOurs && !g.files.count(kJournal), "... and once it is moved away the recovery finishes");
            }
        }
        check(found, "(the test reached the moment between the two renames)");
    }

    // What the reports say.
    {
        Folder f;
        f.files = {{"dxgi.dll", kOldOurs}, {"dxgi.chain.dll", kMod}, {kTarget, "Game.exe\n"}, {kManifest, writeManifest(installedWithMod)}};
        const Report r = remove(f, "dxgi.dll");
        check(r.ok && r.otherBack && r.otherAsInstalled, "removal: the mod is back, and byte for byte what it was when PushFPS Native was installed");
        Folder g;
        g.files = {{"dxgi.dll", kOldOurs}, {"dxgi.chain.dll", kMod + " (updated since)"}, {kTarget, "Game.exe\n"}, {kManifest, writeManifest(installedWithMod)}};
        const Report u = remove(g, "dxgi.dll");
        check(u.ok && u.otherBack && !u.otherAsInstalled && g.files.at("dxgi.dll") == kMod + " (updated since)",
              "removal: a mod the user updated since is given back as it is now, and not called unchanged");
    }
    // What is refused before anything is touched.
    {
        Folder f;
        f.files = {{"dxgi.dll", kMod}, {"dxgi.chain.dll", "an older kept mod"}};
        const auto before = f.files;
        const Report r = install(f, request(Existing::Other));
        check(!r.ok && r.asBefore && f.files == before, "a second mod is never chained over a kept one");
        Folder g;
        g.files = {{"dxgi.dll", kMod}};
        Request q = request(Existing::None);
        const Report n = install(g, q);
        check(!n.ok && g.files.at("dxgi.dll") == kMod && g.files.size() == 1, "a file that appeared under the library's name is not written over");
        q.library = "..\\evil.dll";
        check(!install(g, q).ok && g.files.size() == 1, "only the five library names are ever written");
        q = request(Existing::None);
        q.target = "Game.exe\nLibrary=d3d9.dll";
        check(!install(g, q).ok, "a program name with a line break is refused");
        q = request(Existing::None);
        q.folder = "C:\\Games\nSinglePlayer=1";
        check(!install(g, q).ok, "a folder with a line break is refused");
        q = request(Existing::None);
        q.gameClass = "blocked";
        check(!install(g, q).ok && g.files.size() == 1, "nothing is ever installed for a game that is blocked");
        Folder h;
        h.files = {{kJournal, "garbage"}, {"dxgi.dll", kMod}};
        const auto untouched = h.files;
        const Report bad = recover(h);
        check(!bad.ok && h.files == untouched, "an unreadable journal: nothing is touched on a guess");
        check(!install(h, request(Existing::Other)).ok && h.files == untouched, "and nothing is installed over it");
    }
    // The two text files.
    {
        Manifest m, back;
        m.library = "vulkan-1.dll";
        m.target = "Spiel \xC3\xA4.exe";
        m.folder = "D:\\Spiele\\Gro\xC3\x9F";
        m.version = "1.2.0";
        m.architecture = "x86";
        m.dllSha256 = Folder::sum("a");
        m.steamAppId = 4000000000u;
        m.gameClass = "unknown";
        m.singlePlayer = true;
        m.keptMod = true;
        m.keptModSha256 = Folder::sum("b");
        check(parseManifest(writeManifest(m), back) && back.library == m.library && back.target == m.target && back.version == m.version &&
                  back.architecture == m.architecture && back.dllSha256 == m.dllSha256 && back.keptMod && back.keptModSha256 == m.keptModSha256 &&
                  back.folder == m.folder && back.steamAppId == m.steamAppId && back.gameClass == m.gameClass && back.singlePlayer && !back.playsOffline,
              "the record written is the record read");
        for (const char* line : {"Class=unknown", "SteamAppId=4000000000", "PlaysOffline=0", "SinglePlayer=1", "Folder=D:"}) {
            std::string without = writeManifest(m);
            const size_t at = without.find(line);
            without.erase(at, without.find('\n', at) - at + 1);
            check(at != std::string::npos && !parseManifest(without, back), std::string("a record without its ") + line + " line is not a record");
        }
        std::string odd = writeManifest(m);
        odd.replace(odd.find("Class=unknown"), 13, "Class=trusted");
        check(!parseManifest(odd, back), "a record with a class nobody knows is refused");
        odd = writeManifest(m);
        odd.replace(odd.find("SteamAppId=4000000000"), 21, "SteamAppId=99999999999");
        check(!parseManifest(odd, back), "a record with a number that is none is refused");
        std::string text = writeManifest(m);
        check(!parseManifest(text.substr(0, text.size() / 2), back), "half a record is not a record");
        check(!parseManifest("", back) && !parseManifest(std::string(100000, 'x'), back), "nothing, and a huge file, are not records");
        text = writeManifest(m);
        text.replace(text.find("Library=vulkan-1.dll"), 20, "Library=kernel32.dll");
        check(!parseManifest(text, back), "a record that names another library is refused");
        Journal j, jb;
        Manifest planned = m;
        planned.library = "d3d9.dll";
        j.operation = "install";
        j.library = "d3d9.dll";
        j.existing = Existing::Other;
        j.ourSha = planned.dllSha256;
        j.otherSha = planned.keptModSha256;
        j.hadTarget = true;
        j.previousTarget = "Old Game.exe\n";
        j.hadManifest = true;
        j.previousManifest = writeManifest(m);
        j.newTarget = planned.target + "\n";
        j.newManifest = writeManifest(planned);
        check(parseJournal(writeJournal(j), jb) && jb.operation == j.operation && jb.library == j.library && jb.existing == j.existing && jb.ourSha == j.ourSha &&
                  jb.otherSha == j.otherSha && jb.hadTarget && jb.previousTarget == j.previousTarget && jb.hadManifest && jb.previousManifest == j.previousManifest &&
                  jb.newTarget == j.newTarget && jb.newManifest == j.newManifest,
              "the journal written is the journal read, the notes of before and after included");
        text = writeJournal(j);
        bool cutRefused = true;
        for (size_t cut = 0; cut + 1 < text.size(); ++cut) {        // (without its very last line break it is still whole)
            Journal partial;
            cutRefused = cutRefused && !parseJournal(text.substr(0, cut), partial);
        }
        check(cutRefused, "a journal cut short anywhere is no journal");
        Journal wrong = j;
        wrong.newTarget = "Another.exe\n";
        check(!parseJournal(writeJournal(wrong), jb), "a journal whose planned notes do not belong together is refused");
        wrong = j;
        wrong.ourSha = Folder::sum("c");
        check(!parseJournal(writeJournal(wrong), jb), "a journal whose record names another file is refused");
    }
    std::printf(failures ? "%d FAILED of %d checks\n" : "all passed (%d checks)\n", failures ? failures : checks, checks);
    return failures ? 1 : 0;
}
