// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// A recording's frame: the picture as shown (and, for a comparison clip, the game's own frame beside
// it) scaled into the recording's size and layout, the labels laid over, and the result written as the
// two planes of NV12 (BT.709, limited range) that the video encoder takes. One thread a 2 x 2 block:
// four lumas and their shared chroma. The layouts are RecordPlan.h's compareGeometry().

Texture2D<float4> Made : register(t0);        // PushFPS Native's picture, display-encoded
Texture2D<float4> Original : register(t1);    // the game's own frame, display-encoded
Texture2D<float4> Labels : register(t2);      // two badges, straight alpha: the original's at the top, PushFPS Native's below it
SamplerState Linear : register(s0);
RWTexture2D<float> PlaneY : register(u0);
RWTexture2D<float2> PlaneUV : register(u1);

cbuffer Params : register(b0) {
    float2 outSize;
    float2 srcSize;
    float4 madeDst;           // x, y, w, h in output pixels
    float4 madeSrc;           // x, y, w, h in source pixels
    float4 origDst;
    float4 origSrc;
    uint mode;                // 0 one picture, 1 split, 2 side by side, 3 vertical, 4 reveal
    float lineX;              // split: original left of it; reveal: PushFPS Native left of it
    float lineCentre;         // where the divider or the reveal's line is drawn (may lie off the picture)
    float k;                  // the output's height / 1080: the size of the decorations
    float4 label0;            // where the original's badge goes (w, h = 0: none)
    float4 label1;            // where PushFPS Native's badge goes
    float2 labelTex;          // the badges' texture size
    float2 pad;
};

static const float3 kGreen = float3(0.537f, 0.961f, 0.165f);   // #89F52A
static const float3 kGraphite = float3(0.106f, 0.106f, 0.125f);

bool inside(float2 p, float4 r) { return p.x >= r.x && p.y >= r.y && p.x < r.x + r.z && p.y < r.y + r.w; }

// The source at output pixel p, mapped from `dst` to `src`; four taps when it is shrunk a lot.
float3 sampleRect(Texture2D<float4> tex, float2 p, float4 dst, float4 src) {
    const float2 scale = src.zw / max(dst.zw, 1e-3f);
    const float2 s = src.xy + (p - dst.xy) * scale;
    float3 c;
    if (max(scale.x, scale.y) > 1.5f) {
        const float2 q = scale * 0.25f;
        c = 0.25f * (tex.SampleLevel(Linear, (s + float2(-q.x, -q.y)) / srcSize, 0).rgb + tex.SampleLevel(Linear, (s + float2(q.x, -q.y)) / srcSize, 0).rgb +
                     tex.SampleLevel(Linear, (s + float2(-q.x, q.y)) / srcSize, 0).rgb + tex.SampleLevel(Linear, (s + float2(q.x, q.y)) / srcSize, 0).rgb);
    } else {
        c = tex.SampleLevel(Linear, s / srcSize, 0).rgb;
    }
    return saturate(c);
}

// The picture at p, and which one it is (0 the original, 1 PushFPS Native, -1 the background).
float3 picture(float2 p, out int side) {
    side = -1;
    float3 c = float3(0, 0, 0);
    if (mode == 1) {
        side = p.x < lineX ? 0 : 1;
    } else if (mode == 4) {
        side = p.x < lineX ? 1 : 0;
    } else if (mode == 0) {
        side = inside(p, madeDst) ? 1 : -1;
    } else {
        side = inside(p, origDst) ? 0 : (inside(p, madeDst) ? 1 : -1);
    }
    if (side == 0) c = sampleRect(Original, p, origDst, origSrc);
    else if (side == 1) c = sampleRect(Made, p, madeDst, madeSrc);
    return c;
}

// A badge over the picture; in the split and the reveal only over its own picture.
float3 badge(float2 p, int side, float3 c) {
    float3 o = c;
    const bool cut = mode == 1 || mode == 4;
    if (label0.z > 0 && inside(p, label0) && (!cut || side == 0)) {
        const float4 b = Labels.Load(int3(int2(p - label0.xy), 0));
        o = lerp(o, b.rgb, b.a);
    }
    if (label1.z > 0 && inside(p, label1) && (!cut || side == 1)) {
        const float4 b = Labels.Load(int3(int2(p - label1.xy) + int2(0, int(label0.w)), 0));
        o = lerp(o, b.rgb, b.a);
    }
    return o;
}

// The split's divider (a white core between two dark edges) or the reveal's line (a white core in a
// green glow, with a round graphite handle and two chevrons in the middle).
float3 decorate(float2 p, float3 c) {
    float3 o = c;
    const float dx = abs(p.x - lineCentre);
    if (mode == 1) {
        if (dx < 1.5f * k + 0.5f) o = float3(1, 1, 1);
        else if (dx < 2.5f * k + 0.5f) o = lerp(o, float3(0, 0, 0), 0.6f);
    } else if (mode == 4) {
        const float glow = exp(-dx * dx / (2.0f * (6.0f * k) * (6.0f * k)));
        o = lerp(o, kGreen, 0.55f * glow);
        if (dx < 1.5f * k + 0.5f) o = float3(1, 1, 1);
        const float2 h = float2(lineCentre, outSize.y * 0.5f);
        const float r = length(p - h), radius = 22.0f * k;
        if (r < radius) {
            o = kGraphite;
            // Chevrons pointing left and right: two V shapes either side of the middle.
            const float2 d = p - h;
            const float ax = abs(d.x), ay = abs(d.y);
            const float arm = abs((ax - 4.0f * k) - (6.0f * k - ay));      // distance from the line of the V's arm
            if (ax > 3.0f * k && ax < 11.0f * k && ay < 6.5f * k && arm < 1.6f * k) o = float3(1, 1, 1);
        } else if (r < radius + 2.0f * k) {
            o = kGreen;
        }
    }
    return o;
}

float3 colourAt(float2 p) {
    int side;
    float3 c = picture(p, side);
    c = badge(p, side, c);
    return decorate(p, c);
}

float lumaOf(float3 c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint2 blocks = uint2(outSize) >> 1;
    if (id.x >= blocks.x || id.y >= blocks.y) return;
    const int2 q = int2(id.xy) * 2;
    float3 sum = float3(0, 0, 0);
    [unroll] for (int j = 0; j < 4; ++j) {
        const int2 o = int2(j & 1, j >> 1);
        const float3 c = colourAt(float2(q + o) + 0.5f);
        PlaneY[q + o] = (16.0f + 219.0f * lumaOf(c)) / 255.0f;
        sum += c;
    }
    const float3 a = sum * 0.25f;
    const float y = lumaOf(a);
    const float cb = (a.b - y) / 1.8556f, cr = (a.r - y) / 1.5748f;
    PlaneUV[int2(id.xy)] = float2((128.0f + 224.0f * cb) / 255.0f, (128.0f + 224.0f * cr) / 255.0f);
}
