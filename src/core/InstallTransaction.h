// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Putting PushFPS Native's DLL beside a game, and taking it away again, as a transaction: every change to
// the game's folder is planned before the first one is made, written down in a journal in that folder, and
// undone when a later step fails. A program that dies half-way (a crash, the power) leaves the journal, and
// recover() finishes the job or puts everything back the next time the app looks at that folder.
//
// The rule above all others: a file that is not PushFPS Native's own (another mod's dxgi.dll that the user
// chose to keep) is only ever renamed, never deleted and never written over, so its bytes are in the folder
// under its own name or under <name>.chain.dll at every moment, whatever fails.
//
// Pure: the steps run on the Fs handed in. The app runs them on the real folder (launcher/InstallFs.cpp);
// the tests run them on a folder in memory in which any operation can be made to fail or the program to
// "die" after it (tests/unit/InstallTests.cpp tries every operation of every scenario).
#pragma once
#include <string>
#include <vector>

namespace pfn::install {

inline constexpr const char* kTarget = "pushfps-native-target.txt";
inline constexpr const char* kManifest = "pushfps-native-install.ini";
inline constexpr const char* kJournal = "pushfps-native-install.journal";

// The files of one library name in a game's folder ("dxgi.dll": dxgi.chain.dll, ...).
struct Names {
    std::string library, chain, staged, old, removed, legacyNew;
    explicit Names(const std::string& lib) : library(lib) {
        const std::string base = lib.size() > 4 ? lib.substr(0, lib.size() - 4) : lib;
        chain = base + ".chain.dll";                           // another mod's file, kept
        staged = base + ".pushfps-native.tmp";                 // PushFPS Native's file before it gets its name
        old = base + ".pushfps-native-old.tmp";                // PushFPS Native's file of the version before, while it is replaced
        removed = base + ".pushfps-native-removed.tmp";        // PushFPS Native's file on its way out
        legacyNew = lib + ".pushfps-new";                      // what versions up to 1.1.0 called the staged file of an update
    }
};

// A temporary file of PushFPS Native's own, by its name: nothing ever loads one.
inline bool temporary(const std::string& name) {
    return (name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) || (name.size() > 12 && name.compare(name.size() - 12, 12, ".pushfps-new") == 0);
}

// File operations in the game's folder, by plain file name. Every one that changes something is finished
// (on the disk) when it returns true, and changed nothing when it returns false. None of them ever writes
// over a file: move() fails when the new name is taken, and write() is only used for PushFPS Native's own
// three small files.
struct Fs {
    virtual ~Fs() = default;
    virtual bool exists(const std::string& name) = 0;
    virtual bool hash(const std::string& name, std::string& sha256) = 0;        // false: no such file, or unreadable
    virtual bool sourceHash(std::string& sha256) = 0;                           // the app's own DLL for this game's architecture
    virtual bool copySource(const std::string& name) = 0;                       // that DLL into the folder under `name` (a name that is free)
    virtual bool move(const std::string& from, const std::string& to) = 0;      // one rename, to a name that is free
    virtual bool remove(const std::string& name) = 0;                           // true when it is gone (also when it never was there)
    virtual bool write(const std::string& name, const std::string& text) = 0;   // whole or not at all
    virtual bool read(const std::string& name, std::string& text) = 0;
};

// What the app wrote beside a game: which file is PushFPS Native's, for which program in which folder, how
// the app classified the game (src/core/Eligibility.h) and the word the player gave for it, and what it
// kept. The DLL does nothing in a program whose record does not fit it (src/core/InstallIdentity.h).
struct Manifest {
    std::string library, target, version, architecture, dllSha256;
    std::string folder;                 // the game's folder (its true path) when PushFPS Native was installed
    unsigned steamAppId = 0;            // the game's Steam app, when it is one and that could be told
    std::string gameClass = "unknown";  // verified, offline-only or unknown: as the app found it then
    bool playsOffline = false;          // the player's word: "I play this game offline"
    bool singlePlayer = false;          // the player's word: "a single-player game without anti-cheat, and I play it offline"
    bool keptMod = false;
    std::string keptModSha256;          // the kept mod's file as it was when PushFPS Native was installed
};

// What is under the library's name before an install.
enum class Existing { None, Other, Ours };

struct Request {
    std::string library;                // dxgi.dll, d3d9.dll, d3d8.dll, opengl32.dll or vulkan-1.dll
    std::string target;                 // the game's program (file name)
    std::string folder;                 // the game's folder (its true path)
    std::string version;                // PushFPS Native's version
    std::string architecture;           // x64 or x86
    unsigned steamAppId = 0;
    std::string gameClass = "unknown";  // verified, offline-only or unknown
    bool playsOffline = false, singlePlayer = false;      // the player's word, as given in the app
    Existing existing = Existing::None; // as the app found it; Other only with the user's word to keep that mod
};

struct Report {
    bool ok = false;
    std::string failedAt;               // the step that failed, in words
    bool asBefore = true;               // after a failure: the folder is as it was before (checked step by step), but for `leftovers`
    std::vector<std::string> leftovers; // temporary files of PushFPS Native's own it could not delete: nothing loads them, a later run deletes them
    bool otherBack = false;             // remove: another mod's file got its name back
    bool otherAsInstalled = false;      // ... and it is byte for byte the file that was there when PushFPS Native was installed
    bool nothingToDo = false;           // recover: no journal
    bool finished = false;              // recover: the interrupted job was completed (false: put back)
    std::string operation;              // recover: what was interrupted, "install" or "remove"
};

// ---------------------------------------------------------------------------------------------
// The two small text files (one "Key=value" a line).

namespace detail {

inline std::string hexOf(const std::string& bytes) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

inline bool fromHex(const std::string& hex, std::string& bytes) {
    bytes.clear();
    if (hex.size() % 2 || hex.size() > 16384) return false;
    auto value = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (size_t i = 0; i < hex.size(); i += 2) {
        const int a = value(hex[i]), b = value(hex[i + 1]);
        if (a < 0 || b < 0) return false;
        bytes += char(a * 16 + b);
    }
    return true;
}

// The value of `key` in "Key=value" lines; false when the key is not there. Values hold no line breaks.
inline bool valueOf(const std::string& text, const char* key, std::string& value) {
    const std::string k = std::string(key) + "=";
    size_t pos = 0;
    int lines = 0;
    while (pos < text.size() && lines++ < 256) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        if (text.compare(pos, k.size(), k) == 0) {
            value = text.substr(pos + k.size(), end - pos - k.size());
            while (!value.empty() && (value.back() == '\r' || value.back() == ' ')) value.pop_back();
            return true;
        }
        pos = end + 1;
    }
    return false;
}

inline bool plain(const std::string& s, size_t most) {
    if (s.empty() || s.size() > most) return false;
    for (unsigned char c : s)
        if (c < 0x20 || c == 0x7f) return false;
    return true;
}

inline bool isSha(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

inline bool isLibrary(const std::string& s) {
    return s == "dxgi.dll" || s == "d3d9.dll" || s == "d3d8.dll" || s == "opengl32.dll" || s == "vulkan-1.dll";
}

inline bool isClass(const std::string& s) { return s == "verified" || s == "offline-only" || s == "unknown"; }

inline bool flag(const std::string& text, const char* key, bool& out) {
    std::string v;
    if (!valueOf(text, key, v) || (v != "0" && v != "1")) return false;
    out = v == "1";
    return true;
}

inline bool number(const std::string& s, unsigned& out) {
    if (s.empty() || s.size() > 10) return false;
    unsigned long long v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + unsigned(c - '0');
    }
    if (v > 0xFFFFFFFFull) return false;
    out = unsigned(v);
    return true;
}

}  // namespace detail

inline std::string writeManifest(const Manifest& m) {
    return "; PushFPS Native: what its app put beside this game. The app's Remove takes this file away again.\n"
           "; PushFPS Native does nothing in a game whose record does not fit: change nothing here by hand.\n"
           "Schema=1\nLibrary=" + m.library + "\nTarget=" + m.target + "\nFolder=" + m.folder + "\nVersion=" + m.version + "\nArchitecture=" + m.architecture +
           "\nDllSha256=" + m.dllSha256 + "\nSteamAppId=" + std::to_string(m.steamAppId) + "\nClass=" + m.gameClass + "\nPlaysOffline=" +
           (m.playsOffline ? "1" : "0") + "\nSinglePlayer=" + (m.singlePlayer ? "1" : "0") + "\nKeptMod=" + (m.keptMod ? "1" : "0") + "\nKeptModSha256=" +
           m.keptModSha256 + "\n";
}

// False for anything that is not a manifest this version understands (a damaged or foreign file).
inline bool parseManifest(const std::string& text, Manifest& m) {
    using namespace detail;
    std::string schema, app;
    m = Manifest{};
    if (text.size() > 8192 || !valueOf(text, "Schema", schema) || schema != "1") return false;
    if (!valueOf(text, "Library", m.library) || !isLibrary(m.library)) return false;
    if (!valueOf(text, "Target", m.target) || !plain(m.target, 260)) return false;
    if (!valueOf(text, "Folder", m.folder) || !plain(m.folder, 2048)) return false;
    if (!valueOf(text, "Version", m.version) || !plain(m.version, 32)) return false;
    if (!valueOf(text, "Architecture", m.architecture) || (m.architecture != "x64" && m.architecture != "x86")) return false;
    if (!valueOf(text, "DllSha256", m.dllSha256) || !isSha(m.dllSha256)) return false;
    if (!valueOf(text, "SteamAppId", app) || !number(app, m.steamAppId)) return false;
    if (!valueOf(text, "Class", m.gameClass) || !isClass(m.gameClass)) return false;
    if (!flag(text, "PlaysOffline", m.playsOffline) || !flag(text, "SinglePlayer", m.singlePlayer)) return false;
    if (!flag(text, "KeptMod", m.keptMod)) return false;
    valueOf(text, "KeptModSha256", m.keptModSha256);
    if (m.keptMod ? !isSha(m.keptModSha256) : !m.keptModSha256.empty()) return false;
    return true;
}

// The journal: enough to finish an interrupted job or to put everything back, from the folder's state alone.
struct Journal {
    std::string operation;              // install or remove
    std::string library;
    Existing existing = Existing::None; // install: what was under the name before
    std::string ourSha;                 // install: the new file; remove: the file being taken away
    std::string otherSha;               // install over another mod: that mod's file; remove: the kept mod's file
    std::string oldSha;                 // install over PushFPS Native: the file of the version before
    bool hadTarget = false, hadManifest = false;
    std::string previousTarget, previousManifest;      // their contents before, to put back
    std::string newTarget, newManifest;                // install: their contents when the job is done, to finish it
};

inline std::string writeJournal(const Journal& j) {
    return std::string("; PushFPS Native was changing this folder when this file was written. Its app finishes or undoes that\n"
                       "; the next time it looks at this game (or with its Repair button). Do not delete this file.\n") +
           "Schema=1\nOperation=" + j.operation + "\nLibrary=" + j.library + "\nExisting=" +
           (j.existing == Existing::Other ? "other" : j.existing == Existing::Ours ? "ours" : "none") + "\nOurSha256=" + j.ourSha + "\nOtherSha256=" + j.otherSha +
           "\nOldSha256=" + j.oldSha + "\nHadTarget=" + (j.hadTarget ? "1" : "0") + "\nPreviousTarget=" + detail::hexOf(j.previousTarget) + "\nHadManifest=" +
           (j.hadManifest ? "1" : "0") + "\nPreviousManifest=" + detail::hexOf(j.previousManifest) + "\nNewTarget=" + detail::hexOf(j.newTarget) +
           "\nNewManifest=" + detail::hexOf(j.newManifest) + "\nEnd=1\n";
}

inline bool parseJournal(const std::string& text, Journal& j) {
    using namespace detail;
    std::string schema, existing, flag, hex;
    j = Journal{};
    if (text.size() > 65536 || !valueOf(text, "Schema", schema) || schema != "1") return false;
    if (!valueOf(text, "Operation", j.operation) || (j.operation != "install" && j.operation != "remove")) return false;
    if (!valueOf(text, "Library", j.library) || !isLibrary(j.library)) return false;
    if (!valueOf(text, "Existing", existing)) return false;
    if (existing == "none") j.existing = Existing::None;
    else if (existing == "other") j.existing = Existing::Other;
    else if (existing == "ours") j.existing = Existing::Ours;
    else return false;
    if (!valueOf(text, "OurSha256", j.ourSha) || !isSha(j.ourSha)) return false;
    valueOf(text, "OtherSha256", j.otherSha);
    valueOf(text, "OldSha256", j.oldSha);
    if (!j.otherSha.empty() && !isSha(j.otherSha)) return false;
    if (!j.oldSha.empty() && !isSha(j.oldSha)) return false;
    if (!valueOf(text, "HadTarget", flag) || (flag != "0" && flag != "1")) return false;
    j.hadTarget = flag == "1";
    if (!valueOf(text, "PreviousTarget", hex) || !fromHex(hex, j.previousTarget)) return false;
    if (!valueOf(text, "HadManifest", flag) || (flag != "0" && flag != "1")) return false;
    j.hadManifest = flag == "1";
    if (!valueOf(text, "PreviousManifest", hex) || !fromHex(hex, j.previousManifest)) return false;
    if (!valueOf(text, "NewTarget", hex) || !fromHex(hex, j.newTarget)) return false;
    if (!valueOf(text, "NewManifest", hex) || !fromHex(hex, j.newManifest)) return false;
    if (!valueOf(text, "End", flag) || flag != "1") return false;          // the last line: a journal cut short is no journal
    if (j.operation == "install") {
        Manifest m;
        if (!parseManifest(j.newManifest, m) || m.library != j.library || m.dllSha256 != j.ourSha || j.newTarget != m.target + "\n") return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// The steps.

namespace detail {

// Whether the file under `name` is the one with this hash. Unknown: it is there and cannot be read right
// now (another program has it). Nothing is ever deleted, and no direction chosen, on an Unknown.
enum class Is { Yes, No, Unknown };
inline Is is(Fs& fs, const std::string& name, const std::string& sha) {
    if (!fs.exists(name)) return Is::No;
    std::string h;
    if (!fs.hash(name, h)) return Is::Unknown;
    return !sha.empty() && h == sha ? Is::Yes : Is::No;
}

// Deletes a file of PushFPS Native's own; one that will not go is noted, never an error.
inline void drop(Fs& fs, const std::string& name, Report& r) {
    if (!fs.remove(name) || fs.exists(name)) r.leftovers.push_back(name);
}

// The journal is the last thing to go. It stays while one of PushFPS Native's two notes could not be deleted
// (recover() deletes them at a later run); a temporary file that would not go does not hold it: tidy()
// deletes those by their names alone.
inline void closeJournal(Fs& fs, Report& r) {
    for (const std::string& name : r.leftovers)
        if (!temporary(name)) return;
    if (!fs.remove(kJournal)) r.leftovers.push_back(kJournal);
}

// One of the two notes with exactly this text (written only when it does not hold it already).
inline bool note(Fs& fs, const char* name, const std::string& text) {
    std::string now;
    if (fs.read(name, now) && now == text) return true;
    return fs.write(name, text);
}

// The two notes as they were before the job.
inline bool putBackNotes(Fs& fs, const Journal& j) {
    bool ok = true;
    ok = (j.hadTarget ? note(fs, kTarget, j.previousTarget) : fs.remove(kTarget) && !fs.exists(kTarget)) && ok;
    ok = (j.hadManifest ? note(fs, kManifest, j.previousManifest) : fs.remove(kManifest) && !fs.exists(kManifest)) && ok;
    return ok;
}

// Everything of an install is in place: PushFPS Native's new file under the library's name, the two notes
// as planned, and a mod it was to keep under its .chain.dll name.
inline bool installComplete(Fs& fs, const Journal& j) {
    const Names n(j.library);
    std::string text;
    if (is(fs, n.library, j.ourSha) != Is::Yes) return false;
    if (!fs.read(kManifest, text) || text != j.newManifest) return false;
    if (!fs.read(kTarget, text) || text != j.newTarget) return false;
    if (j.existing == Existing::Other && is(fs, n.chain, j.otherSha) != Is::Yes) return false;
    return true;
}

// An install that did not finish: the files back under the names they had. True when the folder is as before
// (the journal is gone then); false keeps the journal for another try, and leaves the two notes as they are.
// Another mod's file is only ever renamed back; PushFPS Native's new file is deleted only where its hash
// says it is that file. A file somebody else put under the library's name in between is never touched.
inline bool undoInstall(Fs& fs, const Journal& j, Report& r) {
    const Names n(j.library);
    const Is lib = is(fs, n.library, j.ourSha);
    if (lib == Is::Unknown) return false;
    bool files = true;
    switch (j.existing) {
    case Existing::Ours:
        // The version before waits under its temporary name while the new one has (or was to get) the library's name.
        if (fs.exists(n.old)) {
            if (lib == Is::Yes) files = fs.remove(n.library);
            files = files && !fs.exists(n.library) && fs.move(n.old, n.library);
        }
        files = files && is(fs, n.library, j.oldSha) == Is::Yes;
        break;
    case Existing::Other:
        if (fs.exists(n.chain)) {
            // The mod was moved aside: what has its name now is PushFPS Native's new file, or nothing.
            if (lib == Is::Yes) files = fs.remove(n.library);
            files = files && !fs.exists(n.library) && fs.move(n.chain, n.library);
        }
        files = files && is(fs, n.library, j.otherSha) == Is::Yes && !fs.exists(n.chain);
        break;
    case Existing::None:
        // Nothing was under the name before. What is there now and is not PushFPS Native's new file is
        // somebody else's, put there since: it stays.
        if (lib == Is::Yes) files = fs.remove(n.library) && !fs.exists(n.library);
        break;
    }
    if (!files) return false;
    bool ok = putBackNotes(fs, j);
    drop(fs, n.staged, r);
    if (ok) ok = fs.remove(kJournal) && !fs.exists(kJournal);
    return ok;
}

}  // namespace detail

// Puts PushFPS Native's DLL beside the game under request.library. On any failure the folder is put back
// as it was (report.asBefore says whether that worked; if not, the journal stays for recover()).
inline Report install(Fs& fs, const Request& q) {
    using namespace detail;
    Report r;
    const Names n(q.library);
    auto fail = [&](const char* at) { r.ok = false; r.failedAt = at; return r; };
    if (!isLibrary(q.library) || !plain(q.target, 260) || !plain(q.folder, 2048) || !plain(q.version, 32) || (q.architecture != "x64" && q.architecture != "x86") ||
        !isClass(q.gameClass))
        return fail("the request is not one PushFPS Native makes");
    if (fs.exists(kJournal)) return fail("an earlier change to this folder was interrupted: it has to be finished or undone first");

    // Everything is read and planned before anything changes: a failure up to the journal has at most the
    // staged copy to delete.
    Journal j;
    j.operation = "install";
    j.library = q.library;
    j.existing = q.existing;
    if (!fs.sourceHash(j.ourSha) || !isSha(j.ourSha)) return fail("the app's own DLL could not be read");
    Manifest before;
    j.hadTarget = fs.read(kTarget, j.previousTarget);
    j.hadManifest = fs.read(kManifest, j.previousManifest);
    const bool hadGoodManifest = j.hadManifest && parseManifest(j.previousManifest, before) && before.library == q.library;
    if (q.existing == Existing::None && fs.exists(n.library)) return fail("a file is under the library's name that was not there a moment ago");
    if (q.existing != Existing::None && !fs.exists(n.library)) return fail("the file under the library's name is gone");
    Manifest m;
    m.library = q.library;
    m.target = q.target;
    m.folder = q.folder;
    m.version = q.version;
    m.architecture = q.architecture;
    m.dllSha256 = j.ourSha;
    m.steamAppId = q.steamAppId;
    m.gameClass = q.gameClass;
    m.playsOffline = q.playsOffline;
    m.singlePlayer = q.singlePlayer;
    if (q.existing == Existing::Other) {
        // Two mods are never kept: which of them the game should get is not PushFPS Native's to guess.
        if (fs.exists(n.chain)) return fail("a kept mod is already there under the .chain.dll name");
        if (!fs.hash(n.library, j.otherSha) || !isSha(j.otherSha)) return fail("the other mod's file could not be read");
        if (j.otherSha == j.ourSha) return fail("the file under the library's name is PushFPS Native's own");
        m.keptMod = true;
        m.keptModSha256 = j.otherSha;
    } else if (fs.exists(n.chain)) {
        // A mod kept by an install before stays kept; its file as it was then, if that was written down.
        m.keptMod = true;
        if (hadGoodManifest && before.keptMod) m.keptModSha256 = before.keptModSha256;
        else if (!fs.hash(n.chain, m.keptModSha256) || !isSha(m.keptModSha256)) return fail("the kept mod's file could not be read");
    }
    if (q.existing == Existing::Ours && (!fs.hash(n.library, j.oldSha) || !isSha(j.oldSha))) return fail("PushFPS Native's file beside the game could not be read");
    j.newTarget = q.target + "\n";
    j.newManifest = writeManifest(m);
    if (!fs.remove(n.staged) || !fs.remove(n.old) || fs.exists(n.staged) || fs.exists(n.old)) return fail("an old temporary file of PushFPS Native's could not be deleted");
    // The staged copy is PushFPS Native's own temporary file: one that cannot be deleted again is noted, and nothing loads it.
    if (!fs.copySource(n.staged)) { drop(fs, n.staged, r); return fail("PushFPS Native could not be copied into the game's folder"); }
    if (is(fs, n.staged, j.ourSha) != Is::Yes) { drop(fs, n.staged, r); return fail("the copy in the game's folder is not the app's own DLL"); }
    if (!fs.write(kJournal, writeJournal(j))) { drop(fs, n.staged, r); return fail("the journal could not be written"); }

    // From here on every failure is undone from the journal.
    auto undo = [&](const char* at) {
        r.asBefore = undoInstall(fs, j, r);
        return fail(at);
    };
    if (q.existing == Existing::Other && !fs.move(n.library, n.chain)) return undo("the other mod's file could not be renamed");
    if (q.existing == Existing::Ours && !fs.move(n.library, n.old)) return undo("PushFPS Native's file of the version before could not be moved aside (is the game running?)");
    if (!fs.move(n.staged, n.library)) return undo("PushFPS Native could not be put in place (is the game running?)");
    if (!note(fs, kTarget, j.newTarget)) return undo("the note of which program it is for could not be written");
    if (!note(fs, kManifest, j.newManifest)) return undo("the record of the installation could not be written");
    if (!installComplete(fs, j)) return undo("the files in the game's folder are not what was just written");
    // Done: the rest is tidying, and cannot make the installation wrong.
    if (q.existing == Existing::Ours) drop(fs, n.old, r);
    closeJournal(fs, r);
    r.ok = true;
    return r;
}

// Takes PushFPS Native away from the game: its file (only when `library` is its own, as the app found),
// its two notes, and gives a kept mod its name back.
inline Report remove(Fs& fs, const std::string& library) {
    using namespace detail;
    Report r;
    const Names n(library);
    auto fail = [&](const char* at) { r.ok = false; r.failedAt = at; return r; };
    if (!isLibrary(library)) return fail("the request is not one PushFPS Native makes");
    if (fs.exists(kJournal)) return fail("an earlier change to this folder was interrupted: it has to be finished or undone first");
    Journal j;
    j.operation = "remove";
    j.library = library;
    if (!fs.hash(n.library, j.ourSha) || !isSha(j.ourSha)) return fail("PushFPS Native's file beside the game could not be read");
    const bool chain = fs.exists(n.chain);
    if (chain && (!fs.hash(n.chain, j.otherSha) || !isSha(j.otherSha))) return fail("the kept mod's file could not be read");
    j.existing = chain ? Existing::Other : Existing::None;
    j.hadTarget = fs.read(kTarget, j.previousTarget);
    j.hadManifest = fs.read(kManifest, j.previousManifest);
    Manifest m;
    const bool known = j.hadManifest && parseManifest(j.previousManifest, m);
    if (!fs.remove(n.removed) || fs.exists(n.removed)) return fail("an old temporary file of PushFPS Native's could not be deleted");
    if (!fs.write(kJournal, writeJournal(j))) return fail("the journal could not be written");
    // Renamed first, deleted last: a file another program has open for a moment (a virus scanner) can still
    // be renamed, and its name is then free at once for the kept mod's file.
    if (!fs.move(n.library, n.removed)) {
        r.asBefore = fs.remove(kJournal) && !fs.exists(kJournal);
        return fail("PushFPS Native's file could not be moved away (is the game running, or does the folder need administrator rights?)");
    }
    if (chain && !fs.move(n.chain, n.library)) {
        r.asBefore = fs.move(n.removed, n.library) && fs.remove(kJournal) && !fs.exists(kJournal);
        return fail("the kept mod's file could not get its name back");
    }
    if (chain) {
        // The rename worked, so the mod has its name back. Whether it is byte for byte the file of the day
        // PushFPS Native was installed is only said when it could be read again and compared.
        r.otherBack = true;
        r.otherAsInstalled = is(fs, n.library, j.otherSha) == Is::Yes && known && m.keptMod && m.keptModSha256 == j.otherSha;
    }
    drop(fs, kTarget, r);
    drop(fs, kManifest, r);
    drop(fs, n.removed, r);
    closeJournal(fs, r);
    r.ok = true;
    return r;
}

// A journal left by a job that did not end. An install whose new file has the library's name is finished
// (the journal holds the two notes as they were to be); one that had not got that far is undone. A removal
// that had begun is finished; one that had not leaves PushFPS Native installed. Nothing at all happens
// without a journal, and nothing on a guess: a file that cannot be read right now stops the recovery,
// which keeps its journal for the next try.
inline Report recover(Fs& fs) {
    using namespace detail;
    Report r;
    std::string text;
    if (!fs.exists(kJournal)) { r.ok = true; r.nothingToDo = true; return r; }
    auto wait = [&](const char* why) { r.ok = false; r.asBefore = false; r.failedAt = why; return r; };
    Journal j;
    if (!fs.read(kJournal, text) || !parseJournal(text, j)) return wait("the journal of an interrupted change cannot be read");
    const Names n(j.library);
    r.operation = j.operation;
    const Is lib = is(fs, n.library, j.ourSha);
    if (lib == Is::Unknown) return wait("the file under the library's name cannot be read right now");
    if (j.operation == "install") {
        const Is kept = j.existing == Existing::Other ? is(fs, n.chain, j.otherSha) : Is::Yes;
        if (kept == Is::Unknown) return wait("the kept mod's file cannot be read right now");
        if (lib == Is::Yes && kept == Is::Yes) {
            // The new file is in place (and the mod it keeps under its .chain.dll name): forward.
            if (!note(fs, kTarget, j.newTarget) || !note(fs, kManifest, j.newManifest) || !installComplete(fs, j))
                return wait("the notes of the installation could not be written");
            if (j.existing == Existing::Ours) drop(fs, n.old, r);
            drop(fs, n.staged, r);
            closeJournal(fs, r);
            r.ok = true;
            r.finished = true;
            return r;
        }
        r.asBefore = undoInstall(fs, j, r);
        r.ok = r.asBefore;
        if (!r.ok) r.failedAt = "the interrupted installation could not be undone completely";
        return r;
    }
    // A removal.
    if (!fs.exists(n.removed) && fs.exists(n.library)) {
        if (lib == Is::Yes) {
            // Not begun: PushFPS Native's file still has the library's name, and stays installed.
            closeJournal(fs, r);
            r.ok = true;
            return r;
        }
        const Is mod = j.existing == Existing::Other ? is(fs, n.library, j.otherSha) : Is::No;
        if (mod == Is::Unknown) return wait("the file under the library's name cannot be read right now");
        if (mod == Is::No) {
            // A file that is neither PushFPS Native's nor the kept mod's has the name: somebody put it there
            // since. Whether the two notes are still somebody's cannot be told from here; they stay.
            closeJournal(fs, r);
            r.ok = true;
            return r;
        }
    }
    // Begun: PushFPS Native's file is gone from the library's name.
    if (j.existing == Existing::Other && fs.exists(n.chain) && !fs.exists(n.library) && !fs.move(n.chain, n.library))
        return wait("the kept mod's file could not get its name back");
    if (j.existing == Existing::Other) r.otherBack = fs.exists(n.library) && !fs.exists(n.chain);
    drop(fs, kTarget, r);
    drop(fs, kManifest, r);
    drop(fs, n.removed, r);
    closeJournal(fs, r);
    r.ok = true;
    r.finished = true;
    return r;
}

// With no journal in the folder: PushFPS Native's own temporary files that an earlier job could not delete
// (another program had them open) are deleted now. Never anything else.
inline void tidy(Fs& fs) {
    if (fs.exists(kJournal)) return;
    for (const char* library : {"dxgi.dll", "d3d9.dll", "d3d8.dll", "opengl32.dll", "vulkan-1.dll"}) {
        const Names n(library);
        fs.remove(n.staged);
        fs.remove(n.old);
        fs.remove(n.removed);
        fs.remove(n.legacyNew);
    }
    // What a write that did not finish leaves (the app writes each small file under <name>.tmp first).
    for (const char* note : {kTarget, kManifest, kJournal}) fs.remove(std::string(note) + ".tmp");
}

}  // namespace pfn::install
