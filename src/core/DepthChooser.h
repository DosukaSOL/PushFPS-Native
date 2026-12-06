// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Which of the game's depth buffers is the scene's, and when to copy it (pure: no Windows, so it is
// tested on its own). The library's hooks report every depth buffer bound, every draw and every clear;
// the chooser picks, frame by frame, the depth buffer of the back buffer's size that took the most
// draws, and asks for its copy at the moment it holds the most: just before a clear that comes after
// the scene in the same frame (some games clear it for their interface or a first-person weapon), or
// at Present. The convention (near 0 or near 1) is read from the value it is cleared to; one never seen
// cleared is not used.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace pfn {

class DepthChooser {
public:
    using Key = std::uintptr_t;   // the depth texture's address: only compared, never dereferenced here
    enum Convention { kUnknown = 0, kStandard = 1, kReversed = 2 };   // the values of Engine::submit's `depth`

    // A depth buffer is bound (0: none). `eligible`: the back buffer's size, one sample, a known format.
    void bind(Key key, bool eligible) {
        current_ = key ? &entry(key) : nullptr;
        if (current_) current_->eligible = eligible;
    }
    void draw() {
        if (!current_) return;
        ++current_->draws;
        ++current_->sinceClear;
    }
    // A clear of a depth buffer's depth to `value`. True: copy the chosen buffer now, before the clear.
    bool clear(Key key, float value) {
        Entry& e = entry(key);
        e.convention = value < 0.5f ? kReversed : kStandard;
        bool copyNow = false;
        if (key == chosen_ && e.sinceClear > 0 && e.sinceClear >= bestThisFrame_) {
            bestThisFrame_ = e.sinceClear;
            copiedConvention_ = conventionOf(chosen_);
            copyNow = true;
        }
        e.sinceClear = 0;
        if (key == chosen_) chosenConvention_ = e.convention;
        return copyNow;
    }
    // At Present. True: copy the chosen buffer now (it holds more of this frame than a copy before a clear).
    bool atPresent() {
        const Entry* e = find(chosen_);
        if (!e || e->sinceClear == 0 || e->sinceClear < bestThisFrame_) return false;
        bestThisFrame_ = e->sinceClear;
        copiedConvention_ = chosenConvention_;
        return true;
    }
    // Whether this frame has a copy (before a clear or at Present), and its convention (kUnknown: do not use it).
    bool copied() const { return bestThisFrame_ > 0; }
    int convention() const { return copied() ? copiedConvention_ : kUnknown; }
    // After Present: picks the depth buffer for the next frame. Returns the key chosen (0: none).
    Key endFrame() {
        Key best = 0;
        unsigned most = 0;
        for (size_t k = 0; k < count_; ++k)
            if (entries_[k].eligible && entries_[k].draws > most) { most = entries_[k].draws; best = entries_[k].key; }
        if (best != chosen_) {
            chosen_ = best;
            const Entry* e = find(best);
            chosenConvention_ = e ? e->convention : kUnknown;
        }
        // The chosen one's convention carries over (a game that clears at the start of a frame keeps the
        // convention seen then); everything else starts again.
        Entry keep;
        bool kept = false;
        for (size_t k = 0; k < count_; ++k)
            if (entries_[k].key == chosen_ && chosen_) { keep = entries_[k]; kept = true; }
        current_ = nullptr;
        count_ = 0;
        if (kept) {
            keep.draws = keep.sinceClear = 0;
            entries_[count_++] = keep;
        }
        bestThisFrame_ = 0;
        return chosen_;
    }
    Key chosen() const { return chosen_; }
    // The depth buffer was destroyed or the game reset its state (ClearState): nothing is bound.
    void unbind() { current_ = nullptr; }

private:
    struct Entry {
        Key key = 0;
        unsigned draws = 0, sinceClear = 0;
        bool eligible = false;
        int convention = kUnknown;
    };
    // A fixed table, never moved: a draw on another thread may still hold a pointer into it (it then
    // counts for the wrong buffer for a moment, never writes outside the table).
    static constexpr size_t kMaxEntries = 64;
    Entry& entry(Key key) {
        if (Entry* e = find(key)) return *e;
        size_t k = count_;
        if (count_ < kMaxEntries) {
            ++count_;
        } else {                                  // a game binding hundreds of depth buffers: forget the least drawn
            k = 0;
            for (size_t j = 1; j < count_; ++j)
                if (entries_[j].draws < entries_[k].draws && entries_[j].key != chosen_) k = j;
            if (current_ == &entries_[k]) current_ = nullptr;
        }
        entries_[k] = Entry{};
        entries_[k].key = key;
        return entries_[k];
    }
    Entry* find(Key key) {
        if (!key) return nullptr;
        for (size_t k = 0; k < count_; ++k)
            if (entries_[k].key == key) return &entries_[k];
        return nullptr;
    }
    const Entry* find(Key key) const { return const_cast<DepthChooser*>(this)->find(key); }
    int conventionOf(Key key) const {
        const Entry* e = find(key);
        return e ? e->convention : kUnknown;
    }

    std::array<Entry, kMaxEntries> entries_{};
    size_t count_ = 0;
    Entry* current_ = nullptr;
    Key chosen_ = 0;
    int chosenConvention_ = kUnknown;
    int copiedConvention_ = kUnknown;
    unsigned bestThisFrame_ = 0;
};

}  // namespace pfn
