// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement: what its three passes share. The same maths, in the same order, as the reference
// in src/enhance/EnhanceRules.h (the build compares the two picture by picture): change both together.

// The numbers both use, under the same names (scripts/check_shader_constants.py compares them).
static const float kShoulderStart = 0.75;
static const float kShoulderRate = 5.778;
static const float kPerceptualGamma = 2.2;
static const float kColorKnee = 0.25;
static const float kColorFloor = 0.02;
static const float kHueFrom = 0.02;
static const float kHueTo = 0.10;
static const float kSoftSmall = 0.1;
static const float kSoftMost = 10.0;
static const float kCapBlendFrom = 0.01;
static const float kCapBlendTo = 0.03;
static const float kGuideEdge = 16.0;

float Luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float SrgbEncode1(float c)
{
    c = max(c, 0.0);
    return c <= 0.0031308 ? 12.92 * c : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}
float3 SrgbEncode(float3 c) { return float3(SrgbEncode1(c.r), SrgbEncode1(c.g), SrgbEncode1(c.b)); }
float SrgbDecode1(float c) { return c <= 0.04045 ? c / 12.92 : pow(max((c + 0.055) / 1.055, 0.0), 2.4); }
float3 SrgbDecode(float3 c) { return float3(SrgbDecode1(c.r), SrgbDecode1(c.g), SrgbDecode1(c.b)); }

// Bright values bent under 1 by a soft shoulder that starts at three quarters.
float Shoulder(float x) { return x <= kShoulderStart ? x : kShoulderStart + (1.0 - kShoulderStart) * (1.0 - exp(-kShoulderRate * (x - kShoulderStart))); }
float3 EncodeProxy(float3 original)
{
    const float3 o = max(original, 0.0);
    return SrgbEncode(float3(Shoulder(o.r), Shoulder(o.g), Shoulder(o.b)));
}
