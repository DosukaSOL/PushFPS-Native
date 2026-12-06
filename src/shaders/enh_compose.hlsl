// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement, third pass: what the model changed, brought to the full-size picture along the
// picture's own edges, shaped by the user's controls and laid over the game's frame.
#include "enh_common.hlsli"

cbuffer Constants : register(b0)
{
    uint2 modelSize;
    uint2 fullSize;
    float total, brighten, darken, color;           // fractions: 1 = as the model made it
    float shadows, midtones, highlights, hue;
    float maxBrighten, maxDarken;                   // 0 = no limit
    uint splitX;                                    // left of this column the frame is shown as the game made it; 0 none
    uint shape;                                     // 1: any of shadows, midtones, highlights, hue or the limits is in use
};
Texture2D<float4> Source : register(t0);    // the game's frame
Texture2D<float4> Low : register(t1);       // the picture the model was given, linear
Texture2D<float4> Change : register(t2);    // what the model changed
RWTexture2D<unorm float4> Enhanced : register(u0);

float Perceptual(float y) { return pow(max(y, 0.0), 1.0 / kPerceptualGamma); }
float LinearOf(float p) { return pow(max(p, 0.0), kPerceptualGamma); }

float3 ColorDelta(float3 base, float3 delta)
{
    float3 result = delta;
    if (color != 1.0)
    {
        const float dy = Luma(delta);
        const float3 chroma = delta - dy;
        float gain = color;
        if (color > 1.0)
        {
            const float level = max(Luma(base), kColorFloor);
            const float peak = max(abs(chroma.r), max(abs(chroma.g), abs(chroma.b)));
            gain = 1.0 + (color - 1.0) * kColorKnee / (kColorKnee + peak / level);
        }
        result = dy + chroma * gain;
    }
    return result;
}

float3 ShapeDelta(float3 base, float3 delta)
{
    const float yb = Luma(base);
    const float t = saturate(Perceptual(yb));
    delta *= shadows * (1.0 - t) * (1.0 - t) + midtones * 2.0 * t * (1.0 - t) + highlights * t * t;
    if (hue != 1.0)
    {
        const float dy = Luma(delta);
        float3 dc = delta - dy;
        const float3 cb = base - yb;
        const float len = length(cb);
        const float weight = smoothstep(kHueFrom, kHueTo, len / max(abs(yb), 1e-4));
        if (len > 1e-6 && weight > 0.0)
        {
            const float3 dir = cb / len;
            const float along = dot(dc, dir);
            dc = along * dir + (dc - along * dir) * (1.0 + (hue - 1.0) * weight);
            delta = dy + dc;
        }
    }
    return delta;
}

float SoftKeep(float x)
{
    return x < kSoftSmall ? 1.0 - x * x / 3.0 + 2.0 * x * x * x * x / 15.0 : (1.0 - 2.0 / (exp(2.0 * min(x, kSoftMost)) + 1.0)) / max(x, kSoftSmall);
}

float3 CapDelta(float3 base, float3 delta)
{
    const float yb = Luma(base), dy = Luma(delta);
    const float cap = dy > 0.0 ? maxBrighten : maxDarken;
    float keep = 1.0;
    if (cap > 0.0 && abs(dy) > 1e-7)
    {
        const float pb = Perceptual(yb), change = abs(Perceptual(yb + dy) - pb);
        keep = SoftKeep(change / cap);
        const float blend = smoothstep(kCapBlendFrom, kCapBlendTo, change);
        if (blend > 0.0)
        {
            const float limited = (dy > 0.0 ? 1.0 : -1.0) * change * keep;
            keep = lerp(keep, saturate((LinearOf(pb + limited) - yb) / dy), blend);
        }
    }
    return delta * keep;
}

float ShadowSafe(float base, float rawDelta, float requestedDelta)
{
    const float anchorDelta = min(rawDelta, 0.0);
    const float anchor = base + anchorDelta;
    float result = base + requestedDelta;
    if (base >= 0.0 && anchor > 0.0 && requestedDelta < anchorDelta) result = anchor / (1.0 + (anchorDelta - requestedDelta) / anchor);
    return result;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x < fullSize.x && id.y < fullSize.y)
    {
        const float4 game = Source[id.xy];
        float3 shown = game.rgb;
        if (total != 0.0 && !(splitX > 0 && id.x < splitX))
        {
            const float3 base = SrgbDecode(saturate(game.rgb));
            // The change at this pixel: from the four model-size pixels around it, each counted by its
            // bilinear share, less where the picture there differs from this pixel.
            const bool sameSize = modelSize.x == fullSize.x && modelSize.y == fullSize.y;
            const float2 pos = (float2(id.xy) + 0.5) * float2(modelSize) / float2(fullSize) - 0.5;
            const int2 origin = int2(floor(pos));
            const float2 f = frac(pos);
            float3 delta = 0.0;
            float weights = 0.0;
            for (int y = 0; y < 2; ++y)
            {
                for (int x = 0; x < 2; ++x)
                {
                    const int2 q = clamp(origin + int2(x, y), int2(0, 0), int2(modelSize) - 1);
                    float weight = (x != 0 ? f.x : 1.0 - f.x) * (y != 0 ? f.y : 1.0 - f.y);
                    if (!sameSize) weight /= 1.0 + kGuideEdge * Luma(abs(base - Low[uint2(q)].rgb));
                    delta += Change[uint2(q)].rgb * weight;
                    weights += weight;
                }
            }
            delta /= max(weights, 1e-6);
            const float3 raw = delta;
            if (darken != 1.0 || brighten != 1.0) delta = min(delta, 0.0) * darken + max(delta, 0.0) * brighten;
            delta = ColorDelta(base, delta);
            if (shape != 0) delta = ShapeDelta(base, delta);
            delta *= total;
            if (shape != 0 && (maxBrighten != 0.0 || maxDarken != 0.0)) delta = CapDelta(base, delta);
            const float3 result = max(0.0, float3(ShadowSafe(base.r, raw.r, delta.r), ShadowSafe(base.g, raw.g, delta.g), ShadowSafe(base.b, raw.b, delta.b)));
            shown = SrgbEncode(result);
        }
        Enhanced[id.xy] = float4(saturate(shown), 1.0);
    }
}
