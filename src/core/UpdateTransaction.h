// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The app's own update as a transaction with a way back, without Windows (tests/unit/UpdateTxTests.cpp
// breaks every operation and cuts the power at every step). What is downloaded and how it is checked is
// UpdateRules.h; this is what happens in the app's folder once every file is there and checked.
//
// In the app's folder:
//   the three programs (kPrograms)
//   previous\            the version before: the three programs, and previous.ini with their SHA-256
//   update\              the new version's files while they are downloaded and checked
//   update-state.ini     the journal: where an update stands
//
// An update:
//   1. every file is downloaded into update\ and checked            (nothing of the installation is touched)
//   2. keep()      the running version is copied into previous\ and read back
//   3. switchTo()  the journal says Switching; each program in turn: the old one to "<name>.old", the new
//                  one from update\ into its place; then the journal says Installed
//   4. the old app starts the new one and waits for its word that it is healthy. Without that word in
//      time, or when the new one ends first: back()
//   5. healthy()   the new app runs and its files are right: the journal says Healthy, the .old files and
//                  update\ go. previous\ stays, for "Go back to the version before"
// back(): every program from previous\ again. The copy is checked against previous.ini before anything is
// touched; a program that is already the one from before is left alone, so a way back that was cut off is
// simply taken again.
// atStart(): what a starting app does first. A switch or a way back that was cut off (a power cut) is taken
// back to the version in previous\. A new version that began kStartsAllowed times without ever becoming
// healthy is taken back too.
//
// What this cannot do: between the two renames of one program there is an instant in which that program
// has no file under its name. A power cut in that instant leaves the app unable to start by itself; its
// programs are then in previous\ (start "PushFPS Native.exe" there: it puts itself back) and under
// "<name>.old".
#pragma once
#include <string>
#include <vector>

namespace pfn::update_tx {

inline const std::vector<std::string>& programs() {
    static const std::vector<std::string> p = {"PushFPS Native.exe", "pushfps-native-dxgi.dll", "pushfps-native-x86.dll"};
    return p;
}
// The name a program has among a release's files (GitHub turns the space into a dash: UpdateRules.h).
inline std::string assetOf(const std::string& program) { return program == "PushFPS Native.exe" ? std::string("PushFPS-Native.exe") : program; }

constexpr const char* kJournal = "update-state.ini";
constexpr const char* kPrevious = "previous\\";
constexpr const char* kPreviousList = "previous\\previous.ini";
constexpr const char* kStaging = "update\\";
// A new version may begin this many times without becoming healthy; the next start takes it back.
constexpr int kStartsAllowed = 2;

// The app's folder, as the transaction needs it. Every name is relative to the folder.
struct Fs {
    virtual ~Fs() = default;
    virtual bool exists(const std::string& name) = 0;
    virtual bool hash(const std::string& name, std::string& sha256) = 0;       // false: no such file, or unreadable
    virtual bool copy(const std::string& from, const std::string& to) = 0;     // to a name that is free; a copy that fails may leave part of a file
    virtual bool move(const std::string& from, const std::string& to) = 0;     // one rename, to a name that is free (a running program can be renamed)
    virtual bool remove(const std::string& name) = 0;                          // true when it is gone (also when it never was there)
    virtual bool write(const std::string& name, const std::string& text) = 0;  // whole or not at all
    virtual bool read(const std::string& name, std::string& text) = 0;
};

// ---- The journal
enum class Phase { None, Switching, Installed, Healthy, GoingBack, WentBack };
struct Journal {
    Phase phase = Phase::None;
    std::string from, to;       // the versions an update leads from and to (a way back: from the new one to the one before)
    int starts = 0;             // starts of `to` since it was installed that have not become healthy
    std::string failed;         // the version last gone back from
    std::string why;            // why (shown once, by the version that is back)
    bool told = false;          // whether that was shown
    bool damaged = false;       // the file is there and could not be read whole
};

namespace detail {
inline const char* phaseName(Phase p) {
    switch (p) {
    case Phase::Switching: return "switching";
    case Phase::Installed: return "installed";
    case Phase::Healthy: return "healthy";
    case Phase::GoingBack: return "going-back";
    case Phase::WentBack: return "went-back";
    default: return "none";
    }
}
// One line's worth: no line break gets into the file through a value.
inline std::string oneLine(std::string s) {
    for (char& c : s)
        if (c == '\n' || c == '\r') c = ' ';
    if (s.size() > 300) s.resize(300);
    return s;
}
inline bool versionLike(const std::string& s) {
    if (s.empty() || s.size() > 20) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || c == '.')) return false;
    return true;
}
inline bool hexLike(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}
// "Key=value" lines; the last line of a whole file is "End=1".
inline bool lines(const std::string& text, std::vector<std::pair<std::string, std::string>>& out) {
    bool ended = false;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == ';') continue;
        if (ended) return false;                    // something after the end
        const size_t eq = line.find('=');
        if (eq == std::string::npos) return false;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "End") { ended = v == "1"; if (!ended) return false; }
        else out.emplace_back(k, v);
    }
    return ended;
}
}  // namespace detail

inline std::string writeJournal(const Journal& j) {
    std::string t = "; PushFPS Native: where its own update stands. Written by the app; removing it is harmless.\n";
    t += std::string("Phase=") + detail::phaseName(j.phase) + "\n";
    t += "From=" + detail::oneLine(j.from) + "\nTo=" + detail::oneLine(j.to) + "\nStarts=" + std::to_string(j.starts < 0 ? 0 : j.starts > 99 ? 99 : j.starts) + "\n";
    t += "Failed=" + detail::oneLine(j.failed) + "\nWhy=" + detail::oneLine(j.why) + "\nTold=" + (j.told ? "1" : "0") + "\nEnd=1\n";
    return t;
}
inline Journal parseJournal(const std::string& text) {
    Journal j;
    std::vector<std::pair<std::string, std::string>> kv;
    if (!detail::lines(text, kv)) { j.damaged = true; return j; }
    for (const auto& [k, v] : kv) {
        if (k == "Phase") {
            j.phase = v == "switching" ? Phase::Switching : v == "installed" ? Phase::Installed : v == "healthy" ? Phase::Healthy : v == "going-back" ? Phase::GoingBack :
                      v == "went-back" ? Phase::WentBack : Phase::None;
            if (j.phase == Phase::None && v != "none") { j = Journal{}; j.damaged = true; return j; }
        } else if (k == "From") { if (v.empty() || detail::versionLike(v)) j.from = v; }
        else if (k == "To") { if (v.empty() || detail::versionLike(v)) j.to = v; }
        else if (k == "Failed") { if (v.empty() || detail::versionLike(v)) j.failed = v; }
        else if (k == "Why") j.why = detail::oneLine(v);
        else if (k == "Told") j.told = v == "1";
        else if (k == "Starts") {
            int n = 0;
            for (char c : v) {
                if (c < '0' || c > '9' || n > 99) { n = 99; break; }
                n = n * 10 + (c - '0');
            }
            j.starts = n > 99 ? 99 : n;
        }
    }
    return j;
}
inline Journal readJournal(Fs& fs) {
    std::string text;
    if (!fs.exists(kJournal)) return Journal{};
    if (!fs.read(kJournal, text)) { Journal j; j.damaged = true; return j; }
    return parseJournal(text);
}

// ---- The version before, kept in the folder "previous"
struct Kept {
    bool ok = false;                 // all three programs are there and are the ones the list names
    std::string version;
    std::vector<std::string> sums;   // in the order of programs()
};
inline std::string writeKept(const std::string& version, const std::vector<std::string>& sums) {
    std::string t = "; PushFPS Native: the version before this one, kept so the app can go back to it.\nVersion=" + detail::oneLine(version) + "\n";
    for (size_t k = 0; k < programs().size() && k < sums.size(); ++k) t += "Sha256." + std::to_string(k) + "=" + sums[k] + "\n";
    return t + "End=1\n";
}
// Whether previous\ holds a whole version: its list reads, and every program there is the one it names.
inline Kept readKept(Fs& fs) {
    Kept kept;
    std::string text;
    std::vector<std::pair<std::string, std::string>> kv;
    if (!fs.read(kPreviousList, text) || !detail::lines(text, kv)) return kept;
    kept.sums.assign(programs().size(), std::string());
    for (const auto& [k, v] : kv) {
        if (k == "Version" && detail::versionLike(v)) kept.version = v;
        for (size_t n = 0; n < programs().size(); ++n)
            if (k == "Sha256." + std::to_string(n) && detail::hexLike(v)) kept.sums[n] = v;
    }
    if (kept.version.empty()) return kept;
    for (size_t n = 0; n < programs().size(); ++n) {
        std::string have;
        if (kept.sums[n].empty() || !fs.hash(kPrevious + programs()[n], have) || have != kept.sums[n]) return kept;
    }
    kept.ok = true;
    return kept;
}

// Copies the installed version into previous\ (what was there goes first: it is the app's own copy of an
// older version). The list is written last, after every copy was read back: a copy that was cut off has no
// list and counts for nothing. Nothing of the installation itself is touched.
inline bool keep(Fs& fs, const std::string& version, std::string& why) {
    if (!detail::versionLike(version)) { why = "the installed version has no number"; return false; }
    // While a switch or a way back that was cut off has not been put right, the programs in place may be of
    // two versions, and previous\ is the only whole one there is: it is not replaced.
    const Journal j = readJournal(fs);
    if (j.damaged || j.phase == Phase::Switching || j.phase == Phase::GoingBack) { why = "an update that was cut off has to be put right first (start the app again)"; return false; }
    if (!fs.remove(kPreviousList)) { why = "the copy of the version before could not be replaced"; return false; }
    std::vector<std::string> sums;
    for (const std::string& p : programs()) {
        std::string have, copied;
        if (!fs.hash(p, have)) { why = p + " of the installed version could not be read"; return false; }
        if (!fs.remove(kPrevious + p) || !fs.copy(p, kPrevious + p) || !fs.hash(kPrevious + p, copied) || copied != have) {
            why = "the installed version could not be copied aside (" + p + ")";
            return false;
        }
        sums.push_back(have);
    }
    if (!fs.write(kPreviousList, writeKept(version, sums))) { why = "the copy of the installed version could not be noted"; return false; }
    return true;
}

// ---- The switch
// Every new program is in update\ under its release name and has the SHA-256 given (they were checked
// against the signed list when they were downloaded; here once more, as they lie on the disk), and
// previous\ holds the installed version `from`. Each program in turn: the old file to "<name>.old", the
// new one into its place. A step that fails puts every program back as it was and the journal with it.
inline bool switchTo(Fs& fs, const std::string& from, const std::string& to, const std::vector<std::string>& newSums, std::string& why) {
    const Journal before = readJournal(fs);
    const Kept kept = readKept(fs);
    if (!kept.ok || kept.version != from) { why = "the installed version was not copied aside first"; return false; }
    if (newSums.size() != programs().size() || !detail::versionLike(to)) { why = "the update is not complete"; return false; }
    for (size_t k = 0; k < programs().size(); ++k) {
        std::string have;
        if (!fs.hash(kStaging + assetOf(programs()[k]), have) || have != newSums[k]) { why = assetOf(programs()[k]) + " of the update is not the file that was checked"; return false; }
    }
    Journal j;
    j.phase = Phase::Switching;
    j.from = from;
    j.to = to;
    j.failed = before.failed;
    if (!fs.write(kJournal, writeJournal(j))) { why = "the update could not be begun (its journal could not be written)"; return false; }
    struct Done { std::string name; bool hadOld; bool newIn; };
    std::vector<Done> done;
    bool ok = true;
    for (const std::string& p : programs()) {
        const bool had = fs.exists(p);
        if (had && (!fs.remove(p + ".old") || !fs.move(p, p + ".old"))) { ok = false; why = p + " could not be moved aside"; break; }
        done.push_back({p, had, false});
        if (!fs.move(kStaging + assetOf(p), p)) { ok = false; why = "the new " + p + " could not be put in place"; break; }
        done.back().newIn = true;
    }
    if (!ok) {
        // Back as it was, last first. Should even that fail, the journal stays "switching" and the next
        // start takes the installation back from previous\.
        bool undone = true;
        for (size_t k = done.size(); k-- > 0;) {
            const Done& d = done[k];
            if (d.newIn && !fs.move(d.name, kStaging + assetOf(d.name))) undone = false;
            if (d.hadOld && !fs.exists(d.name) && !fs.move(d.name + ".old", d.name)) undone = false;
        }
        if (undone) {
            Journal back = before;
            back.damaged = false;
            if (before.phase == Phase::None && before.failed.empty()) fs.remove(kJournal);
            else fs.write(kJournal, writeJournal(back));
        } else {
            why += "; it will be put right when the app next starts";
        }
        return false;
    }
    j.phase = Phase::Installed;
    j.starts = 0;
    if (!fs.write(kJournal, writeJournal(j))) {
        // The new version is in place and the journal still says "switching": the next start would take it
        // back. Said as it is.
        why = "the update is in place but could not be noted; the app will go back to the version before at its next start";
        return false;
    }
    return true;
}

// ---- The way back
// Every program from previous\ again. `goneFrom`: the version that is given up. True when the installation
// is the version from before, whole. False with why: when previous\ is not whole nothing is touched; when a
// step fails the journal says "going back" and the next start takes the way back again.
inline bool back(Fs& fs, const std::string& goneFrom, const std::string& reason, std::string& why) {
    const Kept kept = readKept(fs);
    if (!kept.ok) { why = "the copy of the version before is not complete, so there is nothing to go back to"; return false; }
    const Journal before = readJournal(fs);
    Journal j;
    j.phase = Phase::GoingBack;
    j.from = goneFrom;
    j.to = kept.version;
    j.failed = detail::versionLike(goneFrom) ? goneFrom : before.failed;
    j.why = reason;
    if (!fs.write(kJournal, writeJournal(j))) { why = "the way back could not be begun (its journal could not be written)"; return false; }
    for (size_t k = 0; k < programs().size(); ++k) {
        const std::string& p = programs()[k];
        std::string have;
        if (fs.hash(p, have) && have == kept.sums[k]) continue;       // already the one from before
        if (fs.exists(p) && (!fs.remove(p + ".bad") || !fs.move(p, p + ".bad"))) { why = p + " could not be moved aside"; return false; }
        std::string copied;
        if (!fs.copy(kPrevious + p, p) || !fs.hash(p, copied) || copied != kept.sums[k]) { why = p + " of the version before could not be put back"; return false; }
    }
    j.phase = Phase::WentBack;
    j.told = false;
    if (!fs.write(kJournal, writeJournal(j))) { why = "the version before is back, but that could not be noted"; return false; }
    return true;
}

// ---- A start of the app
struct Start {
    bool goBack = false;        // call back(fs, goneFrom, reason, ...) and start the app again
    std::string goneFrom, reason;
    bool watched = false;       // this version was just installed and has not been healthy yet: call healthy() once it runs well
    std::string say;            // something to tell the person, once
    bool sayBad = false;
};
// Reads the journal and decides; counts this start of a version that is not healthy yet. `own`: the running
// app's version. Never changes a program itself.
inline Start atStart(Fs& fs, const std::string& own) {
    Start s;
    Journal j = readJournal(fs);
    if (j.damaged) {
        // A journal that cannot be read says nothing. The installation is taken as it is; the file goes.
        fs.remove(kJournal);
        return s;
    }
    switch (j.phase) {
    case Phase::Switching:
    case Phase::GoingBack: {
        const Kept kept = readKept(fs);
        if (kept.ok) {
            s.goBack = true;
            s.goneFrom = j.phase == Phase::Switching ? j.to : j.from;
            s.reason = j.phase == Phase::Switching ? "the update to " + j.to + " was cut off before it was finished" : (j.why.empty() ? std::string("going back was cut off") : j.why);
        } else {
            s.say = "An update was cut off, and the copy of the version before is not whole. If PushFPS Native does not work as it should, download it again from its page.";
            s.sayBad = true;
            fs.remove(kJournal);
        }
        return s;
    }
    case Phase::Installed:
        if (j.to != own) {
            // Not this version's journal (an older or newer copy was put here by hand): it says nothing.
            fs.remove(kJournal);
            return s;
        }
        if (j.starts >= kStartsAllowed) {
            const Kept kept = readKept(fs);
            if (kept.ok && kept.version != own) {
                s.goBack = true;
                s.goneFrom = own;
                s.reason = "version " + own + " began " + std::to_string(j.starts) + " times without running properly";
                return s;
            }
        }
        ++j.starts;
        fs.write(kJournal, writeJournal(j));
        s.watched = true;
        return s;
    case Phase::WentBack:
        if (!j.told) {
            s.say = "PushFPS Native " + own + " is back" + (j.failed.empty() ? std::string() : ", in place of " + j.failed) + (j.why.empty() ? std::string(".") : ": " + j.why + ".");
            j.told = true;
            fs.write(kJournal, writeJournal(j));
        }
        return s;
    default:
        return s;
    }
}

// The new version runs and its files are right: it stays. What the update left goes (the old programs
// under "<name>.old", files given up under "<name>.bad", update\); previous\ stays.
inline void tidy(Fs& fs, const std::vector<std::string>& staged = {}) {
    for (const std::string& p : programs()) {
        fs.remove(p + ".old");
        fs.remove(p + ".bad");
        fs.remove(kStaging + assetOf(p));
    }
    for (const std::string& s : staged) fs.remove(kStaging + s);
}
inline bool healthy(Fs& fs, const std::string& own) {
    Journal j = readJournal(fs);
    if (j.damaged || j.phase != Phase::Installed || j.to != own) return false;
    j.phase = Phase::Healthy;
    j.starts = 0;
    if (!fs.write(kJournal, writeJournal(j))) return false;
    tidy(fs);
    return true;
}

// Whether "Go back to the version before" can be offered, and to which version.
inline std::string canGoBackTo(Fs& fs, const std::string& own) {
    const Journal j = readJournal(fs);
    if (j.phase == Phase::Switching || j.phase == Phase::GoingBack) return {};
    const Kept kept = readKept(fs);
    return kept.ok && kept.version != own ? kept.version : std::string();
}

}  // namespace pfn::update_tx
