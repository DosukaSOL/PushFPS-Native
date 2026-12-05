// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "PresentPass.h"

#include "present_overlay_ps.h"
#include "present_ps.h"
#include "present_vs.h"

namespace pfn {

bool PresentPass::init(ID3D11Device* device, std::string& why) {
    if (FAILED(device->CreateVertexShader(g_present_vs, sizeof g_present_vs, nullptr, &vs_)) ||
        FAILED(device->CreatePixelShader(g_present_ps, sizeof g_present_ps, nullptr, &ps_)) ||
        FAILED(device->CreatePixelShader(g_present_overlay_ps, sizeof g_present_overlay_ps, nullptr, &psOverlay_))) {
        why = "present shaders";
        return false;
    }
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = sizeof(PresentConstants);
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BLEND_DESC bo{};
    bo.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_BLEND_DESC bp{};
    bp.RenderTarget[0].BlendEnable = TRUE;
    bp.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bp.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bp.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bp.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bp.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bp.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bp.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    D3D11_DEPTH_STENCIL_DESC dd{};
    if (FAILED(device->CreateBuffer(&cb, nullptr, &cb_)) || FAILED(device->CreateSamplerState(&sd, &linear_)) ||
        FAILED(device->CreateBlendState(&bo, &opaque_)) || FAILED(device->CreateBlendState(&bp, &premultiplied_)) ||
        FAILED(device->CreateRasterizerState(&rd, &raster_)) || FAILED(device->CreateDepthStencilState(&dd, &noDepth_))) {
        why = "present pass states";
        return false;
    }
    return true;
}

void PresentPass::setup(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, UINT w, UINT h, const PresentConstants& c) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        *static_cast<PresentConstants*>(m.pData) = c;
        ctx->Unmap(cb_.Get(), 0);
    }
    D3D11_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(raster_.Get());
    ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ID3D11Buffer* cb = cb_.Get();
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ID3D11SamplerState* s = linear_.Get();
    ctx->PSSetSamplers(0, 1, &s);
}

void PresentPass::draw(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* src, ID3D11RenderTargetView* rtv, UINT w, UINT h, const PresentConstants& c) {
    setup(ctx, rtv, w, h, c);
    ctx->OMSetBlendState(opaque_.Get(), nullptr, 0xffffffff);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 1, &src);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
}

void PresentPass::overlay(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* src, ID3D11RenderTargetView* rtv, UINT w, UINT h, const PresentConstants& c) {
    setup(ctx, rtv, w, h, c);
    ctx->OMSetBlendState(premultiplied_.Get(), nullptr, 0xffffffff);
    ctx->PSSetShader(psOverlay_.Get(), nullptr, 0);
    ctx->PSSetShaderResources(1, 1, &src);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(1, 1, &none);
}

}  // namespace pfn
