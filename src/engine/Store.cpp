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

namespace {
// A file's last change and size in one number; 0 when it is not there.
unsigned long long stampOf(const std::wstring& file) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (file.empty() || !GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &a)) return 0;
    const unsigned long long t = (static_cast<unsigned long long>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
    return (t ^ (static_cast<unsigned long long>(a.nFileSizeLow) << 40)) | 1ull;
}
}  // namespace

Store::Store() {
    const paths::GameFiles& files = paths::ownGameFiles();
    file_ = files.settings;
    s_ = paths::loadGameSettings(files);
    stamp_ = stampOf(file_);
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
    const unsigned long long now = GetTickCount64();
    Settings s;
    bool write = false;
    std::wstring watched;
    unsigned long long known = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (dirty_ && now - changedAt_ >= 1000) {
            dirty_ = false;
            s = s_;
            write = true;
        } else if (dirty_ || test_ || now - lookedAt_ < 1000) {
            return;
        }
        lookedAt_ = now;
        watched = file_;
        known = stamp_;
    }
    if (write) {
        // Under the lock the app takes too, for a moment only: this is the presenter's thread. A write that
        // does not work is tried again a second later, ten times; then at the next change.
        const std::wstring file = paths::saveGameSettings(paths::gameExePath(), s, 100);
        std::lock_guard<std::mutex> lock(mutex_);
        if (file.empty()) {
            if (failed_ == 0) PFN_LOG("settings could not be written (tried again for a while)");
            if (++failed_ <= 10 && !dirty_) {
                dirty_ = true;
                changedAt_ = now;
            }
            return;
        }
        failed_ = 0;
        file_ = file;
        stamp_ = stampOf(file);
        return;
    }
    // Once a second: has the app written the file since (its settings panel, Switch off for this game)?
    // Then it is read again, unless the game's own menu changed something in this very moment.
    if (session::shutOff.load(std::memory_order_relaxed)) return;
    const unsigned long long stamp = stampOf(watched);
    if (stamp == 0 || stamp == known) return;
    std::string text;
    if (!paths::readFile(watched, text, 64 * 1024) || !settings_file::looksWritten(text)) return;      // half a look at a file being replaced: next second
    const Settings fresh = settings_file::parse(text);
    std::lock_guard<std::mutex> lock(mutex_);
    if (dirty_) return;
    s_ = fresh;
    stamp_ = stamp;
    PFN_LOG("settings were changed outside the game: read again");
}

}  // namespace pfn
