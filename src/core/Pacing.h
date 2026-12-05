// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// When to show the frames made between two real frames, for the VRR / tearing pacing: the game's
// frame interval is followed by a slow average that ignores single hitches, and the frames in
// between are spread evenly over it. With V-Sync pacing every frame simply waits for its refresh.
// Pure: times in seconds, given by the caller.
#pragma once
#include <algorithm>
#include <cmath>

namespace pfn {

class FramePacer {
public:
    // A real frame arrived at time `now`. Returns the interval the in-between frames are spread over.
    double realFrame(double now) {
        if (last_ > 0.0) {
            const double d = now - last_;
            if (d > 0.0 && d < kGap) {
                if (interval_ <= 0.0) interval_ = d;
                else {
                    // A hitch moves the average only a little; a new steady rate moves it within a second.
                    const double clamped = std::clamp(d, interval_ * 0.5, interval_ * 2.0);
                    interval_ += (clamped - interval_) * kFollow;
                }
            } else {
                interval_ = 0.0;              // a pause (loading, alt-tab): start again
            }
        }
        last_ = now;
        return interval_;
    }
    double interval() const { return interval_; }
    // When frame k of m (1..m-1 in between, m the real one) is due, counted from the real frame's arrival.
    double dueAfter(int k, int m) const { return interval_ <= 0.0 ? 0.0 : interval_ * double(k - 1) / double(m); }
    void reset() { last_ = 0.0; interval_ = 0.0; }

    static constexpr double kGap = 0.25;    // a longer gap is a pause, not a frame interval
    static constexpr double kFollow = 0.1;

private:
    double last_ = 0.0;
    double interval_ = 0.0;
};

// The game's own frame rate limit: the next frame may start at `next`, which moves on by one interval
// a frame and never falls further behind than one interval (so a slow stretch is not made up by a burst).
class FrameLimiter {
public:
    // Returns how long to wait before the frame presented at `now` may go on (0 = at once).
    double wait(double now, int fps) {
        if (fps <= 0) { next_ = 0.0; return 0.0; }
        const double interval = 1.0 / double(fps);
        if (next_ <= 0.0 || now - next_ > interval) next_ = now;
        const double w = std::max(next_ - now, 0.0);
        next_ += interval;
        return w;
    }

private:
    double next_ = 0.0;
};

}  // namespace pfn
