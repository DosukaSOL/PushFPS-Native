// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The binary interface of NVIDIA's NGX as far as AI picture enhancement uses it, declared here in PushFPS
// Native's own words: PushFPS Native links no NVIDIA library and includes no NVIDIA header. It calls two
// NVIDIA files that are already on the PC by the functions they export:
//
//   the driver's NGX core (_nvngx.dll), for a block of parameters;
//   the model's file (nvngx_dlssnr.dll), for the model itself.
//
// The parameter block is a C++ object with virtual functions. Its table is fixed by the order below (eight
// setters, eight getters, Reset) as Microsoft's compiler lays out overloaded virtual functions, which is
// the compiler both NVIDIA's files and PushFPS Native's release builds are made with. Do not reorder, and
// do not build a release with another compiler: tests/games/FakeNgx.cpp is built by the same compiler and
// so cannot catch a wrong order.
#pragma once
#include <d3d11.h>
#include <d3d12.h>

namespace pfn::ngx {

using Result = unsigned int;
inline constexpr Result kSuccess = 1;
inline bool ok(Result r) { return r == kSuccess; }
// 0xBAD00000 and the kind of failure in the low bits (1 not supported, 2 platform error (the caller was
// not accepted), 5 invalid parameter, 7 not initialised, 11 unable to initialise the feature, ...).
inline constexpr Result kFail = 0xBAD00000u;
inline constexpr Result kFailPlatform = kFail | 2;
inline constexpr Result kFailInvalidParameter = kFail | 5;
inline constexpr Result kFailNotInitialized = kFail | 7;
inline constexpr Result kFailUnableToInitialize = kFail | 11;

struct Handle;      // a feature made by the model's file: opaque

struct Parameter {
    virtual void Set(const char* name, unsigned long long value) = 0;
    virtual void Set(const char* name, float value) = 0;
    virtual void Set(const char* name, double value) = 0;
    virtual void Set(const char* name, unsigned int value) = 0;
    virtual void Set(const char* name, int value) = 0;
    virtual void Set(const char* name, ID3D11Resource* value) = 0;
    virtual void Set(const char* name, ID3D12Resource* value) = 0;
    virtual void Set(const char* name, void* value) = 0;
    virtual Result Get(const char* name, unsigned long long* value) const = 0;
    virtual Result Get(const char* name, float* value) const = 0;
    virtual Result Get(const char* name, double* value) const = 0;
    virtual Result Get(const char* name, unsigned int* value) const = 0;
    virtual Result Get(const char* name, int* value) const = 0;
    virtual Result Get(const char* name, ID3D11Resource** value) const = 0;
    virtual Result Get(const char* name, ID3D12Resource** value) const = 0;
    virtual Result Get(const char* name, void** value) const = 0;
    virtual void Reset() = 0;
};
// The setters by the type they write, so no call picks an overload by accident.
inline void setU32(Parameter* p, const char* name, unsigned int v) { p->Set(name, v); }
inline void setI32(Parameter* p, const char* name, int v) { p->Set(name, v); }
inline void setF32(Parameter* p, const char* name, float v) { p->Set(name, v); }
inline void setPointer(Parameter* p, const char* name, void* v) { p->Set(name, v); }
inline void setTexture(Parameter* p, const char* name, ID3D12Resource* v) { p->Set(name, v); }

// Passed to the core when it starts: where it may look for feature files, and its log (unused: off).
struct PathList {
    const wchar_t* const* path;
    unsigned int length;
};
struct Logging {
    void (*callback)(const char* message, int level, int feature);
    int minimumLevel;
    bool disableOtherSinks;
};
struct FeatureCommonInfo {
    PathList paths;
    void* internalData;
    Logging logging;
};

inline constexpr int kSdkVersion = 0x15;          // the interface version both files are asked for
inline constexpr int kEngineCustom = 0;
inline constexpr int kFeatureEnhance = 18;        // the model's feature number in its own file
// The application number the model's file is started with (the number of the application NVIDIA released
// the model in; the file accepts no other).
inline constexpr unsigned long long kModelAppId = 0x0876232Cull;

// The driver's core.
using CoreInit = Result (*)(const char* projectId, int engineType, const char* engineVersion, const wchar_t* dataPath, ID3D12Device* device, int sdkVersion,
                            const FeatureCommonInfo* info);
using CoreAllocate = Result (*)(Parameter** out);
using CoreDestroy = Result (*)(Parameter* p);
using CoreShutdown = Result (*)(ID3D12Device* device);
// The model's file.
using ModelInit = Result (*)(unsigned long long appId, const wchar_t* dataPath, ID3D12Device* device, int sdkVersion, const void* info);
using ModelCreate = Result (*)(ID3D12GraphicsCommandList* list, int feature, Parameter* p, Handle** out);
using ModelEvaluate = Result (*)(ID3D12GraphicsCommandList* list, const Handle* feature, const Parameter* p, void* progress);
using ModelRelease = Result (*)(Handle* feature);
using ModelShutdown = Result (*)(ID3D12Device* device);
// Set in the parameter block before the feature is made: the model asks through it how its output relates
// to its input in size.
using RatioCallback = Result (*)(Parameter* p);

namespace name {
// When the feature is made.
inline constexpr const char* kWidth = "DLSSNR.Width";
inline constexpr const char* kHeight = "DLSSNR.Height";
inline constexpr const char* kInputWidth = "DLSSNR.InputWidth";
inline constexpr const char* kInputHeight = "DLSSNR.InputHeight";
inline constexpr const char* kOutputWidth = "DLSSNR.OutputWidth";
inline constexpr const char* kOutputHeight = "DLSSNR.OutputHeight";
inline constexpr const char* kOutputDotWidth = "DLSSNR.Output.Width";
inline constexpr const char* kOutputDotHeight = "DLSSNR.Output.Height";
inline constexpr const char* kUpscaling = "DLSSNR.Upscaling";
inline constexpr const char* kScale = "DLSSNR.Scale";
inline constexpr const char* kScalingRatio = "DLSSNR.ScalingRatio";
inline constexpr const char* kRatioCallback = "DLSSNRComputeScalingRatioCallback";
inline constexpr const char* kRenderPreset = "DLSSNR.Hint.Render.Preset";
inline constexpr const char* kStdWidth = "Width";
inline constexpr const char* kStdHeight = "Height";
inline constexpr const char* kPerfQuality = "PerfQualityValue";
inline constexpr const char* kCreationNodeMask = "CreationNodeMask";
inline constexpr const char* kVisibilityNodeMask = "VisibilityNodeMask";
// At every frame.
inline constexpr const char* kColor = "DLSSNR.Color";
inline constexpr const char* kOutput = "DLSSNR.Output";
inline constexpr const char* kMotion = "DLSSNR.MVec";
inline constexpr const char* kDepth = "DLSSNR.Depth";
inline constexpr const char* kColorW = "DLSSNR.ColorSubrectWidth";
inline constexpr const char* kColorH = "DLSSNR.ColorSubrectHeight";
inline constexpr const char* kOutputW = "DLSSNR.OutputSubrectWidth";
inline constexpr const char* kOutputH = "DLSSNR.OutputSubrectHeight";
inline constexpr const char* kMotionW = "DLSSNR.MVecSubrectWidth";
inline constexpr const char* kMotionH = "DLSSNR.MVecSubrectHeight";
inline constexpr const char* kDepthW = "DLSSNR.DepthSubrectWidth";
inline constexpr const char* kDepthH = "DLSSNR.DepthSubrectHeight";
inline constexpr const char* kMotionScaleX = "DLSSNR.MVecScaleX";
inline constexpr const char* kMotionScaleY = "DLSSNR.MVecScaleY";
inline constexpr const char* kDepthInverted = "DLSSNR.DepthInverted";
inline constexpr const char* kIndicatorInvertX = "DLSS.Indicator.Invert.X.Axis";
inline constexpr const char* kIndicatorInvertY = "DLSS.Indicator.Invert.Y.Axis";
inline constexpr const char* kEnabled = "DLSSNR.Enabled";
inline constexpr const char* kReset = "DLSSNR.Reset";
inline constexpr const char* kStyle = "DLSSNR.Style";
inline constexpr const char* kIntensity = "DLSSNR.Intensity";
inline constexpr const char* kTone = "DLSSNR.LocalToneStrength";
inline constexpr const char* kStructure = "DLSSNR.LocalStructureStrength";
inline constexpr const char* kSkin = "DLSSNR.SkinStructureStrength";
inline constexpr const char* kAutoMask = "DLSSNR.UseAutoMask";
inline constexpr const char* kUiCorrection = "DLSSNR.UICorrection";
}  // namespace name

}  // namespace pfn::ngx
