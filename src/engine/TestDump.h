// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// For the tests only: with PUSHFPS_NATIVE_TEST_DIR set, the settings come from PUSHFPS_NATIVE_TEST_*
// variables, and every made frame (plus, with PUSHFPS_NATIVE_TEST_MENU=1, a few shown frames with the
// menu) is written to that folder as raw pixels for tests/integration/check_frames.py. Without the
// variable none of this exists.
#pragma once
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../core/Settings.h"

namespace pfn {

class TestDump {
public:
    // The settings test mode uses (PUSHFPS_NATIVE_TEST_*), for the game side too; false outside test mode.
    static bool environmentSettings(Settings& s);
    static std::unique_ptr<TestDump> fromEnvironment(ID3D11Device* device);
    void override(Settings& s) const;
    // Recording in test mode: files go to the test folder; PUSHFPS_NATIVE_TEST_RECORD is a script such as
    // "R3,C3,S30" (at real frame 3 toggle recording and a comparison clip, at 30 save the replay; M a marker).
    const std::wstring& folder() const { return dir_; }
    double pieceSeconds() const { return piece_; }
    double partSeconds() const { return part_; }       // a recording in parts of so many seconds; 0: one file
    uint64_t partBytes() const { return partBytes_; }  // or of so many bytes
    std::vector<int> recordActions(int realFrame) const;
    bool menu() const { return menu_; }
    int tab() const { return tab_; }
    void onGenerated(ID3D11DeviceContext* ctx, Microsoft::WRL::ComPtr<ID3D11Texture2D>* frames, int count, ID3D11Buffer* stats,
                     ID3D11Texture2D* realA, ID3D11Texture2D* realB,
                     ID3D11Texture2D* depthA = nullptr, ID3D11Texture2D* depthB = nullptr, int depthMode = 0,
                     ID3D11Texture2D* gameA = nullptr, ID3D11Texture2D* gameB = nullptr);
    void onRealShown();
    void beforePresent(ID3D11DeviceContext* ctx, IDXGISwapChain* swap);

private:
    void write(const std::wstring& name, const void* data, size_t bytes);
    void dumpTexture(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const wchar_t* prefix, int index);
    void dumpDepth(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const wchar_t* prefix, int index, int mode);
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    std::wstring dir_;
    Settings settings_;
    double piece_ = 0.5;
    double part_ = 0;
    uint64_t partBytes_ = 0;
    std::vector<std::pair<int, int>> script_;     // (real frame, rec::Recorder::Action)
    bool menu_ = false;
    int tab_ = -1;
    int pairs_ = 0;
    int shots_ = 0;
    int real_ = 0;
    int shotAt_ = -1;
};

}  // namespace pfn
