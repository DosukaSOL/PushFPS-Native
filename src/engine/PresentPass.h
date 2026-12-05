// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#pragma once
#include <d3d11_4.h>
#include <wrl/client.h>

#include <string>

namespace pfn {

struct PresentConstants {
    INT srcW, srcH;
    UINT inEncoding, outMode, hdrConvert, gammaMode;
    float sharpen, brightness, contrast, saturation;
    float paperNits, peakNits, highlights, hdrSaturation, overlayNits, compareSplit;
};
static_assert(sizeof(PresentConstants) == 64, "the present pass's constants are 64 bytes, as in present.hlsl");

class PresentPass {
public:
    bool init(ID3D11Device* device, std::string& why);
    // The frame `src` (its size in the constants) onto `rtv`, which covers the whole back buffer.
    void draw(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* src, ID3D11RenderTargetView* rtv, UINT w, UINT h, const PresentConstants& c);
    // The settings window's texture (premultiplied) over what is there.
    void overlay(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* src, ID3D11RenderTargetView* rtv, UINT w, UINT h, const PresentConstants& c);

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    void setup(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, UINT w, UINT h, const PresentConstants& c);
    Com<ID3D11VertexShader> vs_;
    Com<ID3D11PixelShader> ps_, psOverlay_;
    Com<ID3D11Buffer> cb_;
    Com<ID3D11SamplerState> linear_;
    Com<ID3D11BlendState> opaque_, premultiplied_;
    Com<ID3D11RasterizerState> raster_;
    Com<ID3D11DepthStencilState> noDepth_;
};

}  // namespace pfn
