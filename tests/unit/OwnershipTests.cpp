// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Who owns a shared texture and its keyed mutex (src/core/SlotOwnership.h): every step from every state,
// and long random runs of a game thread and a presenter with every kind of failure thrown in, in which
// a pretend keyed mutex and a pretend texture check that nobody reads what they do not own and nobody
// releases a key they do not hold.
#include <cstdio>
#include <string>
#include <vector>

#include "../../src/core/SlotOwnership.h"

using namespace pfn::own;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

static const State kStates[] = {State::Free, State::Writing, State::Queued, State::Reading, State::Held, State::Stuck};
static const char* name(State s) {
    switch (s) {
    case State::Free: return "Free";
    case State::Writing: return "Writing";
    case State::Queued: return "Queued";
    case State::Reading: return "Reading";
    case State::Held: return "Held";
    default: return "Stuck";
    }
}

// A keyed mutex as DXGI's behaves, as far as the two rules need: one owner at a time, handed over by key.
struct PretendMutex {
    int owner = 0;          // 0 nobody, 1 the game, 2 the presenter
    int key = 0;            // the key it was last released with: 0 the game may take it, 1 the presenter
    int wrongReleases = 0;  // ReleaseSync by a side that does not own it
    bool acquire(int who, int wantKey) {
        if (owner != 0 || key != wantKey) return false;
        owner = who;
        return true;
    }
    void release(int who, int newKey) {
        if (owner != who) { ++wrongReleases; return; }
        owner = 0;
        key = newKey;
    }
};

struct Generator {
    unsigned long long s;
    unsigned next(unsigned n) {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return unsigned((s >> 33) % n);
    }
};

int main() {
    // ---- Every step from every state: allowed from exactly the states it should be ----
    for (State from : kStates) {
        auto fresh = [&] {
            Slot s;
            s.state = from;
            if (from == State::Stuck) s.stuck = Stuck::KeyNotHandedOver;
            return s;
        };
        Counters c;
        Slot s = fresh();
        check(gameTakes(s, c) == (from == State::Free), std::string("the game takes a texture only when it is free (from ") + name(from) + ")");
        s = fresh();
        check(gameGivesBack(s, c) == (from == State::Writing), std::string("the game gives back only what it is writing (from ") + name(from) + ")");
        s = fresh();
        s.key = true;
        check(keyGoesBack(s, c) == (from == State::Reading || from == State::Held) && (s.key == !(from == State::Reading || from == State::Held)),
              std::string("the key goes back only from a texture the presenter owns (from ") + name(from) + ")");
        s = fresh();
        check(gameSubmits(s, c) == (from == State::Writing), std::string("the game hands over only what it wrote (from ") + name(from) + ")");
        s = fresh();
        check(gameFindsItBusy(s, 7, c) == (from == State::Writing), std::string("only a texture the game took can be found busy (from ") + name(from) + ")");
        for (Key k : {Key::NotKeyed, Key::Owned, Key::TimedOut, Key::Abandoned, Key::Failed}) {
            s = fresh();
            const bool got = engineTakes(s, k, c);
            const bool should = from == State::Queued && (k == Key::NotKeyed || k == Key::Owned);
            check(got == should, std::string("the presenter reads only a queued texture whose key it got (from ") + name(from) + ")");
            check(mayRead(s) == (got || from == State::Reading || from == State::Held), "and may read exactly then");
            check(s.key == (got && k == Key::Owned), "and holds the key exactly when AcquireSync gave it");
            if (from == State::Queued && !should) check(s.state == State::Stuck && !mayRead(s), "a failed hand-over leaves the texture stuck, not free");
        }
        s = fresh();
        check(frameNotReady(s, c) == (from == State::Queued), std::string("only a queued frame can be not ready (from ") + name(from) + ")");
        s = fresh();
        check(frameDropped(s, Dropped::AtPause, c) == (from == State::Queued), std::string("only a queued frame is dropped (from ") + name(from) + ")");
        s = fresh();
        check(engineHolds(s, c) == (from == State::Reading), std::string("the presenter holds only what it is reading (from ") + name(from) + ")");
        s = fresh();
        const Released r = engineReleases(s, 9, true, c);
        check(r.ok == (from == State::Reading || from == State::Held), std::string("the presenter releases only what it owns (from ") + name(from) + ")");
        check(!r.releaseKey, "and owes no ReleaseSync for a key it never got");
        if (!r.ok) check(s.state == from, "a refused step changes nothing");
        s = fresh();
        const Released rc = reclaim(s, Key::Owned, 100, c);
        check(rc.ok == (from == State::Stuck), std::string("only a stuck texture is reclaimed (from ") + name(from) + ")");
    }
    {
        // A refused step is counted, and an allowed one is not.
        Counters c;
        Slot s;
        gameSubmits(s, c);
        engineReleases(s, 1, true, c);
        check(c.violations == 2, "refused steps are counted");
        Counters ok;
        Slot t;
        gameTakes(t, ok);
        gameSubmits(t, ok);
        engineTakes(t, Key::Owned, ok);
        engineHolds(t, ok);
        const Released r = engineReleases(t, 5, true, ok);
        check(ok.violations == 0 && r.ok && r.releaseKey && t.state == State::Free && t.freeValue == 5 && !t.key, "the whole round, with a keyed mutex: one ReleaseSync owed, at the end");
        // The key handed back first, as the engine does it: once, however often it is asked.
        Slot u;
        Counters cu;
        gameTakes(u, cu);
        gameSubmits(u, cu);
        engineTakes(u, Key::Owned, cu);
        const bool first = keyGoesBack(u, cu), second = keyGoesBack(u, cu);
        const Released ru = engineReleases(u, 7, true, cu);
        check(first && !second && ru.ok && !ru.releaseKey && cu.violations == 0 && u.state == State::Free, "the key goes back once: asked twice, and by the bookkeeping after, it is handed back one time");
    }
    {
        // What a failed hand-over leaves, and how it comes back.
        Counters c;
        Slot s;
        gameTakes(s, c);
        gameSubmits(s, c);
        check(!engineTakes(s, Key::TimedOut, c) && s.state == State::Stuck && s.stuck == Stuck::KeyNotHandedOver && c.keyTimeouts == 1, "a key not handed over: stuck");
        Released r = reclaim(s, Key::TimedOut, 0, c);
        check(r.ok && !r.releaseKey && s.state == State::Stuck, "still not handed over: still stuck, nothing released");
        r = reclaim(s, Key::Owned, 0, c);
        check(r.ok && r.releaseKey && s.state == State::Free && c.reclaimed == 1, "handed over later: released with the game's key, free again");
        gameTakes(s, c);
        gameSubmits(s, c);
        check(!engineTakes(s, Key::Abandoned, c) && s.stuck == Stuck::KeyAbandoned && c.keyAbandoned == 1, "an abandoned key: stuck");
        r = reclaim(s, Key::Owned, ~0ull, c);
        check(r.ok && !r.releaseKey && s.state == State::Stuck, "an abandoned key is never reclaimed");
        madeAnew(s);
        check(s.state == State::Free && s.stuck == Stuck::None && !s.key, "textures made anew start free");
        gameTakes(s, c);
        gameSubmits(s, c);
        engineTakes(s, Key::NotKeyed, c);
        r = engineReleases(s, 40, false, c);
        check(r.ok && !r.releaseKey && s.state == State::Stuck && s.stuck == Stuck::FreeNotDone && s.pendingFree == 40 && c.freeTimeouts == 1, "the reading not finished in time: stuck until it is");
        check(reclaim(s, Key::NotKeyed, 39, c).ok && s.state == State::Stuck, "not finished yet: still stuck");
        check(reclaim(s, Key::NotKeyed, 40, c).ok && s.state == State::Free, "finished: free");
        gameTakes(s, c);
        check(gameFindsItBusy(s, 55, c) && s.state == State::Stuck && s.pendingFree == 55, "the game finds a texture's last reader not done: it does not write, the texture is stuck");
        check(c.violations == 0, "none of this was a refused step");
    }

    // ---- Long random runs: a game thread and a presenter over three textures, every failure thrown in ----
    unsigned long long steps = 0;
    for (unsigned run = 0; run < 400; ++run) {
        Generator g{0x9E3779B97F4A7C15ull * (run + 1)};
        const bool keyed = run % 2 == 0;
        const unsigned trouble = run % 5 == 0 ? 0 : 1 + run % 7;      // out of 20: how often a hand-over fails
        Slot slots[3];
        PretendMutex mutex[3];
        bool written[3] = {};       // the texture holds a finished frame the presenter may read
        Counters c;
        int held = -1;
        uint64_t freeCounter = 0, freeCompleted = 0;
        int readsUnowned = 0, readsUnwritten = 0;
        std::vector<int> queue;
        for (int step = 0; step < 4000; ++step, ++steps) {
            // The free fence catches up, sooner or later.
            if (g.next(3) == 0) freeCompleted = freeCounter;
            // The game: takes a free texture, writes, hands over (or gives back, or finds it busy).
            if (g.next(2) == 0) {
                int i = -1;
                for (int k = 0; k < 3; ++k)
                    if (slots[k].state == State::Free) { i = k; break; }
                if (i >= 0 && gameTakes(slots[i], c)) {
                    if (!keyed && slots[i].freeValue > freeCompleted) {
                        gameFindsItBusy(slots[i], slots[i].freeValue, c);
                    } else if (keyed && !mutex[i].acquire(1, 0)) {
                        gameGivesBack(slots[i], c);                    // AcquireSync(0) timed out on the game's side
                    } else if (g.next(20) < trouble) {
                        if (keyed) mutex[i].release(1, 0);
                        gameGivesBack(slots[i], c);                    // the copy failed
                    } else {
                        written[i] = true;
                        if (keyed && g.next(20) >= trouble) mutex[i].release(1, 1);      // (with trouble: the game keeps the key too long)
                        gameSubmits(slots[i], c);
                        queue.push_back(i);
                    }
                }
            }
            // A game that kept a key lets it go some time later.
            for (int k = 0; k < 3; ++k)
                if (keyed && mutex[k].owner == 1 && slots[k].state != State::Writing && g.next(4) == 0) mutex[k].release(1, 1);
            // The presenter: stuck textures first, then the next frame.
            for (int k = 0; k < 3; ++k) {
                if (slots[k].state != State::Stuck) continue;
                Key key = Key::NotKeyed;
                if (slots[k].stuck == Stuck::KeyNotHandedOver) key = mutex[k].acquire(2, 1) ? Key::Owned : Key::TimedOut;
                const Released r = reclaim(slots[k], key, freeCompleted, c);
                if (key == Key::Owned && !r.releaseKey) ++readsUnowned;          // a key taken and not given back
                if (r.releaseKey) mutex[k].release(2, 0);
            }
            if (!queue.empty() && g.next(2) == 0) {
                const int i = queue.front();
                queue.erase(queue.begin());
                const unsigned what = g.next(20);
                if (what < trouble / 2) {
                    // Dropped unshown (a pause, a stale frame): with a keyed mutex the key has to come back to the game.
                    if (keyed) {
                        const Key key = mutex[i].acquire(2, 1) ? Key::Owned : Key::TimedOut;
                        if (engineTakes(slots[i], key, c)) {
                            const Released r = engineReleases(slots[i], freeCounter, true, c);
                            if (r.releaseKey) mutex[i].release(2, 0);
                        }
                    } else {
                        frameDropped(slots[i], g.next(2) == 0 ? Dropped::DeviceLost : Dropped::AtPause, c);
                    }
                } else if (!keyed && what < trouble) {
                    frameNotReady(slots[i], c);
                } else {
                    Key key = Key::NotKeyed;
                    if (keyed) key = mutex[i].acquire(2, 1) ? Key::Owned : (g.next(9) == 0 ? Key::Abandoned : Key::TimedOut);
                    if (engineTakes(slots[i], key, c)) {
                        // Reads: the new frame, and the held one.
                        for (int k : {i, held}) {
                            if (k < 0) continue;
                            if (!mayRead(slots[k]) || (keyed && mutex[k].owner != 2)) ++readsUnowned;
                            if (!written[k]) ++readsUnwritten;
                        }
                        if (held >= 0) {
                            // As the engine does it: the key goes back first (keyGoesBack, then ReleaseSync),
                            // the bookkeeping after. One time in eight the release is cut short there (an
                            // exception) and run again from its start: the key must not be released twice.
                            const bool done = keyed || g.next(20) >= trouble;
                            const int times = g.next(8) == 0 ? 2 : 1;
                            for (int t = 0; t < times; ++t)
                                if (keyGoesBack(slots[held], c)) mutex[held].release(2, 0);
                            const Released r = engineReleases(slots[held], ++freeCounter, done, c);
                            if (r.releaseKey) mutex[held].release(2, 0);
                            if (done && !keyed) freeCompleted = freeCounter;
                        }
                        engineHolds(slots[i], c);
                        held = i;
                    }
                }
            }
            // A resize now and then: with the presenter stopped, everything queued is dropped and the textures are made anew.
            if (g.next(900) == 0) {
                queue.clear();
                held = -1;
                for (int k = 0; k < 3; ++k) {
                    madeAnew(slots[k]);
                    mutex[k] = PretendMutex{};
                    written[k] = false;
                }
                freeCompleted = freeCounter;
            }
            // What must hold after every single step.
            for (int k = 0; k < 3; ++k) {
                if (slots[k].key && !mayRead(slots[k])) ++readsUnowned;
                if (keyed && mayRead(slots[k]) && mutex[k].owner != 2) ++readsUnowned;
                if (keyed && mutex[k].owner == 2 && !slots[k].key) ++readsUnowned;
            }
        }
        int wrong = 0;
        for (const PretendMutex& m : mutex) wrong += m.wrongReleases;
        const std::string label = std::string(keyed ? "keyed" : "fences") + ", trouble " + std::to_string(trouble) + "/20, run " + std::to_string(run);
        check(c.violations == 0, label + ": no step was refused");
        check(readsUnowned == 0, label + ": nothing was read, and no key held, without owning it");
        check(readsUnwritten == 0, label + ": nothing was read that the game had not written");
        check(wrong == 0, label + ": no ReleaseSync without the key");
        if (trouble == 0) check(c.keyTimeouts + c.keyAbandoned + c.freeTimeouts + c.readyTimeouts == 0 && c.staleFrames + c.lostFrames == 0, label + ": without trouble nothing is counted");
    }
    std::printf("%llu steps in the random runs\n", steps);
    std::printf(failures ? "%d FAILED of %d checks\n" : "all passed (%d checks)\n", failures ? failures : checks, checks);
    return failures ? 1 : 0;
}
