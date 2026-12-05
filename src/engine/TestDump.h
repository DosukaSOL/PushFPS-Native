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

#include "../core/Settings.h"

namespace pfn {

class TestDump {
public:
    static std::unique_ptr<TestDump> fromEnvironment(ID3D11Device* device);
    void override(Settings& s) const;
    bool menu() const { return menu_; }
    int tab() const { return tab_; }
    void onGenerated(ID3D11DeviceContext* ctx, Microsoft::WRL::ComPtr<ID3D11Texture2D>* frames, int count, ID3D11Buffer* stats,
                     ID3D11Texture2D* realA, ID3D11Texture2D* realB);
    void onRealShown();
    void beforePresent(ID3D11DeviceContext* ctx, IDXGISwapChain* swap);

private:
    void write(const std::wstring& name, const void* data, size_t bytes);
    void dumpTexture(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const wchar_t* prefix, int index);
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    std::wstring dir_;
    Settings settings_;
    bool menu_ = false;
    int tab_ = -1;
    int pairs_ = 0;
    int shots_ = 0;
    int real_ = 0;
    int shotAt_ = -1;
};

}  // namespace pfn
