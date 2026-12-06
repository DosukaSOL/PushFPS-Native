// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// How a recording becomes the file the player is told about (src/record/RecordFinish.h), on a folder in
// memory: every operation fails in turn, every pair of operations fails, and thousands of rounds fail at
// random. After every single run:
//   - nothing that is not this recording's has changed (other recordings, files under the very names this
//     one wants, a working file a crashed session left);
//   - what was recorded is still somewhere and the result says where, unless no frame was ever written;
//   - "saved" is only said of a file that is there and opens.
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "../../src/record/RecordFinish.h"

using namespace pfn::rec;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

namespace {

struct File {
    int content = 0;          // whose frames: 1 this recording's, 0 nothing, other numbers other things'
    bool opens = false;
    bool standard = false;
    unsigned long long size = 0;
    bool operator==(const File& o) const { return content == o.content && opens == o.opens && standard == o.standard && size == o.size; }
};

// A folder in memory whose operations can be made to fail: the Nth operation of a run, a second one, or
// each with a chance.
struct Folder : FinishFs {
    std::map<std::wstring, File> files;
    int ops = 0;
    int failAt = -1, failAlso = -1;
    std::mt19937* dice = nullptr;
    int chance = 0;                 // of 100
    bool damages = false;           // the standard file is "made" and does not open (a damaged file nobody reported)
    bool failNow() {
        const int n = ops++;
        if (n == failAt || n == failAlso) return true;
        return dice && int((*dice)() % 100) < chance;
    }
    bool exists(const std::wstring& p) override { return files.count(p) != 0; }
    unsigned long long size(const std::wstring& p) override { return files.count(p) ? files[p].size : 0; }
    bool moveNew(const std::wstring& from, const std::wstring& to) override {
        if (failNow()) return false;
        if (!files.count(from) || files.count(to)) return false;
        files[to] = files[from];
        files.erase(from);
        return true;
    }
    bool remove(const std::wstring& p) override {
        if (failNow()) return false;
        return files.erase(p) != 0;
    }
    bool plays(const std::wstring& p, std::string& why) override {
        if (failNow()) { why = "made to fail"; return false; }
        if (!files.count(p) || !files[p].opens) { why = "it does not open"; return false; }
        return true;
    }
    // The standard MP4 of `from` at `to`. Failing leaves half a file there, as a full disk would.
    bool standard(const std::wstring& from, const std::wstring& to, std::string& why) {
        if (files.count(to)) { why = "the name is taken"; return false; }         // a real writer would have written over it: the steps must never ask
        const bool fails = failNow();
        if (!files.count(from)) { why = "nothing to read"; return false; }
        files[to] = File{files[from].content, !fails && !damages, !fails, fails ? 100ull : files[from].size};
        if (fails) why = "the disk is full";
        return !fails;
    }
};

const std::wstring kWanted = L"C:\\rec\\PushFPS Native 2026-12-06 20-15-03 Game.mp4";
const std::wstring kWritten = writingName(kWanted);

struct Case {
    const char* name;
    unsigned frames;
    bool closed;
    bool standardWanted;
    bool writtenOpens;
    std::vector<std::pair<std::wstring, File>> others;       // what else is in the folder
};

std::vector<Case> cases() {
    const File other{7, true, true, 5000};
    const File crashed{8, true, false, 9000};
    std::vector<Case> c;
    c.push_back({"an ordinary recording", 300, true, true, true, {}});
    c.push_back({"another recording beside it", 300, true, true, true, {{L"C:\\rec\\PushFPS Native 2026-12-06 20-10-00 Game.mp4", other}}});
    c.push_back({"something has taken the recording's name since it began", 300, true, true, true, {{kWanted, other}}});
    c.push_back({"its name and the next one are taken", 300, true, true, true, {{kWanted, other}, {finish_detail::stem(kWanted) + L" (2).mp4", crashed}}});
    c.push_back({"a file is under its finishing name", 300, true, true, true, {{finishingName(kWanted), crashed}}});
    c.push_back({"a file is under its unfinished name", 300, true, true, true, {{unfinishedName(kWanted), crashed}}});
    c.push_back({"the game is closing with a large recording", 300, true, false, true, {{kWanted, other}}});
    c.push_back({"the encoder could not finish the file", 300, false, true, true, {{unfinishedName(kWanted), crashed}}});
    c.push_back({"the encoder finished a file that does not open", 300, true, true, false, {}});
    c.push_back({"the encoder finished a file that does not open, the game closing", 300, true, false, false, {{kWanted, other}}});
    c.push_back({"no frame was ever written", 0, true, true, false, {{kWanted, other}}});
    return c;
}

Folder folderOf(const Case& c) {
    Folder f;
    for (auto& o : c.others) f.files[o.first] = o.second;
    f.files[kWritten] = File{1, c.writtenOpens, false, c.frames ? 9000ull : 40ull};
    return f;
}

// What must hold after any run, whatever failed.
void judge(const Case& c, Folder& f, const Finished& r, const std::string& how) {
    const std::string at = std::string(c.name) + ", " + how;
    for (auto& o : c.others) check(f.files.count(o.first) && f.files[o.first] == o.second, at + ": a file that is not this recording's was changed");
    int mine = 0, mineOpening = 0;
    for (auto& e : f.files) {
        if (e.second.content != 1) continue;
        ++mine;
        if (e.second.opens) ++mineOpening;
    }
    if (c.frames == 0) {
        check(r.kind == Finished::Kind::Nothing && r.path.empty(), at + ": a recording without a frame is nothing");
        return;
    }
    check(mine >= 1, at + ": what was recorded is gone");
    check(r.kind != Finished::Kind::Nothing, at + ": the result says nothing is left of a recording that had frames");
    check(!r.path.empty() && f.files.count(r.path) && f.files[r.path].content == 1, at + ": the result does not name this recording's file");
    if (c.writtenOpens) check(mineOpening >= 1, at + ": a recording that opened no longer does");
    if (r.saved()) {
        check(f.files.count(r.path) && f.files[r.path].opens, at + ": called saved, and it does not open");
        check(r.kind != Finished::Kind::Standard || (f.files.count(r.path) && f.files[r.path].standard), at + ": called a standard MP4, and it is not one");
    }
    if (!c.closed) check(!r.saved(), at + ": a file the encoder could not finish was called saved");
    if (!c.writtenOpens) check(r.kind != Finished::Kind::AsWritten, at + ": a file that does not open was called saved as written");
}

Finished run(Folder& f, const Case& c) {
    return finishRecording(f, kWritten, kWanted, c.frames, c.closed, c.standardWanted, [&](const std::wstring& to, std::string& why) { return f.standard(kWritten, to, why); });
}

}  // namespace

int main() {
    // ---- Names
    {
        Folder f;
        check(freeName(f, kWanted) == kWanted, "a free name is taken as it is");
        f.files[kWanted] = File{7, true, true, 1};
        check(freeName(f, kWanted) == finish_detail::stem(kWanted) + L" (2).mp4", "a taken name gets (2)");
        for (int k = 2; k < 100; ++k) f.files[finish_detail::stem(kWanted) + L" (" + std::to_wstring(k) + L").mp4"] = File{7, true, true, 1};
        check(freeName(f, kWanted).empty(), "a hundred taken names: none is free, and none is taken away");
        Folder g;
        g.files[writingName(kWanted)] = File{8, true, false, 1};
        check(freeStart(g, kWanted) == finish_detail::stem(kWanted) + L" (2).mp4", "a new recording does not start over another one's working file");
        Folder h;
        h.files[finishingName(kWanted)] = File{8, true, false, 1};
        check(freeStart(h, kWanted) == finish_detail::stem(kWanted) + L" (2).mp4", "nor over a file under its finishing name");
        check(writingName(L"a.mp4") == L"a (recording).mp4" && finishingName(L"a.mp4") == L"a (finishing).mp4" && unfinishedName(L"a.mp4") == L"a (unfinished).mp4", "the working names");
    }

    // ---- With nothing failing
    for (const Case& c : cases()) {
        Folder f = folderOf(c);
        const Finished r = run(f, c);
        judge(c, f, r, "nothing failing");
        const std::string n = c.name;
        if (c.frames == 0) {
            check(!f.files.count(kWritten), n + ": the empty working file is taken away");
            continue;
        }
        if (!c.closed) {
            check(r.kind == Finished::Kind::Unfinished && r.path == finish_detail::stem(unfinishedName(kWanted)) + L" (2).mp4" && !r.why.empty(),
                  n + ": kept under a free unfinished name, with the reason");
            continue;
        }
        if (!c.writtenOpens && !c.standardWanted) {
            check(r.kind == Finished::Kind::Unfinished && !r.why.empty(), n + ": kept as unfinished, with the reason");
            continue;
        }
        if (c.standardWanted) {
            // (A written file that does not open can still be read for its standard copy in this pretend folder.)
            check(r.kind == Finished::Kind::Standard && r.why.empty(), n + ": a standard MP4, and nothing to report");
            check(!f.files.count(kWritten), n + ": the fragmented file goes once the standard one opens");
            int halfMade = 0;
            for (auto& e : f.files) halfMade += e.second.content == 1 && e.first != r.path;
            check(halfMade == 0, n + ": nothing of this recording is left beside the saved file");
        } else {
            check(r.kind == Finished::Kind::AsWritten && r.why == "the game is closing", n + ": kept as written, and why");
        }
        // The name it must have: the one it wanted, or the first numbered one nothing else has.
        std::wstring expect = kWanted;
        for (int k = 2; k < 100; ++k) {
            bool taken = false;
            for (auto& o : c.others) taken = taken || o.first == expect;
            if (!taken) break;
            expect = finish_detail::stem(kWanted) + L" (" + std::to_wstring(k) + L").mp4";
        }
        check(r.path == expect, n + ": the recording has the name it wanted, or the first free one after it");
    }

    // ---- Every operation failing in turn, and every pair
    int runs = 0;
    for (const Case& c : cases()) {
        Folder probe = folderOf(c);
        run(probe, c);
        const int n = probe.ops;
        for (int a = 0; a < n + 2; ++a) {
            Folder f = folderOf(c);
            f.failAt = a;
            const Finished r = run(f, c);
            judge(c, f, r, "operation " + std::to_string(a) + " failing");
            ++runs;
            for (int b = a + 1; b < n + 4; ++b) {
                Folder g = folderOf(c);
                g.failAt = a;
                g.failAlso = b;
                const Finished r2 = run(g, c);
                judge(c, g, r2, "operations " + std::to_string(a) + " and " + std::to_string(b) + " failing");
                ++runs;
            }
        }
    }
    // ---- At random, at every rate of failure
    std::mt19937 dice(20261206);
    for (int round = 0; round < 6000; ++round) {
        const std::vector<Case> all = cases();
        const Case& c = all[size_t(dice() % all.size())];
        Folder f = folderOf(c);
        f.dice = &dice;
        f.chance = int(dice() % 101);
        const Finished r = run(f, c);
        judge(c, f, r, "failing at random (" + std::to_string(f.chance) + " in 100)");
        ++runs;
    }

    // ---- Particular failures, and what the player is told
    {
        // Making the standard file fails half way (a full disk): the half-made file goes, the recording is
        // saved as it was written, and the reason is passed on.
        const Case c = cases()[0];
        Folder f = folderOf(c);
        f.failAt = 0;                                           // the first operation is making the standard file
        const Finished r = run(f, c);
        check(r.kind == Finished::Kind::AsWritten && r.path == kWanted && r.why == "the disk is full", "a full disk: saved as written, under its name, with the reason");
        check(f.files.size() == 1, "a full disk: the half-made standard file is taken away again");
    }
    {
        // The standard file is made and does not open (a damaged file): it is not what is kept.
        const Case c = cases()[0];
        Folder f = folderOf(c);
        f.failAt = 1;                                           // opening the standard file
        const Finished r = run(f, c);
        check(r.kind == Finished::Kind::AsWritten && f.files.count(kWanted) && !f.files[kWanted].standard, "a standard file that does not open is not kept in the recording's place");
    }
    {
        // The standard file is made without an error and is damaged all the same: found by opening it.
        const Case c = cases()[0];
        Folder f = folderOf(c);
        f.damages = true;
        const Finished r = run(f, c);
        judge(c, f, r, "a damaged standard file");
        check(r.kind == Finished::Kind::AsWritten && r.path == kWanted && f.files.size() == 1 && !f.files[kWanted].standard,
              "a damaged standard file: found by opening it, taken away, and the recording saved as written");
    }
    {
        // The standard file opens and cannot be given its name: it is reported under the name it has.
        const Case c = cases()[0];
        Folder f = folderOf(c);
        f.failAt = 2;                                           // the rename
        const Finished r = run(f, c);
        check(r.kind == Finished::Kind::Standard && r.path == finishingName(kWanted) && f.files.count(r.path), "a rename that fails: saved, and reported under its working name");
    }
    {
        // The fragmented file cannot be deleted after the standard one is there: both stay, nothing is lost.
        const Case c = cases()[0];
        Folder f = folderOf(c);
        f.failAt = 3;
        const Finished r = run(f, c);
        check(r.kind == Finished::Kind::Standard && r.path == kWanted && f.files.count(kWritten), "a working file that cannot be deleted stays beside the saved one");
    }
    {
        // The replay: made from pieces that are not this function's to touch.
        Folder f;
        const File piece{1, true, false, 3000};
        f.files[L"C:\\replay\\piece-1.mp4"] = piece;
        f.files[L"C:\\replay\\piece-2.mp4"] = piece;
        const std::wstring out = L"C:\\rec\\PushFPS Native 2026-12-06 20-15-03 Game replay.mp4";
        auto join = [&](const std::wstring& to, std::string& why) { return f.standard(L"C:\\replay\\piece-1.mp4", to, why); };
        Finished r = finishMade(f, out, join);
        check(r.kind == Finished::Kind::Standard && r.path == out && f.files.size() == 3, "a replay is made under its name, and its pieces stay");
        r = finishMade(f, out, join);
        check(r.kind == Finished::Kind::Standard && r.path == finish_detail::stem(out) + L" (2).mp4", "a second replay of the same second does not write over the first");
        Folder g;
        g.files[L"C:\\replay\\piece-1.mp4"] = piece;
        g.failAt = 0;
        auto join2 = [&](const std::wstring& to, std::string& why) { return g.standard(L"C:\\replay\\piece-1.mp4", to, why); };
        r = finishMade(g, out, join2);
        check(r.kind == Finished::Kind::Nothing && r.why == "the disk is full" && g.files.size() == 1 && g.files.count(L"C:\\replay\\piece-1.mp4"),
              "a replay that cannot be made: nothing is called saved, nothing half-made stays, the pieces stay");
    }

    std::printf("%d checks over %d runs\n", checks, runs);
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
