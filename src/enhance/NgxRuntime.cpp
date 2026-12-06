// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "NgxRuntime.h"

#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>

#include <cstdio>
#include <cstring>
#include <cwchar>

#include "../core/Log.h"
#include "../core/Paths.h"

#if defined(_M_X64) || defined(__x86_64__)

namespace pfn::enhance {
namespace {

// A GUID of PushFPS Native's own, by which the driver's core tells its users apart.
constexpr const char* kProjectId = "6f0b8a52-3c1e-4d7a-9b24-51c0e7f3a9d6";

bool exists(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
// A plain file: not a link to somewhere else.
bool plainFile(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}
std::wstring env(const wchar_t* name) {
    wchar_t buf[1024];
    const DWORD n = GetEnvironmentVariableW(name, buf, 1024);
    return n > 0 && n < 1024 ? std::wstring(buf, n) : std::wstring();
}
bool startsWithNoCase(const std::wstring& s, const std::wstring& prefix) {
    return s.size() >= prefix.size() && _wcsnicmp(s.c_str(), prefix.c_str(), prefix.size()) == 0;
}

// A file opened for reading in a way that keeps everyone else from writing to it, deleting it or renaming
// it (and so from renaming a folder above it) for as long as the handle is open.
HANDLE holdFile(const std::wstring& path) {
    return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// Whether a file carries a valid signature of NVIDIA's. `held`: the file, open (holdFile), so what is
// checked is what is loaded afterwards. Asked of Windows with nothing fetched from the network (no
// revocation lookups, certificates from the PC's own store only): PushFPS Native's DLL makes no network
// request, here either. The two libraries are loaded when asked, so the DLL does not depend on them in games
// that never use this.
bool signedByNvidia(const std::wstring& path, HANDLE held) {
    if (held == INVALID_HANDLE_VALUE) return false;
    HMODULE wt = LoadLibraryExW(L"wintrust.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE c32 = LoadLibraryExW(L"crypt32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!wt || !c32) return false;
    using VerifyFn = LONG(WINAPI*)(HWND, GUID*, LPVOID);
    using ProvDataFn = CRYPT_PROVIDER_DATA*(WINAPI*)(HANDLE);
    using SignerFn = CRYPT_PROVIDER_SGNR*(WINAPI*)(CRYPT_PROVIDER_DATA*, DWORD, BOOL, DWORD);
    using NameFn = DWORD(WINAPI*)(PCCERT_CONTEXT, DWORD, DWORD, void*, LPWSTR, DWORD);
    const auto verify = reinterpret_cast<VerifyFn>(GetProcAddress(wt, "WinVerifyTrust"));
    const auto provData = reinterpret_cast<ProvDataFn>(GetProcAddress(wt, "WTHelperProvDataFromStateData"));
    const auto signerOf = reinterpret_cast<SignerFn>(GetProcAddress(wt, "WTHelperGetProvSignerFromChain"));
    const auto nameOf = reinterpret_cast<NameFn>(GetProcAddress(c32, "CertGetNameStringW"));
    if (!verify || !provData || !signerOf || !nameOf) return false;
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof file;
    file.pcwszFilePath = path.c_str();
    file.hFile = held;
    WINTRUST_DATA data{};
    data.cbStruct = sizeof data;
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool nvidia = false;
    if (verify(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data) == ERROR_SUCCESS) {
        CRYPT_PROVIDER_DATA* prov = provData(data.hWVTStateData);
        CRYPT_PROVIDER_SGNR* signer = prov ? signerOf(prov, 0, FALSE, 0) : nullptr;
        if (signer && signer->csCertChain > 0 && signer->pasCertChain && signer->pasCertChain[0].pCert) {
            wchar_t name[256] = {};
            nameOf(signer->pasCertChain[0].pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name, 256);
            nvidia = std::wcsncmp(name, L"NVIDIA Corporation", 18) == 0;
        }
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    verify(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    return nvidia;
}

// Inside Windows' own folders, which only an administrator can write to (the driver store is one).
bool inWindowsFolder(const std::wstring& path) {
    wchar_t sys[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    std::wstring folder = path.substr(0, path.find_last_of(L'\\')), real;
    if (!paths::truePath(folder, real)) return false;
    // truePath gives \\?\C:\...; compare without that prefix.
    if (real.rfind(L"\\\\?\\", 0) == 0) real = real.substr(4);
    return startsWithNoCase(real + L"\\", std::wstring(sys, n) + L"\\");
}

// The driver's NGX core: the one already in this program if a game loaded it, else where the driver's
// registry entry says it is.
std::wstring corePath() {
    if (HMODULE m = GetModuleHandleW(L"_nvngx.dll")) {
        wchar_t buf[1024];
        const DWORD n = GetModuleFileNameW(m, buf, 1024);
        if (n > 0 && n < 1024) return std::wstring(buf, n);
    }
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"System\\CurrentControlSet\\Services\\nvlddmkm\\NGXCore", 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) return {};
    wchar_t value[1024] = {};
    DWORD bytes = sizeof value - sizeof(wchar_t), type = 0;
    const LONG r = RegQueryValueExW(key, L"NGXPath", nullptr, &type, reinterpret_cast<BYTE*>(value), &bytes);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || !value[0]) return {};
    std::wstring dir = value;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    return dir + L"\\_nvngx.dll";
}

ngx::Result ratioCallback(ngx::Parameter* p) {
    if (p) ngx::setF32(p, ngx::name::kScalingRatio, 1.0f);
    return ngx::kSuccess;
}

// ---- The model's file asks who called it -------------------------------------------------------------
// It takes the file name of the program part its caller is in and goes on only for the driver's own NGX
// core. PushFPS Native answers that one question, for its own part of the program only, with the core's
// name: the replacement below stands in the model file's own table of imported functions (nowhere else in
// the program) while the feature exists, and every other question goes to Windows untouched.
using NameFn = DWORD(WINAPI*)(HMODULE, LPWSTR, DWORD);
NameFn g_realName = nullptr;
HMODULE g_self = nullptr;
LONG g_inUse = 0;      // one user of the model at a time in a program
// The device the driver's core is started for (held for good in a real game: see NgxRuntime::stop).
SRWLOCK g_keptLock = SRWLOCK_INIT;
ID3D12Device* g_keptDevice = nullptr;

constexpr wchar_t kCoreName[] = L"nvngx.dll";
constexpr DWORD kCoreNameLength = 9;

DWORD WINAPI nameOfModule(HMODULE module, LPWSTR out, DWORD size) {
    if (module && module == g_self) {
        if (!out || size == 0) return 0;
        if (size <= kCoreNameLength) {      // as Windows answers a buffer too small
            for (DWORD i = 0; i + 1 < size; ++i) out[i] = kCoreName[i];
            out[size - 1] = 0;
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
            return size;
        }
        for (DWORD i = 0; i <= kCoreNameLength; ++i) out[i] = kCoreName[i];
        return kCoreNameLength;
    }
    return g_realName ? g_realName(module, out, size) : 0;
}

// Where a loaded file keeps the address of a function it imports by name from Windows' own libraries.
void** importSlot(HMODULE module, const char* function) {
    auto* base = reinterpret_cast<unsigned char*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        const char* dll = reinterpret_cast<const char*>(base + d->Name);
        if (_stricmp(dll, "kernel32.dll") != 0 && _strnicmp(dll, "api-ms-", 7) != 0 && _strnicmp(dll, "ext-ms-", 7) != 0) continue;
        if (!d->OriginalFirstThunk || !d->FirstThunk) continue;
        const auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (size_t i = 0; names[i].u1.AddressOfData; ++i) {
            if (IMAGE_SNAP_BY_ORDINAL(names[i].u1.Ordinal)) continue;
            const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(byName->Name), function) == 0) return reinterpret_cast<void**>(&slots[i].u1.Function);
        }
    }
    return nullptr;
}

bool writeSlot(void** slot, void* value) {
    DWORD old = 0, ignored = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof(void*), old, &ignored);
    return true;
}

// ---- Guarded calls -----------------------------------------------------------------------------------
// One small function a call: a function with __try may hold no object that needs destroying. `fault`:
// the exception's code, 0 for none.
#if defined(_MSC_VER)
#define PFN_GUARD(call)                                                  \
    ngx::Result result = ngx::kFail;                                     \
    fault = 0;                                                           \
    __try {                                                              \
        result = call;                                                   \
    } __except (fault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) { \
        result = ngx::kFail;                                             \
    }                                                                    \
    return result;
#else
#define PFN_GUARD(call) \
    fault = 0;          \
    return call;
#endif

__declspec(noinline) ngx::Result callCoreInit(ngx::CoreInit f, const wchar_t* data, ID3D12Device* device, const ngx::FeatureCommonInfo* info, const char* version,
                                              unsigned long& fault) {
    PFN_GUARD(f(kProjectId, ngx::kEngineCustom, version, data, device, ngx::kSdkVersion, info))
}
__declspec(noinline) ngx::Result callAllocate(ngx::CoreAllocate f, ngx::Parameter** out, unsigned long& fault) { PFN_GUARD(f(out)) }
__declspec(noinline) ngx::Result callDestroy(ngx::CoreDestroy f, ngx::Parameter* p, unsigned long& fault) { PFN_GUARD(f(p)) }
__declspec(noinline) ngx::Result callCoreShutdown(ngx::CoreShutdown f, ID3D12Device* device, unsigned long& fault) { PFN_GUARD(f(device)) }
__declspec(noinline) ngx::Result callModelInit(ngx::ModelInit f, const wchar_t* data, ID3D12Device* device, unsigned long& fault) {
    PFN_GUARD(f(ngx::kModelAppId, data, device, ngx::kSdkVersion, nullptr))
}
__declspec(noinline) ngx::Result callCreate(ngx::ModelCreate f, ID3D12GraphicsCommandList* list, ngx::Parameter* p, ngx::Handle** out, unsigned long& fault) {
    PFN_GUARD(f(list, ngx::kFeatureEnhance, p, out))
}
__declspec(noinline) ngx::Result callEvaluate(ngx::ModelEvaluate f, ID3D12GraphicsCommandList* list, const ngx::Handle* h, const ngx::Parameter* p, unsigned long& fault) {
    PFN_GUARD(f(list, h, p, nullptr))
}
__declspec(noinline) ngx::Result callRelease(ngx::ModelRelease f, ngx::Handle* h, unsigned long& fault) { PFN_GUARD(f(h)) }
__declspec(noinline) ngx::Result callModelShutdown(ngx::ModelShutdown f, ID3D12Device* device, unsigned long& fault) { PFN_GUARD(f(device)) }

// Writing into the parameter block is a call into NVIDIA's code as well.
struct CreateValues {
    unsigned w, h;
    int preset;
};
__declspec(noinline) bool fillCreate(ngx::Parameter* p, const CreateValues& v, unsigned long& fault) {
    using namespace ngx;
    bool written = false;
    fault = 0;
#if defined(_MSC_VER)
    __try {
#endif
        setU32(p, name::kWidth, v.w);
        setU32(p, name::kHeight, v.h);
        setU32(p, name::kInputWidth, v.w);
        setU32(p, name::kInputHeight, v.h);
        setU32(p, name::kOutputWidth, v.w);
        setU32(p, name::kOutputHeight, v.h);
        setU32(p, name::kOutputDotWidth, v.w);
        setU32(p, name::kOutputDotHeight, v.h);
        setU32(p, name::kUpscaling, 0);
        setF32(p, name::kScale, 1.0f);
        setF32(p, name::kScalingRatio, 1.0f);
        setPointer(p, name::kRatioCallback, reinterpret_cast<void*>(&ratioCallback));
        setI32(p, name::kRenderPreset, v.preset);
        setU32(p, name::kStdWidth, v.w);
        setU32(p, name::kStdHeight, v.h);
        setI32(p, name::kPerfQuality, 1);
        setU32(p, name::kCreationNodeMask, 1);
        setU32(p, name::kVisibilityNodeMask, 1);
        written = true;
#if defined(_MSC_VER)
    } __except (fault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        written = false;
    }
#endif
    return written;
}
__declspec(noinline) bool fillFrame(ngx::Parameter* p, const NgxRuntime::Frame& f, unsigned long& fault) {
    using namespace ngx;
    bool written = false;
    fault = 0;
#if defined(_MSC_VER)
    __try {
#endif
        setTexture(p, name::kColor, f.color);
        setTexture(p, name::kOutput, f.output);
        setTexture(p, name::kMotion, f.motion);
        setTexture(p, name::kDepth, f.depth);
        setU32(p, name::kColorW, f.w);
        setU32(p, name::kColorH, f.h);
        setU32(p, name::kOutputW, f.w);
        setU32(p, name::kOutputH, f.h);
        setU32(p, name::kMotionW, f.w);
        setU32(p, name::kMotionH, f.h);
        setU32(p, name::kDepthW, f.w);
        setU32(p, name::kDepthH, f.h);
        setF32(p, name::kMotionScaleX, 1.0f);
        setF32(p, name::kMotionScaleY, 1.0f);
        setI32(p, name::kDepthInverted, 1);
        setI32(p, name::kIndicatorInvertX, 0);
        setI32(p, name::kIndicatorInvertY, 0);
        setI32(p, name::kEnabled, 1);
        setI32(p, name::kReset, f.reset ? 1 : 0);
        setI32(p, name::kStyle, 0);
        setF32(p, name::kIntensity, 1.0f);
        setF32(p, name::kTone, f.tone);
        setF32(p, name::kStructure, f.structure);
        setF32(p, name::kSkin, -1.0f);
        setI32(p, name::kAutoMask, 0);
        setI32(p, name::kUiCorrection, 0);
        written = true;
#if defined(_MSC_VER)
    } __except (fault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        written = false;
    }
#endif
    return written;
}

std::string code(const char* step, ngx::Result r, unsigned long fault) {
    char t[160];
    if (fault) std::snprintf(t, sizeof t, "%s: stopped by exception 0x%08lx inside NVIDIA's file", step, fault);
    else std::snprintf(t, sizeof t, "%s: answered 0x%08x", step, r);
    return t;
}

}  // namespace

void RuntimeFiles::letGo() {
    if (coreHeld != INVALID_HANDLE_VALUE) CloseHandle(coreHeld);
    if (modelHeld != INVALID_HANDLE_VALUE) CloseHandle(modelHeld);
    coreHeld = modelHeld = INVALID_HANDLE_VALUE;
}

bool elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return true;       // not known: taken for elevated
    TOKEN_ELEVATION e{};
    DWORD size = 0;
    const bool known = GetTokenInformation(token, TokenElevation, &e, sizeof e, &size) != 0;
    CloseHandle(token);
    return !known || e.TokenIsElevated != 0;
}

std::wstring pushFpsFolder() {
    auto holdsPushFps = [](std::wstring dir) {
        while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/' || dir.back() == L'\r' || dir.back() == L'\n' || dir.back() == L' ')) dir.pop_back();
        return !dir.empty() && exists(dir + L"\\PushFPS.exe") ? dir : std::wstring();
    };
    // Where PushFPS Native's app found it: the app writes this when it runs from PushFPS's own folder (the
    // copy PushFPS installs), so a PushFPS installed somewhere else is found too.
    std::string text;
    if (paths::readFile(paths::dataFolder() + L"\\pushfps-folder.txt", text, 4096)) {
        const std::wstring dir = holdsPushFps(paths::widen(text.substr(0, text.find('\n'))));
        if (!dir.empty()) return dir;
    }
    const std::wstring local = env(L"LOCALAPPDATA");
    return local.empty() ? std::wstring() : holdsPushFps(local + L"\\Programs\\PushFPS");
}

Why findFiles(unsigned vendorId, const wchar_t* adapterDescription, RuntimeFiles& out, std::string& detail) {
    out.letGo();
    out.coreDll.clear();
    out.modelDir.clear();
    out.kind = Runtime::None;
    out.test = false;
    const wchar_t* file = L"\\nvngx_dlssnr.dll";
    // The build's stand-ins for the two files: in test mode, and only in the build's own test games (their
    // names): no setting of the environment makes a real game load a file from a folder it names.
    const std::wstring test = env(L"PUSHFPS_NATIVE_TEST_DIR").empty() ? std::wstring() : env(L"PUSHFPS_NATIVE_TEST_ENHANCE");
    if (!test.empty() && startsWithNoCase(paths::gameExeName(), L"TestGame")) {
        out.test = true;
        out.kind = Runtime::CrossGeneration;
        out.coreDll = test + L"\\_nvngx.dll";
        out.modelDir = test;
        detail = "test stand-ins in " + paths::narrow(test);
        return exists(out.coreDll) && exists(test + file) ? Why::Ok : Why::NoFile;
    }
    const int generation = rtxGeneration(vendorId, adapterDescription);
    if (!generation) {
        detail = "the game's graphics card is not an NVIDIA RTX 20, 30, 40 or 50";
        return Why::NoCard;
    }
    const std::wstring push = pushFpsFolder();
    if (push.empty()) {
        detail = "no installed PushFPS found";
        return Why::NoPushFps;
    }
    const std::wstring base = push + L"\\runtime\\experimental\\";
    const std::wstring original = base + L"nr-original", cross = base + L"nr-ampere";
    bool haveOriginal = plainFile(original + file);
    const bool haveCross = plainFile(cross + file);
    bool unsignedOriginal = false;
    // NVIDIA's original is taken only with NVIDIA's signature on it (asked only where it would be used), and
    // stays held from this check until it is loaded.
    if (generation == 50 && haveOriginal) {
        out.modelHeld = holdFile(original + file);
        if (!signedByNvidia(original + file, out.modelHeld)) {
            unsignedOriginal = true;
            haveOriginal = false;
            CloseHandle(out.modelHeld);
            out.modelHeld = INVALID_HANDLE_VALUE;
        }
    }
    out.kind = chooseRuntime(generation, haveOriginal, haveCross);
    detail = "PushFPS in " + paths::narrow(push) + ", RTX " + std::to_string(generation) + ": original " +
             (unsignedOriginal ? "there without NVIDIA's signature" : haveOriginal ? "there" : "not there") + ", cross-generation copy " + (haveCross ? "there" : "not there");
    if (out.kind == Runtime::None) return unsignedOriginal ? Why::NotNvidias : Why::NoFile;
    if (out.kind == Runtime::CrossGeneration && elevated()) {
        // The copy carries no signature, and PushFPS's folder can be written without administrator rights:
        // a file from there is not loaded into a program that has them.
        detail += "; this game runs with administrator rights, where only files signed by NVIDIA are loaded";
        out.kind = Runtime::None;
        return Why::NeedsSigned;
    }
    out.modelDir = out.kind == Runtime::Original ? original : cross;
    out.coreDll = corePath();
    if (out.coreDll.empty() || !plainFile(out.coreDll)) {
        detail += "; the driver's NGX core was not found";
        return Why::NoCore;
    }
    // The core is NVIDIA's by its signature (then held until it is loaded), or by sitting where only an
    // administrator can put a file.
    if (!inWindowsFolder(out.coreDll)) {
        out.coreHeld = holdFile(out.coreDll);
        if (!signedByNvidia(out.coreDll, out.coreHeld)) {
            detail += "; the driver's NGX core at " + paths::narrow(out.coreDll) + " is neither signed by NVIDIA nor in Windows' own folders";
            return Why::NoCore;
        }
    }
    return Why::Ok;
}

Microsoft::WRL::ComPtr<ID3D12Device> NgxRuntime::keptDevice(const LUID& luid) {
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    AcquireSRWLockExclusive(&g_keptLock);
    if (g_keptDevice) {
        const LUID on = g_keptDevice->GetAdapterLuid();
        if (on.LowPart == luid.LowPart && on.HighPart == luid.HighPart && SUCCEEDED(g_keptDevice->GetDeviceRemovedReason())) device = g_keptDevice;
    }
    ReleaseSRWLockExclusive(&g_keptLock);
    return device;
}

bool NgxRuntime::shim(std::string& why) {
    if (nameSlot_) return true;
    if (!g_self) GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&nameOfModule), &g_self);
    void** slot = importSlot(model_, "GetModuleFileNameW");
    if (!g_self || !slot || !*slot) {
        why = "the model's file does not ask for its caller the way this version knows";
        return false;
    }
    if (*slot != reinterpret_cast<void*>(&nameOfModule)) {
        nameOriginal_ = *slot;
        g_realName = reinterpret_cast<NameFn>(nameOriginal_);
        if (!writeSlot(slot, reinterpret_cast<void*>(&nameOfModule))) {
            why = "the model's file could not be prepared";
            return false;
        }
    }
    nameSlot_ = slot;
    return true;
}

void NgxRuntime::unshim() {
    if (nameSlot_ && nameOriginal_) writeSlot(nameSlot_, nameOriginal_);
    nameSlot_ = nullptr;
    nameOriginal_ = nullptr;
}

bool NgxRuntime::start(ID3D12Device* device, RuntimeFiles& files, std::string& why) {
    if (InterlockedCompareExchange(&g_inUse, 1, 0) != 0) {
        why = "AI picture enhancement is already running for another picture of this game";
        return false;
    }
    device_ = device;
    unsigned long fault = 0;
    if (!files.test) {
        // The model's file lets go of NVIDIA's driver library when it is done; kept loaded by PushFPS
        // Native, that never unloads the driver's part under the game.
        wchar_t sys[MAX_PATH];
        const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
        HMODULE nvapi = n && n < MAX_PATH ? LoadLibraryExW((std::wstring(sys, n) + L"\\nvapi64.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) : nullptr;
        HMODULE pinned = nullptr;
        if (!nvapi || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(nvapi), &pinned)) {
            why = "NVIDIA's driver library (nvapi64.dll) could not be loaded";
            return false;
        }
    }
    const std::wstring modelFile = files.modelDir + L"\\nvngx_dlssnr.dll";
    {
        std::string sha;
        if (!files.test && paths::sha256File(modelFile, sha)) PFN_LOG("enhance: the model's file %s, SHA-256 %s", paths::narrow(modelFile).c_str(), sha.c_str());
    }
    // Both files stay loaded until the game ends: unloading NVIDIA's code under a running game is a risk
    // with nothing to gain. (Loaded by their full paths, with only their own folder and System32 searched.)
    core_ = LoadLibraryExW(files.coreDll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!core_) {
        why = "the driver's NGX core could not be loaded (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    coreInit_ = reinterpret_cast<ngx::CoreInit>(GetProcAddress(core_, "NVSDK_NGX_D3D12_Init_ProjectID"));
    coreAllocate_ = reinterpret_cast<ngx::CoreAllocate>(GetProcAddress(core_, "NVSDK_NGX_D3D12_AllocateParameters"));
    coreDestroy_ = reinterpret_cast<ngx::CoreDestroy>(GetProcAddress(core_, "NVSDK_NGX_D3D12_DestroyParameters"));
    coreShutdown_ = reinterpret_cast<ngx::CoreShutdown>(GetProcAddress(core_, "NVSDK_NGX_D3D12_Shutdown1"));
    if (!coreInit_ || !coreAllocate_ || !coreDestroy_ || !coreShutdown_) {
        why = "the driver's NGX core lacks a function this needs (an older driver?)";
        return false;
    }
    model_ = LoadLibraryExW(modelFile.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!model_) {
        why = "the model's file could not be loaded (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    modelInit_ = reinterpret_cast<ngx::ModelInit>(GetProcAddress(model_, "NVSDK_NGX_D3D12_Init_Ext"));
    modelCreate_ = reinterpret_cast<ngx::ModelCreate>(GetProcAddress(model_, "NVSDK_NGX_D3D12_CreateFeature"));
    modelEvaluate_ = reinterpret_cast<ngx::ModelEvaluate>(GetProcAddress(model_, "NVSDK_NGX_D3D12_EvaluateFeature"));
    modelRelease_ = reinterpret_cast<ngx::ModelRelease>(GetProcAddress(model_, "NVSDK_NGX_D3D12_ReleaseFeature"));
    modelShutdown_ = reinterpret_cast<ngx::ModelShutdown>(GetProcAddress(model_, "NVSDK_NGX_D3D12_Shutdown1"));
    files.letGo();          // both are loaded: Windows itself keeps a loaded file from being changed
    if (!modelInit_ || !modelCreate_ || !modelEvaluate_ || !modelRelease_ || !modelShutdown_) {
        why = "the model's file lacks a function this needs";
        return false;
    }
    if (!shim(why)) return false;

    const std::wstring data = paths::dataFolder() + L"\\ngx";
    CreateDirectoryW(data.c_str(), nullptr);
    const wchar_t* searched[] = {files.modelDir.c_str()};
    ngx::FeatureCommonInfo info{};
    info.paths.path = searched;
    info.paths.length = 1;
    test_ = files.test;
    AcquireSRWLockExclusive(&g_keptLock);
    const bool startedBefore = g_keptDevice == device;
    ReleaseSRWLockExclusive(&g_keptLock);
    ngx::Result r = ngx::kSuccess;
    if (startedBefore) {
        PFN_LOG("enhance: the driver's core is already started for this game");
    } else {
        r = callCoreInit(coreInit_, data.c_str(), device, &info, PFN_VERSION_STRING, fault);
        PFN_LOG("enhance: %s", code("the driver's core started", r, fault).c_str());
        if (!ngx::ok(r)) {
            why = code("starting the driver's NGX core", r, fault);
            return false;
        }
        // Started for this device: the device is kept (a device that was kept before and is not this one has
        // stopped working; it is left as it is).
        device->AddRef();
        AcquireSRWLockExclusive(&g_keptLock);
        g_keptDevice = device;
        ReleaseSRWLockExclusive(&g_keptLock);
    }
    coreStarted_ = true;
    r = callModelInit(modelInit_, files.modelDir.c_str(), device, fault);
    PFN_LOG("enhance: %s", code("the model started", r, fault).c_str());
    if (!ngx::ok(r)) {
        why = code("starting the model", r, fault);
        if (r == ngx::kFailPlatform) why += " (it did not accept its caller)";
        return false;
    }
    modelStarted_ = true;
    r = callAllocate(coreAllocate_, &params_, fault);
    if (!ngx::ok(r) || !params_) {
        params_ = nullptr;
        why = code("getting the parameter block", r, fault);
        return false;
    }
    return true;
}

bool NgxRuntime::create(ID3D12GraphicsCommandList* list, unsigned w, unsigned h, int renderPreset, std::string& why) {
    if (!params_ || !modelCreate_) {
        why = "not started";
        return false;
    }
    releaseFeature();
    unsigned long fault = 0;
    if (!fillCreate(params_, CreateValues{w, h, renderPreset}, fault)) {
        why = code("writing the feature's parameters", 0, fault);
        return false;
    }
    ngx::Handle* made = nullptr;
    const ngx::Result r = callCreate(modelCreate_, list, params_, &made, fault);
    PFN_LOG("enhance: %s (%ux%u, model %d)", code("the feature was made", r, fault).c_str(), w, h, renderPreset);
    if (!ngx::ok(r) || !made) {
        why = code("making the feature", r, fault);
        return false;
    }
    feature_ = made;
    return true;
}

bool NgxRuntime::evaluate(ID3D12GraphicsCommandList* list, const Frame& f, std::string& why) {
    if (!feature_) {
        why = "no feature";
        return false;
    }
    unsigned long fault = 0;
    if (!fillFrame(params_, f, fault)) {
        why = code("writing a frame's parameters", 0, fault);
        return false;
    }
    const ngx::Result r = callEvaluate(modelEvaluate_, list, feature_, params_, fault);
    if (!ngx::ok(r)) {
        why = code("the model's work on a frame", r, fault);
        return false;
    }
    return true;
}

void NgxRuntime::releaseFeature() {
    if (!feature_) return;
    unsigned long fault = 0;
    const ngx::Result r = callRelease(modelRelease_, feature_, fault);
    if (!ngx::ok(r)) PFN_LOG("enhance: %s", code("releasing the feature", r, fault).c_str());
    feature_ = nullptr;
}

void NgxRuntime::stop() {
    if (!device_) return;
    unsigned long fault = 0;
    releaseFeature();
    if (modelStarted_) {
        const ngx::Result r = callModelShutdown(modelShutdown_, device_, fault);
        if (!ngx::ok(r)) PFN_LOG("enhance: %s", code("stopping the model", r, fault).c_str());
        modelStarted_ = false;
    }
    unshim();
    if (params_) {
        callDestroy(coreDestroy_, params_, fault);
        params_ = nullptr;
    }
    if (coreStarted_) {
        if (test_) {
            const ngx::Result r = callCoreShutdown(coreShutdown_, device_, fault);
            if (!ngx::ok(r)) PFN_LOG("enhance: %s", code("stopping the driver's core", r, fault).c_str());
            AcquireSRWLockExclusive(&g_keptLock);
            if (g_keptDevice == device_) {
                g_keptDevice->Release();
                g_keptDevice = nullptr;
            }
            ReleaseSRWLockExclusive(&g_keptLock);
        } else {
            // In a real game the driver's core is never stopped by PushFPS Native. It is the graphics
            // driver's own part, and a game with DLSS of its own uses the very same one in this program:
            // the one time this was run on a real card (a game with DLSS of its own, 6 December 2026), stopping it
            // ended in a fault inside NVIDIA's file as the game closed. What is PushFPS Native's own has
            // been given back above (the feature, the model, the parameter block); the core stays started
            // for the device, which is kept and used again if the picture is set up anew.
            PFN_LOG("enhance: the model stopped; the driver's core is left as it is (the game may use it too)");
        }
        coreStarted_ = false;
    }
    device_ = nullptr;
    InterlockedExchange(&g_inUse, 0);
}

}  // namespace pfn::enhance

#endif
