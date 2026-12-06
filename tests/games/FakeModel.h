// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What the build's stand-in for the model does to a picture, in one place: the stand-in's shader
// (fake_model.hlsl) does it on the graphics card, tests/integration/CheckEnhance.cpp on the processor. It is
// no model, only something whose answer can be worked out: colour gains that follow the tone strength, and a
// checker of eight pixels that follows the structure strength (so a picture that came back shifted, flipped
// or with the wrong strengths does not pass).
#pragma once

namespace fakemodel {

inline constexpr float kGainR = 1.10f, kGainG = 1.02f, kGainB = 0.94f;
inline constexpr float kLift = 0.04f;

inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
// One channel of the answer for the pixel at (x, y); `given` and the result are the stored values, 0..1.
inline float answer(float given, int channel, unsigned x, unsigned y, float tone, float structure) {
    const float gains[3] = {kGainR, kGainG, kGainB};
    const float gain = 1.0f + (gains[channel] - 1.0f) * tone;
    const float lift = structure * kLift * ((((x >> 3) + (y >> 3)) & 1u) ? 1.0f : -1.0f);
    return clamp01(given * gain + lift);
}

}  // namespace fakemodel
