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

std::unique_ptr<TestDump> TestDump::fromEnvironment(ID3D11Device* device) {
    const std::wstring dir = env(L"PUSHFPS_NATIVE_TEST_DIR");
    if (dir.empty()) return nullptr;
    auto t = std::unique_ptr<TestDump>(new TestDump());
    t->device_ = device;
    t->dir_ = dir;
    CreateDirectoryW(dir.c_str(), nullptr);
    Settings s;
    s.fgMultiplier = int(envFloat(L"PUSHFPS_NATIVE_TEST_FG", 2));
    s.pacing = 0;
    s.holdStill = envFloat(L"PUSHFPS_NATIVE_TEST_HOLD", 1) != 0;
    s.startupNotice = envFloat(L"PUSHFPS_NATIVE_TEST_NOTICE", 0) != 0;
    s.perfOverlay = envFloat(L"PUSHFPS_NATIVE_TEST_PERF", 0) != 0;
    s.sharpen = envFloat(L"PUSHFPS_NATIVE_TEST_SHARPEN", 0);
    s.clamp();
    t->settings_ = s;
    t->menu_ = envFloat(L"PUSHFPS_NATIVE_TEST_MENU", 0) != 0;
    t->tab_ = int(envFloat(L"PUSHFPS_NATIVE_TEST_TAB", -1));
    PFN_LOG("test mode: frames go to the test folder, frame generation %dX", s.fgMultiplier);
    return t;
}

void TestDump::override(Settings& s) const { s = settings_; }

void TestDump::write(const std::wstring& name, const void* data, size_t bytes) {
    const std::wstring path = dir_ + L"\\" + name;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(f, data, DWORD(bytes), &w, nullptr);
    CloseHandle(f);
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
                           ID3D11Texture2D* realA, ID3D11Texture2D* realB) {
    ++pairs_;
    if (pairs_ > 64) return;
    dumpTexture(ctx, realA, L"realA", pairs_);
    dumpTexture(ctx, realB, L"realB", pairs_);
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
