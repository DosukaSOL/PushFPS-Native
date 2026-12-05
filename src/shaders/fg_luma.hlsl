// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// fullLuma() and halve() of the reference: one thread a half-size pixel writes its four full-size
// lumas and their average.
#include "fg_common.hlsli"

Texture2D<float4> Colour : register(t0);
RWTexture2D<float> Full : register(u0);
RWTexture2D<float> Half : register(u1);

cbuffer Params : register(b0) {
    int2 fullSize;
    int2 halfSize;
    uint encoding;
    uint3 pad;
};

float lumaAt(int2 p) {
    p = clamp(p, int2(0, 0), fullSize - 1);
    return lumaOf(Colour.Load(int3(p, 0)).rgb, encoding);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int2 h = int2(id.xy);
    if (h.x >= halfSize.x || h.y >= halfSize.y) return;
    const int2 p = h * 2;
    const float a = lumaAt(p), b = lumaAt(p + int2(1, 0)), c = lumaAt(p + int2(0, 1)), d = lumaAt(p + int2(1, 1));
    Full[p] = a;
    if (p.x + 1 < fullSize.x) Full[p + int2(1, 0)] = b;
    if (p.y + 1 < fullSize.y) Full[p + int2(0, 1)] = c;
    if (p.x + 1 < fullSize.x && p.y + 1 < fullSize.y) Full[p + int2(1, 1)] = d;
    Half[h] = 0.25f * (a + b + c + d);
}
