// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Who may touch one of the engine's shared textures, and who holds its keyed mutex. The game's thread and
// the presenter thread hand each texture back and forth; every hand-over goes through one of the steps
// below, which refuses (and counts) anything that is not allowed from the state the texture is in. The
// two rules everything else follows from:
//
//   - the presenter reads a texture only while it owns it (Reading or Held), and with a keyed mutex only
//     after AcquireSync gave it the key;
//   - ReleaseSync is called only for a key that AcquireSync gave, exactly once.
//
// A hand-over that fails (the key was not handed over in time, the last reader is not done) does not make
// the texture free again on a guess: it is Stuck, nobody reads or writes it, and the presenter tries again
// later. Pure, so every state and every step is tested (tests/unit/OwnershipTests.cpp); the engine counts
// refused steps, and the build fails when a test game's log reports one.
#pragma once
#include <cstdint>

namespace pfn::own {

enum class State {
    Free,       // the game may take it
    Writing,    // the game is copying a frame into it
    Queued,     // handed over, waiting for the presenter
    Reading,    // the presenter is using it for the frame being shown
    Held,       // the presenter keeps it as the older frame of the next pair
    Stuck       // a hand-over failed: nobody touches it until it is reclaimed, or made anew
};

enum class Stuck {
    None,
    KeyNotHandedOver,   // AcquireSync(1) timed out: the game still has the key, or never released it
    KeyAbandoned,       // the keyed mutex was abandoned (the other device is gone): never reclaimed
    FreeNotDone         // the presenter's last reading of it has not finished on the graphics card
};

// What taking the keyed mutex gave.
enum class Key { NotKeyed, Owned, TimedOut, Abandoned, Failed };

struct Slot {
    State state = State::Free;
    Stuck stuck = Stuck::None;
    bool key = false;               // the presenter holds the keyed mutex
    uint64_t freeValue = 0;         // the game's next copy into it waits for this on the free fence
    uint64_t pendingFree = 0;       // Stuck::FreeNotDone: the value the free fence has to reach
};

// Counted for the whole session, written to the log when the engine ends and shown in the diagnostics.
struct Counters {
    unsigned violations = 0;        // a step that was not allowed from the texture's state (a bug: never expected)
    unsigned keyTimeouts = 0;
    unsigned keyAbandoned = 0;
    unsigned readyTimeouts = 0;     // the game's copy did not finish in time: the frame was not read
    unsigned freeTimeouts = 0;
    unsigned staleFrames = 0;       // a frame for textures that were made anew since: not read (counted by the engine)
    unsigned reclaimed = 0;
    unsigned pauseTimeouts = 0;     // the presenter did not stop in time: the change that needed it was not made
    unsigned lostFrames = 0;        // frames not shown because the graphics device was gone
    unsigned unavailable() const { return keyTimeouts + keyAbandoned + readyTimeouts + staleFrames + lostFrames; }
};

namespace detail {
inline bool refuse(Counters& c) {
    ++c.violations;
    return false;
}
}  // namespace detail

inline bool mayRead(const Slot& s) { return s.state == State::Reading || s.state == State::Held; }

// ---- The game's thread ----

inline bool gameTakes(Slot& s, Counters& c) {
    if (s.state != State::Free) return detail::refuse(c);
    s.state = State::Writing;
    return true;
}

inline bool gameGivesBack(Slot& s, Counters& c) {
    if (s.state != State::Writing) return detail::refuse(c);
    s.state = State::Free;
    return true;
}

inline bool gameSubmits(Slot& s, Counters& c) {
    if (s.state != State::Writing) return detail::refuse(c);
    s.state = State::Queued;
    return true;
}

// The last reader of a free texture is not done with it and the deadline passed: the game does not write
// into it (and does not queue a wait for it on its own graphics queue).
inline bool gameFindsItBusy(Slot& s, uint64_t pendingFree, Counters& c) {
    if (s.state != State::Writing) return detail::refuse(c);
    s.state = State::Stuck;
    s.stuck = Stuck::FreeNotDone;
    s.pendingFree = pendingFree;
    ++c.freeTimeouts;
    return true;
}

// ---- The presenter ----

// The presenter is about to use a queued frame; `key` is what taking the keyed mutex gave (NotKeyed where
// fences order the two devices). True: it owns the texture and may read it. False: it may not; the texture
// is Stuck, and no ReleaseSync is owed.
inline bool engineTakes(Slot& s, Key key, Counters& c) {
    if (s.state != State::Queued) return detail::refuse(c);
    if (key == Key::NotKeyed || key == Key::Owned) {
        s.state = State::Reading;
        s.key = key == Key::Owned;
        return true;
    }
    s.state = State::Stuck;
    s.key = false;
    if (key == Key::Abandoned) {
        s.stuck = Stuck::KeyAbandoned;
        ++c.keyAbandoned;
    } else {
        s.stuck = Stuck::KeyNotHandedOver;
        ++c.keyTimeouts;
    }
    return false;
}

// The game's copy of a queued frame did not finish before the deadline (its ready value was never
// signalled): the frame is not read. Without a keyed mutex the texture is the game's again at once (its
// next copy is ordered after this one on its own queue).
inline bool frameNotReady(Slot& s, Counters& c) {
    if (s.state != State::Queued) return detail::refuse(c);
    s.state = State::Free;
    ++c.readyTimeouts;
    return true;
}

// A queued frame that is not shown and not read, where no keyed mutex is in the way: taken out of the
// queue at a pause (nothing wrong, not counted), or arriving after the graphics device was lost.
enum class Dropped { AtPause, DeviceLost };
inline bool frameDropped(Slot& s, Dropped why, Counters& c) {
    if (s.state != State::Queued) return detail::refuse(c);
    s.state = State::Free;
    if (why == Dropped::DeviceLost) ++c.lostFrames;
    return true;
}

inline bool engineHolds(Slot& s, Counters& c) {
    if (s.state != State::Reading) return detail::refuse(c);
    s.state = State::Held;
    return true;
}

// The presenter is about to hand the keyed mutex back: ReleaseSync is its very next call. From this moment
// the key is no longer its own, so nothing that goes wrong afterwards (an exception between the call and
// the bookkeeping, a release that runs twice) can release it a second time. True when there is a key to
// hand back. The texture is not read again after this.
inline bool keyGoesBack(Slot& s, Counters& c) {
    if (!mayRead(s)) return detail::refuse(c);
    const bool had = s.key;
    s.key = false;
    return had;
}

struct Released {
    bool ok = false;            // the step was allowed
    bool releaseKey = false;    // ReleaseSync(0) has to be called now: the presenter held the key
};

// The presenter is done with a texture it owned. `freeValue`: the value it signalled on the free fence
// after its last use. `freeDone`: where the game waits for that on the processor (not on its graphics
// queue), whether the fence got there before the deadline; true everywhere else.
inline Released engineReleases(Slot& s, uint64_t freeValue, bool freeDone, Counters& c) {
    Released r;
    if (!mayRead(s)) {
        detail::refuse(c);
        return r;
    }
    r.ok = true;
    r.releaseKey = s.key;
    s.key = false;
    s.freeValue = freeValue;
    if (freeDone) {
        s.state = State::Free;
    } else {
        s.state = State::Stuck;
        s.stuck = Stuck::FreeNotDone;
        s.pendingFree = freeValue;
        ++c.freeTimeouts;
    }
    return r;
}

// A Stuck texture, looked at again by the presenter. KeyNotHandedOver: `key` is what a new AcquireSync(1)
// with no waiting gave; when it gave the key, ReleaseSync(0) is owed at once (returned) and the texture is
// free. FreeNotDone: `freeCompleted` is the free fence's value now. KeyAbandoned is never reclaimed.
inline Released reclaim(Slot& s, Key key, uint64_t freeCompleted, Counters& c) {
    Released r;
    if (s.state != State::Stuck) {
        detail::refuse(c);
        return r;
    }
    r.ok = true;
    bool free = false;
    if (s.stuck == Stuck::KeyNotHandedOver && key == Key::Owned) {
        r.releaseKey = true;
        free = true;
    } else if (s.stuck == Stuck::FreeNotDone && freeCompleted >= s.pendingFree) {
        free = true;
    }
    if (free) {
        s.state = State::Free;
        s.stuck = Stuck::None;
        s.pendingFree = 0;
        ++c.reclaimed;
    }
    return r;
}

// The textures were made anew (a resize, the depth twins, another way of sharing): everything about the
// old ones is forgotten. Only ever with the presenter stopped.
inline void madeAnew(Slot& s) { s = Slot{}; }

}  // namespace pfn::own
