// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// median() of the reference: a 3 x 3 median of each component, indices clamped to the field.
Texture2D<float2> Src : register(t0);
RWTexture2D<float2> Dst : register(u0);

cbuffer Params : register(b0) {
    int2 fieldSize;
    int2 pad;
};

void sort2(inout float a, inout float b) { const float lo = min(a, b), hi = max(a, b); a = lo; b = hi; }

// Median of nine by the classic 19-exchange network (Paeth); only the middle value is used.
float median9(float v[9]) {
    sort2(v[1], v[2]); sort2(v[4], v[5]); sort2(v[7], v[8]);
    sort2(v[0], v[1]); sort2(v[3], v[4]); sort2(v[6], v[7]);
    sort2(v[1], v[2]); sort2(v[4], v[5]); sort2(v[7], v[8]);
    sort2(v[0], v[3]); sort2(v[5], v[8]); sort2(v[4], v[7]);
    sort2(v[3], v[6]); sort2(v[1], v[4]); sort2(v[2], v[5]);
    sort2(v[4], v[7]); sort2(v[4], v[2]); sort2(v[6], v[4]);
    sort2(v[4], v[2]);
    return v[4];
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const int i = int(id.x), j = int(id.y);
    if (i >= fieldSize.x || j >= fieldSize.y) return;
    float xs[9], ys[9];
    int k = 0;
    [unroll] for (int dj = -1; dj <= 1; ++dj) {
        [unroll] for (int di = -1; di <= 1; ++di) {
            const int2 p = clamp(int2(i + di, j + dj), int2(0, 0), fieldSize - 1);
            const float2 v = Src.Load(int3(p, 0));
            xs[k] = v.x;
            ys[k] = v.y;
            ++k;
        }
    }
    Dst[int2(i, j)] = float2(median9(xs), median9(ys));
}
