// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// coarseResidual(), isCut() and isFast() of the reference: one group of 256 over the coarsest level, with the
// coarsest forward field. B is read in A's brightness.
#include "fg_common.hlsli"

Texture2D<float> CoarseA : register(t0);
Texture2D<float> CoarseB : register(t1);
Texture2D<float2> Field : register(t2);
RWStructuredBuffer<float> Stats : register(u0);

cbuffer Params : register(b0) {
    int2 size;
    int2 fieldSize;
};

groupshared float g_s[256];

[numthreads(256, 1, 1)]
void main(uint3 gtid : SV_GroupThreadID) {
    const uint tid = gtid.x;
    const uint n = uint(size.x * size.y);
    const float g = Stats[kStatGainF], o = Stats[kStatOffsetF];
    const float ma = Stats[kStatMeanA];
    const float mb = Stats[kStatMeanB] * g + o;            // the mean of B in A's brightness
    float s = 0;
    for (uint k = tid; k < n; k += 256) {
        const int2 p = int2(int(k % uint(size.x)), int(k / uint(size.x)));
        const int2 b = clamp(int2(uint2(p) / uint(kBlock)), int2(0, 0), fieldSize - 1);
        const int2 v = roundi2(Field.Load(int3(b, 0)));
        const int2 q = clamp(p + v, int2(0, 0), size - 1);
        s += abs((CoarseA.Load(int3(p, 0)) - ma) - (CoarseB.Load(int3(q, 0)) * g + o - mb));
    }
    g_s[tid] = s;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint st = 128; st > 0; st >>= 1) {
        if (tid < st) g_s[tid] += g_s[tid + st];
        GroupMemoryBarrierWithGroupSync();
    }
    if (tid != 0) return;
    const float residual = g_s[0] / float(n);
    const float variation = Stats[kStatVariation];
    const float contrast = Stats[kStatContrast];
    bool cut;
    if (variation < kCutFloor * 0.5f) cut = false;
    else if (contrast < kCutContrast) cut = true;
    else cut = residual > kCutFloor * 0.5f && residual > kCutShare * variation;
    // isFast(): a cut not from the contrast of a flat picture.
    const bool fast = cut && !(variation >= kCutFloor * 0.5f && contrast < kCutContrast);
    Stats[kStatResidual] = residual;
    Stats[kStatCut] = cut ? 1.0f : 0.0f;
    Stats[kStatFast] = fast ? 1.0f : 0.0f;
}
