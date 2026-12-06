// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement: the motion the model is given. For each of the model's pixels, where that place
// was in the frame before, as an offset in the model's own pixels. From the frame generation's backward
// field (the newer frame to the older); nothing for a pair that is a cut, and nothing without a frame
// before. The same statements as enhance::motionFor (src/enhance/EnhanceRules.h) and fg::fieldAt.
#include "fg_common.hlsli"

cbuffer Constants : register(b0)
{
    uint2 modelSize;
    uint2 fullSize;
    int2 fieldSize;
    uint hasField;      // 0: no frame before (all zero)
    uint pad0;
};
Texture2D<float2> FieldG : register(t0);
StructuredBuffer<float> Stats : register(t1);
RWTexture2D<float2> Motion : register(u0);

// fg::fieldAt: the field at a position of the game's picture (in its pixels), in the game's pixels.
float2 fieldAt(float x, float y)
{
    const float bs = float(kBlock * 2);
    const float gx = clamp(x / bs - 0.5f, 0.0f, float(fieldSize.x - 1));
    const float gy = clamp(y / bs - 0.5f, 0.0f, float(fieldSize.y - 1));
    const int i0 = int(gx), j0 = int(gy);
    const int i1 = min(i0 + 1, fieldSize.x - 1), j1 = min(j0 + 1, fieldSize.y - 1);
    const float ax = gx - float(i0), ay = gy - float(j0);
    const float2 a = FieldG.Load(int3(i0, j0, 0)), b = FieldG.Load(int3(i1, j0, 0)), c = FieldG.Load(int3(i0, j1, 0)), d = FieldG.Load(int3(i1, j1, 0));
    return ((a * (1 - ax) + b * ax) * (1 - ay) + (c * (1 - ax) + d * ax) * ay) * 2;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x < modelSize.x && id.y < modelSize.y)
    {
        float2 v = float2(0, 0);
        if (hasField != 0 && Stats[kStatCut] == 0)
        {
            const float2 at = (float2(id.xy) + 0.5) * float2(fullSize) / float2(modelSize);
            v = fieldAt(at.x, at.y) * float2(modelSize) / float2(fullSize);
        }
        Motion[id.xy] = v;
    }
}
