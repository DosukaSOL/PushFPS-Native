// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A stand-in for the model's file (nvngx_dlssnr.dll), for the build's tests only. It is no model: its
// "answer" is FakeModel.h's, worked out on the graphics card by a real Direct3D 12 compute pass recorded
// into the caller's command list, the way the real file records its own. What it does keep of the real
// file is its interface and its strictness:
//
//   - every call is refused unless its caller's file name says "nvngx.dll" (asked of Windows through this
//     file's own import of GetModuleFileNameW, as the real file asks);
//   - it starts for one application number only;
//   - every parameter is read with the type the real file takes it as, and a missing or mistyped one, a
//     texture of the wrong size, format or kind, fails the call;
//   - the feature number, the sizes and the callback are checked when the feature is made.
//
// Faults for the tests, from PUSHFPS_NATIVE_TEST_ENHANCE_FAULT: "create" (making the feature fails),
// "evaluate@N" (the Nth frame fails), "crash@N" (the Nth frame faults inside this file), "hang@N" (the Nth
// frame never comes back), "slow@N" (the Nth frame takes two seconds). What it was asked goes to
// fake-ngx.log in PUSHFPS_NATIVE_TEST_DIR, and the motion it was handed with each of its first four frames
// to enh_modelmotion_NNNN there (read back from the graphics card, for tests/integration/CheckEnhance.cpp).
#include <windows.h>

#include <d3d12.h>
#include <intrin.h>
#include <wrl/client.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <utility>
#include <cwchar>
#include <cwctype>
#include <initializer_list>
#include <mutex>
#include <string>
#include <vector>

#include "../../src/enhance/NgxAbi.h"
#include "fake_model_cs.h"

using namespace pfn::ngx;
using Microsoft::WRL::ComPtr;

namespace pfn::ngx {
// A feature of this stand-in's.
struct Handle {
    unsigned w = 0, h = 0;
    int preset = 0;
    ComPtr<ID3D12DescriptorHeap> heap;
    // The motion handed over with a frame, copied to where the processor can read it; written to a file
    // once that frame's work is done (at the next frame, or when the feature is given back).
    ComPtr<ID3D12Resource> motionRead;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT motionAt{};
    UINT64 motionBytes = 0;     // the buffer's size (its last row is as long as the picture's, not as the pitch)
    int motionOf = 0;           // the frame whose motion waits in the buffer (0: none)
};
}  // namespace pfn::ngx

namespace {

std::mutex g_mutex;
ComPtr<ID3D12Device> g_device;
ComPtr<ID3D12RootSignature> g_root;
ComPtr<ID3D12PipelineState> g_pipeline;
int g_features = 0;
int g_evaluations = 0;

void note(const char* format, ...) {
    wchar_t dir[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_DIR", dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    CreateDirectoryW(dir, nullptr);
    char line[512];
    va_list args;
    va_start(args, format);
    const int len = vsnprintf(line, sizeof line - 2, format, args);
    va_end(args);
    if (len <= 0) return;
    line[len] = '\n';
    HANDLE f = CreateFileW((std::wstring(dir, n) + L"\\fake-ngx.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(f, line, DWORD(len + 1), &written, nullptr);
    CloseHandle(f);
}

// The real file's rule: the part of the program the call came from must be the driver's NGX core, by its
// file name.
bool callerIsCore(void* returnAddress, const char* call) {
    HMODULE module = nullptr;
    wchar_t path[1024] = {};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(returnAddress), &module) ||
        !GetModuleFileNameW(module, path, 1024)) {
        note("refused %s: the caller's file could not be named", call);
        return false;
    }
    for (wchar_t* p = path; *p; ++p) *p = wchar_t(towlower(*p));
    if (wcsstr(path, L"nvngx.dll")) return true;
    note("refused %s: the caller is not nvngx.dll", call);
    return false;
}

// The fault asked for at count `n` of `kind`, e.g. "evaluate@3,hang@9".
bool fault(const char* kind, int n) {
    char all[256] = {};
    const DWORD len = GetEnvironmentVariableA("PUSHFPS_NATIVE_TEST_ENHANCE_FAULT", all, sizeof all);
    if (!len || len >= sizeof all) return false;
    char want[48];
    if (n < 0) snprintf(want, sizeof want, ",%s,", kind);
    else snprintf(want, sizeof want, ",%s@%d,", kind, n);
    return (std::string(",") + all + ",").find(want) != std::string::npos;
}

bool u32(const Parameter* p, const char* name, unsigned& out) {
    if (ok(p->Get(name, &out))) return true;
    note("parameter %s: missing, or not written as an unsigned number", name);
    return false;
}
bool i32(const Parameter* p, const char* name, int& out) {
    if (ok(p->Get(name, &out))) return true;
    note("parameter %s: missing, or not written as a signed number", name);
    return false;
}
bool f32(const Parameter* p, const char* name, float& out) {
    if (ok(p->Get(name, &out))) return true;
    note("parameter %s: missing, or not written as a float", name);
    return false;
}
bool texture(const Parameter* p, const char* name, ID3D12Resource*& out) {
    out = nullptr;
    if (ok(p->Get(name, &out)) && out) return true;
    note("parameter %s: missing, or not written as a Direct3D 12 resource", name);
    return false;
}
// A texture of the feature's size, of this format, with these flags.
bool suits(ID3D12Resource* r, const char* name, const Handle* h, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS needs) {
    const D3D12_RESOURCE_DESC d = r->GetDesc();
    if (d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && d.Width == h->w && d.Height == h->h && d.Format == format && (d.Flags & needs) == needs &&
        d.SampleDesc.Count == 1)
        return true;
    note("texture %s: %llux%u format %u flags 0x%x does not suit a feature of %ux%u", name, static_cast<unsigned long long>(d.Width), d.Height, unsigned(d.Format),
         unsigned(d.Flags), h->w, h->h);
    return false;
}

bool makePipeline(ID3D12Device* device) {
    D3D12_DESCRIPTOR_RANGE ranges[2]{};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = 1;
    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[1].NumDescriptors = 1;
    D3D12_ROOT_PARAMETER parameters[3]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.Num32BitValues = 4;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable.NumDescriptorRanges = 1;
    parameters[1].DescriptorTable.pDescriptorRanges = &ranges[0];
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[2].DescriptorTable.NumDescriptorRanges = 1;
    parameters[2].DescriptorTable.pDescriptorRanges = &ranges[1];
    D3D12_ROOT_SIGNATURE_DESC rd{};
    rd.NumParameters = 3;
    rd.pParameters = parameters;
    ComPtr<ID3DBlob> blob, errors;
    if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors)) ||
        FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&g_root))))
        return false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = g_root.Get();
    pd.CS.pShaderBytecode = g_fake_model;
    pd.CS.BytecodeLength = sizeof g_fake_model;
    return SUCCEEDED(device->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g_pipeline)));
}

}  // namespace

extern "C" {

__declspec(dllexport) __declspec(noinline) Result NVSDK_NGX_D3D12_Init_Ext(unsigned long long appId, const wchar_t* dataPath, ID3D12Device* device, int sdkVersion,
                                                                           const void*) {
    if (!callerIsCore(_ReturnAddress(), "Init_Ext")) return kFailPlatform;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (appId != kModelAppId || !dataPath || !device || sdkVersion != kSdkVersion) {
        note("Init_Ext: refused (application 0x%llx, interface 0x%x)", appId, sdkVersion);
        return kFailInvalidParameter;
    }
    if (g_device) return kFail;          // started twice
    if (!makePipeline(device)) return kFailUnableToInitialize;
    g_device = device;
    g_evaluations = 0;
    note("Init_Ext: started");
    return kSuccess;
}

// The motion read back for frame `motionOf`, as a file.
static void writeMotion(Handle* h) {
    if (!h || !h->motionOf || !h->motionRead) return;
    const int frame = h->motionOf;
    h->motionOf = 0;
    wchar_t dir[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_DIR", dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    const D3D12_RANGE whole{0, SIZE_T(h->motionBytes)}, none{0, 0};
    void* at = nullptr;
    if (FAILED(h->motionRead->Map(0, &whole, &at)) || !at) return;
    std::vector<unsigned char> px(size_t(h->w) * h->h * 4);
    for (unsigned y = 0; y < h->h; ++y) memcpy(px.data() + size_t(y) * h->w * 4, static_cast<unsigned char*>(at) + size_t(y) * h->motionAt.Footprint.RowPitch, size_t(h->w) * 4);
    h->motionRead->Unmap(0, &none);
    wchar_t name[96];
    swprintf(name, 96, L"\\enh_modelmotion_%04d_%ux%u_fmt34.raw", frame, h->w, h->h);
    const std::wstring path = std::wstring(dir, n) + name, part = path + L".part";
    HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    const bool good = WriteFile(f, px.data(), DWORD(px.size()), &written, nullptr) && written == px.size();
    CloseHandle(f);
    if (!good || !MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(part.c_str());
}

__declspec(dllexport) __declspec(noinline) Result NVSDK_NGX_D3D12_CreateFeature(ID3D12GraphicsCommandList* list, int feature, Parameter* p, Handle** out) {
    if (!callerIsCore(_ReturnAddress(), "CreateFeature")) return kFailPlatform;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_device) return kFailNotInitialized;
    if (!list || feature != kFeatureEnhance || !p || !out) return kFailInvalidParameter;
    if (fault("create", -1)) {
        note("CreateFeature: failing as the test asked");
        return kFailUnableToInitialize;
    }
    unsigned w = 0, h = 0, v = 0, upscaling = 1, nodes = 0;
    int preset = -1, quality = -1;
    float scale = 0, ratio = 0;
    void* callback = nullptr;
    bool good = u32(p, name::kWidth, w) && u32(p, name::kHeight, h);
    for (const char* n : {name::kInputWidth, name::kOutputWidth, name::kOutputDotWidth, name::kStdWidth}) good = good && u32(p, n, v) && v == w;
    for (const char* n : {name::kInputHeight, name::kOutputHeight, name::kOutputDotHeight, name::kStdHeight}) good = good && u32(p, n, v) && v == h;
    good = good && u32(p, name::kUpscaling, upscaling) && upscaling == 0 && f32(p, name::kScale, scale) && scale == 1.0f && i32(p, name::kRenderPreset, preset) &&
           i32(p, name::kPerfQuality, quality) && u32(p, name::kCreationNodeMask, nodes) && nodes == 1 && u32(p, name::kVisibilityNodeMask, nodes) && nodes == 1;
    if (good && !ok(p->Get(name::kRatioCallback, &callback))) {
        note("parameter %s: missing, or not written as a pointer", name::kRatioCallback);
        good = false;
    }
    if (!good || !callback || w < 64 || h < 64 || (w & 1) || (h & 1) || preset < 0 || preset > 2) {
        note("CreateFeature: refused (%ux%u, model %d)", w, h, preset);
        return kFailInvalidParameter;
    }
    // The real file asks the caller's function how its output relates to its input in size.
    p->Set(name::kScalingRatio, 0.0f);
    if (!ok(reinterpret_cast<RatioCallback>(callback)(p)) || !f32(p, name::kScalingRatio, ratio) || ratio != 1.0f) {
        note("CreateFeature: the size callback did not answer 1");
        return kFailInvalidParameter;
    }
    auto* made = new Handle();
    made->w = w;
    made->h = h;
    made->preset = preset;
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 2;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g_device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&made->heap)))) {
        delete made;
        return kFailUnableToInitialize;
    }
    {
        // Where the motion of a frame is copied for the processor to read (missing: it is simply not written).
        D3D12_RESOURCE_DESC md{};
        md.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        md.Width = w;
        md.Height = h;
        md.DepthOrArraySize = 1;
        md.MipLevels = 1;
        md.Format = DXGI_FORMAT_R16G16_FLOAT;
        md.SampleDesc.Count = 1;
        UINT64 total = 0;
        g_device->GetCopyableFootprints(&md, 0, 1, 0, &made->motionAt, nullptr, nullptr, &total);
        D3D12_HEAP_PROPERTIES rh{};
        rh.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = total;
        rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
        rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        made->motionBytes = total;
        if (!total || FAILED(g_device->CreateCommittedResource(&rh, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&made->motionRead))))
            made->motionRead.Reset();
    }
    ++g_features;
    *out = made;
    note("CreateFeature: %ux%u, model %d", w, h, preset);
    return kSuccess;
}

__declspec(dllexport) __declspec(noinline) Result NVSDK_NGX_D3D12_EvaluateFeature(ID3D12GraphicsCommandList* list, const Handle* h, const Parameter* p, void*) {
    if (!callerIsCore(_ReturnAddress(), "EvaluateFeature")) return kFailPlatform;
    int count = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_device) return kFailNotInitialized;
        if (!list || !h || !p) return kFailInvalidParameter;
        count = ++g_evaluations;
    }
    if (fault("evaluate", count)) {
        note("EvaluateFeature %d: failing as the test asked", count);
        return kFail;
    }
    if (fault("crash", count)) {
        note("EvaluateFeature %d: faulting as the test asked", count);
        volatile int* nowhere = nullptr;
        *nowhere = 1;
    }
    if (fault("hang", count)) {
        note("EvaluateFeature %d: never coming back, as the test asked", count);
        Sleep(INFINITE);
    }
    if (fault("slow", count)) {
        note("EvaluateFeature %d: two seconds, as the test asked", count);
        Sleep(2000);
    }
    ID3D12Resource *color = nullptr, *output = nullptr, *motion = nullptr, *depth = nullptr;
    unsigned v = 0;
    int enabled = 0, reset = -1, flag = -1, style = -1;
    float tone = -1, structure = -1, f = 0;
    bool good = texture(p, name::kColor, color) && texture(p, name::kOutput, output) && texture(p, name::kMotion, motion) && texture(p, name::kDepth, depth);
    good = good && suits(color, name::kColor, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_NONE) &&
           suits(output, name::kOutput, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) &&
           suits(motion, name::kMotion, h, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_FLAG_NONE) && suits(depth, name::kDepth, h, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_NONE);
    for (const char* n : {name::kColorW, name::kOutputW, name::kMotionW, name::kDepthW}) good = good && u32(p, n, v) && v == h->w;
    for (const char* n : {name::kColorH, name::kOutputH, name::kMotionH, name::kDepthH}) good = good && u32(p, n, v) && v == h->h;
    good = good && f32(p, name::kMotionScaleX, f) && f == 1.0f && f32(p, name::kMotionScaleY, f) && f == 1.0f && i32(p, name::kDepthInverted, flag) &&
           i32(p, name::kIndicatorInvertX, flag) && i32(p, name::kIndicatorInvertY, flag) && i32(p, name::kEnabled, enabled) && enabled == 1 &&
           i32(p, name::kReset, reset) && (reset == 0 || reset == 1) && i32(p, name::kStyle, style) && f32(p, name::kIntensity, f) && f32(p, name::kTone, tone) &&
           f32(p, name::kStructure, structure) && f32(p, name::kSkin, f) && i32(p, name::kAutoMask, flag) && i32(p, name::kUiCorrection, flag);
    if (!good || tone < 0 || tone > 1 || structure < 0 || structure > 1) {
        note("EvaluateFeature %d: refused", count);
        return kFailInvalidParameter;
    }
    // The first frame of a feature must say that nothing came before it.
    if (count == 1 && reset != 1) {
        note("EvaluateFeature 1: the first frame did not ask for a fresh start");
        return kFailInvalidParameter;
    }
    // The frame before has been worked through (its caller waited for the answer): its motion can be read.
    Handle* own = const_cast<Handle*>(h);       // the stand-in's own object, handed out by CreateFeature
    writeMotion(own);
    if (count <= 4 && h->motionRead) {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = motion;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        list->ResourceBarrier(1, &b);
        D3D12_TEXTURE_COPY_LOCATION from{}, to{};
        from.pResource = motion;
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource = h->motionRead.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint = h->motionAt;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(1, &b);
        own->motionOf = count;
    }
    const UINT step = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = h->heap->GetCPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = h->heap->GetGPUDescriptorHandleForHeapStart();
    g_device->CreateShaderResourceView(color, nullptr, cpu);
    D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
    ud.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    cpu.ptr += step;
    g_device->CreateUnorderedAccessView(output, nullptr, &ud, cpu);
    ID3D12DescriptorHeap* heaps[] = {h->heap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetComputeRootSignature(g_root.Get());
    list->SetPipelineState(g_pipeline.Get());
    struct {
        unsigned w, h;
        float tone, structure;
    } constants{h->w, h->h, tone, structure};
    list->SetComputeRoot32BitConstants(0, 4, &constants, 0);
    list->SetComputeRootDescriptorTable(1, gpu);
    gpu.ptr += step;
    list->SetComputeRootDescriptorTable(2, gpu);
    list->Dispatch((h->w + 7) / 8, (h->h + 7) / 8, 1);
    if (count <= 8 || reset) note("EvaluateFeature %d: reset %d, tone %.2f, structure %.2f", count, reset, tone, structure);
    return kSuccess;
}

__declspec(dllexport) __declspec(noinline) Result NVSDK_NGX_D3D12_ReleaseFeature(Handle* h) {
    if (!callerIsCore(_ReturnAddress(), "ReleaseFeature")) return kFailPlatform;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!h) return kFailInvalidParameter;
    writeMotion(h);
    delete h;
    --g_features;
    note("ReleaseFeature");
    return kSuccess;
}

__declspec(dllexport) __declspec(noinline) Result NVSDK_NGX_D3D12_Shutdown1(ID3D12Device* device) {
    if (!callerIsCore(_ReturnAddress(), "Shutdown1")) return kFailPlatform;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_device) return kFailNotInitialized;
    if (device != g_device.Get()) return kFailInvalidParameter;
    const bool clean = g_features == 0;
    note("Shutdown1: %s, %d frames", clean ? "clean" : "a feature was not released", g_evaluations);
    g_pipeline.Reset();
    g_root.Reset();
    g_device.Reset();
    return clean ? kSuccess : kFail;
}

}  // extern "C"
