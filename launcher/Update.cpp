// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Update.h"

#include <bcrypt.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincrypt.h>
#include <winhttp.h>

#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "../src/core/Paths.h"
#include "../src/core/UpdateRules.h"
#include "Install.h"
#include "UpdateKey.h"

#ifndef PFN_VERSION_STRING
#define PFN_VERSION_STRING "0.0.0"
#endif
#define PFN_WIDE2(x) L##x
#define PFN_WIDE(x) PFN_WIDE2(x)
#define PFN_VERSION_STRING_W PFN_WIDE(PFN_VERSION_STRING)

namespace pfn::launcher {
namespace {

const wchar_t* kUninstallKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PushFPSNative";

std::wstring lower(std::wstring s) {
    for (wchar_t& c : s) c = wchar_t(towlower(c));
    return s;
}
bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p)) && p) out = p;
    if (p) CoTaskMemFree(p);
    return out;
}
std::wstring shortcutPath() {
    const std::wstring programs = knownFolder(FOLDERID_Programs);
    return programs.empty() ? std::wstring() : programs + L"\\PushFPS Native.lnk";
}

// ---- HTTPS through Windows (WinHTTP): GitHub's hosts only, redirects followed by hand and checked.
bool httpGet(const std::string& url, std::string& body, size_t maxBytes, std::string& why) {
    body.clear();
    HINTERNET session = WinHttpOpen(L"PushFPS-Native-Updater/" PFN_VERSION_STRING_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) session = WinHttpOpen(L"PushFPS-Native-Updater/" PFN_VERSION_STRING_W, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { why = "Windows' HTTPS could not start"; return false; }
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
    if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof protocols)) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof protocols);
    }
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 60000);
    std::wstring current = paths::widen(url);
    bool ok = false;
    for (int hop = 0; hop < 6 && !ok; ++hop) {
        URL_COMPONENTS u{};
        u.dwStructSize = sizeof u;
        wchar_t host[256] = {}, path[2048] = {}, extra[2048] = {};
        u.lpszHostName = host;
        u.dwHostNameLength = 255;
        u.lpszUrlPath = path;
        u.dwUrlPathLength = 2047;
        u.lpszExtraInfo = extra;
        u.dwExtraInfoLength = 2047;
        if (!WinHttpCrackUrl(current.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS || u.nPort != INTERNET_DEFAULT_HTTPS_PORT) {
            why = "an address that is not plain HTTPS was refused";
            break;
        }
        if (!update::allowedRedirectHost(paths::narrow(host))) {
            why = "an address outside GitHub was refused";
            break;
        }
        HINTERNET connect = WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
        HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", (std::wstring(path) + extra).c_str(), nullptr, WINHTTP_NO_REFERER,
                                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                    : nullptr;
        if (!request) {
            if (connect) WinHttpCloseHandle(connect);
            why = "GitHub could not be reached";
            break;
        }
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy);
        const wchar_t* headers = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
        DWORD status = 0, size = sizeof status;
        if (!WinHttpSendRequest(request, headers, DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(request, nullptr) ||
            !WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
            why = "GitHub could not be reached (no internet, or a firewall)";
        } else if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            wchar_t location[4096] = {};
            DWORD len = sizeof location;
            if (WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, location, &len, WINHTTP_NO_HEADER_INDEX)) current = location;
            else why = "a redirect without an address";
        } else if (status == 200) {
            char buf[65536];
            ok = true;
            for (;;) {
                DWORD got = 0;
                if (!WinHttpReadData(request, buf, sizeof buf, &got)) { ok = false; why = "the download broke off"; break; }
                if (got == 0) break;
                if (body.size() + got > maxBytes) { ok = false; why = "the download is larger than it can be"; break; }
                body.append(buf, got);
            }
        } else {
            why = "GitHub answered " + std::to_string(status);
        }
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        if (!ok && !why.empty()) break;
    }
    WinHttpCloseHandle(session);
    if (!ok && why.empty()) why = "too many redirects";
    return ok;
}

// SHA-256 through Windows (CNG).
bool hash256(const std::string& data, unsigned char out[32]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
            ok = BCryptHashData(h, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), ULONG(data.size()), 0) == 0 && BCryptFinishHash(h, out, 32, 0) == 0;
            BCryptDestroyHash(h);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return ok;
}

std::string sha256(const std::string& data) {
    unsigned char hash[32] = {};
    std::string out;
    if (!hash256(data, hash)) return out;
    static const char* hex = "0123456789abcdef";
    for (unsigned char c : hash) {
        out += hex[c >> 4];
        out += hex[c & 15];
    }
    return out;
}

// RSA-PSS (SHA-256, 32-byte salt) over `data` with the key in UpdateKey.h, checked by Windows (CNG).
bool signatureOk(const std::string& data, const std::string& signature) {
    if (signature.empty() || signature.size() > 1024) return false;
    DWORD derSize = 0;
    if (!CryptStringToBinaryA(kUpdatePublicKey, 0, CRYPT_STRING_BASE64HEADER, nullptr, &derSize, nullptr, nullptr) || !derSize) return false;
    std::vector<BYTE> der(derSize);
    if (!CryptStringToBinaryA(kUpdatePublicKey, 0, CRYPT_STRING_BASE64HEADER, der.data(), &derSize, nullptr, nullptr)) return false;
    CERT_PUBLIC_KEY_INFO* info = nullptr;
    DWORD infoSize = 0;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, der.data(), derSize, CRYPT_DECODE_ALLOC_FLAG, nullptr, &info, &infoSize) || !info) return false;
    BCRYPT_KEY_HANDLE key = nullptr;
    const bool rsa = std::strcmp(info->Algorithm.pszObjId, szOID_RSA_RSA) == 0;
    const BOOL imported = rsa && CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, info, 0, nullptr, &key);
    LocalFree(info);
    if (!imported || !key) return false;
    unsigned char hash[32] = {};
    bool ok = false;
    if (hash256(data, hash)) {
        BCRYPT_PSS_PADDING_INFO pss{BCRYPT_SHA256_ALGORITHM, 32};
        ok = BCryptVerifySignature(key, &pss, hash, sizeof hash, reinterpret_cast<PUCHAR>(const_cast<char*>(signature.data())), ULONG(signature.size()),
                                   BCRYPT_PAD_PSS) == 0;
    }
    BCryptDestroyKey(key);
    return ok;
}

bool writeAll(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    const bool ok = WriteFile(h, data.data(), DWORD(data.size()), &n, nullptr) && n == data.size() && FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}

std::wstring iniFile() { return paths::dataFolder() + L"\\update.ini"; }
std::string readIni() {
    std::string t;
    paths::readFile(iniFile(), t, 4096);
    return t;
}
long long iniValue(const std::string& t, const char* key, long long fallback) {
    const std::string k = std::string(key) + "=";
    const size_t p = t.find(k);
    if (p == std::string::npos || (p > 0 && t[p - 1] != '\n')) return fallback;
    return atoll(t.c_str() + p + k.size());
}
void writeIni(bool autoCheck, long long last) {
    paths::writeFileAtomically(iniFile(), "; PushFPS Native's update check\nAutoCheck=" + std::to_string(autoCheck ? 1 : 0) + "\nLastCheck=" + std::to_string(last) + "\n");
}

}  // namespace

// ---------------------------------------------------------------------------------------------
std::wstring appFolder() {
    wchar_t p[MAX_PATH * 2] = {};
    const DWORD n = GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
    std::wstring s(p, n);
    const size_t slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? s : s.substr(0, slash);
}

std::wstring installFolder() {
    const std::wstring programs = knownFolder(FOLDERID_UserProgramFiles);     // %LOCALAPPDATA%\Programs
    return programs.empty() ? std::wstring() : programs + L"\\PushFPS Native";
}

bool runningInstalled() {
    const std::wstring f = installFolder();
    return !f.empty() && lower(appFolder()) == lower(f);
}

bool managedByPushFps() {
    const std::wstring here = appFolder();
    if (exists(here + L"\\PUSHFPS-NATIVE-VERSION.txt")) return true;
    const size_t slash = here.find_last_of(L"\\/");
    const std::wstring parent = slash == std::wstring::npos ? here : here.substr(0, slash);
    return exists(parent + L"\\PushFPS.exe") || exists(parent + L"\\VeyraPushFPS.exe");
}

bool installApp(std::wstring& why, bool start) {
    const std::wstring from = appFolder(), to = installFolder();
    if (to.empty()) { why = L"the Programs folder was not found"; return false; }
    if (managedByPushFps()) { why = L"this copy belongs to PushFPS, which keeps it up to date"; return false; }
    if (lower(from) == lower(to)) { why = L"already installed"; return false; }
    SHCreateDirectoryExW(nullptr, to.c_str(), nullptr);
    const wchar_t* needed[] = {L"PushFPS Native.exe", L"pushfps-native-dxgi.dll", L"pushfps-native-x86.dll"};
    const wchar_t* extra[] = {L"README.md", L"LICENSE", L"THIRD_PARTY_NOTICES.md", L"SECURITY.md", L"READ-ME-FIRST.txt"};
    for (const wchar_t* f : needed) {
        const std::wstring src = from + L"\\" + f, dst = to + L"\\" + f;
        if (!exists(src)) { why = std::wstring(f) + L" is missing beside the app: unzip the whole download"; return false; }
        if (CopyFileW(src.c_str(), dst.c_str(), FALSE)) continue;
        // A copy already there may be running: it is moved aside (and removed at its next start).
        if (!MoveFileExW(dst.c_str(), (dst + L".old").c_str(), MOVEFILE_REPLACE_EXISTING) || !CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
            why = std::wstring(L"could not copy ") + f;
            return false;
        }
    }
    for (const wchar_t* f : extra)
        if (exists(from + L"\\" + f)) CopyFileW((from + L"\\" + f).c_str(), (to + L"\\" + f).c_str(), FALSE);
    const std::wstring exe = to + L"\\PushFPS Native.exe";
    // The Start menu shortcut (COM started here too: the command line runs before the window starts it).
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IShellLinkW* link = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) && link) {
        link->SetPath(exe.c_str());
        link->SetWorkingDirectory(to.c_str());
        link->SetDescription(L"PushFPS Native: frame generation, HDR, recording");
        IPersistFile* file = nullptr;
        const std::wstring lnk = shortcutPath();
        if (!lnk.empty() && SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file) {
            file->Save(lnk.c_str(), TRUE);
            file->Release();
        }
        link->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    // The entry in Windows' list of apps (for this user only).
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        auto text = [&](const wchar_t* name, const std::wstring& v) {
            RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), DWORD((v.size() + 1) * sizeof(wchar_t)));
        };
        auto number = [&](const wchar_t* name, DWORD v) { RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof v); };
        text(L"DisplayName", L"PushFPS Native");
        text(L"DisplayVersion", paths::widen(PFN_VERSION_STRING));
        text(L"Publisher", L"DosukaSOL");
        text(L"DisplayIcon", exe);
        text(L"InstallLocation", to);
        text(L"UninstallString", L"\"" + exe + L"\" --uninstall-app");
        text(L"URLInfoAbout", L"https://github.com/DosukaSOL/PushFPS-Native");
        number(L"NoModify", 1);
        number(L"NoRepair", 1);
        RegCloseKey(key);
    }
    if (!start) return true;
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe + L"\"";
    if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, to.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return true;
}

bool pushFpsKeepsNative() {
    const std::wstring programs = knownFolder(FOLDERID_UserProgramFiles);
    return !programs.empty() && exists(programs + L"\\PushFPS\\native\\PushFPS Native.exe");
}

bool uninstallApp(const std::vector<std::wstring>& games, std::wstring& why) {
    // The game list is shared with PushFPS's Native mode: while PushFPS still has its copy, the games keep
    // their file.
    const bool keepGames = pushFpsKeepsNative();
    for (const std::wstring& g : games) {
        if (keepGames) break;
        std::wstring message;
        remove(g, message);         // a game whose folder cannot be written keeps its file; the rest go on
    }
    const std::wstring lnk = shortcutPath();
    if (!lnk.empty()) DeleteFileW(lnk.c_str());
    RegDeleteKeyW(HKEY_CURRENT_USER, kUninstallKey);
    // The folder itself, once this app has closed, and only the installed folder by its exact name.
    const std::wstring folder = installFolder();
    if (!runningInstalled() || folder.size() < 24 || lower(folder).rfind(L"\\programs\\pushfps native") != folder.size() - 24) {
        why = L"removed from your games; this copy was not installed, so its folder is left as it is";
        return true;
    }
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring cmdExe = std::wstring(sys) + L"\\cmd.exe", pingExe = std::wstring(sys) + L"\\PING.EXE";
    // The folder's name reaches cmd through an environment variable: cmd expands it once, so nothing in the
    // path (a % or a & in a user name) is ever read as a command.
    std::wstring env;
    if (wchar_t* block = GetEnvironmentStringsW()) {
        for (const wchar_t* e = block; *e; e += wcslen(e) + 1)
            if (_wcsnicmp(e, L"PFN_REMOVE_FOLDER=", 18) != 0) env.append(e).push_back(L'\0');
        FreeEnvironmentStringsW(block);
    }
    env.append(L"PFN_REMOVE_FOLDER=" + folder).push_back(L'\0');
    env.push_back(L'\0');
    std::wstring cmd = L"\"" + cmdExe + L"\" /d /c \"\"" + pingExe + L"\" -n 3 127.0.0.1 >nul & rmdir /s /q \"%PFN_REMOVE_FOLDER%\"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(cmdExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, env.data(), sys, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return true;
}

bool signatureMatches(const std::wstring& path, const std::wstring& signature) {
    std::string data, sig;
    return paths::readFile(path, data, 256 * 1024) && paths::readFile(signature, sig, 4096) && signatureOk(data, sig);
}

void cleanUpAfterUpdate() {
    const std::wstring f = appFolder();
    for (const std::string& a : update::files()) DeleteFileW((f + L"\\" + paths::widen(update::installedName(a)) + L".old").c_str());
    const std::wstring staging = f + L"\\update";
    for (const std::string& a : update::files()) DeleteFileW((staging + L"\\" + paths::widen(a)).c_str());
    RemoveDirectoryW(staging.c_str());
}

// ---------------------------------------------------------------------------------------------
Updater::~Updater() {
    if (thread_.joinable()) thread_.join();
}

void Updater::check() {
    if (state_ == State::Checking || state_ == State::Installing) return;
    if (thread_.joinable()) thread_.join();
    state_ = State::Checking;
    thread_ = std::thread([this] { run(false); });
}

void Updater::install() {
    if (state_ == State::Checking || state_ == State::Installing) return;
    if (thread_.joinable()) thread_.join();
    state_ = State::Installing;
    thread_ = std::thread([this] { run(true); });
}

std::string Updater::version() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return version_;
}
std::string Updater::message() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return message_;
}
void Updater::set(State s, const std::string& message) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        message_ = message;
    }
    state_ = s;
}

void Updater::run(bool install) {
    // One update at a time, whichever copy of the app starts it.
    HANDLE once = install ? CreateMutexW(nullptr, FALSE, L"Local\\PushFPSNativeUpdate") : nullptr;
    if (once && WaitForSingleObject(once, 0) == WAIT_TIMEOUT) {
        CloseHandle(once);
        set(State::Failed, "another PushFPS Native window is updating");
        return;
    }
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string why, body;
    update::Release release;
    if (!httpGet(update::kLatestUrl, body, 4 * 1024 * 1024, why)) {
        set(State::Failed, why);
    } else if (!update::parseRelease(body, release)) {
        set(State::Failed, "GitHub's answer could not be read");
    } else {
        const update::Plan plan = update::plan(release, update::parseVersion(PFN_VERSION_STRING));
        {
            std::lock_guard<std::mutex> lock(mutex_);
            version_ = plan.version.ok ? update::text(plan.version) : std::string();
        }
        markChecked();
        if (!plan.ok) {
            if (plan.why == "up to date") set(State::UpToDate, "up to date");
            else if (plan.why == "the release is not signed") set(State::NotSigned, plan.why);
            else set(State::Failed, plan.why);
        } else if (!install) {
            set(State::Available, "");
        } else if (!runningInstalled() || managedByPushFps()) {
            set(State::Failed, "only an installed PushFPS Native updates itself");
        } else {
            set(State::Installing, "downloading");
            std::string sums, signature;
            if (!httpGet(plan.sumsUrl, sums, 256 * 1024, why) || !httpGet(plan.signatureUrl, signature, 4096, why)) {
                set(State::Failed, why);
            } else if (!signatureOk(sums, signature)) {
                set(State::Failed, "the update's signature does not match: nothing was installed");
            } else if (const std::string bad = update::checkSums(sums, plan.version); !bad.empty()) {
                set(State::Failed, bad);
            } else {
                // Every file is downloaded and checked before any is put in place.
                const std::wstring folder = appFolder(), staging = folder + L"\\update";
                CreateDirectoryW(staging.c_str(), nullptr);
                bool ok = true;
                for (const update::Asset& a : plan.files) {
                    std::string data;
                    if (!httpGet(a.url, data, 64 * 1024 * 1024, why)) { ok = false; break; }
                    if (sha256(data) != *update::sumFor(sums, a.name)) { ok = false; why = a.name + " does not match its signed checksum: nothing was installed"; break; }
                    if (!writeAll(staging + L"\\" + paths::widen(a.name), data)) { ok = false; why = "the update could not be written to the app's folder"; break; }
                }
                // Put in place: each old file moved aside (a running program can be renamed), the new one
                // moved in; any failure puts the old files back.
                struct Moved { std::wstring target; bool hadOld; };
                std::vector<Moved> moved;
                for (size_t k = 0; ok && k < plan.files.size(); ++k) {
                    const std::wstring target = folder + L"\\" + paths::widen(update::installedName(plan.files[k].name));
                    const std::wstring fresh = staging + L"\\" + paths::widen(plan.files[k].name);
                    const bool had = exists(target);
                    if (had && !MoveFileExW(target.c_str(), (target + L".old").c_str(), MOVEFILE_REPLACE_EXISTING)) { ok = false; why = "an old file could not be moved aside"; break; }
                    moved.push_back({target, had});
                    if (!MoveFileExW(fresh.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { ok = false; why = "a new file could not be put in place"; break; }
                }
                if (!ok) {
                    for (const Moved& m : moved) {
                        DeleteFileW(m.target.c_str());
                        if (m.hadOld) MoveFileExW((m.target + L".old").c_str(), m.target.c_str(), MOVEFILE_REPLACE_EXISTING);
                    }
                    set(State::Failed, why);
                } else {
                    HKEY key = nullptr;
                    if (RegOpenKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
                        const std::wstring v = paths::widen(update::text(plan.version));
                        RegSetValueExW(key, L"DisplayVersion", 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), DWORD((v.size() + 1) * sizeof(wchar_t)));
                        RegCloseKey(key);
                    }
                    restart_ = true;
                    set(State::Installed, "installed");
                }
            }
        }
    }
    if (SUCCEEDED(co)) CoUninitialize();
    if (once) {
        ReleaseMutex(once);
        CloseHandle(once);
    }
}

bool autoCheck() { return iniValue(readIni(), "AutoCheck", 1) != 0; }
void setAutoCheck(bool on) { writeIni(on, iniValue(readIni(), "LastCheck", 0)); }
bool checkDue() {
    const long long last = iniValue(readIni(), "LastCheck", 0), now = static_cast<long long>(std::time(nullptr));
    return autoCheck() && (now - last > 20 * 3600 || now < last);
}
void markChecked() { writeIni(autoCheck(), static_cast<long long>(std::time(nullptr))); }

}  // namespace pfn::launcher
