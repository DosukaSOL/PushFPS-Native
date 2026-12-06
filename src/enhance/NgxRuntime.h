// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement's two NVIDIA files: finding them on this PC, deciding whether they may be loaded,
// and every call into them. Each call is made inside a guard: a fault in NVIDIA's code comes back as a
// failure with its exception code, never as a crash of the game. 64-bit only.
#pragma once
#include <d3d12.h>
#include <windows.h>
#include <wrl/client.h>

#include <string>

#include "EnhanceRules.h"
#include "NgxAbi.h"

namespace pfn::enhance {

struct RuntimeFiles {
    std::wstring coreDll;       // the driver's NGX core
    std::wstring modelDir;      // the folder holding the model's file
    Runtime kind = Runtime::None;
    bool test = false;          // the build's stand-ins (PUSHFPS_NATIVE_TEST_ENHANCE, only in the build's test games)
    // A file whose signature was checked is held open from that check until it is loaded, in a way that lets
    // nobody write to it, replace it or rename a folder above it in between.
    HANDLE coreHeld = INVALID_HANDLE_VALUE, modelHeld = INVALID_HANDLE_VALUE;
    RuntimeFiles() = default;
    RuntimeFiles(const RuntimeFiles&) = delete;
    RuntimeFiles& operator=(const RuntimeFiles&) = delete;
    ~RuntimeFiles() { letGo(); }
    void letGo();
};

// The files for this PC and this graphics card, or why not. `detail` is for the log (paths, what was
// checked). Nothing is loaded here.
//
// What may be loaded into the game:
//   - NVIDIA's own model file: only with a valid signature of NVIDIA's, checked here on the very file that
//     is then loaded;
//   - the cross-generation copy (it carries no signature, nobody's): only from the installed PushFPS's own
//     folder, and never into a game that runs with administrator rights, because that folder can be written
//     without them;
//   - the driver's NGX core: with NVIDIA's signature, or from Windows' own folders, which only an
//     administrator can write to.
Why findFiles(unsigned vendorId, const wchar_t* adapterDescription, RuntimeFiles& out, std::string& detail);
// The installed PushFPS's folder (the one holding PushFPS.exe), or empty.
std::wstring pushFpsFolder();
// This program runs with administrator rights.
bool elevated();

class NgxRuntime {
public:
    ~NgxRuntime() { stop(); }
    // The Direct3D 12 device the driver's core is started for in this program, when it is on the card `luid`
    // and still works; else null. The model runs on that one device for as long as the game runs: the core
    // is started for a device once, and in a real game PushFPS Native never stops it (see stop()).
    static Microsoft::WRL::ComPtr<ID3D12Device> keptDevice(const LUID& luid);
    // Loads both files, starts the core and the model for `device`, and gets the parameter block.
    bool start(ID3D12Device* device, RuntimeFiles& files, std::string& why);
    // Makes the feature for pictures of w x h. `list` is an open command list of `device`; the caller
    // executes it and waits for it before the first frame.
    bool create(ID3D12GraphicsCommandList* list, unsigned w, unsigned h, int renderPreset, std::string& why);
    struct Frame {
        ID3D12Resource* color = nullptr;    // the encoded picture, in the non-pixel-shader-resource state
        ID3D12Resource* output = nullptr;   // the model's answer, in the unordered-access state
        ID3D12Resource* motion = nullptr;   // where each pixel was in the picture before, in the model's pixels (zero: unknown)
        ID3D12Resource* depth = nullptr;    // zero: a finished frame has no depth
        unsigned w = 0, h = 0;
        bool reset = false;                 // the picture has nothing to do with the one before
        float tone = 1, structure = 1;      // the model's own strengths, 0..1
    };
    // Records one evaluation into `list` (a list holding nothing else).
    bool evaluate(ID3D12GraphicsCommandList* list, const Frame& f, std::string& why);
    void releaseFeature();
    void stop();
    bool running() const { return feature_ != nullptr; }

private:
    bool shim(std::string& why);
    void unshim();
    ID3D12Device* device_ = nullptr;
    HMODULE core_ = nullptr, model_ = nullptr;
    ngx::CoreInit coreInit_ = nullptr;
    ngx::CoreAllocate coreAllocate_ = nullptr;
    ngx::CoreDestroy coreDestroy_ = nullptr;
    ngx::CoreShutdown coreShutdown_ = nullptr;
    ngx::ModelInit modelInit_ = nullptr;
    ngx::ModelCreate modelCreate_ = nullptr;
    ngx::ModelEvaluate modelEvaluate_ = nullptr;
    ngx::ModelRelease modelRelease_ = nullptr;
    ngx::ModelShutdown modelShutdown_ = nullptr;
    ngx::Parameter* params_ = nullptr;
    ngx::Handle* feature_ = nullptr;
    bool coreStarted_ = false, modelStarted_ = false;
    bool test_ = false;                 // the build's stand-ins: stopped in full, so each test starts from nothing
    void** nameSlot_ = nullptr;         // the model file's import of GetModuleFileNameW
    void* nameOriginal_ = nullptr;
};

}  // namespace pfn::enhance
