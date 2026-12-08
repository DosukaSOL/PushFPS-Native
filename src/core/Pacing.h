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

// Adaptive frame generation: the moments of one pair (shares of the game's frame, 0 = frame A itself)
// at which frames are shown, for `ratio` frames shown per game frame (at most `maxTicks`). `carry` is
// where the first moment falls (from the pair before); next() gives where it falls in the next pair, so
// the moments stay one output interval apart across pairs.
class OutputClock {
public:
    static constexpr double kSnap = 0.02;      // a moment this close to A shows A itself
    int ticks(double ratio, int maxTicks, double* out) {
        ratio_ = ratio;
        if (ratio < 1.05) { carry_ = 0; return 0; }
        if (carry_ < 0 || carry_ >= 1.0 / ratio) carry_ = 0;
        int n = 0;
        for (double p = carry_; p < 1.0 - 1e-6 && n < maxTicks; p += 1.0 / ratio) out[n++] = p < kSnap ? 0.0 : p;
        last_ = n ? out[n - 1] : 0.0;
        return n;
    }
    // After the pair's moments were shown.
    void next() { carry_ = ratio_ >= 1.05 ? std::max(last_ + 1.0 / ratio_ - 1.0, 0.0) : 0.0; }
    void reset() { carry_ = 0; }

private:
    double carry_ = 0, ratio_ = 0, last_ = 0;
};

// Even frame timing (Settings::evenTiming): how long after a real frame's arrival its first frame is
// shown, learned from how long frames have taken to be ready. Without it the frames of a pair are spread
// from the moment the engine is ready, so every change in how long that took (a copy that waited, a busy
// processor) moves the whole pair and makes the gaps between frames uneven. With it they are spread from
// the arrival plus a delay that almost every frame is ready within: the 95th percentile of the last
// second's readings. A higher reading raises it at once (a frame that is late is shown late anyway);
// lower readings bring it down slowly (kLower a reading), so one quick frame does not undo it; with fewer
// than kFew readings in the last second it stays as it is. Never more than the cap given with each
// reading, and the caller limits it again for each pair so a pair always ends before the next real frame
// is due (wait()). The idea is the "pair phase" of the engine PushFPS is built on (Veyra's), written here
// for a game's own frames. Pure: times in seconds, given by the caller.
class PresentPhase {
public:
    static constexpr int kKeep = 256;           // readings kept (a second at up to 256 frames a second)
    static constexpr int kFew = 8;              // fewer readings in the last second: the delay is kept
    static constexpr double kWindow = 1.0;      // readings older than this are not counted
    static constexpr double kLower = 0.00025;   // how far one reading can bring the delay down
    static constexpr double kGap = 0.25;        // no reading for this long (a pause): start again
    static constexpr double kRoom = 0.002;      // what is left free for the presents at the end of a pair

    // A frame that arrived at `arrived` was ready `took` seconds later. `cap`: the most the delay may be.
    void observe(double arrived, double took, double cap) {
        if (count_ > 0 && arrived - times_[(next_ + kKeep - 1) % kKeep] > kGap) reset();
        if (!(took >= 0.0) || !(cap > 0.0)) return;
        times_[next_] = arrived;
        took_[next_] = took;
        next_ = (next_ + 1) % kKeep;
        count_ = std::min(count_ + 1, kKeep);
        double recent[kKeep];
        int n = 0;
        for (int k = 0; k < count_; ++k) {
            const int at = (next_ + kKeep - 1 - k) % kKeep;
            if (arrived - times_[at] > kWindow) break;
            recent[n++] = took_[at];
        }
        if (n < kFew) { delay_ = std::min(delay_, cap); return; }
        std::sort(recent, recent + n);
        const double p95 = std::min(recent[int(std::ceil(0.95 * n)) - 1], cap);
        delay_ = p95 > delay_ ? p95 : std::max(p95, delay_ - kLower);
    }
    double delay() const { return delay_; }
    // How long after its arrival this pair's first frame waits: the delay, but never so long that the pair,
    // `span` seconds from its first frame to its last, ends later than kRoom before the next real frame is
    // due, one `interval` after this one.
    double wait(double interval, double span) const {
        if (interval <= 0.0) return 0.0;
        return std::clamp(std::min(delay_, interval - span - kRoom), 0.0, delay_);
    }
    void reset() { count_ = 0; next_ = 0; delay_ = 0.0; }

private:
    double times_[kKeep] = {};
    double took_[kKeep] = {};
    int count_ = 0, next_ = 0;
    double delay_ = 0.0;
};

}  // namespace pfn
