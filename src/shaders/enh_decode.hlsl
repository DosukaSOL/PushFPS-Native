// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement, second pass: the model's answer back in the picture's own light, and from it
// what the model changed (its answer minus its input), at the size the model works at.
#include "enh_common.hlsli"

cbuffer Constants : register(b0)
{
    uint2 modelSize;
    uint2 pad0;
};
Texture2D<float4> Low : register(t0);       // the picture the model was given, linear
Texture2D<float4> Proxy : register(t1);     // as it was given to the model
Texture2D<float4> Neural : register(t2);    // the model's answer
RWTexture2D<float4> Change : register(u0);

float CbrtSigned(float x) { return (x < 0.0 ? -1.0 : 1.0) * pow(abs(x), 1.0 / 3.0); }

static const float3x3 kRgbToLms = {
    0.4122214708, 0.5363325363, 0.0514459929,
    0.2119034982, 0.6806995451, 0.1073969566,
    0.0883024619, 0.2817188376, 0.6299787005 };
static const float3x3 kLabFromLms = {
    0.2104542553, 0.7936177850, -0.0040720468,
    1.9779984951, -2.4285922050, 0.4505937099,
    0.0259040371, 0.7827717662, -0.8086757660 };
static const float3x3 kLmsFromLab = {
    1.0, 0.3963377774, 0.2158037573,
    1.0, -0.1055613458, -0.0638541728,
    1.0, -0.0894841775, -1.2914855480 };
static const float3x3 kRgbFromLms = {
    4.0767416621, -3.3077115913, 0.2309699292,
    -1.2684380046, 2.6097574011, -0.3413193965,
    -0.0041960863, -0.7034186147, 1.7076147010 };
static const float3x3 kToAp1 = {
    0.613097, 0.339523, 0.047379,
    0.070194, 0.916354, 0.013452,
    0.020616, 0.109570, 0.869815 };
static const float3x3 kFromAp1 = {
    1.705051, -0.621792, -0.083259,
    -0.130256, 1.140805, -0.010548,
    -0.024003, -0.128969, 1.152972 };

float3 ToLab(float3 c)
{
    const float3 lms = mul(kRgbToLms, c);
    return mul(kLabFromLms, float3(CbrtSigned(lms.x), CbrtSigned(lms.y), CbrtSigned(lms.z)));
}
float3 FromLab(float3 lab)
{
    const float3 l = mul(kLmsFromLab, lab);
    return mul(kRgbFromLms, l * l * l);
}
// `scaled` with the hue of `hueFrom`, its own lightness and colourfulness kept; inside the AP1 gamut.
float3 WithHueOf(float3 scaled, float3 hueFrom)
{
    float3 a = ToLab(scaled);
    const float3 b = ToLab(hueFrom);
    const float ca = length(a.yz), cb = length(b.yz);
    a.yz = b.yz * (cb == 0.0 ? 1.0 : ca / cb);
    return mul(kFromAp1, max(mul(kToAp1, FromLab(a)), 0.0));
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x < modelSize.x && id.y < modelSize.y)
    {
        const float3 original = max(Low[id.xy].rgb, 0.0);
        const float3 proxy = SrgbDecode(Proxy[id.xy].rgb);
        const float3 neural = SrgbDecode(Neural[id.xy].rgb);
        const float oy = Luma(original), py = Luma(proxy), ny = Luma(neural);
        float ratio = 0.0;
        if (oy < py) ratio = oy / py;
        else if (ny > 0.0) ratio = (ny + max(0.0, oy - py)) / ny;
        const float3 decoded = WithHueOf(neural * ratio, neural);
        Change[id.xy] = float4(decoded - original, 1.0);
    }
}
