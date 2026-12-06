// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Shared by the frame generation's compute shaders. Every constant here has the same name and value
// in src/fg/FgReference.h; scripts/check_shader_constants.py fails the build when they differ.
#ifndef PFN_FG_COMMON
#define PFN_FG_COMMON

static const int kBlock = 8;
static const int kCoarseRange = 8;
static const int kRefineSteps = 3;
static const float kLambda = 0.05f;
static const float kZeroWins = 0.6f;
static const float kZeroBias = 0.012f;
static const float kSameMotion = 0.01f;
static const float kStillEps = 0.004f;
static const uint kStillPairs = 5;
static const float kCutShare = 0.5f;
static const float kCutFloor = 0.02f;
static const float kCutContrast = 0.25f;
static const float kDepthSame = 0.1f;
static const float kDepthTie = 1.5f;
static const float kDepthCovered = 0.25f;

// The statistics buffer the analysis writes and the interpolation reads (floats).
static const uint kStatGainF = 0;      // B onto A: g
static const uint kStatOffsetF = 1;    //           o
static const uint kStatGainB = 2;      // A onto B: g
static const uint kStatOffsetB = 3;    //           o
static const uint kStatMeanA = 4;
static const uint kStatMeanB = 5;
static const uint kStatDevA = 6;
static const uint kStatDevB = 7;
static const uint kStatContrast = 8;
static const uint kStatVariation = 9;
static const uint kStatResidual = 10;
static const uint kStatCut = 11;       // 1 when the pair is a cut
static const uint kStatFast = 12;      // 1 when the cut was found by the residual (the fast-motion response applies)
static const uint kStatCount = 16;

// Same rounding as roundi() in the reference.
int roundi(float v) { return (int)floor(v + 0.5f); }
int2 roundi2(float2 v) { return int2(roundi(v.x), roundi(v.y)); }

// Encoding of the frames: 0 display-encoded SDR, 1 linear scRGB (1.0 = 80 nits), 2 PQ.
float perceptual(float c, uint encoding) {
    if (encoding == 1) return pow(clamp(c * 0.25f, 0.0f, 1.0f), 1.0f / 2.2f);
    return clamp(c, 0.0f, 1.0f);
}
float lumaOf(float3 rgb, uint encoding) {
    return 0.2126f * perceptual(rgb.r, encoding) + 0.7152f * perceptual(rgb.g, encoding) + 0.0722f * perceptual(rgb.b, encoding);
}

#endif
