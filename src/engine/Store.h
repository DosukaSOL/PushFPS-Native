// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The settings of the running game: read once, changed by the menu, written back a moment later.
#pragma once
#include <mutex>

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
};

}  // namespace pfn
