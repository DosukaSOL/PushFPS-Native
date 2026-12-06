// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "FgPipeline.h"

#include <algorithm>
#include <cstring>

#include "../core/Log.h"
#include "fg_cut_cs.h"
#include "fg_down_cs.h"
#include "fg_interp_cs.h"
#include "fg_luma_cs.h"
#include "fg_median_cs.h"
#include "fg_motion_cs.h"
#include "fg_still_cs.h"
#include "fg_stats_cs.h"

namespace pfn {
namespace {

// The same rule as levelsFor() in the reference.
int levelsFor(int halfW, int halfH) {
    int n = 1, w = halfW, h = halfH;
    while (n < 5) {
        const int nw = (w + 1) / 2, nh = (h + 1) / 2;
        if (nw < 32 || nh < 18) break;
        w = nw;
        h = nh;
        ++n;
    }
    return n;
}

UINT groups(UINT n, UINT size) { return (n + size - 1) / size; }

constexpr UINT kStatCount = 16;
constexpr UINT kStatGainF = 0;
constexpr UINT kStatGainB = 2;
constexpr UINT kStatCut = 11;           // as in fg_common.hlsli

}  // namespace

bool FgPipeline::init(ID3D11Device* device, std::string& why) {
    device_ = device;
    auto cs = [&](const BYTE* code, size_t size, Com<ID3D11ComputeShader>& out, const char* name) {
        if (FAILED(device->CreateComputeShader(code, size, nullptr, &out))) { why = std::string("compute shader ") + name; return false; }
        return true;
    };
    if (!cs(g_fg_luma, sizeof g_fg_luma, luma_, "luma") || !cs(g_fg_down, sizeof g_fg_down, down_, "down") ||
        !cs(g_fg_stats, sizeof g_fg_stats, stats_cs_, "stats") || !cs(g_fg_motion, sizeof g_fg_motion, motion_, "motion") ||
        !cs(g_fg_cut, sizeof g_fg_cut, cut_, "cut") || !cs(g_fg_median, sizeof g_fg_median, median_cs_, "median") ||
        !cs(g_fg_still, sizeof g_fg_still, still_, "still") || !cs(g_fg_interp, sizeof g_fg_interp, interp_, "interp"))
        return false;
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = 64;
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cb, nullptr, &cb_))) { why = "constant buffer"; return false; }
    D3D11_BUFFER_DESC sb{};
    sb.ByteWidth = kStatCount * sizeof(float);
    sb.Usage = D3D11_USAGE_DEFAULT;
    sb.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    sb.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    sb.StructureByteStride = sizeof(float);
    const float zeros[kStatCount] = {1, 0, 1, 0};
    D3D11_SUBRESOURCE_DATA init{zeros, 0, 0};
    {
        // A copy the processor may read (missing: a cut is simply never known to it).
        D3D11_BUFFER_DESC rd{};
        rd.ByteWidth = kStatCount * sizeof(float);
        rd.Usage = D3D11_USAGE_STAGING;
        rd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device->CreateBuffer(&rd, nullptr, &statsRead_))) statsRead_.Reset();
        statsCopied_ = cutBefore_ = false;
    }
    if (FAILED(device->CreateBuffer(&sb, &init, &stats_)) || FAILED(device->CreateShaderResourceView(stats_.Get(), nullptr, &statsSrv_)) ||
        FAILED(device->CreateUnorderedAccessView(stats_.Get(), nullptr, &statsUav_))) {
        why = "statistics buffer";
        return false;
    }
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&sd, &clamp_))) { why = "sampler"; return false; }
    return true;
}

bool FgPipeline::make(Tex& t, UINT w, UINT h, DXGI_FORMAT f) {
    t = Tex{};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = std::max(w, 1u);
    d.Height = std::max(h, 1u);
    d.MipLevels = d.ArraySize = 1;
    d.Format = f;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &t.tex))) return false;
    if (FAILED(device_->CreateShaderResourceView(t.tex.Get(), nullptr, &t.srv))) return false;
    if (FAILED(device_->CreateUnorderedAccessView(t.tex.Get(), nullptr, &t.uav))) return false;
    t.w = w;
    t.h = h;
    return true;
}

bool FgPipeline::resize(UINT width, UINT height, std::string& why) {
    haveLast_ = false;
    width_ = width;
    height_ = height;
    const UINT hw = (width + 1) / 2, hh = (height + 1) / 2;
    levels_ = levelsFor(int(hw), int(hh));
    for (int s = 0; s < 2; ++s) {
        if (!make(full_[s], width, height, DXGI_FORMAT_R32_FLOAT)) { why = "luma texture"; return false; }
        UINT lw = hw, lh = hh;
        for (int l = 0; l < levels_; ++l) {
            if (!make(level_[s][l], lw, lh, DXGI_FORMAT_R32_FLOAT)) { why = "pyramid texture"; return false; }
            lw = (lw + 1) / 2;
            lh = (lh + 1) / 2;
        }
    }
    UINT lw = hw, lh = hh;
    for (int l = 0; l < levels_; ++l) {
        const UINT fw = (lw + 7) / 8, fh = (lh + 7) / 8;
        if (!make(fieldF_[l], fw, fh, DXGI_FORMAT_R32G32_FLOAT) || !make(fieldB_[l], fw, fh, DXGI_FORMAT_R32G32_FLOAT)) { why = "field texture"; return false; }
        if (l == 0 && (!make(median_[0], fw, fh, DXGI_FORMAT_R32G32_FLOAT) || !make(median_[1], fw, fh, DXGI_FORMAT_R32G32_FLOAT))) { why = "field texture"; return false; }
        lw = (lw + 1) / 2;
        lh = (lh + 1) / 2;
    }
    if (!make(still_tex_, width, height, DXGI_FORMAT_R32_UINT)) { why = "still texture"; return false; }
    Com<ID3D11DeviceContext> ctx;
    device_->GetImmediateContext(&ctx);
    const UINT zero[4] = {0, 0, 0, 0};
    // The immediate context is only ever used by PushFPS Native's presenter thread, which is the caller.
    ctx->ClearUnorderedAccessViewUint(still_tex_.uav.Get(), zero);
    PFN_LOG("frame generation: %ux%u, %d levels", width, height, levels_);
    return true;
}

void FgPipeline::constants(ID3D11DeviceContext* ctx, const void* data, UINT bytes) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memset(m.pData, 0, 64);
        std::memcpy(m.pData, data, std::min(bytes, 64u));
        ctx->Unmap(cb_.Get(), 0);
    }
}

void FgPipeline::run(ID3D11DeviceContext* ctx, ID3D11ComputeShader* cs, std::initializer_list<ID3D11ShaderResourceView*> srvs,
                     std::initializer_list<ID3D11UnorderedAccessView*> uavs, UINT gx, UINT gy) {
    ID3D11ShaderResourceView* s[kInputs] = {};
    ID3D11UnorderedAccessView* u[4] = {};
    UINT k = 0;
    for (auto* v : srvs) if (k < kInputs) s[k++] = v;
    const UINT ns = k;
    k = 0;
    for (auto* v : uavs) if (k < 4) u[k++] = v;
    const UINT nu = k;
    ctx->CSSetShader(cs, nullptr, 0);
    ID3D11Buffer* cb = cb_.Get();
    ctx->CSSetConstantBuffers(0, 1, &cb);
    ID3D11SamplerState* smp = clamp_.Get();
    ctx->CSSetSamplers(0, 1, &smp);
    ctx->CSSetShaderResources(0, kInputs, s);
    ctx->CSSetUnorderedAccessViews(0, 4, u, nullptr);
    ctx->Dispatch(std::max(gx, 1u), std::max(gy, 1u), 1);
    ID3D11ShaderResourceView* none[kInputs] = {};
    ID3D11UnorderedAccessView* nu4[4] = {};
    ctx->CSSetShaderResources(0, ns ? kInputs : 0, none);
    ctx->CSSetUnorderedAccessViews(0, nu ? 4 : 0, nu4, nullptr);
}

void FgPipeline::analyze(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* colourB, UINT encoding, bool pairWithLast, bool backwardOnly) {
    // The pair before: its statistics were copied aside when it was analysed. Read now, if the card has
    // finished them (it has, a frame later); never waited for.
    cutBefore_ = false;
    if (statsCopied_ && statsRead_) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(statsRead_.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) {
            cutBefore_ = static_cast<const float*>(m.pData)[kStatCut] != 0;
            ctx->Unmap(statsRead_.Get(), 0);
        }
    }
    statsCopied_ = false;
    if (!pairWithLast) haveLast_ = false;
    cur_ = haveLast_ ? 1 - cur_ : cur_;
    const int b = cur_, a = 1 - cur_;
    struct { INT fw, fh, hw, hh; UINT enc, p0, p1, p2; } lc{INT(width_), INT(height_), INT(level_[b][0].w), INT(level_[b][0].h), encoding, 0, 0, 0};
    constants(ctx, &lc, sizeof lc);
    run(ctx, luma_.Get(), {colourB}, {full_[b].uav.Get(), level_[b][0].uav.Get()}, groups(level_[b][0].w, 8), groups(level_[b][0].h, 8));
    for (int l = 1; l < levels_; ++l) {
        struct { INT sw, sh, dw, dh; } dc{INT(level_[b][l - 1].w), INT(level_[b][l - 1].h), INT(level_[b][l].w), INT(level_[b][l].h)};
        constants(ctx, &dc, sizeof dc);
        run(ctx, down_.Get(), {level_[b][l - 1].srv.Get()}, {level_[b][l].uav.Get()}, groups(level_[b][l].w, 8), groups(level_[b][l].h, 8));
    }
    if (!haveLast_) { haveLast_ = true; return; }
    const int top = levels_ - 1;
    {
        struct { INT w, h, p0, p1; } sc{INT(level_[a][top].w), INT(level_[a][top].h), 0, 0};
        constants(ctx, &sc, sizeof sc);
        run(ctx, stats_cs_.Get(), {level_[a][top].srv.Get(), level_[b][top].srv.Get()}, {statsUav_.Get()}, 1, 1);
    }
    for (int dir = 0; dir < 2; ++dir) {
        const int from = dir == 0 ? a : b, to = dir == 0 ? b : a;
        Tex* fields = dir == 0 ? fieldF_ : fieldB_;
        // The forward motion at the coarsest level is what the cut is judged by; the rest of it is for
        // making frames.
        const int last = dir == 0 && backwardOnly ? top : 0;
        for (int l = top; l >= last; --l) {
            struct { INT pw, ph, fw, fh, qw, qh; UINT coarsest, finest, hasParent, gainIndex, p0, p1; } mc{
                INT(level_[from][l].w), INT(level_[from][l].h), INT(fields[l].w), INT(fields[l].h),
                l < top ? INT(fields[l + 1].w) : 1, l < top ? INT(fields[l + 1].h) : 1,
                l == top ? 1u : 0u, l == 0 ? 1u : 0u, l < top ? 1u : 0u, dir == 0 ? kStatGainF : kStatGainB, 0, 0};
            constants(ctx, &mc, sizeof mc);
            run(ctx, motion_.Get(), {level_[from][l].srv.Get(), level_[to][l].srv.Get(), l < top ? fields[l + 1].srv.Get() : nullptr, statsSrv_.Get()},
                {fields[l].uav.Get()}, groups(fields[l].w, 8), groups(fields[l].h, 8));
        }
    }
    {
        struct { INT w, h, fw, fh; } cc{INT(level_[a][top].w), INT(level_[a][top].h), INT(fieldF_[top].w), INT(fieldF_[top].h)};
        constants(ctx, &cc, sizeof cc);
        run(ctx, cut_.Get(), {level_[a][top].srv.Get(), level_[b][top].srv.Get(), fieldF_[top].srv.Get()}, {statsUav_.Get()}, 1, 1);
    }
    for (int dir = backwardOnly ? 1 : 0; dir < 2; ++dir) {
        Tex& src = dir == 0 ? fieldF_[0] : fieldB_[0];
        struct { INT fw, fh, p0, p1; } mc{INT(src.w), INT(src.h), 0, 0};
        constants(ctx, &mc, sizeof mc);
        run(ctx, median_cs_.Get(), {src.srv.Get()}, {median_[dir].uav.Get()}, groups(src.w, 8), groups(src.h, 8));
    }
    if (statsRead_) {
        ctx->CopyResource(statsRead_.Get(), stats_.Get());
        statsCopied_ = true;
    }
}

void FgPipeline::feedStill(ID3D11DeviceContext* ctx) {
    const int b = cur_, a = 1 - cur_;
    struct { INT w, h, p0, p1; } sc{INT(width_), INT(height_), 0, 0};
    constants(ctx, &sc, sizeof sc);
    run(ctx, still_.Get(), {full_[a].srv.Get(), full_[b].srv.Get()}, {still_tex_.uav.Get()}, groups(width_, 8), groups(height_, 8));
}

void FgPipeline::interpolate(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* colourA, ID3D11ShaderResourceView* colourB, float t,
                             bool holdStill, int fastMode, ID3D11ShaderResourceView* depthA, ID3D11ShaderResourceView* depthB, int depthMode,
                             ID3D11UnorderedAccessView* out) {
    const int b = cur_, a = 1 - cur_;
    if (!depthA || !depthB) depthMode = 0;
    struct { INT w, h, fw, fh; float t; UINT useStill, fastMode, depthMode; } ic{INT(width_), INT(height_), INT(median_[0].w), INT(median_[0].h), t,
                                                                               holdStill ? 1u : 0u, UINT(fastMode), UINT(depthMode)};
    constants(ctx, &ic, sizeof ic);
    run(ctx, interp_.Get(),
        {colourA, colourB, full_[a].srv.Get(), full_[b].srv.Get(), median_[0].srv.Get(), median_[1].srv.Get(), still_tex_.srv.Get(), statsSrv_.Get(),
         depthMode ? depthA : nullptr, depthMode ? depthB : nullptr},
        {out}, groups(width_, 8), groups(height_, 8));
}

}  // namespace pfn
