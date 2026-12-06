// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Install.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../src/core/AntiCheat.h"
#include "../src/core/Eligibility.h"
#include "../src/core/InstallIdentity.h"
#include "../src/core/InstallTransaction.h"
#include "../src/core/Paths.h"
#include "../src/core/SteamLookup.h"
#include "InstallFs.h"

namespace pfn::launcher {
namespace {

// Reads `size` bytes at `offset`; false when the file is shorter.
bool readAt(HANDLE f, ULONGLONG offset, void* out, DWORD size) {
    LARGE_INTEGER li;
    li.QuadPart = LONGLONG(offset);
    if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) return false;
    DWORD got = 0;
    return ReadFile(f, out, size, &got, nullptr) && got == size;
}

struct Section { DWORD va, vsize, raw, rawSize; };

bool rvaToOffset(const std::vector<Section>& sections, DWORD rva, ULONGLONG& offset) {
    for (const Section& s : sections) {
        const DWORD size = std::max(s.vsize, s.rawSize);
        if (rva >= s.va && rva < s.va + size) {
            if (rva - s.va >= s.rawSize) return false;
            offset = ULONGLONG(s.raw) + (rva - s.va);
            return true;
        }
    }
    return false;
}

void readImports(HANDLE f, Scan& out) {
    IMAGE_DOS_HEADER dos{};
    if (!readAt(f, 0, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 16 * 1024 * 1024) return;
    DWORD sig = 0;
    IMAGE_FILE_HEADER fh{};
    if (!readAt(f, ULONGLONG(dos.e_lfanew), &sig, 4) || sig != IMAGE_NT_SIGNATURE) return;
    if (!readAt(f, ULONGLONG(dos.e_lfanew) + 4, &fh, sizeof fh)) return;
    out.readable = true;
    out.x64 = fh.Machine == IMAGE_FILE_MACHINE_AMD64;
    out.x86 = fh.Machine == IMAGE_FILE_MACHINE_I386;
    if ((!out.x64 && !out.x86) || fh.NumberOfSections == 0 || fh.NumberOfSections > 96) return;
    // The import directory sits at a different place in a 32-bit program's optional header.
    const ULONGLONG ohAt = ULONGLONG(dos.e_lfanew) + 4 + sizeof fh;
    IMAGE_DATA_DIRECTORY dir{};
    if (out.x64) {
        IMAGE_OPTIONAL_HEADER64 oh{};
        if (fh.SizeOfOptionalHeader < sizeof oh || !readAt(f, ohAt, &oh, sizeof oh) || oh.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return;
        if (oh.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) return;
        dir = oh.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    } else {
        IMAGE_OPTIONAL_HEADER32 oh{};
        if (fh.SizeOfOptionalHeader < sizeof oh || !readAt(f, ohAt, &oh, sizeof oh) || oh.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return;
        if (oh.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) return;
        dir = oh.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    }
    std::vector<Section> sections;
    for (WORD i = 0; i < fh.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER sh{};
        if (!readAt(f, ohAt + fh.SizeOfOptionalHeader + ULONGLONG(i) * sizeof sh, &sh, sizeof sh)) return;
        sections.push_back({sh.VirtualAddress, sh.Misc.VirtualSize, sh.PointerToRawData, sh.SizeOfRawData});
    }
    ULONGLONG at = 0;
    if (!dir.VirtualAddress || !rvaToOffset(sections, dir.VirtualAddress, at)) return;
    static const char* kGraphics[] = {"d3d11.dll", "d3d12.dll", "dxgi.dll", "d3d9.dll", "d3d8.dll", "d3d10.dll", "d3d10_1.dll", "opengl32.dll", "vulkan-1.dll"};
    for (int i = 0; i < 1024; ++i) {
        IMAGE_IMPORT_DESCRIPTOR d{};
        if (!readAt(f, at + ULONGLONG(i) * sizeof d, &d, sizeof d) || d.Name == 0) break;
        ULONGLONG nameAt = 0;
        char name[256] = {};
        if (!rvaToOffset(sections, d.Name, nameAt)) continue;
        DWORD len = 0;
        for (; len < sizeof name - 1; ++len)
            if (!readAt(f, nameAt + len, &name[len], 1) || name[len] == 0) break;
        name[len] = 0;
        const std::string n = anticheat::lower(name);
        for (const char* g : kGraphics)
            if (n == g && std::find(out.graphics.begin(), out.graphics.end(), n) == out.graphics.end()) out.graphics.push_back(n);
    }
}

Scan readProgram(const std::wstring& path) {
    Scan s;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        readImports(f, s);
        CloseHandle(f);
    }
    return s;
}

bool has(const std::vector<std::string>& g, const char* n) { return std::find(g.begin(), g.end(), n) != g.end(); }

// Whether a program with these imports loads `library` when it starts (Direct3D 10, 11 and 12 load
// dxgi.dll themselves).
bool loads(const std::vector<std::string>& g, const std::string& library) {
    if (has(g, library.c_str())) return true;
    if (library == "dxgi.dll") return has(g, "d3d11.dll") || has(g, "d3d12.dll") || has(g, "d3d10.dll") || has(g, "d3d10_1.dll");
    return false;
}

std::wstring base(const std::string& library) { return paths::widen(library.substr(0, library.size() - 4)); }

bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring noteFile(const std::wstring& folder, const char* name) { return folder + L"\\" + paths::widen(name); }

// What is under one of the five names beside a game. PushFPS Native's own file is known by the app's
// record of the installation (the file's hash is the one written down); a file without a record that fits
// is still taken for PushFPS Native's when Windows' own description of it says so (every version before 1.2
// installed without a record).
struct Beside {
    bool there = false, ours = false, byRecord = false;
    std::string version;
};
Beside lookAt(const std::wstring& folder, const std::string& library, const install::Manifest* record) {
    Beside b;
    const std::wstring file = folder + L"\\" + paths::widen(library);
    if (!exists(file)) return b;
    b.there = true;
    std::string product, sha;
    b.version = versionOf(file, &product);
    b.byRecord = record && record->library == library && hashFile(file, sha) && sha == record->dllSha256;
    b.ours = b.byRecord || product == "PushFPS Native";
    if (b.byRecord && b.version.empty()) b.version = record->version;
    return b;
}

bool readRecord(const std::wstring& folder, install::Manifest& record) {
    std::string text;
    return paths::readFile(noteFile(folder, install::kManifest), text, 4096) && install::parseManifest(text, record);
}

// The library PushFPS Native is beside the game under; empty: it is not there.
std::string installedLibrary(const std::wstring& folder) {
    install::Manifest record;
    const bool have = readRecord(folder, record);
    for (const std::string& n : libraryNames())
        if (lookAt(folder, n, have ? &record : nullptr).ours) return n;
    return {};
}

std::wstring unsafeAny(const GameFolder& folder) {
    for (const std::string& n : libraryNames()) {
        const std::wstring why = unsafeFile(folder, n);
        if (!why.empty()) return why;
    }
    return {};
}

std::wstring leftoverNote(const install::Report& r) {
    if (r.leftovers.empty()) return {};
    std::wstring names;
    for (const std::string& n : r.leftovers) names += (names.empty() ? L"" : L", ") + paths::widen(n);
    return L" (Not deleted yet, because another program has it open: " + names + L". It does nothing, and the app deletes it the next time it looks at this game.)";
}

// An earlier change to the folder that did not finish is finished or undone before anything else; then
// PushFPS Native's own temporary files go, and its two notes when its file is no longer there at all.
// False when the folder could not be settled: `message` and `result` say why, and nothing more is done.
bool settle(const GameFolder& folder, FolderFs& fs, std::wstring& message, Result& result, install::Report* report = nullptr) {
    const install::Report rec = install::recover(fs);
    if (report) *report = rec;
    if (!rec.ok) {
        result = fs.accessDenied() ? Result::AccessDenied : Result::Interrupted;
        message = L"An earlier change to this game's folder was interrupted, and could not be finished or undone yet: " + paths::widen(rec.failedAt) +
                  L". Nothing of another mod's was deleted. Close the game if it is running, then use Repair.";
        return false;
    }
    install::tidy(fs);
    if (!fs.exists(install::kJournal) && installedLibrary(folder.path).empty()) {
        fs.remove(install::kTarget);
        fs.remove(install::kManifest);
    }
    return true;
}

Result failure(const install::Report& r, const FolderFs& fs) {
    if (r.asBefore && fs.accessDenied()) return Result::AccessDenied;
    if (fs.sharing()) return Result::Running;
    return r.asBefore ? Result::Failed : Result::Interrupted;
}

std::wstring afterFailure(const install::Report& r) {
    return r.asBefore ? L"The game's folder is as it was before." + leftoverNote(r)
                      : L"The game's folder could not be put back completely: use Repair (nothing of another mod's was deleted).";
}

eligibility::Class classOf(const std::string& name) {
    return name == "verified" ? eligibility::Class::Verified : name == "offline-only" ? eligibility::Class::OfflineOnly
           : name == "unknown" ? eligibility::Class::Unknown : eligibility::Class::Blocked;
}

// Where a game is from, when its own folder (or one of the three above it) shows it. Epic's and GOG's
// records say nothing about anti-cheat or online play, so such a game is one nobody could check.
std::string storeOf(const std::wstring& folder) {
    std::wstring dir = folder;
    for (int up = 0; up < 4 && !dir.empty(); ++up) {
        if (GetFileAttributesW((dir + L"\\.egstore").c_str()) != INVALID_FILE_ATTRIBUTES) return "epic";
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileExW((dir + L"\\goggame-*.info").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (h != INVALID_HANDLE_VALUE) { FindClose(h); return "gog"; }
        const size_t cut = dir.find_last_of(L"\\/");
        if (cut == std::wstring::npos || cut < 3) break;
        dir = dir.substr(0, cut);
    }
    return {};
}

// What an installation writes down about the game and the player's word, from what the app found.
void describe(const Scan& s, const GameFolder& folder, bool playsOffline, bool singlePlayer, install::Request& q) {
    q.target = paths::narrow(folder.exeName);
    q.folder = paths::narrow(folder.shown);
    q.architecture = s.x86 ? "x86" : "x64";
    q.steamAppId = s.steamAppId;
    q.gameClass = s.gameClass == "blocked" ? "unknown" : s.gameClass;
    q.playsOffline = playsOffline || s.playsOffline;
    q.singlePlayer = singlePlayer || s.singlePlayer;
}

std::wstring wordStillNeeded(const Scan& s) {
    const std::string needs = s.needs();
    if (needs == "offline") return L" It stays off in this game until you have said that you play it offline: switch that on under \"This game\" and press Install.";
    if (needs == "single-player")
        return L" It stays off in this game until you have said that it is a single-player game without anti-cheat: switch that on under \"This game\" and press Install.";
    return {};
}

bool newer(const std::string& a, const std::string& b) {     // a is a later version than b
    int x[3] = {}, y[3] = {};
    if (std::sscanf(a.c_str(), "%d.%d.%d", &x[0], &x[1], &x[2]) != 3 || std::sscanf(b.c_str(), "%d.%d.%d", &y[0], &y[1], &y[2]) != 3) return false;
    return std::lexicographical_compare(y, y + 3, x, x + 3);
}

}  // namespace

const std::vector<std::string>& libraryNames() {
    static const std::vector<std::string> names = {"dxgi.dll", "d3d9.dll", "d3d8.dll", "opengl32.dll", "vulkan-1.dll"};
    return names;
}

// Direct3D 10 to 12 first (a game that also links an older API for a menu or a fallback renders with the
// newer one), then Vulkan, Direct3D 9, Direct3D 8, OpenGL. A program that links none of them (it loads its
// graphics library at run time) gets dxgi.dll, the commonest; the app's "Installed as" choice overrides it.
std::string libraryFor(const std::vector<std::string>& graphics, bool agilitySdk) {
    if (agilitySdk || has(graphics, "d3d12.dll") || has(graphics, "d3d11.dll") || has(graphics, "dxgi.dll") || has(graphics, "d3d10.dll") ||
        has(graphics, "d3d10_1.dll"))
        return "dxgi.dll";
    if (has(graphics, "vulkan-1.dll")) return "vulkan-1.dll";
    if (has(graphics, "d3d9.dll")) return "d3d9.dll";
    if (has(graphics, "d3d8.dll")) return "d3d8.dll";
    if (has(graphics, "opengl32.dll")) return "opengl32.dll";
    return "dxgi.dll";
}

Scan peek(const std::wstring& exe) { return readProgram(exe); }

std::wstring folderOf(const std::wstring& path) {
    const size_t s = path.find_last_of(L"\\/");
    return s == std::wstring::npos ? L"." : path.substr(0, s);
}

std::wstring fileOf(const std::wstring& path) {
    const size_t s = path.find_last_of(L"\\/");
    return s == std::wstring::npos ? path : path.substr(s + 1);
}

std::string versionOf(const std::wstring& dll, std::string* product) {
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(dll.c_str(), &ignored);
    if (!size || size > 1024 * 1024) return {};
    std::vector<unsigned char> data(size);
    if (!GetFileVersionInfoW(dll.c_str(), 0, size, data.data())) return {};
    auto query = [&](const wchar_t* key) -> std::string {
        wchar_t* value = nullptr;
        UINT len = 0;
        std::wstring path = std::wstring(L"\\StringFileInfo\\040904b0\\") + key;
        if (VerQueryValueW(data.data(), path.c_str(), reinterpret_cast<void**>(&value), &len) && value && len) return paths::narrow(std::wstring(value, wcsnlen(value, len)));
        return {};
    };
    if (product) *product = query(L"ProductName");
    return query(L"ProductVersion");
}

std::string Scan::apiSummary() const {
    auto has = [&](const char* n) { return std::find(graphics.begin(), graphics.end(), n) != graphics.end(); };
    if (has("d3d12.dll") || agilitySdk) return has("d3d11.dll") ? "Direct3D 11 and 12" : "Direct3D 12";
    if (has("d3d11.dll")) return "Direct3D 11";
    if (has("d3d10.dll") || has("d3d10_1.dll")) return "Direct3D 10";
    if (has("d3d9.dll")) return "Direct3D 9";
    if (has("d3d8.dll")) return "Direct3D 8";
    const bool vk = has("vulkan-1.dll"), gl = has("opengl32.dll");
    if (vk || gl) {
        if (has("dxgi.dll")) return "Vulkan or OpenGL, perhaps Direct3D too";
        return vk && gl ? "Vulkan or OpenGL" : vk ? "Vulkan" : "OpenGL";
    }
    if (has("dxgi.dll")) return "Direct3D (loaded later)";
    return "not shown in the program itself (loaded later)";
}

// Every graphics library PushFPS Native stands in for is supported since 1.1; what is left is the program
// itself (a 64-bit or 32-bit Windows program).
bool Scan::likelySupported() const { return !readable || x64 || x86; }

Scan scan(const std::wstring& exe, const std::string& as, steam::Cache* cache) {
    Scan s = readProgram(exe);
    const std::wstring folder = folderOf(exe);
    s.agilitySdk = exists(folder + L"\\D3D12\\D3D12Core.dll");
    s.installAs = libraryFor(s.graphics, s.agilitySdk);
    for (const std::string& n : libraryNames())
        if (anticheat::lower(as) == n) { s.installAs = n; s.installAsChosen = true; }
    const auto byExe = anticheat::fromExe(paths::narrow(fileOf(exe)));
    if (byExe.found) { s.antiCheat = byExe.product; s.antiCheatWhere = fileOf(exe); }
    std::wstring dir = folder;
    for (int up = 0; up < 4 && s.antiCheat.empty() && !dir.empty(); ++up) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (h != INVALID_HANDLE_VALUE) {
            int count = 0;
            do {
                const auto m = anticheat::fromName(paths::narrow(fd.cFileName));
                if (m.found) { s.antiCheat = m.product; s.antiCheatWhere = dir + L"\\" + fd.cFileName; break; }
            } while (++count < 4000 && FindNextFileW(h, &fd));
            FindClose(h);
        }
        const size_t cut = dir.find_last_of(L"\\/");
        if (cut == std::wstring::npos || cut < 3) break;
        dir = dir.substr(0, cut);
    }
    // Steam's own record of the game: Valve Anti-Cheat, an MMO or multiplayer without single-player
    // is refused like an anti-cheat; online play beside single-player needs the player's word.
    const steam::Lookup st = steam::lookUp(exe, cache);
    s.steamGame = st.steamGame;
    s.steamAppId = st.appid;
    s.steamInfoRead = st.infoRead;
    s.steamName = st.facts.name;
    // The same rule the DLL applies at every start of the game (src/core/Eligibility.h).
    eligibility::Inputs in;
    in.antiCheat = s.antiCheat;
    in.steamGame = st.steamGame;
    in.appid = st.appid;
    in.recordRead = st.infoRead;
    in.facts = st.facts;
    const eligibility::Verdict verdict = eligibility::classify(in);
    s.gameClass = eligibility::name(verdict.cls);
    s.classReason = verdict.reason;
    s.store = st.steamGame ? "steam" : storeOf(folder);
    if (s.antiCheat.empty() && verdict.cls == eligibility::Class::Blocked) {
        s.antiCheat = verdict.reason;
        s.antiCheatWhere = L"Steam's record of the game";
    }
    if (verdict.cls == eligibility::Class::OfflineOnly) {
        s.onlineToo = true;
        s.onlineReason = verdict.reason;
    }
    // What is beside the game now, against the app's own record of what it installed.
    install::Manifest record;
    const bool haveRecord = readRecord(folder, record);
    std::string note;
    const bool haveNote = paths::readFile(noteFile(folder, install::kTarget), note, 1024);
    s.interrupted = exists(noteFile(folder, install::kJournal));
    std::string oursLibrary;
    bool oursByRecord = false;
    for (const std::string& n : libraryNames()) {
        const Beside b = lookAt(folder, n, haveRecord ? &record : nullptr);
        if (!b.there) continue;
        if (n == s.installAs) {
            if (b.ours) { s.dxgi = Scan::Dxgi::Ours; s.oursVersion = b.version; }
            else s.dxgi = Scan::Dxgi::Other;
        } else if (b.ours) {
            s.oursElsewhere = paths::widen(n);
            if (s.oursVersion.empty()) s.oursVersion = b.version;
        }
        if (b.ours && (oursLibrary.empty() || n == s.installAs)) { oursLibrary = n; oursByRecord = b.byRecord; }
    }
    if (oursLibrary.empty()) s.record = Scan::Record::None;
    else if (!haveRecord) s.record = Scan::Record::Missing;
    else if (!oursByRecord || !haveNote || note != record.target + "\n") s.record = Scan::Record::Stale;
    else s.record = Scan::Record::Ok;
    if (!oursLibrary.empty()) {
        s.oursTarget = haveRecord ? record.target : note;
        while (!s.oursTarget.empty() && (s.oursTarget.back() == '\n' || s.oursTarget.back() == '\r' || s.oursTarget.back() == ' ')) s.oursTarget.pop_back();
        // The word given for this game. A version before 1.2 wrote none down, and installed a game with
        // online play only on the player's word to play it offline: that word is kept.
        if (haveRecord) {
            s.playsOffline = record.playsOffline;
            s.singlePlayer = record.singlePlayer;
        } else if (s.onlineToo && !exists(noteFile(folder, install::kManifest))) {
            s.playsOffline = true;
        }
        // The record is of this folder, too: a game that was moved or copied has to be looked at again.
        if (s.record == Scan::Record::Ok && !identity::detail::sameName(record.folder, paths::narrow(paths::shownPath(folder)))) s.record = Scan::Record::Stale;
    }
    s.chain = exists(folder + L"\\" + base(s.installAs) + L".chain.dll");
    // Whether PushFPS Native writes into this folder at all.
    GameFolder place;
    if (!openGameFolder(exe, place, s.folderProblem)) {
        if (s.folderProblem.empty()) s.folderProblem = L"the game's folder could not be opened";
    } else {
        s.folderProblem = unsafeFile(place, s.installAs);
    }
    // Every other program in the folder that loads the same library gets the same file too: one of
    // the other architecture could not load it at all (it would not start).
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW((folder + L"\\*.exe").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h != INVALID_HANDLE_VALUE) {
        int count = 0;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const std::wstring other = folder + L"\\" + fd.cFileName;
            if (anticheat::lower(paths::narrow(fd.cFileName)) == anticheat::lower(paths::narrow(fileOf(exe)))) continue;
            const Scan o = readProgram(other);
            if (o.readable && (o.x64 != s.x64 || o.x86 != s.x86) && (loads(o.graphics, s.installAs) || (!o.x64 && !o.x86))) {
                s.blocker32 = fd.cFileName;
                break;
            }
        } while (++count < 200 && FindNextFileW(h, &fd));
        FindClose(h);
    }
    return s;
}

std::string Scan::needs() const {
    eligibility::Words words;
    words.playsOffline = playsOffline;
    words.singlePlayer = singlePlayer;
    const eligibility::Class cls = classOf(gameClass);
    return eligibility::satisfied(cls, words) ? "" : eligibility::needs(cls);
}

std::vector<std::string> Scan::plan(bool keepOther) const {
    std::vector<std::string> p;
    // Nothing is planned where nothing would be installed.
    if (!folderProblem.empty() || !antiCheat.empty() || (readable && !x64 && !x86) || !blocker32.empty() || !oursElsewhere.empty()) return p;
    const std::string kept = installAs.substr(0, installAs.size() - 4) + ".chain.dll";
    if (dxgi == Dxgi::Other) {
        if (!keepOther || chain) return p;
        p.push_back("Rename the other mod's " + installAs + " to " + kept + ": it is kept, and PushFPS Native loads it, so both work");
    } else if (chain) {
        if (dxgi == Dxgi::None && !keepOther) return p;
        p.push_back(kept + ", a mod kept before, stays as it is: PushFPS Native loads it");
    }
    if (dxgi == Dxgi::Ours) p.push_back("Replace PushFPS Native's " + installAs + (oursVersion.empty() ? "" : " (" + oursVersion + ")") + " with this app's own");
    else p.push_back(std::string("Copy PushFPS Native (") + (x86 ? "32-bit" : "64-bit") + ") into the game's folder as " + installAs);
    p.push_back("Write two small notes beside it: pushfps-native-target.txt (which program it is for) and pushfps-native-install.ini (what was installed)");
    p.push_back("Nothing else in the game's folder is changed, and Remove undoes all of it");
    return p;
}

Result install(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, bool keepOther, bool playsOffline, bool singlePlayer,
               const std::string& as, std::wstring& message) {
    // The folder first: whether PushFPS Native writes there at all, alone, with nothing half-done in it.
    GameFolder folder;
    std::wstring why;
    if (!openGameFolder(exe, folder, why)) { message = L"Not installed: " + why + L"."; return Result::UnsafeFolder; }
    why = unsafeAny(folder);
    if (!why.empty()) { message = L"Not installed: " + why + L". PushFPS Native does not write through links."; return Result::UnsafeFolder; }
    FolderLock lock(folder, 20000);
    if (!lock.held()) { message = L"Another copy of the app is changing this game's folder right now: try again in a moment."; return Result::Busy; }
    Result result = Result::Failed;
    {
        FolderFs settling(folder, {});
        if (!settle(folder, settling, message, result)) return result;
    }
    const Scan s = scan(exe, as);
    if (!s.antiCheat.empty()) {
        message = s.antiCheatWhere == L"Steam's record of the game"
                      ? L"Not installed: " + paths::widen(s.antiCheat) + L". PushFPS Native is only for single-player games without anti-cheat."
                      : L"Not installed: " + paths::widen(s.antiCheat) + L" was found (" + fileOf(s.antiCheatWhere) +
                            L"). PushFPS Native is only for single-player games without anti-cheat.";
        return Result::Blocked;
    }
    if (s.readable && !s.x64 && !s.x86) { message = L"Not installed: this program is not for an x64 or x86 processor."; return Result::NotX64; }
    const std::wstring name = paths::widen(s.installAs);
    const std::wstring kept = base(s.installAs) + L".chain.dll";
    if (!s.blocker32.empty()) {
        message = L"Not installed: " + s.blocker32 + L" in the same folder is a program of the other architecture (" +
                  std::wstring(s.x64 ? L"32-bit" : L"64-bit") + L"), and it would no longer start with this " + name + L" beside it.";
        return Result::Folder32;
    }
    if (!s.oursElsewhere.empty()) {
        message = L"PushFPS Native is already beside this game as " + s.oursElsewhere + L": remove it first.";
        return Result::Failed;
    }
    // The player's word, where the game needs one: given now, or at an earlier install of this game.
    eligibility::Words words;
    words.playsOffline = playsOffline || s.playsOffline;
    words.singlePlayer = singlePlayer || s.singlePlayer;
    if (!eligibility::satisfied(classOf(s.gameClass), words)) {
        if (s.onlineToo) {
            message = L"Not installed yet: " + paths::widen(s.onlineReason) +
                      L". Install it only if you play this game offline: online servers can ban a changed game.";
            return Result::OfflineOnly;
        }
        message = L"Not installed yet: " + paths::widen(s.classReason) +
                  L". PushFPS Native only goes into single-player games without anti-cheat, and what nobody could check is not taken for one. "
                  L"If this is a single-player game without anti-cheat and you play it offline, say so (the switch under \"This game\" in the app, or --confirm-single-player).";
        return Result::NeedsWord;
    }
    install::Request q;
    q.library = s.installAs;
    if (s.dxgi == Scan::Dxgi::Other) {
        if (!keepOther) { message = L"Another mod's " + name + L" is beside this game. Choose to keep it, or remove it first."; return Result::OtherMod; }
        // One mod is kept, never two: which of them the game should get is not PushFPS Native's to guess.
        if (s.chain) {
            message = L"Not installed: another mod's " + name + L" and a mod kept before (" + kept + L") are both beside this game. Take one of them away first.";
            return Result::Failed;
        }
        q.existing = install::Existing::Other;
    } else if (s.dxgi == Scan::Dxgi::Ours) {
        q.existing = install::Existing::Ours;
    } else if (s.chain && !keepOther) {
        message = L"A mod kept before (" + kept + L") is beside this game. Choose to keep it (PushFPS Native loads it), or take it away first.";
        return Result::OtherMod;
    }
    const std::wstring ourDll = s.x86 ? dll86 : dll64;
    if (!exists(ourDll)) { message = L"The app's own " + fileOf(ourDll) + L" is missing beside it."; return Result::Failed; }
    if (q.existing != install::Existing::None && inUse(folder.path + L"\\" + name)) {
        message = L"The game seems to be running (a program has " + name + L" loaded): close it and try again. Nothing was changed.";
        return Result::Running;
    }
    describe(s, folder, playsOffline, singlePlayer, q);
    q.version = versionOf(ourDll, nullptr);
    if (q.version.empty()) q.version = "unknown";
    FolderFs fs(folder, ourDll);
    const install::Report r = install::install(fs, q);
    if (!r.ok) {
        message = L"Not installed: " + paths::widen(r.failedAt) + L". " + afterFailure(r);
        return failure(r, fs);
    }
    message = L"Installed as " + name + L" (" + (s.x86 ? L"32-bit" : L"64-bit") + L")" +
              (q.existing == install::Existing::Other ? L"; the other mod's file is kept as " + kept + L" and still loaded" : L"") +
              L". Start the game and press Ctrl+Shift+N for PushFPS Native's settings." + leftoverNote(r);
    return Result::Ok;
}

Result remove(const std::wstring& exe, std::wstring& message) {
    GameFolder folder;
    std::wstring why;
    if (!openGameFolder(exe, folder, why)) { message = L"Not removed: " + why + L"."; return Result::UnsafeFolder; }
    why = unsafeAny(folder);
    if (!why.empty()) { message = L"Not removed: " + why + L". PushFPS Native does not write through links."; return Result::UnsafeFolder; }
    FolderLock lock(folder, 20000);
    if (!lock.held()) { message = L"Another copy of the app is changing this game's folder right now: try again in a moment."; return Result::Busy; }
    FolderFs fs(folder, {});
    Result result = Result::Failed;
    if (!settle(folder, fs, message, result)) return result;
    // Whichever of the five names PushFPS Native is beside the game under.
    const std::string installed = installedLibrary(folder.path);
    if (installed.empty()) {
        const std::string loaded = libraryFor(readProgram(exe).graphics, exists(folder.path + L"\\D3D12\\D3D12Core.dll"));
        if (exists(folder.path + L"\\" + paths::widen(loaded))) {
            message = L"The graphics library beside this game is not PushFPS Native's; it was left alone.";
            return Result::Failed;
        }
        message = L"PushFPS Native is not beside this game: there was nothing to remove.";
        return Result::Ok;
    }
    const std::wstring name = paths::widen(installed);
    if (inUse(folder.path + L"\\" + name)) {
        message = L"The game seems to be running (a program has " + name + L" loaded): close it and try again. Nothing was changed.";
        return Result::Running;
    }
    const install::Report r = install::remove(fs, installed);
    if (!r.ok) {
        message = L"Not removed: " + paths::widen(r.failedAt) + L". " + afterFailure(r);
        return failure(r, fs);
    }
    message = L"Removed: PushFPS Native's " + name + L" and its notes are gone from the game's folder.";
    if (r.otherBack)
        message += r.otherAsInstalled ? L" The other mod's " + name + L" has its name back, byte for byte the file it was when PushFPS Native was installed."
                                      : L" The other mod's " + name + L" has its name back, as it is now (it was changed, or not written down, since PushFPS Native was installed).";
    else if (exists(folder.path + L"\\" + base(installed) + L".chain.dll"))
        message += L" A mod kept before is still there as " + base(installed) + L".chain.dll: rename it to " + name + L" to use it again.";
    message += leftoverNote(r);
    return Result::Ok;
}

Result repair(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, const std::string& version, std::wstring& message) {
    GameFolder folder;
    std::wstring why;
    if (!openGameFolder(exe, folder, why)) { message = L"Not repaired: " + why + L"."; return Result::UnsafeFolder; }
    why = unsafeAny(folder);
    if (!why.empty()) { message = L"Not repaired: " + why + L". PushFPS Native does not write through links."; return Result::UnsafeFolder; }
    FolderLock lock(folder, 20000);
    if (!lock.held()) { message = L"Another copy of the app is changing this game's folder right now: try again in a moment."; return Result::Busy; }
    install::Report settled;
    Result result = Result::Failed;
    {
        FolderFs settling(folder, {});
        if (!settle(folder, settling, message, result, &settled)) return result;
    }
    std::wstring did;
    if (!settled.nothingToDo) {
        did = settled.operation == "remove" ? (settled.finished ? L"A removal that was interrupted has been finished. " : L"A removal that had not begun was called off: PushFPS Native is still installed. ")
                                            : (settled.finished ? L"An installation that was interrupted has been finished. "
                                                                : L"An installation that was interrupted has been undone: the game's folder is as it was before it. ");
    }
    const Scan s = scan(exe);
    const std::string library = s.dxgi == Scan::Dxgi::Ours ? s.installAs : paths::narrow(s.oursElsewhere);
    if (library.empty()) {
        message = did.empty() ? L"PushFPS Native is not beside this game: there is nothing to repair." : did + L"PushFPS Native is not beside this game.";
        return Result::Ok;
    }
    if (s.record == Scan::Record::Ok) {
        message = did + L"PushFPS Native's " + paths::widen(library) + L" and its notes beside this game are as the app wrote them." + wordStillNeeded(s);
        return Result::Ok;
    }
    // Its file is there without a record that fits (a version before 1.2 installed it, or a note was deleted
    // or changed): the same file again, through the same steps as an installation, with its notes.
    if (!s.antiCheat.empty()) {
        message = did + L"Not repaired: " + paths::widen(s.antiCheat) + L". PushFPS Native stays off in this game; use Remove to take it away.";
        return Result::Blocked;
    }
    if (newer(s.oursVersion, version)) {
        message = did + L"Not repaired: PushFPS Native beside this game (" + paths::widen(s.oursVersion) + L") is newer than this app (" + paths::widen(version) +
                  L"). Update the app, or use the copy of it that installed it.";
        return Result::Failed;
    }
    const std::wstring name = paths::widen(library);
    const std::wstring ourDll = s.x86 ? dll86 : dll64;
    if (!exists(ourDll)) { message = did + L"Not repaired: the app's own " + fileOf(ourDll) + L" is missing beside it."; return Result::Failed; }
    if (inUse(folder.path + L"\\" + name)) {
        message = did + L"The game seems to be running (a program has " + name + L" loaded): close it and try again.";
        return Result::Running;
    }
    install::Request q;
    q.library = library;
    describe(s, folder, false, false, q);
    q.version = versionOf(ourDll, nullptr);
    if (q.version.empty()) q.version = "unknown";
    q.existing = install::Existing::Ours;
    FolderFs fs(folder, ourDll);
    const install::Report r = install::install(fs, q);
    if (!r.ok) {
        message = did + L"Not repaired: " + paths::widen(r.failedAt) + L". " + afterFailure(r);
        return failure(r, fs);
    }
    message = did + L"Repaired: PushFPS Native's " + name + L" and its notes beside this game are the app's own again." + wordStillNeeded(s) + leftoverNote(r);
    return Result::Ok;
}

void settleInterrupted(const std::wstring& exe) {
    GameFolder folder;
    std::wstring why, message;
    if (!openGameFolder(exe, folder, why) || !unsafeAny(folder).empty()) return;
    if (!exists(noteFile(folder.path, install::kJournal))) return;       // nothing interrupted: the folder is not touched at all
    FolderLock lock(folder, 0);
    if (!lock.held()) return;
    Result result = Result::Failed;
    FolderFs fs(folder, {});
    settle(folder, fs, message, result);
}

bool refresh(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, const std::string& version, const std::string& backFrom) {
    GameFolder folder;
    std::wstring why, message;
    if (!openGameFolder(exe, folder, why) || !unsafeAny(folder).empty()) return false;
    FolderLock lock(folder, 0);
    if (!lock.held()) return false;
    Result result = Result::Failed;
    {
        FolderFs settling(folder, {});
        if (!settle(folder, settling, message, result)) return false;
    }
    const Scan s = scan(exe);
    if (s.oursVersion.empty() || !s.antiCheat.empty()) return false;
    // Only ever newer, never back (another copy of the app, such as PushFPS's own, may be older): except
    // from the one version this app just gave up, whose file is the one to get away from.
    if (!newer(version, s.oursVersion) && (backFrom.empty() || s.oursVersion != backFrom || s.oursVersion == version)) return false;
    const std::string library = s.dxgi == Scan::Dxgi::Ours ? s.installAs : paths::narrow(s.oursElsewhere);
    const std::wstring& source = s.x86 ? dll86 : dll64;
    if (library.empty() || !exists(source)) return false;
    if (inUse(folder.path + L"\\" + paths::widen(library))) return false;       // the game is running: at the app's next start
    install::Request q;
    q.library = library;
    describe(s, folder, false, false, q);
    // Still for the program it was installed for, with the word that was given for it then. (A game nobody
    // could check, installed by a version that did not ask, gets the new file too: it does nothing there
    // until the player has given their word in the app.)
    if (!s.oursTarget.empty()) q.target = s.oursTarget;
    q.version = versionOf(source, nullptr);
    if (q.version.empty()) q.version = version;
    q.existing = install::Existing::Ours;
    FolderFs fs(folder, source);
    return install::install(fs, q).ok;
}

}  // namespace pfn::launcher
