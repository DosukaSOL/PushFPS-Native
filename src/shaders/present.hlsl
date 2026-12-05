// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The last pass before a frame is shown: sharpening, colour, and the conversion to the screen's
// format (Native HDR's expand() is src/hdr/HdrReference.h, statement for statement). VSMain draws one
// triangle over the screen; PSMain draws the frame; PSOverlay lays the settings window on top in the
// output's own brightness.

Texture2D<float4> Source : register(t0);
Texture2D<float4> OverlayTex : register(t1);
SamplerState LinearClamp : register(s0);

cbuffer Present : register(b0) {
    int2 srcSize;
    uint inEncoding;      // 0 SDR (display-encoded), 1 scRGB, 2 PQ
    uint outMode;         // 0 SDR, 1 scRGB, 2 PQ
    uint hdrConvert;      // SDR in, HDR out: 1 = Native HDR's expansion, 0 = plain (paper white)
    uint gammaMode;       // 0 sRGB, 1 gamma 2.2
    float sharpen;        // 0..1
    float brightness;     // linear multiplier, 1 = unchanged
    float contrast;       // around mid grey in the encoded values, 1 = unchanged
    float saturation;     // around luminance in linear light, 1 = unchanged
    float paperNits;
    float peakNits;
    float highlights;
    float hdrSaturation;
    float overlayNits;    // how bright the settings window's white is on an HDR output
    float compareSplit;   // > 0: left of this share of the width, the picture as the game made it
};

struct VsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VsOut VSMain(uint id : SV_VertexID) {
    VsOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float decode1(float c, uint g) {
    c = saturate(c);
    if (g == 0) return c <= 0.04045f ? c / 12.92f : pow((c + 0.055f) / 1.055f, 2.4f);
    return pow(c, 2.2f);
}
float encode1(float l, uint g) {
    l = saturate(l);
    if (g == 0) return l <= 0.0031308f ? l * 12.92f : 1.055f * pow(l, 1.0f / 2.4f) - 0.055f;
    return pow(l, 1.0f / 2.2f);
}
float3 decode3(float3 c, uint g) { return float3(decode1(c.r, g), decode1(c.g, g), decode1(c.b, g)); }
float3 encode3(float3 c, uint g) { return float3(encode1(c.r, g), encode1(c.g, g), encode1(c.b, g)); }

float lum(float3 c) { return dot(c, float3(0.2126f, 0.7152f, 0.0722f)); }

float hdrGain(float y) {
    const float ratio = max(peakNits / paperNits, 1.0f);
    const float k = 1.0f - 0.5f * saturate(highlights) - 0.05f;
    float w = saturate((y - k) / (1.0f - k));
    w = w * w * (3.0f - 2.0f * w);
    return 1.0f + (ratio - 1.0f) * w;
}

float3 expand(float3 c) {
    c = max(c, 0.0f);
    const float y = lum(c);
    if (hdrSaturation != 1.0f && y > 0.0f) c = max(y + (c - y) * hdrSaturation, 0.0f);
    float3 o = c * (paperNits * hdrGain(min(y, 1.0f)));
    const float top = max(o.r, max(o.g, o.b));
    if (top > peakNits) o *= peakNits / top;
    return o;
}

float3 pqEncode(float3 nits) {
    const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float3 y = pow(saturate(nits / 10000.0f), m1);
    return pow((c1 + c2 * y) / (1.0f + c3 * y), m2);
}

// The encoded values a sharpening pass works on: perceptual in every encoding.
float3 toPerceptual(float3 c) {
    if (inEncoding == 1) return pow(saturate(max(c, 0.0f) / 125.0f), 1.0f / 2.2f);   // scRGB up to 10000 nits
    return c;
}
float3 fromPerceptual(float3 p) {
    if (inEncoding == 1) return pow(max(p, 0.0f), 2.2f) * 125.0f;
    return p;
}

// Contrast-adaptive sharpening: the centre is pushed away from the average of its four neighbours,
// less where the local contrast is already high, and never beyond the neighbourhood's own range,
// so edges get no halos.
float3 sharpened(int2 p) {
    const float3 c = toPerceptual(Source.Load(int3(p, 0)).rgb);
    if (sharpen <= 0.0f) return c;
    const int2 hi = srcSize - 1;
    const float3 n = toPerceptual(Source.Load(int3(clamp(p + int2(0, -1), 0, hi), 0)).rgb);
    const float3 s = toPerceptual(Source.Load(int3(clamp(p + int2(0, 1), 0, hi), 0)).rgb);
    const float3 w = toPerceptual(Source.Load(int3(clamp(p + int2(-1, 0), 0, hi), 0)).rgb);
    const float3 e = toPerceptual(Source.Load(int3(clamp(p + int2(1, 0), 0, hi), 0)).rgb);
    const float3 lo = min(c, min(min(n, s), min(w, e)));
    const float3 up = max(c, max(max(n, s), max(w, e)));
    const float3 blur = (n + s + w + e) * 0.25f;
    const float range = saturate(lum(up) - lum(lo));
    const float amount = sharpen * 1.5f * (1.0f - range);
    return clamp(c + (c - blur) * amount, lo, up);
}

// The picture as the game made it, in the output's format: no sharpening, no colour, no expansion.
float4 untouched(int2 p) {
    const float3 c = Source.Load(int3(p, 0)).rgb;
    if (inEncoding == 0) {
        if (outMode == 0) return float4(c, 1);
        const float3 nits = decode3(c, gammaMode) * paperNits;
        if (outMode == 1) return float4(nits / 80.0f, 1);
        return float4(pqEncode(nits), 1);
    }
    return float4(c, 1);
}

float4 PSMain(VsOut i) : SV_Target {
    const int2 p = clamp(int2(i.uv * float2(srcSize)), int2(0, 0), srcSize - 1);
    if (compareSplit > 0.0f) {
        const float edge = compareSplit * float(srcSize.x);
        if (abs(float(p.x) + 0.5f - edge) < 1.5f) {
            // The dividing line: PushFPS green, at paper white on an HDR output.
            const float3 g = float3(0.553f, 0.949f, 0.216f);
            if (outMode == 0) return float4(g, 1);
            const float3 nits = pow(g, 2.2f) * paperNits;
            return outMode == 1 ? float4(nits / 80.0f, 1) : float4(pqEncode(nits), 1);
        }
        if (float(p.x) + 0.5f < edge) return untouched(p);
    }
    float3 c = fromPerceptual(sharpened(p));
    if (inEncoding == 0) {
        c = saturate((c - 0.5f) * contrast + 0.5f);
        float3 l = decode3(c, gammaMode) * brightness;
        const float y = lum(l);
        l = max(y + (l - y) * saturation, 0.0f);
        if (outMode == 0) return float4(encode3(saturate(l), gammaMode), 1);
        const float3 nits = hdrConvert != 0 ? expand(l) : l * paperNits;
        if (outMode == 1) return float4(nits / 80.0f, 1);
        return float4(pqEncode(nits), 1);
    }
    if (inEncoding == 1) {
        float3 l = c * brightness;
        const float y = lum(l);
        l = max(y + (l - y) * saturation, 0.0f);
        return float4(l, 1);           // scRGB in, scRGB out
    }
    return float4(c, 1);               // PQ in, PQ out
}

// The settings window, drawn by Dear ImGui into its own texture (premultiplied), laid over the frame.
// Blend state: ONE, INV_SRC_ALPHA. On an HDR output its white is overlayNits bright.
float4 PSOverlay(VsOut i) : SV_Target {
    const float4 o = OverlayTex.SampleLevel(LinearClamp, i.uv, 0);
    if (o.a <= 0.0f) discard;
    if (outMode == 0) return o;
    const float3 straight = o.rgb / max(o.a, 1e-4f);
    const float3 nits = pow(saturate(straight), 2.2f) * overlayNits;
    if (outMode == 1) return float4(nits / 80.0f * o.a, o.a);
    return float4(pqEncode(nits) * o.a, o.a);
}
