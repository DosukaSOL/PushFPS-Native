// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The settings of the running game: read at the start, changed by the menu and written back a moment
// later, and read again when the app changes the file while the game runs.
#pragma once
#include <mutex>
#include <string>

#include "../core/Settings.h"

namespace pfn {

class Store {
public:
    static Store& get();
    Settings settings();
    void set(const Settings& s);      // takes effect at once; the file is written ~1 s after the last change
    void tick();                      // called often from the presenter thread
    void forceForTest(const Settings& s);

private:
    Store();
    std::mutex mutex_;
    Settings s_;
    bool dirty_ = false;
    bool test_ = false;
    unsigned long long changedAt_ = 0;
    std::wstring file_;                    // the settings file last read or written
    unsigned long long stamp_ = 0;         // its time and size then: another value means the app wrote it since
    unsigned long long lookedAt_ = 0;
    int failed_ = 0;                       // writes that did not work, in a row
};

}  // namespace pfn
