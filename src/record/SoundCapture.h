// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Sound for recordings, through Windows' audio (WASAPI), as 48 kHz stereo 16-bit on the recording's
// clock: the game's own sound (process loopback: only what this process and its children play, never
// other programs; Windows 10 2004 or newer), or the default microphone. Each runs a thread of its own
// and lays its packets on an AudioTimeline.
#pragma once
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "AudioTimeline.h"

namespace pfn::rec {

class SoundCapture {
public:
    enum class Source { Game, Microphone };
    ~SoundCapture();
    // Starts capturing; `origin` is the recording clock's zero (100 ns, QueryPerformanceCounter's time).
    // False (with why) when Windows does not give that sound.
    bool start(Source source, int64_t origin, std::string& why);
    void stop();
    bool running() const { return thread_.joinable(); }
    // Everything captured up to `until` (silence where nothing came). Returns out's first frame index.
    int64_t take(int64_t until, std::vector<int16_t>& out);
    // The timeline's frame index of a moment, and the next frame take() hands out.
    int64_t frameAt(int64_t time) {
        std::lock_guard<std::mutex> lock(mutex_);
        return timeline_.frameAt(time);
    }
    int64_t position() {
        std::lock_guard<std::mutex> lock(mutex_);
        return timeline_.position();
    }

private:
    void main(Source source);
    std::thread thread_;
    HANDLE ready_ = nullptr;         // set once the thread knows whether it captures
    std::atomic<int> state_{0};      // 0 starting, 1 capturing, 2 failed
    std::string why_;                // with state_ 2, written before ready_ is set
    std::atomic<bool> quit_{false};
    std::mutex mutex_;
    AudioTimeline timeline_;
};

// The time QueryPerformanceCounter gives now, in 100 ns units (the clock WASAPI stamps packets with).
int64_t now100ns();

}  // namespace pfn::rec
