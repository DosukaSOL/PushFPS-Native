// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Install.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../src/core/AntiCheat.h"
#include "../src/core/Paths.h"
#include "../src/core/SteamLookup.h"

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

Scan scan(const std::wstring& exe, const std::string& as) {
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
    const steam::Lookup st = steam::lookUp(exe);
    s.steamGame = st.steamGame;
    s.steamAppId = st.appid;
    s.steamInfoRead = st.infoRead;
    s.steamName = st.facts.name;
    if (s.antiCheat.empty() && st.judgement.verdict == steam::Verdict::Blocked) {
        s.antiCheat = st.judgement.reason;
        s.antiCheatWhere = L"Steam's record of the game";
    }
    if (st.judgement.verdict == steam::Verdict::OfflineOnly) {
        s.onlineToo = true;
        s.onlineReason = st.judgement.reason;
    }
    for (const std::string& n : libraryNames()) {
        const std::wstring file = folder + L"\\" + paths::widen(n);
        if (!exists(file)) continue;
        std::string product;
        const std::string version = versionOf(file, &product);
        if (n == s.installAs) {
            if (product == "PushFPS Native") { s.dxgi = Scan::Dxgi::Ours; s.oursVersion = version; }
            else s.dxgi = Scan::Dxgi::Other;
        } else if (product == "PushFPS Native") {
            s.oursElsewhere = paths::widen(n);
            if (s.oursVersion.empty()) s.oursVersion = version;
        }
    }
    s.chain = exists(folder + L"\\" + base(s.installAs) + L".chain.dll");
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

Result install(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, bool keepOther, bool playsOffline,
               const std::string& as, std::wstring& message) {
    const Scan s = scan(exe, as);
    if (!s.antiCheat.empty()) {
        message = s.antiCheatWhere == L"Steam's record of the game"
                      ? L"Not installed: " + paths::widen(s.antiCheat) + L". PushFPS Native is only for single-player games without anti-cheat."
                      : L"Not installed: " + paths::widen(s.antiCheat) + L" was found (" + fileOf(s.antiCheatWhere) +
                            L"). PushFPS Native is only for single-player games without anti-cheat.";
        return Result::Blocked;
    }
    if (s.onlineToo && !playsOffline) {
        message = L"Not installed yet: " + paths::widen(s.onlineReason) +
                  L". Install it only if you play this game offline: online servers can ban a changed game.";
        return Result::OfflineOnly;
    }
    if (s.readable && !s.x64 && !s.x86) { message = L"Not installed: this program is not for an x64 or x86 processor."; return Result::NotX64; }
    const std::wstring name = paths::widen(s.installAs);
    if (!s.blocker32.empty()) {
        message = L"Not installed: " + s.blocker32 + L" in the same folder is a program of the other architecture (" +
                  std::wstring(s.x64 ? L"32-bit" : L"64-bit") + L"), and it would no longer start with this " + name + L" beside it.";
        return Result::Folder32;
    }
    if (!s.oursElsewhere.empty()) {
        message = L"PushFPS Native is already beside this game as " + s.oursElsewhere + L": remove it first.";
        return Result::Failed;
    }
    const std::wstring folder = folderOf(exe);
    const std::wstring target = folder + L"\\" + name;
    const std::wstring chain = folder + L"\\" + base(s.installAs) + L".chain.dll";
    if (s.dxgi == Scan::Dxgi::Other) {
        if (!keepOther) { message = L"Another mod's " + name + L" is beside this game. Choose to keep it, or remove it first."; return Result::OtherMod; }
        if (s.chain) { message = L"Not installed: a " + base(s.installAs) + L".chain.dll is already there."; return Result::Failed; }
        if (!MoveFileExW(target.c_str(), chain.c_str(), 0)) {
            message = L"The other mod's " + name + L" could not be renamed.";
            return GetLastError() == ERROR_ACCESS_DENIED ? Result::AccessDenied : Result::Failed;
        }
    }
    const std::wstring ourDll = s.x86 ? dll86 : dll64;
    if (!exists(ourDll)) { message = L"The app's own " + fileOf(ourDll) + L" is missing beside it."; return Result::Failed; }
    const std::wstring temp = folder + L"\\" + base(s.installAs) + L".pushfps-native.tmp";
    if (!CopyFileW(ourDll.c_str(), temp.c_str(), FALSE)) {
        const DWORD e = GetLastError();
        message = L"PushFPS Native could not be copied into the game's folder.";
        return e == ERROR_ACCESS_DENIED ? Result::AccessDenied : Result::Failed;
    }
    if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        const DWORD e = GetLastError();
        DeleteFileW(temp.c_str());
        message = e == ERROR_SHARING_VIOLATION ? L"The game seems to be running: close it and try again." : L"PushFPS Native could not be put in place.";
        return e == ERROR_ACCESS_DENIED ? Result::AccessDenied : Result::Failed;
    }
    // Which program it is for: the others in the folder that load this dxgi.dll get Windows' own.
    const std::string program = paths::narrow(fileOf(exe)) + "\n";
    paths::writeFileAtomically(folder + L"\\pushfps-native-target.txt", program);
    message = L"Installed as " + name + L" (" + (s.x86 ? L"32-bit" : L"64-bit") + L"). Start the game and press Ctrl+Shift+N for PushFPS Native's settings.";
    return Result::Ok;
}

Result remove(const std::wstring& exe, std::wstring& message) {
    const std::wstring folder = folderOf(exe);
    // Whichever of the five names PushFPS Native is beside the game under.
    std::string installed;
    bool other = false;
    for (const std::string& n : libraryNames()) {
        const std::wstring file = folder + L"\\" + paths::widen(n);
        if (!exists(file)) continue;
        std::string product;
        versionOf(file, &product);
        if (product == "PushFPS Native") installed = n;
        else if (n == libraryFor(readProgram(exe).graphics, exists(folder + L"\\D3D12\\D3D12Core.dll"))) other = true;
    }
    if (installed.empty() && other) {
        message = L"The graphics library beside this game is not PushFPS Native's; it was left alone.";
        return Result::Failed;
    }
    if (!installed.empty()) {
        const std::wstring file = folder + L"\\" + paths::widen(installed);
        const std::wstring leftover = folder + L"\\" + base(installed) + L".pushfps-native-removed.tmp";
        DeleteFileW(leftover.c_str());                 // from an earlier removal, if a scanner held it then
        // Renamed first: a file another program has open (a virus scanner, for a moment) can still be
        // renamed, and its name is then free at once for the other mod's file to come back.
        if (!MoveFileExW(file.c_str(), leftover.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            const DWORD e = GetLastError();
            message = e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED ? L"The game may be running, or the folder needs administrator rights."
                                                                               : paths::widen(installed) + L" could not be removed.";
            return e == ERROR_ACCESS_DENIED ? Result::AccessDenied : Result::Failed;
        }
        DeleteFileW(leftover.c_str());
        const std::wstring chain = folder + L"\\" + base(installed) + L".chain.dll";
        if (exists(chain) && !exists(file) && !MoveFileExW(chain.c_str(), file.c_str(), 0)) {
            DeleteFileW((folder + L"\\pushfps-native-target.txt").c_str());
            message = L"PushFPS Native was removed, but the other mod's file could not get its name back: rename " + base(installed) + L".chain.dll to " +
                      paths::widen(installed) + L".";
            return Result::Failed;
        }
    }
    DeleteFileW((folder + L"\\pushfps-native-target.txt").c_str());
    // The temporary files of older versions (dxgi.dll only) too.
    DeleteFileW((folder + L"\\dxgi.pushfps-native-removed.tmp").c_str());
    message = L"Removed. The game is exactly as it was.";
    return Result::Ok;
}

bool refresh(const std::wstring& exe, const std::wstring& dll64, const std::wstring& dll86, const std::string& version) {
    const Scan s = scan(exe);
    if (s.oursVersion.empty() || !s.antiCheat.empty()) return false;
    // Only ever newer, never back (another copy of the app, such as PushFPS's own, may be older).
    auto parts = [](const std::string& v, int* out) { return std::sscanf(v.c_str(), "%d.%d.%d", &out[0], &out[1], &out[2]) == 3; };
    int have[3] = {}, mine[3] = {};
    if (!parts(s.oursVersion, have) || !parts(version, mine)) return false;
    if (std::lexicographical_compare(mine, mine + 3, have, have + 3) || std::equal(mine, mine + 3, have)) return false;
    const std::wstring folder = folderOf(exe);
    const std::wstring name = s.dxgi == Scan::Dxgi::Ours ? paths::widen(s.installAs) : s.oursElsewhere;
    if (name.empty()) return false;
    const std::wstring target = folder + L"\\" + name, temp = target + L".pushfps-new";
    const std::wstring& source = s.x86 ? dll86 : dll64;
    if (!CopyFileW(source.c_str(), temp.c_str(), FALSE)) return false;
    if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {     // in use: the game is running
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}

}  // namespace pfn::launcher
