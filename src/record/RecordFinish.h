// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// How what the encoder wrote becomes the file the player is told about, without Windows (tested on its
// own, with every operation failing in turn: tests/unit/RecordTests.cpp). Three rules, in this order:
//
//   1. Nothing that was recorded is deleted before something at least as good is there and opens.
//   2. Nothing that is not this recording's is ever written over, renamed or deleted: a name that is taken
//      is left alone and another one is used.
//   3. "Saved" is only said of a file that is there and opens, under the name it really has.
//
// The encoder writes a fragmented MP4 under a working name ("... (recording).mp4"): it plays up to its last
// few seconds even when the game ends abruptly. A standard MP4 (which every editor reads) is made from it
// under a second working name ("... (finishing).mp4"), opened to see that it plays, and only then given the
// recording's name; only then does the fragmented file go. When any of that does not work, the fragmented
// file is what is kept.
#pragma once
#include <string>

namespace pfn::rec {

// The files of one folder, as the steps need them.
struct FinishFs {
    virtual ~FinishFs() = default;
    virtual bool exists(const std::wstring& path) = 0;
    virtual unsigned long long size(const std::wstring& path) = 0;      // 0 when it is not there
    // Renames `from` to `to`. Fails when `to` exists: nothing is ever written over.
    virtual bool moveNew(const std::wstring& from, const std::wstring& to) = 0;
    virtual bool remove(const std::wstring& path) = 0;
    // Whether the file opens as a video with at least one frame in it.
    virtual bool plays(const std::wstring& path, std::string& why) = 0;
};

struct Finished {
    enum class Kind {
        Standard,       // a standard MP4, there and opening
        AsWritten,      // the fragmented MP4 as the encoder wrote it, there and opening
        Unfinished,     // kept, but not known to open (the encoder failed, or the file does not open)
        Nothing         // nothing is left: nothing was recorded, or the file could not be made at all
    };
    Kind kind = Kind::Nothing;
    std::wstring path;      // where it is now (empty for Nothing)
    std::string why;        // what did not work, in words (empty: everything did)
    bool saved() const { return kind == Kind::Standard || kind == Kind::AsWritten; }
};

namespace finish_detail {
inline std::wstring stem(const std::wstring& p) { return p.size() > 4 ? p.substr(0, p.size() - 4) : p; }       // without ".mp4"
}  // namespace finish_detail

// The names one recording goes by on its way.
inline std::wstring writingName(const std::wstring& wanted) { return finish_detail::stem(wanted) + L" (recording).mp4"; }
inline std::wstring finishingName(const std::wstring& wanted) { return finish_detail::stem(wanted) + L" (finishing).mp4"; }
inline std::wstring unfinishedName(const std::wstring& wanted) { return finish_detail::stem(wanted) + L" (unfinished).mp4"; }

// `wanted`, or "name (2).mp4" to "name (99).mp4": the first that nothing has. Empty when all are taken.
inline std::wstring freeName(FinishFs& fs, const std::wstring& wanted) {
    if (!fs.exists(wanted)) return wanted;
    for (int k = 2; k < 100; ++k) {
        const std::wstring p = finish_detail::stem(wanted) + L" (" + std::to_wstring(k) + L").mp4";
        if (!fs.exists(p)) return p;
    }
    return {};
}

// The name a new recording starts under: neither it nor its working names may be anything's already (two
// recordings begun in the same second would otherwise share them, and a working file left by a session
// that crashed is somebody's recording).
inline std::wstring freeStart(FinishFs& fs, const std::wstring& wanted) {
    auto free = [&](const std::wstring& p) { return !fs.exists(p) && !fs.exists(writingName(p)) && !fs.exists(finishingName(p)); };
    if (free(wanted)) return wanted;
    for (int k = 2; k < 100; ++k) {
        const std::wstring p = finish_detail::stem(wanted) + L" (" + std::to_wstring(k) + L").mp4";
        if (free(p)) return p;
    }
    return {};
}

// A file made by `make(to, why)` (a join of the replay's pieces, a standard MP4 of a recording) becomes
// `wanted`: made under the working name, opened, then renamed. What `make` leaves behind when it fails is
// taken away again (it is this recording's own half-made file); what it was to be made from is not touched.
template <class Make>
inline Finished finishMade(FinishFs& fs, const std::wstring& wanted, Make make) {
    Finished r;
    const std::wstring tmp = freeName(fs, finishingName(wanted));
    if (tmp.empty()) { r.why = "no file name is free in the recordings folder"; return r; }
    std::string why;
    if (make(tmp, why) && fs.plays(tmp, why)) {
        const std::wstring final = freeName(fs, wanted);
        r.kind = Finished::Kind::Standard;
        // Could it not be given its name (taken in this very moment, or the folder refuses): it is there and
        // opens under its working name, and that is the name reported.
        r.path = (!final.empty() && fs.moveNew(tmp, final)) ? final : tmp;
        return r;
    }
    if (fs.exists(tmp)) fs.remove(tmp);
    r.why = why.empty() ? "the file could not be made" : why;
    return r;
}

// A recording or a comparison clip whose encoder has stopped. `written`: what the encoder wrote (a
// fragmented MP4 under writingName). `frames`: how many frames went into it. `encoderClosed`: whether the
// encoder finished the file. `standardWanted`: false when the game is closing with a large recording
// (making the standard file would hold the game open). `makeStandard(to, why)` makes the standard MP4.
template <class MakeStandard>
inline Finished finishRecording(FinishFs& fs, const std::wstring& written, const std::wstring& wanted, unsigned frames, bool encoderClosed, bool standardWanted,
                                MakeStandard makeStandard) {
    Finished r;
    if (frames == 0 || !fs.exists(written) || fs.size(written) == 0) {
        // This recording's own file with no frame in it: nothing is lost with it.
        if (fs.exists(written)) fs.remove(written);
        r.why = "nothing was recorded";
        return r;
    }
    // Kept under a name that says what it is, when it cannot be called saved.
    auto keepUnfinished = [&](const std::string& why) {
        const std::wstring keep = freeName(fs, unfinishedName(wanted));
        r.kind = Finished::Kind::Unfinished;
        r.path = (!keep.empty() && fs.moveNew(written, keep)) ? keep : written;
        r.why = why;
        return r;
    };
    if (!encoderClosed) return keepUnfinished("the recording could not be finished; what was written before that is kept (a fragmented MP4 plays up to its last few seconds)");
    std::string why = "the game is closing";
    if (standardWanted) {
        const Finished made = finishMade(fs, wanted, makeStandard);
        if (made.saved()) {
            // The standard file is there and opens: only now does the one it was made from go. If it cannot
            // be deleted it stays beside it, which loses nothing.
            fs.remove(written);
            return made;
        }
        why = made.why;
    }
    // As the encoder wrote it. It has to open to be called saved.
    std::string notOpening;
    if (!fs.plays(written, notOpening)) return keepUnfinished("the file does not open (" + notOpening + "); it is kept as it is");
    const std::wstring final = freeName(fs, wanted);
    r.kind = Finished::Kind::AsWritten;
    r.path = (!final.empty() && fs.moveNew(written, final)) ? final : written;
    r.why = why;
    return r;
}

}  // namespace pfn::rec
