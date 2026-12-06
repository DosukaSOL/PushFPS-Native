// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The stand-in for the model (tests only): FakeModel.h's answer, on the graphics card.
cbuffer Constants : register(b0)
{
    uint2 size;
    float tone;
    float structure;
};
Texture2D<float4> Color : register(t0);
RWTexture2D<unorm float4> Output : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x < size.x && id.y < size.y)
    {
        const float3 given = Color[id.xy].rgb;
        const float3 gain = 1.0 + (float3(1.10, 1.02, 0.94) - 1.0) * tone;
        const float lift = structure * 0.04 * ((((id.x >> 3) + (id.y >> 3)) & 1u) != 0u ? 1.0 : -1.0);
        Output[id.xy] = float4(saturate(given * gain + lift), 1.0);
    }
}
