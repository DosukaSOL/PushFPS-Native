// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// gainOnto() of the reference, both ways, from the coarsest levels of A and B: one group of 256.
#include "fg_common.hlsli"

Texture2D<float> CoarseA : register(t0);
Texture2D<float> CoarseB : register(t1);
RWStructuredBuffer<float> Stats : register(u0);

cbuffer Params : register(b0) {
    int2 size;
    int2 pad;
};

groupshared float g_a[256];
groupshared float g_b[256];

void reduce(uint tid) {
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint s = 128; s > 0; s >>= 1) {
        if (tid < s) { g_a[tid] += g_a[tid + s]; g_b[tid] += g_b[tid + s]; }
        GroupMemoryBarrierWithGroupSync();
    }
}

[numthreads(256, 1, 1)]
void main(uint3 gtid : SV_GroupThreadID) {
    const uint tid = gtid.x;
    const uint n = uint(size.x * size.y);
    float sa = 0, sb = 0;
    for (uint k = tid; k < n; k += 256) {
        const int3 p = int3(int(k % uint(size.x)), int(k / uint(size.x)), 0);
        sa += CoarseA.Load(p);
        sb += CoarseB.Load(p);
    }
    g_a[tid] = sa;
    g_b[tid] = sb;
    reduce(tid);
    const float ma = g_a[0] / float(n), mb = g_b[0] / float(n);
    GroupMemoryBarrierWithGroupSync();
    float da = 0, db = 0;
    for (uint k2 = tid; k2 < n; k2 += 256) {
        const int3 p = int3(int(k2 % uint(size.x)), int(k2 / uint(size.x)), 0);
        da += abs(CoarseA.Load(p) - ma);
        db += abs(CoarseB.Load(p) - mb);
    }
    g_a[tid] = da;
    g_b[tid] = db;
    reduce(tid);
    if (tid != 0) return;
    const float devA = g_a[0] / float(n), devB = g_b[0] / float(n);
    // B onto A (forward), A onto B (backward): source * g + o looks like target.
    const float gF = devB > 1e-4f ? clamp(devA / devB, 0.5f, 2.0f) : 1.0f;
    const float gB = devA > 1e-4f ? clamp(devB / devA, 0.5f, 2.0f) : 1.0f;
    Stats[kStatGainF] = gF;
    Stats[kStatOffsetF] = ma - gF * mb;
    Stats[kStatGainB] = gB;
    Stats[kStatOffsetB] = mb - gB * ma;
    Stats[kStatMeanA] = ma;
    Stats[kStatMeanB] = mb;
    Stats[kStatDevA] = devA;
    Stats[kStatDevB] = devB;
    Stats[kStatContrast] = max(devA, devB) > 1e-6f ? min(devA, devB) / max(devA, devB) : 1.0f;
    Stats[kStatVariation] = 0.5f * (devA + devB);
    Stats[kStatResidual] = 0;
    Stats[kStatCut] = 0;
    Stats[kStatFast] = 0;
}
