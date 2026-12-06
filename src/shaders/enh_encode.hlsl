// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement, first pass: the game's frame brought to the size the model works at, as the
// picture itself in linear light (Low) and encoded the way the model expects it (Proxy).
#include "enh_common.hlsli"

cbuffer Constants : register(b0)
{
    uint2 modelSize;
    uint2 fullSize;
};
Texture2D<float4> Source : register(t0);
RWTexture2D<unorm float4> Proxy : register(u0);
RWTexture2D<float4> Low : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x < modelSize.x && id.y < modelSize.y)
    {
        // The four full-size pixels around this one's centre, by their shares (taken one by one, so the
        // reference in EnhanceRules.h can do exactly the same): the picture as stored, then into linear light.
        const float2 pos = (float2(id.xy) + 0.5) * float2(fullSize) / float2(modelSize) - 0.5;
        const int2 origin = int2(floor(pos));
        const float2 f = frac(pos);
        float3 stored = 0.0;
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 2; ++x)
            {
                const int2 q = clamp(origin + int2(x, y), int2(0, 0), int2(fullSize) - 1);
                stored += Source[uint2(q)].rgb * ((x != 0 ? f.x : 1.0 - f.x) * (y != 0 ? f.y : 1.0 - f.y));
            }
        }
        const float3 picture = SrgbDecode(saturate(stored));
        Low[id.xy] = float4(picture, 1.0);
        Proxy[id.xy] = float4(EncodeProxy(picture), 1.0);
    }
}
