// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// interpolatePixel() of the reference: one thread an output pixel of the frame at time t.
// The output keeps the frames' own encoding; the present pass converts it.
#include "fg_common.hlsli"

Texture2D<float4> ColA : register(t0);
Texture2D<float4> ColB : register(t1);
Texture2D<float> LumA : register(t2);
Texture2D<float> LumB : register(t3);          // read in A's brightness (forward gain)
Texture2D<float2> FieldF : register(t4);       // A to B, median filtered, level 0 (half-size pixels)
Texture2D<float2> FieldG : register(t5);       // B to A
Texture2D<uint> StillN : register(t6);
StructuredBuffer<float> Stats : register(t7);
Texture2D<float> DepthA : register(t8);        // the game's depth buffers of the two frames (depthMode != 0)
Texture2D<float> DepthB : register(t9);
SamplerState ClampSampler : register(s0);      // clamp addressing; only used for Gather
RWTexture2D<float4> Out : register(u0);

cbuffer Params : register(b0) {
    int2 size;
    int2 fieldSize;
    float t;
    uint useStill;
    uint fastMode;                             // FastResponse: 0 the newer frame, 1 the nearer real frame, 2 a blend
    uint depthMode;                            // 0 no depth, 1 standard (near 0, far 1), 2 reversed (near 1, far 0)
};

static float g_gain;
static float g_offset;

float2 fieldAt(Texture2D<float2> f, float x, float y) {
    const float bs = float(kBlock * 2);
    const float gx = clamp(x / bs - 0.5f, 0.0f, float(fieldSize.x - 1));
    const float gy = clamp(y / bs - 0.5f, 0.0f, float(fieldSize.y - 1));
    const int i0 = int(gx), j0 = int(gy);
    const int i1 = min(i0 + 1, fieldSize.x - 1), j1 = min(j0 + 1, fieldSize.y - 1);
    const float ax = gx - float(i0), ay = gy - float(j0);
    const float2 a = f.Load(int3(i0, j0, 0)), b = f.Load(int3(i1, j0, 0)), c = f.Load(int3(i0, j1, 0)), d = f.Load(int3(i1, j1, 0));
    return ((a * (1 - ax) + b * ax) * (1 - ay) + (c * (1 - ax) + d * ax) * ay) * 2;
}

// Plane::sample(): bilinear with pixel centres at +0.5 and clamped reads. The four texels come from
// one Gather taken exactly at their shared corner, so the hardware picks the same four; the weights
// are worked out here at full precision.
float sampleLuma(Texture2D<float> plane, float x, float y, float g, float o) {
    const float fx = x - 0.5f, fy = y - 0.5f;
    const float x0 = floor(fx), y0 = floor(fy);
    const float ax = fx - x0, ay = fy - y0;
    const float4 q = plane.GatherRed(ClampSampler, (float2(x0, y0) + 1.0f) / float2(size)) * g + o;
    // Gather order: x (x0, y0+1), y (x0+1, y0+1), z (x0+1, y0), w (x0, y0).
    return (q.w * (1 - ax) + q.z * ax) * (1 - ay) + (q.x * (1 - ax) + q.y * ax) * ay;
}

float patchError(float x, float y, float2 v) {
    const float ax = x - t * v.x, ay = y - t * v.y;
    const float bx = x + (1 - t) * v.x, by = y + (1 - t) * v.y;
    float e = 0;
    [unroll] for (int j = -1; j <= 1; ++j) {
        [unroll] for (int i = -1; i <= 1; ++i)
            e += abs(sampleLuma(LumA, ax + i, ay + j, 1.0f, 0.0f) - sampleLuma(LumB, bx + i, by + j, g_gain, g_offset));
    }
    return e * (1.0f / 9.0f);
}

float agree(float2 a, float2 b, float tau) {
    const float d = length(a - b) / tau;
    return 1.0f / (1.0f + d * d);
}

void catmullRom(float a, out float w[4]) {
    const float a2 = a * a, a3 = a2 * a;
    w[0] = -0.5f * a3 + a2 - 0.5f * a;
    w[1] = 1.5f * a3 - 2.5f * a2 + 1.0f;
    w[2] = -1.5f * a3 + 2.0f * a2 + 0.5f * a;
    w[3] = 0.5f * a3 - 0.5f * a2;
}

float3 sampleRgb(Texture2D<float4> im, float x, float y) {
    const float fx = x - 0.5f, fy = y - 0.5f;
    const float x0f = floor(fx), y0f = floor(fy);
    const int x0 = int(x0f), y0 = int(y0f);
    float wx[4], wy[4];
    catmullRom(fx - x0f, wx);
    catmullRom(fy - y0f, wy);
    float3 o = 0;
    float3 lo = 3.0e38f, hi = -3.0e38f;
    [unroll] for (int j = 0; j < 4; ++j) {
        [unroll] for (int i = 0; i < 4; ++i) {
            const int2 p = clamp(int2(x0 - 1 + i, y0 - 1 + j), int2(0, 0), size - 1);
            const float3 c = im.Load(int3(p, 0)).rgb;
            o += (wx[i] * wy[j]) * c;
            if ((i == 1 || i == 2) && (j == 1 || j == 2)) { lo = min(lo, c); hi = max(hi, c); }
        }
    }
    return clamp(o, lo, hi);
}

bool inside(float x, float y) { return x >= 0.0f && y >= 0.0f && x <= float(size.x) && y <= float(size.y); }

// nearnessAt() of the reference, from the raw depth (larger is nearer).
float nearAt(Texture2D<float> d, float x, float y) {
    const int2 q = clamp(int2(int(floor(x)), int(floor(y))), int2(0, 0), size - 1);
    const float v = d.Load(int3(q, 0));
    return depthMode == 2 ? v : 1 - v;
}

bool sameSurface(float a, float b) { return abs(a - b) <= kDepthSame * max(max(a, b), 1e-6f); }

bool held(int x, int y) {
    if (useStill == 0 || x < 0 || y < 0 || x >= size.x || y >= size.y) return false;
    return StillN.Load(int3(x, y, 0)) >= kStillPairs;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int2 p = int2(id.xy);
    if (p.x >= size.x || p.y >= size.y) return;
    if (Stats[kStatCut] > 0.5f) {
        const float3 ca = ColA.Load(int3(p, 0)).rgb, cb = ColB.Load(int3(p, 0)).rgb;
        float3 c = cb;
        if (Stats[kStatFast] > 0.5f && fastMode == 1) c = t < 0.5f ? ca : cb;
        else if (Stats[kStatFast] > 0.5f && fastMode == 2) c = ca * (1 - t) + cb * t;
        Out[p] = float4(c, 1);
        return;
    }
    if (held(p.x, p.y)) {
        const float3 a = ColA.Load(int3(p, 0)).rgb, b = ColB.Load(int3(p, 0)).rgb;
        Out[p] = float4(a * (1 - t) + b * t, 1);
        return;
    }
    g_gain = Stats[kStatGainF];
    g_offset = Stats[kStatOffsetF];
    const float x = float(p.x) + 0.5f, y = float(p.y) + 0.5f;
    const float2 vf = fieldAt(FieldF, x, y);
    const float2 vb = -fieldAt(FieldG, x, y);
    const float2 dfb = vf - vb;
    const float ef = patchError(x, y, vf);
    const float eb = dot(dfb, dfb) < kSameMotion ? ef : patchError(x, y, vb);
    int choice = ef <= eb ? 0 : 1;
    const bool depth = depthMode != 0;
    if (depth && dot(dfb, dfb) >= kSameMotion && max(ef, eb) <= kDepthTie * min(ef, eb) + 1e-4f) {
        const float fa = nearAt(DepthA, x - t * vf.x, y - t * vf.y), fb = nearAt(DepthB, x + (1 - t) * vf.x, y + (1 - t) * vf.y);
        const float ba = nearAt(DepthA, x - t * vb.x, y - t * vb.y), bb = nearAt(DepthB, x + (1 - t) * vb.x, y + (1 - t) * vb.y);
        const bool sf = sameSurface(fa, fb), sb = sameSurface(ba, bb);
        if (sf != sb) choice = sf ? 0 : 1;
        else if (sf && !sameSurface(fa + fb, ba + bb)) choice = (fa + fb) > (ba + bb) ? 0 : 1;
    }
    float2 v = choice == 0 ? vf : vb;
    const float em = min(ef, eb);
    if (dot(v, v) >= kSameMotion) {
        const float e0 = patchError(x, y, float2(0, 0));
        if (e0 + kZeroBias < kZeroWins * em) { choice = 2; v = float2(0, 0); }
    }
    const float axp = x - t * v.x, ayp = y - t * v.y, bxp = x + (1 - t) * v.x, byp = y + (1 - t) * v.y;
    const float3 a = sampleRgb(ColA, axp, ayp);
    const float3 b = sampleRgb(ColB, bxp, byp);
    float wa = 1 - t, wb = t;
    if (choice != 2) {
        const float tau = 2.0f + 0.1f * length(v);
        const float2 fa = fieldAt(FieldF, axp, ayp);
        const float2 gbv = fieldAt(FieldG, bxp, byp);
        wa *= agree(fa, v, tau);
        wb *= agree(-gbv, v, tau);
        const bool aOut = !inside(axp, ayp) || held(int(floor(axp)), int(floor(ayp)));
        const bool bOut = !inside(bxp, byp) || held(int(floor(bxp)), int(floor(byp)));
        if (aOut && !bOut) wa = 0;
        if (bOut && !aOut) wb = 0;
        if (depth && !aOut && !bOut) {
            const float na = nearAt(DepthA, axp, ayp), nb = nearAt(DepthB, bxp, byp);
            if (!sameSurface(na, nb)) {
                if (na > nb) wa *= kDepthCovered;
                else wb *= kDepthCovered;
            }
        }
        if (wa + wb < 1e-4f) { wa = 1 - t; wb = t; }
    }
    Out[p] = float4((a * wa + b * wb) / (wa + wb), 1);
}
