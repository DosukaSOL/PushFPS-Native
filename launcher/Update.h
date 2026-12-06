// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The app's own installation and its updates (the app only: the DLL in games never goes online).
//  - Installed: %LOCALAPPDATA%\Programs\PushFPS Native, a Start menu shortcut and an entry in Windows'
//    list of apps. A copy that PushFPS brought along (in PushFPS's own folder) is PushFPS's to update and
//    never installs or updates itself.
//  - Updates: GitHub's latest release of DosukaSOL/PushFPS-Native, taken only as UpdateRules.h says
//    (signed with the key in UpdateKey.h, each file's checksum checked), downloaded with Windows' own
//    HTTPS (WinHTTP) from GitHub's hosts only, put in place with the old files kept until the new app
//    has started.
#pragma once
#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace pfn::launcher {

std::wstring appFolder();          // the folder of the running app
std::wstring installFolder();      // %LOCALAPPDATA%\Programs\PushFPS Native
bool runningInstalled();           // the running app is the installed one
bool managedByPushFps();           // a copy PushFPS brought along: PushFPS updates it

// Copies the running app's files into installFolder(), makes the shortcut and the entry in Windows' list
// of apps, and starts the installed app. False with why.
bool installApp(std::wstring& why, bool start);
// True when PushFPS has its own copy of PushFPS Native (its Native mode), which shares the game list.
bool pushFpsKeepsNative();
// Removes the app: PushFPS Native from every game in `games` first (unless pushFpsKeepsNative()), then the
// shortcut, the entry and the folder (once this app has closed). The settings and logs in
// %LOCALAPPDATA%\PushFPS Native are kept.
bool uninstallApp(const std::vector<std::wstring>& games, std::wstring& why);
// Whether `signature` is a valid signature of the file `path` with the key in UpdateKey.h (CI checks a
// signature made with the release key, tests/data/update, through the app: Windows accepts its signatures).
bool signatureMatches(const std::wstring& path, const std::wstring& signature);

// ---- The app's own update as a transaction with a way back (src/core/UpdateTransaction.h; what each
// step does and how to get out by hand: docs/UPDATES.md).
struct UpdateStart {
    bool restarting = false;     // the version before was put back and has been started: this app closes at once
    bool watched = false;        // this version was just installed and has not run well yet: confirmHealthy() once it does
    std::wstring say;            // something to tell the person, once
    bool sayBad = false;
    std::string wentBackFrom;    // the version given up, when the installed version is one that was gone back to
    bool justWentBack = false;   // this is that version's first start since: the games that got the given-up version's file get this one's
};
// What a starting app does first (an installed app; anything else does nothing): an update or a way back
// that was cut off is taken back to the version kept in "previous"; a new version that began twice
// without running well likewise; otherwise what an update left is tidied away. A copy of the app started
// from the folder "previous" puts itself back.
UpdateStart updateAtStart(bool startAfter = true);
// A watched start runs well: its files are checked (both libraries there, of this version and of their own
// architecture; after an update, every program against the signed list it came with), the journal says
// healthy, and the app that installed it is told (`supervisor`: its process, 0 none). False with why: the
// files are not right; the caller ends with kNotHealthy when it is supervised, and goes back itself when not.
constexpr int kNotHealthy = 86;
bool confirmHealthy(unsigned long supervisor, std::wstring& why);
// After a switch: starts the new version, waits for its word, and goes back to the version before when it
// ends without having given it (it did not start, it crashed, its files were not right). A new version
// that is still running and has not said anything in time is left alone. 0: the new version stays;
// 1: gone back (the version before has been started unless `startAfter` is false); 2: going back failed (why).
int finishUpdate(std::wstring& why, bool startAfter = true);
// "Go back to the version before": the version that can be gone back to ("" none), and going there. True:
// the version before is in place and has been started; this app closes.
std::string canGoBackTo();
bool goBack(const std::string& reason, std::wstring& why, bool startAfter = true);
// For --update-state: the journal and what is kept, as JSON.
std::string updateStateJson();

class Updater {
public:
    enum class State { Idle, Checking, UpToDate, Available, Installing, Installed, Failed, NotSigned };
    ~Updater();
    void check();                     // in the background
    void install();                   // in the background; the app restarts when it is done
    State state() const { return state_.load(); }
    std::string version() const;      // the version offered
    std::string message() const;      // why it failed, or what it is doing
    bool restartWanted() const { return restart_.load(); }

private:
    void run(bool install);
    void set(State s, const std::string& message);
    std::thread thread_;
    std::atomic<State> state_{State::Idle};
    std::atomic<bool> restart_{false};
    mutable std::mutex mutex_;
    std::string version_, message_;
};

// Whether the app checks by itself (once a day), and when it last did: %LOCALAPPDATA%\PushFPS Native\update.ini.
bool autoCheck();
void setAutoCheck(bool on);
bool checkDue();
void markChecked();

}  // namespace pfn::launcher
