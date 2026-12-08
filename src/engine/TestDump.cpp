// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "TestDump.h"

#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <vector>

#include "../core/Log.h"

using Microsoft::WRL::ComPtr;

namespace pfn {
namespace {

std::wstring env(const wchar_t* name) {
    wchar_t buf[1024] = {};
    const DWORD n = GetEnvironmentVariableW(name, buf, 1024);
    return n > 0 && n < 1024 ? std::wstring(buf, n) : std::wstring();
}

float envFloat(const wchar_t* name, float fallback) {
    const std::wstring v = env(name);
    return v.empty() ? fallback : float(_wtof(v.c_str()));
}

}  // namespace

bool TestDump::environmentSettings(Settings& s) {
    if (env(L"PUSHFPS_NATIVE_TEST_DIR").empty()) return false;
    s = Settings{};
    s.fgMultiplier = int(envFloat(L"PUSHFPS_NATIVE_TEST_FG", 2));
    s.pacing = int(envFloat(L"PUSHFPS_NATIVE_TEST_PACING", 0));
    s.evenTiming = envFloat(L"PUSHFPS_NATIVE_TEST_EVEN", 0) != 0;
    s.holdStill = envFloat(L"PUSHFPS_NATIVE_TEST_HOLD", 1) != 0;
    s.useDepth = envFloat(L"PUSHFPS_NATIVE_TEST_DEPTH", 1) != 0;
    s.startupNotice = envFloat(L"PUSHFPS_NATIVE_TEST_NOTICE", 0) != 0;
    s.perfOverlay = envFloat(L"PUSHFPS_NATIVE_TEST_PERF", 0) != 0;
    s.sharpen = envFloat(L"PUSHFPS_NATIVE_TEST_SHARPEN", 0);
    s.recordSize = 0;
    s.recordFps = int(envFloat(L"PUSHFPS_NATIVE_TEST_RECORD_FPS", 0));
    s.recordGameSound = envFloat(L"PUSHFPS_NATIVE_TEST_RECORD_SOUND", 1) != 0;
    s.replay = envFloat(L"PUSHFPS_NATIVE_TEST_REPLAY", 0) != 0;
    s.replaySeconds = 10;
    s.compareLayout = int(envFloat(L"PUSHFPS_NATIVE_TEST_COMPARE_LAYOUT", 0));
    s.compareSeconds = 0;
    s.compareLabels = envFloat(L"PUSHFPS_NATIVE_TEST_COMPARE_LABELS", 1) != 0;
    s.comparePicture = int(envFloat(L"PUSHFPS_NATIVE_TEST_COMPARE_PICTURE", float(s.comparePicture)));
    // The encoder set by hand: quality, rate control, megabits, level, seconds between keyframes, speed, megabytes a part.
    s.recordQuality = int(envFloat(L"PUSHFPS_NATIVE_TEST_RECORD_QUALITY", float(s.recordQuality)));
    s.recordRate = int(envFloat(L"PUSHFPS_NATIVE_TEST_RECORD_RATE", 0));
    s.recordMbps = int(envFloat(L"PUSHFPS_NATIVE_TEST_RECORD_MBPS", float(s.recordMbps)));
    s.recordLevel = int(envFloat(L"PUSHFPS_NATIVE_TEST_RECORD_LEVEL", float(s.recordLevel)));
    s.recordKeyframe = int(envFloat(L"PUSHFPS_NATIVE_TEST_RECORD_KEYFRAME", 0));
    s.recordSpeed = int(envFloat(L"PUSHFPS_NATIVE_TEST_RECORD_SPEED", 0));
    s.clamp();
    // AI picture enhancement, with the build's stand-ins for NVIDIA's two files (PUSHFPS_NATIVE_TEST_ENHANCE is
    // their folder). The controls as twelve whole numbers, in the order of the settings file.
    s.enhance = !env(L"PUSHFPS_NATIVE_TEST_ENHANCE").empty();
    s.enhanceModel = int(envFloat(L"PUSHFPS_NATIVE_TEST_ENHANCE_MODEL", 0));
    s.compare = envFloat(L"PUSHFPS_NATIVE_TEST_SPLIT", 0) != 0;
    const std::wstring look = env(L"PUSHFPS_NATIVE_TEST_ENHANCE_LOOK");
    if (!look.empty()) {
        int* fields[] = {&s.look.tone, &s.look.detail, &s.look.total, &s.look.brighten, &s.look.darken, &s.look.color,
                         &s.look.shadows, &s.look.midtones, &s.look.highlights, &s.look.hue, &s.look.maxBrighten, &s.look.maxDarken};
        size_t at = 0;
        for (int* field : fields) {
            if (at >= look.size()) break;
            *field = _wtoi(look.c_str() + at);
            at = look.find(L',', at);
            if (at == std::wstring::npos) break;
            ++at;
        }
    }
    s.clamp();
    return true;
}

std::unique_ptr<TestDump> TestDump::fromEnvironment(ID3D11Device* device) {
    const std::wstring dir = env(L"PUSHFPS_NATIVE_TEST_DIR");
    if (dir.empty()) return nullptr;
    auto t = std::unique_ptr<TestDump>(new TestDump());
    t->device_ = device;
    t->dir_ = dir;
    CreateDirectoryW(dir.c_str(), nullptr);
    Settings s;
    environmentSettings(s);
    t->settings_ = s;
    t->piece_ = envFloat(L"PUSHFPS_NATIVE_TEST_PIECE", 0.5f);
    t->part_ = envFloat(L"PUSHFPS_NATIVE_TEST_PART", 0);
    t->partBytes_ = uint64_t(std::max(0.0f, envFloat(L"PUSHFPS_NATIVE_TEST_PART_KB", 0))) * 1000ull;
    const std::wstring script = env(L"PUSHFPS_NATIVE_TEST_RECORD");
    for (size_t i = 0; i < script.size();) {
        const wchar_t c = script[i];
        const int action = c == L'R' ? 0 : c == L'S' ? 1 : c == L'C' ? 2 : c == L'M' ? 3 : -1;
        size_t j = i + 1;
        int frame = 0;
        while (j < script.size() && script[j] >= L'0' && script[j] <= L'9') frame = frame * 10 + int(script[j++] - L'0');
        if (action >= 0 && frame > 0) t->script_.push_back({frame, action});
        i = j;
        while (i < script.size() && script[i] == L',') ++i;
    }
    t->menu_ = envFloat(L"PUSHFPS_NATIVE_TEST_MENU", 0) != 0;
    t->tab_ = int(envFloat(L"PUSHFPS_NATIVE_TEST_TAB", -1));
    PFN_LOG("test mode: frames go to the test folder, frame generation %dX", s.fgMultiplier);
    return t;
}

void TestDump::override(Settings& s) const { s = settings_; }

std::vector<int> TestDump::recordActions(int realFrame) const {
    std::vector<int> a;
    for (const auto& [frame, action] : script_)
        if (frame == realFrame) a.push_back(action);
    return a;
}

// Written whole or not at all: the game may close while a pair is being written.
void TestDump::write(const std::wstring& name, const void* data, size_t bytes) {
    const std::wstring path = dir_ + L"\\" + name, part = path + L".part";
    HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    const bool ok = WriteFile(f, data, DWORD(bytes), &w, nullptr) && w == bytes;
    CloseHandle(f);
    if (!ok || !MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(part.c_str());
}

void TestDump::dumpTexture(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const wchar_t* prefix, int index) {
    D3D11_TEXTURE2D_DESC d{};
    tex->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &staging))) return;
    ctx->CopyResource(staging.Get(), tex);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return;
    const size_t bpp = d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
    std::vector<unsigned char> px(size_t(d.Width) * d.Height * bpp);
    for (UINT y = 0; y < d.Height; ++y) memcpy(px.data() + size_t(y) * d.Width * bpp, static_cast<unsigned char*>(m.pData) + size_t(y) * m.RowPitch, size_t(d.Width) * bpp);
    ctx->Unmap(staging.Get(), 0);
    wchar_t name[96];
    swprintf(name, 96, L"%s_%04d_%ux%u_fmt%u.raw", prefix, index, d.Width, d.Height, unsigned(d.Format));
    write(name, px.data(), px.size());
}

void TestDump::onGenerated(ID3D11DeviceContext* ctx, ComPtr<ID3D11Texture2D>* frames, int count, ID3D11Buffer* stats,
                           ID3D11Texture2D* realA, ID3D11Texture2D* realB, ID3D11Texture2D* depthA, ID3D11Texture2D* depthB, int depthMode,
                           ID3D11Texture2D* gameA, ID3D11Texture2D* gameB) {
    ++pairs_;
    if (pairs_ > 64) return;
    dumpTexture(ctx, realA, L"realA", pairs_);
    // Frames made between enhanced pictures: the game's own two frames as well (the motion is worked out
    // from those).
    if (gameA && gameB) {
        dumpTexture(ctx, gameA, L"gameA", pairs_);
        dumpTexture(ctx, gameB, L"gameB", pairs_);
    }
    if (depthMode && depthA && depthB) {
        dumpDepth(ctx, depthA, L"depthA", pairs_, depthMode);
        dumpDepth(ctx, depthB, L"depthB", pairs_, depthMode);
    }
    for (int j = 0; j < count; ++j) {
        D3D11_TEXTURE2D_DESC d{};
        frames[j]->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &staging))) continue;
        ctx->CopyResource(staging.Get(), frames[j].Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) continue;
        std::vector<unsigned char> px(size_t(d.Width) * d.Height * 8);
        for (UINT y = 0; y < d.Height; ++y) memcpy(px.data() + size_t(y) * d.Width * 8, static_cast<unsigned char*>(m.pData) + size_t(y) * m.RowPitch, size_t(d.Width) * 8);
        ctx->Unmap(staging.Get(), 0);
        wchar_t name[64];
        swprintf(name, 64, L"gen_%04d_%d_%ux%u.f16", pairs_, j + 1, d.Width, d.Height);
        write(name, px.data(), px.size());
    }
    if (stats) {
        D3D11_BUFFER_DESC bd{};
        stats->GetDesc(&bd);
        bd.Usage = D3D11_USAGE_STAGING;
        bd.BindFlags = 0;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        bd.MiscFlags = 0;
        bd.StructureByteStride = 0;
        ComPtr<ID3D11Buffer> staging;
        if (SUCCEEDED(device_->CreateBuffer(&bd, nullptr, &staging))) {
            ctx->CopyResource(staging.Get(), stats);
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) {
                wchar_t name[64];
                swprintf(name, 64, L"stats_%04d.f32", pairs_);
                write(name, m.pData, bd.ByteWidth);
                ctx->Unmap(staging.Get(), 0);
            }
        }
    }
    dumpTexture(ctx, realB, L"realB", pairs_);     // last: the checker finds a pair by this file
}

// A depth twin as 32-bit floats (the values the shaders read), named with its convention.
void TestDump::dumpDepth(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const wchar_t* prefix, int index, int mode) {
    D3D11_TEXTURE2D_DESC d{};
    tex->GetDesc(&d);
    const DXGI_FORMAT format = d.Format;
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &staging))) return;
    ctx->CopyResource(staging.Get(), tex);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return;
    std::vector<float> v(size_t(d.Width) * d.Height);
    for (UINT y = 0; y < d.Height; ++y) {
        const unsigned char* row = static_cast<const unsigned char*>(m.pData) + size_t(y) * m.RowPitch;
        for (UINT x = 0; x < d.Width; ++x) {
            float f = 0;
            if (format == DXGI_FORMAT_R24G8_TYPELESS) {
                uint32_t u;
                memcpy(&u, row + x * 4, 4);
                f = float(u & 0xFFFFFFu) / 16777215.0f;
            } else if (format == DXGI_FORMAT_R16_TYPELESS) {
                uint16_t u;
                memcpy(&u, row + x * 2, 2);
                f = float(u) / 65535.0f;
            } else if (format == DXGI_FORMAT_R32G8X24_TYPELESS) {
                memcpy(&f, row + x * 8, 4);
            } else {
                memcpy(&f, row + x * 4, 4);
            }
            v[size_t(y) * d.Width + x] = f;
        }
    }
    ctx->Unmap(staging.Get(), 0);
    wchar_t name[64];
    swprintf(name, 64, L"%ls_%04d_m%d_%ux%u.f32", prefix, index, mode, d.Width, d.Height);
    write(name, v.data(), v.size() * sizeof(float));
}

void TestDump::onRealShown() { ++real_; }

void TestDump::beforePresent(ID3D11DeviceContext* ctx, IDXGISwapChain* swap) {
    if (!menu_ || real_ < 20 || shots_ >= 2 || (real_ % 10) != 0 || shotAt_ == real_) return;
    shotAt_ = real_;
    // The frame about to be shown, menu included, read back from the back buffer before Present.
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
    D3D11_TEXTURE2D_DESC d{};
    back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &staging))) return;
    ctx->CopyResource(staging.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return;
    const size_t bpp = d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
    std::vector<unsigned char> px(size_t(d.Width) * d.Height * bpp);
    for (UINT y = 0; y < d.Height; ++y) memcpy(px.data() + size_t(y) * d.Width * bpp, static_cast<unsigned char*>(m.pData) + size_t(y) * m.RowPitch, size_t(d.Width) * bpp);
    ctx->Unmap(staging.Get(), 0);
    ++shots_;
    wchar_t name[96];
    swprintf(name, 96, L"screen_%d_%ux%u_fmt%u.raw", shots_, d.Width, d.Height, unsigned(d.Format));
    write(name, px.data(), px.size());
}

}  // namespace pfn
