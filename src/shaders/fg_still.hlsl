// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// updateStill() of the reference: how many real pairs in a row each pixel's luma stood still.
#include "fg_common.hlsli"

Texture2D<float> LumaA : register(t0);
Texture2D<float> LumaB : register(t1);
RWTexture2D<uint> Count : register(u0);

cbuffer Params : register(b0) {
    int2 size;
    int2 pad;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int2 p = int2(id.xy);
    if (p.x >= size.x || p.y >= size.y) return;
    const float d = abs(LumaA.Load(int3(p, 0)) - LumaB.Load(int3(p, 0)));
    Count[p] = d < kStillEps ? min(Count[p] + 1, 255u) : 0u;
}
