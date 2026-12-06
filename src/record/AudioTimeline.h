// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// One sound source's samples on the recording's clock (pure, tested on its own). Windows hands sound
// over in packets stamped with the time their first sample was captured; this lays them end to end at
// 48 kHz stereo 16-bit, takes small clock jitter as contiguous, fills a real gap with silence (a game
// that is quiet sends nothing at all), drops what overlaps what was already handed out, and gives the
// recorder continuous blocks up to a moment it chooses (a little behind now, so late packets still fit).
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace pfn::rec {

class AudioTimeline {
public:
    static constexpr int kRate = 48000;
    static constexpr int kChannels = 2;
    static constexpr int64_t kJitterFrames = kRate / 50;       // 20 ms either way counts as contiguous

    // The clock's origin (100 ns units, the same clock as push()'s times).
    void start(int64_t origin) {
        origin_ = origin;
        next_ = 0;
        pendingStart_ = 0;
        pending_.clear();
        started_ = true;
    }
    bool started() const { return started_; }
    // A packet of `frames` frames whose first was captured at `time`; `pcm` null for silence.
    void push(int64_t time, const int16_t* pcm, size_t frames) {
        if (!started_ || frames == 0) return;
        // pending_ always starts at next_ (take() trims it there), so its end is the first free frame.
        const int64_t end = pendingStart_ + int64_t(pending_.size() / kChannels);
        int64_t at = frameAt(time);
        if (at > end - kJitterFrames && at < end + kJitterFrames) at = end;   // jitter: laid end to end
        size_t skip = 0;
        if (at > end) pending_.resize(pending_.size() + size_t(at - end) * kChannels, 0);   // a gap: silence up to it
        else if (at < end) skip = size_t(std::min<int64_t>(end - at, int64_t(frames)));    // overlaps what is there: dropped
        if (skip >= frames) return;
        const size_t off = pending_.size();
        pending_.resize(off + (frames - skip) * kChannels);
        if (pcm) std::memcpy(&pending_[off], pcm + skip * kChannels, (frames - skip) * kChannels * sizeof(int16_t));
        else std::memset(&pending_[off], 0, (frames - skip) * kChannels * sizeof(int16_t));
    }
    // Everything from position() up to the moment `until` (silence where nothing came), into `out`
    // (replaced). Returns the frame index of out's first frame.
    int64_t take(int64_t until, std::vector<int16_t>& out) {
        out.clear();
        const int64_t first = next_;
        if (!started_) return first;
        const int64_t limit = frameAt(until);
        if (limit <= next_) return first;
        out.resize(size_t(limit - next_) * kChannels, 0);
        const int64_t pendEnd = pendingStart_ + int64_t(pending_.size() / kChannels);
        const int64_t a = std::max(next_, pendingStart_), b = std::min(limit, pendEnd);
        if (b > a) std::memcpy(&out[size_t(a - next_) * kChannels], &pending_[size_t(a - pendingStart_) * kChannels], size_t(b - a) * kChannels * sizeof(int16_t));
        next_ = limit;
        // What was handed out leaves the pending samples.
        if (pendEnd <= next_) {
            pending_.clear();
            pendingStart_ = next_;
        } else if (pendingStart_ < next_) {
            pending_.erase(pending_.begin(), pending_.begin() + ptrdiff_t(size_t(next_ - pendingStart_) * kChannels));
            pendingStart_ = next_;
        }
        return first;
    }
    int64_t position() const { return next_; }
    int64_t frameAt(int64_t time) const { return (time - origin_) * kRate / 10000000; }

private:
    int64_t origin_ = 0;
    int64_t next_ = 0;            // the next frame to hand out
    int64_t pendingStart_ = 0;    // the frame index of pending_'s first frame
    std::vector<int16_t> pending_;
    bool started_ = false;
};

}  // namespace pfn::rec
