// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What every library's front does when the game has finished a frame (DXGI's Present, Direct3D 9's
// Present, OpenGL's SwapBuffers, Vulkan's vkQueuePresentKHR): the game's own frame rate limit, a free
// shared texture, the library's own copy into it, the hand-over to the engine and, with Lower delay
// on, a wait until the game's graphics card has finished the frame before (so frames never pile up
// in the game's own queue).
#pragma once
#include <windows.h>

#include "../core/Log.h"
#include "../core/Pacing.h"
#include "../engine/Engine.h"
#include "../engine/Store.h"

namespace pfn {

class Deliverer {
public:
    Deliverer() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        freq_ = double(f.QuadPart);
    }

    // `copy(slot, waitFree, signalReady)` does the library's copy into the engine's shared texture
    // `slot`: on the graphics card it waits for `waitFree` on the engine's free fence before writing
    // and signals `signalReady` on the ready fence after it, and returns Gpu; a copy through the
    // processor uploads with engine.submitPixels itself and returns Cpu; a copy that hands the texture
    // over with its keyed mutex (Direct3D 10) returns Keyed; Failed gives the slot back.
    // Returns false when no texture was free (doNotWait, or one second passed).
    enum class Copied { Gpu, Cpu, Keyed, Failed };
    // Set by a copy that also copied the game's depth into the slot's depth twin: its convention
    // (Engine::submit's `depth`). Cleared after every frame.
    int depth = 0;
    template <class CopyFn>
    bool deliver(Engine& engine, UINT sync, UINT flags, bool doNotWait, CopyFn&& copy) {
        // PushFPS Native's own graphics device is gone: nothing is copied or waited for any more. The game
        // gets the device's state from its own Present (the caller returns engine.status()).
        if (engine.lost()) {
            engine.notHanded();
            return true;
        }
        engine.maintain();
        const Settings s = Store::get().settings();
        if (s.enabled && s.fpsLimit > 0) {
            const double start = now();
            const double wait = limiter_.wait(start, s.fpsLimit);
            if (wait > 0.0) {
                if (wait > 0.002) Sleep(DWORD((wait - 0.0015) * 1000.0));
                while (now() < start + wait) YieldProcessor();
            }
        }
        UINT64 freeValue = 0;
        const int slot = engine.acquire(doNotWait ? 0 : 1000, freeValue);
        if (slot < 0) {
            if (engine.lost()) {            // gone while this present waited
                engine.notHanded();
                return true;
            }
            if (doNotWait) return false;
            ++dropped_;
            if (dropped_ < 10 || (dropped_ % 600) == 0) PFN_LOG("a frame was dropped: nothing was free for 1 s (%u so far)", dropped_);
            engine.notHanded();
            return false;
        }
        // The texture's last reader has to be done with it before the game writes into it. The copy waits for
        // that on the game's graphics queue; it is asked here first, with a deadline, so that a reader that
        // never finishes cannot hold that queue up. (Nearly always done long before: one read of a counter.)
        if (freeValue && !engine.keyedMutex() && !engine.processorSync() && !engine.waitFree(freeValue, 1000)) {
            engine.busy(slot, freeValue);
            engine.notHanded();
            return true;
        }
        const UINT64 ready = engine.nextReadyValue();
        switch (copy(slot, freeValue, ready)) {
        case Copied::Gpu:
            engine.submit(slot, ready, sync, flags, depth);
            // Lower delay: the game's next frame starts only once its graphics card has finished the
            // previous one, so at most one of its frames is ever on the way.
            if (s.enabled && s.lowLatency && lastReady_) engine.waitReady(lastReady_, 250);
            lastReady_ = ready;
            break;
        case Copied::Keyed:
            engine.submit(slot, 0, sync, flags);
            break;
        case Copied::Cpu:
            break;           // submitted by the copy itself, already finished
        case Copied::Failed:
            engine.giveBack(slot);
            engine.notHanded();
            break;
        }
        depth = 0;
        return true;
    }

private:
    double now() const {
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        return double(t.QuadPart) / freq_;
    }
    FrameLimiter limiter_;
    double freq_ = 1;
    UINT dropped_ = 0;
    UINT64 lastReady_ = 0;
};

}  // namespace pfn
