// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// down() of the reference: a 2 x 2 average with clamped reads.
Texture2D<float> Src : register(t0);
RWTexture2D<float> Dst : register(u0);

cbuffer Params : register(b0) {
    int2 srcSize;
    int2 dstSize;
};

float at(int2 p) { return Src.Load(int3(clamp(p, int2(0, 0), srcSize - 1), 0)); }

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int2 q = int2(id.xy);
    if (q.x >= dstSize.x || q.y >= dstSize.y) return;
    const int2 p = q * 2;
    Dst[q] = (at(p) + at(p + int2(1, 0)) + at(p + int2(0, 1)) + at(p + int2(1, 1))) * 0.25f;
}
