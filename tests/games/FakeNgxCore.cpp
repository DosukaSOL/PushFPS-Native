// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A stand-in for the NGX core of NVIDIA's graphics driver (_nvngx.dll), for the build's tests only: the build
// machine has no NVIDIA card and none of NVIDIA's files. It gives out a parameter block that keeps every
// value with the type it was written with, and reads a value back only as that type: a parameter written
// through the wrong overload is then refused by the stand-in for the model, which reads each with the type
// the real file takes. Built by the same compiler as PushFPS Native, so it cannot tell whether the order of
// the block's virtual functions is NVIDIA's (src/enhance/NgxAbi.h says how that is kept).
#include <windows.h>

#include <cstring>
#include <map>
#include <mutex>
#include <string>

#include "../../src/enhance/NgxAbi.h"

using namespace pfn::ngx;

namespace {

struct Value {
    enum Type { U64, F32, F64, U32, I32, D3D11, D3D12, Pointer } type = U64;
    unsigned long long u64 = 0;
    double number = 0;
    void* pointer = nullptr;
};

struct Block final : Parameter {
    std::map<std::string, Value> values;
    void put(const char* name, Value v) {
        if (name) values[name] = v;
    }
    const Value* get(const char* name, Value::Type type) const {
        if (!name) return nullptr;
        const auto it = values.find(name);
        return it != values.end() && it->second.type == type ? &it->second : nullptr;
    }
    void Set(const char* name, unsigned long long value) override { Value v; v.type = Value::U64; v.u64 = value; put(name, v); }
    void Set(const char* name, float value) override { Value v; v.type = Value::F32; v.number = value; put(name, v); }
    void Set(const char* name, double value) override { Value v; v.type = Value::F64; v.number = value; put(name, v); }
    void Set(const char* name, unsigned int value) override { Value v; v.type = Value::U32; v.u64 = value; put(name, v); }
    void Set(const char* name, int value) override { Value v; v.type = Value::I32; v.number = value; put(name, v); }
    void Set(const char* name, ID3D11Resource* value) override { Value v; v.type = Value::D3D11; v.pointer = value; put(name, v); }
    void Set(const char* name, ID3D12Resource* value) override { Value v; v.type = Value::D3D12; v.pointer = value; put(name, v); }
    void Set(const char* name, void* value) override { Value v; v.type = Value::Pointer; v.pointer = value; put(name, v); }
    Result Get(const char* name, unsigned long long* value) const override {
        const Value* v = get(name, Value::U64);
        if (!v || !value) return kFailInvalidParameter;
        *value = v->u64;
        return kSuccess;
    }
    Result Get(const char* name, float* value) const override {
        const Value* v = get(name, Value::F32);
        if (!v || !value) return kFailInvalidParameter;
        *value = float(v->number);
        return kSuccess;
    }
    Result Get(const char* name, double* value) const override {
        const Value* v = get(name, Value::F64);
        if (!v || !value) return kFailInvalidParameter;
        *value = v->number;
        return kSuccess;
    }
    Result Get(const char* name, unsigned int* value) const override {
        const Value* v = get(name, Value::U32);
        if (!v || !value) return kFailInvalidParameter;
        *value = static_cast<unsigned int>(v->u64);
        return kSuccess;
    }
    Result Get(const char* name, int* value) const override {
        const Value* v = get(name, Value::I32);
        if (!v || !value) return kFailInvalidParameter;
        *value = int(v->number);
        return kSuccess;
    }
    Result Get(const char* name, ID3D11Resource** value) const override {
        const Value* v = get(name, Value::D3D11);
        if (!v || !value) return kFailInvalidParameter;
        *value = static_cast<ID3D11Resource*>(v->pointer);
        return kSuccess;
    }
    Result Get(const char* name, ID3D12Resource** value) const override {
        const Value* v = get(name, Value::D3D12);
        if (!v || !value) return kFailInvalidParameter;
        *value = static_cast<ID3D12Resource*>(v->pointer);
        return kSuccess;
    }
    Result Get(const char* name, void** value) const override {
        const Value* v = get(name, Value::Pointer);
        if (!v || !value) return kFailInvalidParameter;
        *value = v->pointer;
        return kSuccess;
    }
    void Reset() override { values.clear(); }
};

std::mutex g_mutex;
ID3D12Device* g_device = nullptr;      // started for this device
int g_blocks = 0;

bool folderExists(const wchar_t* path) {
    const DWORD a = path ? GetFileAttributesW(path) : INVALID_FILE_ATTRIBUTES;
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

}  // namespace

extern "C" {

__declspec(dllexport) Result NVSDK_NGX_D3D12_Init_ProjectID(const char* projectId, int engineType, const char* engineVersion, const wchar_t* dataPath,
                                                            ID3D12Device* device, int sdkVersion, const FeatureCommonInfo* info) {
    std::lock_guard<std::mutex> lock(g_mutex);
    // What the real core refuses: no project, no device, a data folder that is not there, another interface version.
    if (!projectId || strlen(projectId) != 36 || engineType != kEngineCustom || !engineVersion || !device || sdkVersion != kSdkVersion) return kFailInvalidParameter;
    if (!folderExists(dataPath)) return kFailInvalidParameter;
    if (info && info->paths.length && (!info->paths.path || !folderExists(info->paths.path[0]))) return kFailInvalidParameter;
    g_device = device;
    return kSuccess;
}

__declspec(dllexport) Result NVSDK_NGX_D3D12_AllocateParameters(Parameter** out) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_device) return kFailNotInitialized;
    if (!out) return kFailInvalidParameter;
    *out = new Block();
    ++g_blocks;
    return kSuccess;
}

__declspec(dllexport) Result NVSDK_NGX_D3D12_DestroyParameters(Parameter* p) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!p) return kFailInvalidParameter;
    delete static_cast<Block*>(p);
    --g_blocks;
    return kSuccess;
}

__declspec(dllexport) Result NVSDK_NGX_D3D12_Shutdown1(ID3D12Device* device) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_device) return kFailNotInitialized;
    if (device != g_device) return kFailInvalidParameter;
    // A block not given back before the core is stopped is a fault of the caller's.
    const bool clean = g_blocks == 0;
    g_device = nullptr;
    return clean ? kSuccess : kFail;
}

}  // extern "C"
