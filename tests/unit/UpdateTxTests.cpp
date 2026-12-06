// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The app's own update as a transaction (src/core/UpdateTransaction.h), on a folder in memory. Every
// operation is made to fail in turn, the power is cut at every step, and after whatever happened the next
// start of the app (and the one after) must leave one whole version: every program the old one, or every
// program the new one, never a mix, never a file that is neither.
#include <cstdio>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "../../src/core/UpdateTransaction.h"

using namespace pfn::update_tx;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); }
}

// A power cut: thrown by the folder when its time has come; nothing after it happens.
struct Cut {};

// The app's folder in memory. A file's "hash" is 64 hex digits made from its content.
struct MemFs : Fs {
    std::map<std::string, std::string> files;
    int ops = 0;                 // operations that change something, counted
    int failAt = -1;             // this one fails (and changes nothing, except a copy, which may leave part of a file)
    int cutAt = -1;              // at this one the power goes (a copy leaves part of a file; everything else is whole or not at all)
    int spoilAt = -1;            // this one, if it is a copy, says it went well and wrote something else (a disk that lies)
    std::set<std::string> locked;      // names that cannot be removed (a program that is still running)
    static std::string digest(const std::string& content) {
        unsigned long long h = 1469598103934665603ull;
        for (unsigned char c : content) { h ^= c; h *= 1099511628211ull; }
        char b[20];
        std::snprintf(b, sizeof b, "%016llx", h);
        const std::string d = b;
        return d + d + d + d;
    }
    bool step(bool isCopy = false, const std::string& to = {}, const std::string& content = {}) {
        const int n = ops++;
        if (n == cutAt) {
            if (isCopy) files[to] = content.substr(0, content.size() / 2) + "(cut)";
            throw Cut{};
        }
        if (n == failAt) {
            if (isCopy) files[to] = content.substr(0, content.size() / 2) + "(failed)";
            return false;
        }
        return true;
    }
    bool exists(const std::string& name) override { return files.count(name) != 0; }
    bool hash(const std::string& name, std::string& sha) override {
        auto it = files.find(name);
        if (it == files.end()) return false;
        sha = digest(it->second);
        return true;
    }
    bool copy(const std::string& from, const std::string& to) override {
        if (!files.count(from) || files.count(to)) return false;
        const bool spoil = ops == spoilAt;
        if (!step(true, to, files[from])) return false;
        files[to] = spoil ? files[from] + "(spoilt)" : files[from];
        return true;
    }
    bool move(const std::string& from, const std::string& to) override {
        if (!files.count(from) || files.count(to)) return false;
        if (!step()) return false;
        files[to] = files[from];
        files.erase(from);
        return true;
    }
    bool remove(const std::string& name) override {
        if (!files.count(name)) return true;
        if (locked.count(name)) return false;
        if (!step()) return false;
        files.erase(name);
        return true;
    }
    bool write(const std::string& name, const std::string& text) override {
        if (!step()) return false;
        files[name] = text;
        return true;
    }
    bool read(const std::string& name, std::string& text) override {
        auto it = files.find(name);
        if (it == files.end()) return false;
        text = it->second;
        return true;
    }
};

static std::string body(const std::string& version, const std::string& program) { return "program " + program + " of version " + version + " ................"; }
// An installation of `version`.
static MemFs installed(const std::string& version) {
    MemFs fs;
    for (const std::string& p : programs()) fs.files[p] = body(version, p);
    return fs;
}
// The new version's files, downloaded and checked.
static std::vector<std::string> stage(MemFs& fs, const std::string& version) {
    std::vector<std::string> sums;
    for (const std::string& p : programs()) {
        fs.files[kStaging + assetOf(p)] = body(version, p);
        sums.push_back(MemFs::digest(body(version, p)));
    }
    return sums;
}
// Which version the installation is: "" when it is not one whole version.
static std::string whole(MemFs& fs, const std::vector<std::string>& versions) {
    for (const std::string& v : versions) {
        bool all = true;
        for (const std::string& p : programs()) all = all && fs.files.count(p) && fs.files[p] == body(v, p);
        if (all) return v;
    }
    return {};
}
// A start of the app: the version that is installed reads the journal and does what it says. Returns what
// the start said. `own` is the version whose "PushFPS Native.exe" is in place (a mix starts whichever is).
static Start start(MemFs& fs, const std::vector<std::string>& versions) {
    std::string own;
    for (const std::string& v : versions)
        if (fs.files.count(programs()[0]) && fs.files[programs()[0]] == body(v, programs()[0])) own = v;
    if (own.empty()) {
        // No program under the app's name (the instant between two renames): the person starts the copy
        // in previous\, which puts itself back.
        const Kept kept = readKept(fs);
        Start s;
        if (kept.ok) {
            std::string why;
            s.goBack = true;
            back(fs, "", "the app could not be started", why);
        }
        return s;
    }
    Start s = atStart(fs, own);
    if (s.goBack) {
        std::string why;
        back(fs, s.goneFrom, s.reason, why);
    }
    return s;
}

int main() {
    const std::vector<std::string> both = {"1.1.0", "1.2.0"};

    // ---- The journal and the list of the version before: written and read back; damaged ones say so.
    {
        Journal j;
        j.phase = Phase::Installed;
        j.from = "1.1.0";
        j.to = "1.2.0";
        j.starts = 2;
        j.failed = "1.0.9";
        j.why = "a reason\nwith a line break";
        j.told = true;
        const Journal b = parseJournal(writeJournal(j));
        check(!b.damaged && b.phase == Phase::Installed && b.from == "1.1.0" && b.to == "1.2.0" && b.starts == 2 && b.failed == "1.0.9" && b.told && b.why == "a reason with a line break",
              "a journal comes back as written, a line break in a reason does not get into the file");
        for (const Phase p : {Phase::None, Phase::Switching, Phase::Installed, Phase::Healthy, Phase::GoingBack, Phase::WentBack}) {
            Journal one;
            one.phase = p;
            check(parseJournal(writeJournal(one)).phase == p, "every phase reads back");
        }
        const std::string text = writeJournal(j);
        bool allDamaged = true;
        for (size_t cut = 0; cut + 1 < text.size(); ++cut) allDamaged = allDamaged && parseJournal(text.substr(0, cut)).damaged;
        check(allDamaged, "a journal cut off anywhere is damaged, never half believed");
        check(parseJournal("Phase=flying\nEnd=1\n").damaged && parseJournal("Phase=installed\nEnd=1\nmore=1\n").damaged && parseJournal("nonsense").damaged, "an unknown phase, text after the end, and nonsense are damaged");
        const Journal odd = parseJournal("Phase=installed\nFrom=../../x\nTo=1.2.0; rm\nStarts=999999999999\nFailed=<b>\nEnd=1\n");
        check(!odd.damaged && odd.from.empty() && odd.to.empty() && odd.failed.empty() && odd.starts == 99, "versions that are not versions are not taken, a count stays small");
        MemFs fs;
        check(readJournal(fs).phase == Phase::None && !readJournal(fs).damaged, "no journal: nothing is going on");
    }

    // ---- An update that goes well, start to healthy.
    {
        MemFs fs = installed("1.1.0");
        const auto sums = stage(fs, "1.2.0");
        std::string why;
        check(keep(fs, "1.1.0", why), "the installed version is copied aside: " + why);
        const Kept kept = readKept(fs);
        check(kept.ok && kept.version == "1.1.0" && whole(fs, both) == "1.1.0", "previous\\ holds 1.1.0 whole, and the installation is untouched");
        check(switchTo(fs, "1.1.0", "1.2.0", sums, why), "the switch: " + why);
        check(whole(fs, both) == "1.2.0" && readJournal(fs).phase == Phase::Installed, "1.2.0 is in place and the journal says installed");
        for (const std::string& p : programs()) check(fs.files.count(p + ".old") && fs.files[p + ".old"] == body("1.1.0", p), "the old " + p + " is beside it as .old");
        Start s = atStart(fs, "1.2.0");
        check(!s.goBack && s.watched && readJournal(fs).starts == 1, "the new version's first start: watched, counted");
        check(canGoBackTo(fs, "1.2.0") == "1.1.0", "going back to 1.1.0 can be offered");
        check(healthy(fs, "1.2.0") && readJournal(fs).phase == Phase::Healthy, "healthy: the journal says so");
        bool leftovers = false;
        for (const auto& [name, content] : fs.files) leftovers = leftovers || name.find(".old") != std::string::npos || name.rfind(kStaging, 0) == 0;
        check(!leftovers && readKept(fs).ok, "the .old files and update\\ are gone; previous\\ stays");
        s = atStart(fs, "1.2.0");
        check(!s.goBack && !s.watched && s.say.empty() && whole(fs, both) == "1.2.0", "later starts: nothing to do");
        // Going back by hand, afterwards.
        check(back(fs, "1.2.0", "you went back", why) && whole(fs, both) == "1.1.0", "going back by hand puts 1.1.0 in place: " + why);
        const Journal j = readJournal(fs);
        check(j.phase == Phase::WentBack && j.failed == "1.2.0" && !j.told, "the journal: went back from 1.2.0, not told yet");
        s = atStart(fs, "1.1.0");
        check(!s.goBack && s.say.find("1.1.0 is back") != std::string::npos && s.say.find("1.2.0") != std::string::npos && s.say.find("you went back") != std::string::npos, "the version that is back says so once: " + s.say);
        check(atStart(fs, "1.1.0").say.empty(), "and only once");
        check(canGoBackTo(fs, "1.1.0").empty(), "there is nothing to go back to from the version that is back (previous\\ is that version)");
    }

    // ---- A new version that never becomes healthy is taken back at its third start.
    {
        MemFs fs = installed("1.1.0");
        const auto sums = stage(fs, "1.2.0");
        std::string why;
        keep(fs, "1.1.0", why);
        switchTo(fs, "1.1.0", "1.2.0", sums, why);
        Start s = start(fs, both);
        check(s.watched && !s.goBack, "first start");
        s = start(fs, both);
        check(s.watched && !s.goBack, "second start");
        s = start(fs, both);
        check(s.goBack && s.goneFrom == "1.2.0" && whole(fs, both) == "1.1.0" && readJournal(fs).failed == "1.2.0", "third start: back to 1.1.0, and the journal names the version given up");
        s = start(fs, both);
        check(!s.goBack && s.say.find("began 2 times") != std::string::npos, "1.1.0 says why: " + s.say);
    }

    // ---- What must be refused.
    {
        MemFs fs = installed("1.1.0");
        auto sums = stage(fs, "1.2.0");
        std::string why;
        check(!switchTo(fs, "1.1.0", "1.2.0", sums, why) && whole(fs, both) == "1.1.0" && !fs.exists(kJournal), "no switch without the copy of the installed version: " + why);
        keep(fs, "1.1.0", why);
        fs.files[kStaging + assetOf(programs()[1])] += "tampered";
        check(!switchTo(fs, "1.1.0", "1.2.0", sums, why) && whole(fs, both) == "1.1.0" && !fs.exists(kJournal), "a staged file that is not the one that was checked: nothing is touched (" + why + ")");
        sums = stage(fs, "1.2.0");
        check(!switchTo(fs, "1.0.0", "1.2.0", sums, why), "the copy aside must be of the version being left");
        fs.files[kPrevious + programs()[2]] = "something else";
        check(!readKept(fs).ok && !back(fs, "1.1.0", "x", why) && whole(fs, both) == "1.1.0", "a copy aside that is not whole is nothing to go back to, and nothing is touched: " + why);
        check(canGoBackTo(fs, "1.1.0").empty(), "and going back is not offered");
        check(!healthy(fs, "1.1.0"), "healthy means something only after an update");
        check(!keep(fs, "not a version", why), "a version without a number is not kept");
    }

    // ---- Journals that are not this installation's.
    {
        MemFs fs = installed("1.3.0");
        Journal j;
        j.phase = Phase::Installed;
        j.from = "1.1.0";
        j.to = "1.2.0";
        j.starts = 5;
        fs.files[kJournal] = writeJournal(j);
        Start s = atStart(fs, "1.3.0");
        check(!s.goBack && !s.watched && !fs.exists(kJournal), "a journal about another version (a copy put here by hand) says nothing and goes");
        fs.files[kJournal] = "Phase=instal";
        s = atStart(fs, "1.3.0");
        check(!s.goBack && !fs.exists(kJournal) && whole(fs, {"1.3.0"}) == "1.3.0", "a damaged journal says nothing and goes; the installation is taken as it is");
        j.phase = Phase::Switching;
        fs.files[kJournal] = writeJournal(j);
        s = atStart(fs, "1.3.0");
        check(!s.goBack && s.sayBad && !fs.exists(kJournal), "a switch that was cut off with nothing kept aside: said, not acted on (" + s.say + ")");
    }

    // ---- A program still running cannot be removed: the switch says so and changes nothing.
    {
        MemFs fs = installed("1.1.0");
        const auto sums = stage(fs, "1.2.0");
        std::string why;
        keep(fs, "1.1.0", why);
        fs.files[programs()[0] + ".old"] = "an older app that is still running";
        fs.locked.insert(programs()[0] + ".old");
        check(!switchTo(fs, "1.1.0", "1.2.0", sums, why) && whole(fs, both) == "1.1.0", "an .old file that cannot go: no switch (" + why + ")");
        check(readJournal(fs).phase == Phase::None, "and the journal is as before");
    }

    // ---- Every operation fails in turn; then the power is cut at every step. After the next starts the
    //      installation is one whole version.
    auto scenario = [&](int failAt, int cutAt, bool goBackAfter, int& opsUsed) {
        MemFs fs = installed("1.1.0");
        const auto sums = stage(fs, "1.2.0");
        const std::string tag = "fail " + std::to_string(failAt) + ", cut " + std::to_string(cutAt) + (goBackAfter ? ", then back" : "");
        fs.failAt = failAt;
        fs.cutAt = cutAt;
        bool switched = false, wentBack = false, cut = false;
        std::string why;
        try {
            if (keep(fs, "1.1.0", why) && switchTo(fs, "1.1.0", "1.2.0", sums, why)) {
                switched = true;
                if (goBackAfter) wentBack = back(fs, "1.2.0", "you went back", why);
            }
        } catch (const Cut&) {
            cut = true;
        }
        opsUsed = fs.ops;
        // Without a cut and without a way back, the outcome is known at once.
        if (!cut && !goBackAfter) {
            if (switched) check(whole(fs, both) == "1.2.0", tag + ": the switch said yes and 1.2.0 is whole");
            else {
                // A switch that said no has put everything back, or says that the next start will.
                const bool later = why.find("next start") != std::string::npos;
                check(whole(fs, both) == "1.1.0" || later, tag + ": the switch said no and 1.1.0 is whole (" + why + ")");
            }
        }
        if (!cut && wentBack) check(whole(fs, both) == "1.1.0", tag + ": going back said yes and 1.1.0 is whole");
        // The power is back / the app is started again: nothing fails any more.
        fs.failAt = fs.cutAt = -1;
        for (int k = 0; k < 4; ++k) start(fs, both);
        const std::string v = whole(fs, both);
        check(!v.empty(), tag + ": after the next starts the installation is one whole version");
        // Every program in place is one of the two versions' own, byte for byte (never part of a file).
        for (const std::string& p : programs()) check(fs.files.count(p) && (fs.files[p] == body("1.1.0", p) || fs.files[p] == body("1.2.0", p)), tag + ": " + p + " is a whole program");
        const Journal j = readJournal(fs);
        check(j.phase != Phase::Switching && j.phase != Phase::GoingBack && !j.damaged, tag + ": the journal has come to rest");
        // Three starts of 1.2.0 without health take it back; so after four starts it can only be 1.2.0 when...
        // it never is: nothing here calls healthy(). What is left is 1.1.0.
        if (switched || cut) check(v == "1.1.0", tag + ": a new version that never became healthy does not stay (" + v + ")");
    };
    {
        int ops = 0;
        scenario(-1, -1, false, ops);
        const int forward = ops;
        scenario(-1, -1, true, ops);
        const int withBack = ops;
        check(forward > 10 && withBack > forward, "the scenarios do work (" + std::to_string(forward) + " and " + std::to_string(withBack) + " operations)");
        for (int k = 0; k < withBack + 2; ++k) {
            int n = 0;
            scenario(k, -1, false, n);
            scenario(-1, k, false, n);
            scenario(k, -1, true, n);
            scenario(-1, k, true, n);
        }
        // A failure, and then the power goes later on as well.
        for (int f = 0; f < withBack; ++f)
            for (int c = f + 1; c < withBack + 2; ++c) {
                int n = 0;
                scenario(f, c, true, n);
            }
    }

    // ---- A copy that says it went well and did not: found by reading it back, whichever copy it is.
    {
        int spoiltKeeps = 0, spoiltBacks = 0;
        for (int at = 0; at < 40; ++at) {
            MemFs fs = installed("1.1.0");
            const auto sums = stage(fs, "1.2.0");
            fs.spoilAt = at;
            std::string why;
            const bool kept = keep(fs, "1.1.0", why);
            bool anySpoilt = false;
            for (const auto& [name, content] : fs.files) anySpoilt = anySpoilt || content.find("(spoilt)") != std::string::npos;
            if (anySpoilt) {
                ++spoiltKeeps;
                check(!kept && !readKept(fs).ok, "a spoilt copy aside (operation " + std::to_string(at) + "): not taken for the version before");
                continue;
            }
            if (!kept || !switchTo(fs, "1.1.0", "1.2.0", sums, why)) continue;
            const bool went = back(fs, "1.2.0", "you went back", why);
            anySpoilt = false;
            for (const std::string& p : programs()) anySpoilt = anySpoilt || fs.files[p].find("(spoilt)") != std::string::npos;
            if (anySpoilt) {
                ++spoiltBacks;
                check(!went && readJournal(fs).phase == Phase::GoingBack, "a spoilt program on the way back (operation " + std::to_string(at) + "): going back does not say it went well");
                fs.spoilAt = -1;
                for (int k = 0; k < 2; ++k) start(fs, both);
                check(whole(fs, both) == "1.1.0", "and the next start puts the right one in place");
            } else {
                check(went && whole(fs, both) == "1.1.0", "no copy spoilt (operation " + std::to_string(at) + "): 1.1.0 is back");
            }
        }
        check(spoiltKeeps == 3 && spoiltBacks == 3, "each of the three copies aside and each of the three copies back was spoilt once (" + std::to_string(spoiltKeeps) + ", " + std::to_string(spoiltBacks) + ")");
    }

    // ---- The same with a new version that does become healthy when it gets the chance: after a cut it is
    //      either 1.2.0 healthy or 1.1.0 back, and what the journal says fits what is in place.
    {
        for (int cutAt = 0; cutAt < 40; ++cutAt) {
            MemFs fs = installed("1.1.0");
            const auto sums = stage(fs, "1.2.0");
            fs.cutAt = cutAt;
            std::string why;
            try {
                if (keep(fs, "1.1.0", why)) switchTo(fs, "1.1.0", "1.2.0", sums, why);
            } catch (const Cut&) {
            }
            fs.cutAt = -1;
            for (int k = 0; k < 3; ++k) {
                const Start s = start(fs, both);
                if (s.watched) healthy(fs, "1.2.0");
            }
            const std::string v = whole(fs, both);
            const Journal j = readJournal(fs);
            const std::string tag = "cut at " + std::to_string(cutAt) + ", healthy when it can";
            check(!v.empty(), tag + ": one whole version");
            if (v == "1.2.0") check(j.phase == Phase::Healthy && canGoBackTo(fs, "1.2.0") == "1.1.0", tag + ": 1.2.0 stays, healthy, with 1.1.0 to go back to");
            else check(j.phase == Phase::None || j.phase == Phase::WentBack || j.phase == Phase::Healthy, tag + ": 1.1.0, and the journal does not say an update is under way");
        }
    }

    // ---- Operations failing at random, many rounds, with starts in between that fail too.
    {
        std::mt19937 rng(20261206);
        int rounds = 0;
        for (int round = 0; round < 4000; ++round) {
            MemFs fs = installed("1.1.0");
            const auto sums = stage(fs, "1.2.0");
            std::string why;
            for (int attempt = 0; attempt < 3; ++attempt) {
                fs.ops = 0;
                fs.failAt = int(rng() % 30);
                fs.cutAt = (rng() % 3 == 0) ? int(rng() % 30) : -1;
                try {
                    switch (rng() % 4) {
                    case 0:
                        if (keep(fs, whole(fs, both).empty() ? "1.1.0" : whole(fs, both), why) && whole(fs, both) == "1.1.0") {
                            if (!fs.exists(kStaging + assetOf(programs()[0]))) stage(fs, "1.2.0");
                            switchTo(fs, "1.1.0", "1.2.0", sums, why);
                        }
                        break;
                    case 1: start(fs, both); break;
                    case 2: back(fs, whole(fs, both), "at random", why); break;
                    default: healthy(fs, "1.2.0"); break;
                    }
                } catch (const Cut&) {
                }
            }
            fs.failAt = fs.cutAt = -1;
            for (int k = 0; k < 4; ++k) start(fs, both);
            ++rounds;
            const std::string v = whole(fs, both);
            if (v.empty()) {
                check(false, "random round " + std::to_string(round) + ": the installation is not one whole version");
                break;
            }
        }
        check(rounds == 4000, "four thousand random rounds end with one whole version each");
    }

    std::printf(failures ? "%d of %d FAILED\n" : "all %d passed\n", failures ? failures : checks, checks);
    return failures ? 1 : 0;
}
