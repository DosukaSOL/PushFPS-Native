// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The game's depth into PushFPS Native's shared depth texture, as plain 32-bit floats, on the game's own
// device (Direct3D 10 level and up): one full-screen triangle. Not every graphics card shares a texture
// of a depth format, every one shares R32_FLOAT.
Texture2D<float> Depth : register(t0);

float4 VSMain(uint id : SV_VertexID) : SV_Position {
    const float2 p = float2((id << 1) & 2, id & 2);
    return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
}

float PSMain(float4 p : SV_Position) : SV_Target { return Depth.Load(int3(int2(p.xy), 0)); }
