// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Store.h"

#include <windows.h>

#include "../core/Log.h"
#include "../core/Paths.h"
#include "../core/Session.h"

namespace pfn {

Store& Store::get() {
    static Store store;
    return store;
}

Store::Store() {
    std::string text;
    paths::readFile(paths::settingsFile(paths::gameExeName()), text, 64 * 1024);
    s_ = settings_file::parse(text);
}

Settings Store::settings() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!session::shutOff.load(std::memory_order_relaxed)) return s_;
    // Shut off for the rest of this session: the game's frames as they come, nothing added, nothing kept.
    // (The file keeps what the player chose; this copy is never written back.)
    Settings off = s_;
    off.switchEverythingOff();
    return off;
}

void Store::set(const Settings& in) {
    if (session::shutOff.load(std::memory_order_relaxed)) return;       // nothing is changed, or written, once shut off
    Settings s = in;
    s.clamp();
    std::lock_guard<std::mutex> lock(mutex_);
    s_ = s;
    if (test_) return;
    dirty_ = true;
    changedAt_ = GetTickCount64();
}

void Store::forceForTest(const Settings& s) {
    std::lock_guard<std::mutex> lock(mutex_);
    s_ = s;
    test_ = true;
}

void Store::tick() {
    Settings s;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!dirty_ || GetTickCount64() - changedAt_ < 1000) return;
        dirty_ = false;
        s = s_;
    }
    if (!paths::writeFileAtomically(paths::settingsFile(paths::gameExeName()), settings_file::write(s))) PFN_LOG("settings could not be written");
}

}  // namespace pfn
