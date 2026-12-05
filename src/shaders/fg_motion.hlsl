// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// estimate() and searchBlock() of the reference for one level: one thread a block of 8 x 8 pixels.
// The `to` plane is read through the gain that maps its brightness onto `from` (Stats).
#include "fg_common.hlsli"

Texture2D<float> FromPlane : register(t0);
Texture2D<float> ToPlane : register(t1);
Texture2D<float2> Parent : register(t2);
StructuredBuffer<float> Stats : register(t3);
RWTexture2D<float2> Out : register(u0);

cbuffer Params : register(b0) {
    int2 planeSize;
    int2 fieldSize;
    int2 parentSize;
    uint coarsest;        // full search
    uint finest;          // sub-pixel fit
    uint hasParent;
    uint gainIndex;       // kStatGainF (forward) or kStatGainB (backward); the offset follows it
    uint2 pad;
};

static float g_gain;
static float g_offset;
static int2 g_base;

float readTo(int2 p) {
    p = clamp(p, int2(0, 0), planeSize - 1);
    return ToPlane.Load(int3(p, 0)) * g_gain + g_offset;
}

float readFrom(int2 p) {
    p = clamp(p, int2(0, 0), planeSize - 1);
    return FromPlane.Load(int3(p, 0));
}

float sad(int2 d) {
    float s = 0;
    [loop] for (int y = 0; y < kBlock; ++y) {
        [unroll] for (int x = 0; x < kBlock; ++x) s += abs(readFrom(g_base + int2(x, y)) - readTo(g_base + int2(x + d.x, y + d.y)));
    }
    return s;
}

float2 parentAt(int i, int j) {
    i = clamp(i, 0, parentSize.x - 1);
    j = clamp(j, 0, parentSize.y - 1);
    return Parent.Load(int3(i, j, 0));
}

float fit(float cm, float c0, float cp) {
    const float den = cm - 2 * c0 + cp;
    if (den <= 1e-6f) return 0.0f;
    return clamp((cm - cp) / (2 * den), -0.5f, 0.5f);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int i = int(id.x), j = int(id.y);
    if (i >= fieldSize.x || j >= fieldSize.y) return;
    g_base = int2(i * kBlock, j * kBlock);
    g_gain = Stats[gainIndex];
    g_offset = Stats[gainIndex + 1];

    float2 cands[4];
    int count = 0;
    cands[count++] = float2(0, 0);
    float2 pred = float2(0, 0);
    if (hasParent != 0) {
        const float2 p = parentAt(i >> 1, j >> 1);
        const float2 ph = parentAt((i >> 1) + ((i & 1) ? 1 : -1), j >> 1);
        const float2 pv = parentAt(i >> 1, (j >> 1) + ((j & 1) ? 1 : -1));
        cands[count++] = p * 2;
        cands[count++] = ph * 2;
        cands[count++] = pv * 2;
        pred = p * 2;
    }
    const int2 pr = roundi2(pred);
    int2 best = int2(0, 0);
    float bestCost = 3.0e38f;

    // consider(): the first strictly cheaper candidate wins, in the reference's order.
    [loop] for (int k = 0; k < count; ++k) {
        const int2 d = roundi2(cands[k]);
        const float c = sad(d) + kLambda * float(abs(d.x - pr.x) + abs(d.y - pr.y));
        if (c < bestCost) { bestCost = c; best = d; }
    }
    if (coarsest != 0) {
        [loop] for (int dy = -kCoarseRange; dy <= kCoarseRange; ++dy) {
            [loop] for (int dx = -kCoarseRange; dx <= kCoarseRange; ++dx) {
                const int2 d = int2(dx, dy);
                const float c = sad(d) + kLambda * float(abs(d.x - pr.x) + abs(d.y - pr.y));
                if (c < bestCost) { bestCost = c; best = d; }
            }
        }
    }
    static const int2 kStep[8] = {int2(-1, -1), int2(0, -1), int2(1, -1), int2(-1, 0), int2(1, 0), int2(-1, 1), int2(0, 1), int2(1, 1)};
    [loop] for (int s = 0; s < kRefineSteps; ++s) {
        const int2 centre = best;
        [loop] for (int k = 0; k < 8; ++k) {
            const int2 d = centre + kStep[k];
            const float c = sad(d) + kLambda * float(abs(d.x - pr.x) + abs(d.y - pr.y));
            if (c < bestCost) { bestCost = c; best = d; }
        }
        if (best.x == centre.x && best.y == centre.y) break;
    }
    float2 v = float2(best);
    if (finest != 0) {
        const float c0 = sad(best);
        v.x += fit(sad(best + int2(-1, 0)), c0, sad(best + int2(1, 0)));
        v.y += fit(sad(best + int2(0, -1)), c0, sad(best + int2(0, 1)));
    }
    Out[int2(i, j)] = v;
}
