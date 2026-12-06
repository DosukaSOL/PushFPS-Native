// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Recorder.h"

#include <shlobj.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <vector>

#include "../core/Log.h"
#include "../core/Paths.h"
#include "Encoder.h"
#include "Labels.h"
#include "RecordFinish.h"
#include "RecordPlan.h"
#include "SoundCapture.h"
#include "rec_compose_cs.h"

namespace pfn::rec {

using Microsoft::WRL::ComPtr;

namespace {
constexpr int kRecord = 0, kPiece = 1, kCompare = 2;
constexpr int64_t kSecond = 10000000;
constexpr int64_t kSoundMargin = kSecond / 4;      // sound is taken this far behind now, so late packets still fit

struct ComposeConstants {
    float outW, outH, srcW, srcH;
    float madeDst[4], madeSrc[4], origDst[4], origSrc[4];
    UINT mode;
    float lineX, lineCentre, k;
    float label0[4], label1[4];
    float labelTexW, labelTexH, pad0, pad1;
};
static_assert(sizeof(ComposeConstants) == 144, "rec_compose.hlsl's constants are 144 bytes");

void put(float* d, const Rect& r) {
    d[0] = r.x;
    d[1] = r.y;
    d[2] = r.w;
    d[3] = r.h;
}

std::wstring baseName(const std::wstring& p) {
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? p : p.substr(s + 1);
}

std::wstring withoutMp4(const std::wstring& p) { return p.size() > 4 ? p.substr(0, p.size() - 4) : p; }

std::string gameName() {
    std::wstring n = paths::gameExeName();
    if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".exe") == 0) n.resize(n.size() - 4);
    return paths::narrow(n);
}

std::wstring datedName(const char* kind) {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    return paths::widen(fileName(kind, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, gameName()));
}

// The recordings folder as the steps in RecordFinish.h need it. A rename never replaces a file.
struct DiskFs : FinishFs {
    bool failMoves = false;          // test mode: a folder that lets nothing be renamed
    bool exists(const std::wstring& p) override { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
    unsigned long long size(const std::wstring& p) override {
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) return 0;
        return (static_cast<unsigned long long>(fa.nFileSizeHigh) << 32) | fa.nFileSizeLow;
    }
    bool moveNew(const std::wstring& from, const std::wstring& to) override { return !failMoves && MoveFileExW(from.c_str(), to.c_str(), 0) != 0; }
    bool remove(const std::wstring& p) override { return DeleteFileW(p.c_str()) != 0; }
    bool plays(const std::wstring& p, std::string& why) override { return Encoder::plays(p, why); }
};

// A name in `folder` that neither a file nor a recording in progress has (two files in the same second
// get " (2)"). Empty when a hundred of them are taken.
std::wstring freePath(const std::wstring& folder, const std::wstring& name) {
    DiskFs fs;
    return freeStart(fs, folder + L"\\" + name);
}

// Test mode only (PUSHFPS_NATIVE_TEST_RECORD_FAULT, a list): what goes wrong while a file is finished.
struct Faults {
    bool standard = false;      // the standard MP4 fails half way, leaving half a file (a full disk)
    bool damaged = false;       // the standard MP4 is "made" and does not open
    bool rename = false;        // nothing can be renamed
    bool close = false;         // the encoder reports that it could not finish the file
    bool taken = false;         // another program's file appears under the recording's name while it records
    bool piece = false;         // the replay's first piece is damaged before the save
    bool full = false;          // the drive is taken for full once a file has been written for a second
};

void cutShort(const std::wstring& path, unsigned long long keep) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER at{};
    at.QuadPart = LONGLONG(keep);
    if (SetFilePointerEx(f, at, nullptr, FILE_BEGIN)) SetEndOfFile(f);
    CloseHandle(f);
}

bool processAlive(DWORD pid) {
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return false;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}

// Deletes the .mp4 pieces in one folder and the folder (only files PushFPS Native names "piece-*.mp4").
void clearPieces(const std::wstring& dir) {
    WIN32_FIND_DATAW f{};
    HANDLE h = FindFirstFileW((dir + L"\\piece-*.mp4").c_str(), &f);
    if (h != INVALID_HANDLE_VALUE) {
        do DeleteFileW((dir + L"\\" + f.cFileName).c_str());
        while (FindNextFileW(h, &f));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}
}  // namespace

// ---------------------------------------------------------------------------------------------
struct Recorder::Target {
    static constexpr int kCopies = 8;
    int layout = -1;                  // -1 a recording; 0..3 a comparison clip's layout
    int w = 0, h = 0;
    int fps = 60;
    int64_t next = 0;                 // the next moment a frame is due (fps > 0)
    int64_t start = 0;                // the clip's start (the reveal's clock)
    double revealEvery = 3.0;
    Placement plain;
    Settings settings;
    ComPtr<ID3D11Texture2D> y, uv;
    ComPtr<ID3D11UnorderedAccessView> yUav, uvUav;
    struct Copy {
        ComPtr<ID3D11Texture2D> y, uv;
        std::atomic<bool> busy{false};
    } copies[kCopies];
    ComPtr<ID3D11Texture2D> labels;
    ComPtr<ID3D11ShaderResourceView> labelsSrv;
    float label0[4] = {}, label1[4] = {};
    int labelW = 1, labelH = 1;
    std::atomic<unsigned> dropped{0};
    Encoder::Video video;
};

// ---------------------------------------------------------------------------------------------
// The writer thread (encoding, sound) and the file thread (closing, joining, deleting files).
class Recorder::Writer {
public:
    struct Shared {
        std::mutex mutex;
        std::string lastSaved, note;
        unsigned notes = 0;                 // counts every note, so the same words twice are two notes
        double replaySeconds = 0;
        // When the recording and the comparison clip got their first frame (0: not yet): a file begins
        // once its encoder is open, a moment after it was asked for, and its clock counts from there.
        std::atomic<int64_t> recordBegan{0}, compareBegan{0};
        // The recording's (the clip's) first file could not be started: the recorder stops showing it as
        // running, the note says why.
        std::atomic<bool> recordFailed{false}, compareFailed{false};
        // The instant replay was switched off by the recorder itself (its drive is full).
        std::atomic<bool> replayEnded{false};
    };

    Writer(ComPtr<ID3D11DeviceContext> ctx, const Faults& faults) : ctx_(std::move(ctx)), faults_(faults) {
        shared_ = std::make_shared<Shared>();
        files_ = std::thread([this] { fileMain(); });
        thread_ = std::thread([this] { main(); });
    }
    ~Writer() {
        shuttingDown_ = true;
        post([this] { quitting_ = true; });
        {
            std::lock_guard<std::mutex> lock(mutex_);
            quit_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
        {
            std::lock_guard<std::mutex> lock(fileMutex_);
            fileQuit_ = true;
        }
        fileCv_.notify_all();
        if (files_.joinable()) files_.join();
    }
    std::shared_ptr<Shared> shared() const { return shared_; }

    void post(std::function<void()> f) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.push_back(std::move(f));
        }
        cv_.notify_all();
    }
    void postFile(std::function<void()> f) {
        {
            std::lock_guard<std::mutex> lock(fileMutex_);
            fileQueue_.push_back(std::move(f));
        }
        fileCv_.notify_all();
    }
    void note(const std::string& n) {
        PFN_LOG("recording: %s", n.c_str());
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->note = n;
        ++shared_->notes;
    }
    void saved(const std::wstring& path) {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->lastSaved = paths::narrow(baseName(path));
    }
    // What became of a file, told as it is: "saved" only of one that is there and opens (RecordFinish.h),
    // and anything else with the name the file has now and the reason.
    void report(const Finished& r, const char* what) {
        const std::string name = paths::narrow(baseName(r.path));
        switch (r.kind) {
        case Finished::Kind::Standard:
            saved(r.path);
            PFN_LOG("%s: saved %s", what, name.c_str());
            break;
        case Finished::Kind::AsWritten:
            saved(r.path);
            note(std::string("the ") + what + " is saved as it was written (a fragmented MP4: players open it, some editors do not), because " +
                 (r.why.empty() ? std::string("it could not be made a standard MP4") : r.why) + ": " + name);
            break;
        case Finished::Kind::Unfinished:
            note(std::string("the ") + what + " was not saved: " + r.why + ". The file is " + name);
            break;
        default:
            note(std::string("the ") + what + " was not saved: " + r.why);
            break;
        }
    }

    // ---- On the writer thread (posted).
    struct Output {
        int kind = kRecord;
        std::shared_ptr<Target> target;
        std::unique_ptr<Encoder> enc;
        int id = 0;
        int64_t start = 0, end = INT64_MAX;
        int gameTrack = -1, micTrack = -1;
        std::wstring file, final;        // what the encoder writes; the finished file (records and clips)
        std::wstring markers;
        int markerCount = 0;
    };

    // An encoder is opened on a thread of its own, and an output begins with the first frame after its
    // encoder is ready. Opening one takes tenths of a second (seconds, the first time on a PC). The writer
    // thread used to do it between two frames, and the frames that came meanwhile had nowhere to go: every
    // recording began with a hole, and the instant replay lost frames wherever two of its pieces met.
    struct Opening {
        int kind = kRecord;
        std::shared_ptr<Target> target;
        std::wstring file, final;
        int gameTrack = -1, micTrack = -1;
        std::vector<int64_t> markers;      // asked for before the first frame
        std::unique_ptr<Encoder> enc;      // the thread's until `done`
        std::thread thread;
        std::atomic<bool> done{false};
        bool ok = false;                   // written by the thread before `done`
        std::string why;
    };

    void open(int kind, std::shared_ptr<Target> target, int64_t at, bool game, bool mic, const std::wstring& final) {
        auto p = std::make_shared<Opening>();
        p->kind = kind;
        p->target = std::move(target);
        p->final = final;
        p->file = kind == kPiece ? final : writingName(final);
        int tracks = 0;
        if (game && sound(game_, SoundCapture::Source::Game, at)) p->gameTrack = tracks++;
        if (mic && sound(mic_, SoundCapture::Source::Microphone, at)) p->micTrack = tracks++;
        Encoder::Video v = p->target->video;
        v.fragmented = true;
        p->enc = std::make_unique<Encoder>();
        Opening* o = p.get();
        auto work = [o, v, tracks] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            o->ok = o->enc->open(o->file, v, tracks, o->why);
            if (SUCCEEDED(com)) CoUninitialize();
            o->done = true;
        };
        try {
            p->thread = std::thread(work);
        } catch (...) {
            work();                        // no thread to be had: opened here, as it always was
        }
        opening_.push_back(std::move(p));
    }
    bool isOpening(int kind) const {
        for (auto& p : opening_)
            if (p->kind == kind) return true;
        return false;
    }
    // An encoder that will not be used (its recording was stopped before its first frame, the replay was
    // switched off): its thread is waited for and its empty file taken away, on the file thread.
    void discardOpening(int kind) {
        for (size_t k = 0; k < opening_.size();) {
            if (opening_[k]->kind != kind) { ++k; continue; }
            std::shared_ptr<Opening> p = std::move(opening_[k]);
            opening_.erase(opening_.begin() + ptrdiff_t(k));
            postFile([p] {
                if (p->thread.joinable()) p->thread.join();
                if (p->ok && p->enc) p->enc->close();
                p->enc.reset();
                DeleteFileW(p->file.c_str());     // this recording's own working file, with nothing in it
            });
        }
    }
    Output* writing(int kind, const std::shared_ptr<Target>& t) {
        for (auto& o : outputs_)
            if (o->kind == kind && o->target == t && o->end == INT64_MAX && o->enc) return o.get();
        return nullptr;
    }
    // Whether the output being written ends with this frame, so that the next file takes over.
    bool due(const Output& cur, int64_t time) const {
        if (cur.kind == kPiece) return time - cur.start >= int64_t(replay_.piece * double(kSecond)) || (replay_.saveWanted && cur.id == replay_.saveAfter);
        if (cur.kind == kRecord) return parts_.on() && partEnds(double(time - cur.start) / double(kSecond), parts_.bytes, parts_.seconds, parts_.limit, parts_.least);
        return false;
    }
    // Every encoder that is ready takes over at this frame of its target: at once where nothing of its
    // kind is being written (a recording's first file, the replay's first piece), and otherwise when the
    // file being written is due to end, so the one ends and the other begins with the same frame.
    void takeReady(const std::shared_ptr<Target>& t, int64_t time) {
        for (size_t k = 0; k < opening_.size();) {
            Opening& p = *opening_[k];
            if (p.target != t || !p.done.load()) { ++k; continue; }
            if (p.thread.joinable()) p.thread.join();
            Output* cur = writing(p.kind, t);
            if (!p.ok) {
                if (p.kind == kPiece) {
                    pieceRetryAt_ = time + 60 * kSecond;
                    note("the instant replay could not start a file (" + p.why + "); it tries again in a minute");
                } else if (cur) {
                    parts_.seconds = 0;
                    parts_.limit = 0;
                    note("the recording's next part could not be started (" + p.why + "): it goes on in the same file");
                } else {
                    note(std::string(p.kind == kCompare ? "the comparison clip" : "the recording") + " could not be started: " + p.why);
                    (p.kind == kCompare ? shared_->compareFailed : shared_->recordFailed) = true;
                }
                opening_.erase(opening_.begin() + ptrdiff_t(k));
                stopSoundIfUnused();
                continue;
            }
            if (cur && !due(*cur, time)) { ++k; continue; }      // ready before its moment
            if (cur) cur->end = time;
            auto o = std::make_unique<Output>();
            if (!firstOutput_) firstOutput_ = time;
            o->id = ++outputIds_;
            o->kind = p.kind;
            o->target = p.target;
            o->start = time;
            o->file = p.file;
            o->final = p.final;
            o->gameTrack = p.gameTrack;
            o->micTrack = p.micTrack;
            o->enc = std::move(p.enc);
            if (p.kind == kRecord) {
                o->markers = withoutMp4(p.final) + L" markers.txt";
                for (int64_t at : p.markers) writeMarker(*o, std::max(at, time));
                if (cur) {
                    ++parts_.number;
                    parts_.bytes = 0;
                    parts_.sizeLooked = time;
                    PFN_LOG("recording: part %d begins", parts_.number);
                } else {
                    shared_->recordBegan = time;
                }
            } else if (p.kind == kCompare) {
                shared_->compareBegan = time;
            }
            // An encoder that refused the settings it was asked for records with its own: said once, not hidden.
            if (p.kind != kPiece && !o->enc->tuned() && !toldUntuned_) {
                toldUntuned_ = true;
                note("this PC's encoder did not take the encoder settings chosen (rate control, keyframes or speed) and records with its own; the file is as good as it makes it");
            }
            outputs_.push_back(std::move(o));
            opening_.erase(opening_.begin() + ptrdiff_t(k));
        }
    }
    void stopOutput(int kind, int64_t at) {
        bool any = false;
        for (auto& o : outputs_)
            if (o->kind == kind && o->end == INT64_MAX) {
                o->end = std::max(at, o->enc ? o->start + o->enc->lastVideoTime() + 1 : at);
                any = true;
            }
        if (!any && isOpening(kind)) note(kind == kCompare ? "the comparison clip was stopped before its first frame: nothing was saved" : "the recording was stopped before its first frame: nothing was saved");
        discardOpening(kind);
        if (kind == kRecord) parts_ = Parts{};
    }
    // A recording in parts: a new file every so many seconds or megabytes (RecordPlan.h partEnds). Set
    // before the recording's first file is asked for.
    void recordInParts(double seconds, uint64_t bytes, double least, bool game, bool mic, const std::wstring& first) {
        parts_ = Parts{};
        parts_.seconds = seconds;
        parts_.limit = bytes;
        parts_.least = least;
        parts_.lookEvery = int64_t(std::min(1.0, least * 0.5) * double(kSecond));
        parts_.game = game;
        parts_.mic = mic;
        parts_.first = first;
    }
    void writeMarker(Output& o, int64_t at) {
        if (o.markers.empty()) return;
        const std::string line = markerTime(double(at - o.start) / double(kSecond)) + "  Marker " + std::to_string(++o.markerCount) + "\r\n";
        HANDLE h = CreateFileW(o.markers.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD n = 0;
            WriteFile(h, line.data(), DWORD(line.size()), &n, nullptr);
            CloseHandle(h);
        }
    }
    void marker(int64_t at) {
        bool written = false;
        for (auto& o : outputs_) {
            if (o->kind != kRecord || o->end != INT64_MAX) continue;
            writeMarker(*o, at);
            written = true;
        }
        // A marker asked for before the recording's first frame is kept for it.
        if (!written)
            for (auto& p : opening_)
                if (p->kind == kRecord) { p->markers.push_back(at); break; }
    }

    // The instant replay.
    void replayOn(std::shared_ptr<Target> target, bool game, bool mic, double pieceSeconds, double seconds, const std::wstring& dir) {
        replayOff();
        // (The pieces' numbers go on: a piece of the replay that was just switched off may still be closing
        // under its name.)
        const int counter = replay_.counter;
        replay_ = Replay{};
        replay_.counter = counter;
        replay_.on = true;
        replay_.target = std::move(target);
        replay_.game = game;
        replay_.mic = mic;
        replay_.piece = pieceSeconds;
        replay_.seconds = seconds;
        replay_.dir = dir;
        CreateDirectoryW(dir.c_str(), nullptr);
    }
    void replayOff() {
        if (!replay_.on) return;
        for (auto& o : outputs_)
            if (o->kind == kPiece && o->end == INT64_MAX) o->end = o->start + (o->enc ? o->enc->lastVideoTime() + 1 : 0);
        discardOpening(kPiece);
        replay_.on = false;
        replay_.closing = true;     // the pieces are deleted once the last one is closed
    }
    void saveReplay(const std::wstring& path) {
        if (!replay_.on || replay_.saveWanted) return;      // (a save that is still being made is the save)
        replay_.savePath = path;
        replay_.saveWanted = true;
        // The piece in progress ends as soon as the next one's encoder is ready, so the replay goes on
        // without a hole (frame() and takeReady()); the save starts once that piece is closed (close()
        // calls startSave()). Should no frame come to end it (a game that shows nothing), pump() ends it
        // after a second.
        if (Output* cur = current()) {
            replay_.saveAfter = cur->id;
            replay_.saveAsked = now100ns();
        } else {
            startSave();
        }
    }

    void frame(std::shared_ptr<Target> t, int slot, int64_t time) {
        Target::Copy& c = t->copies[slot];
        D3D11_MAPPED_SUBRESOURCE my{}, mu{};
        HRESULT hy = E_FAIL, hu = E_FAIL;
        for (int k = 0; k < 400; ++k) {
            hy = ctx_->Map(c.y.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &my);
            if (hy != DXGI_ERROR_WAS_STILL_DRAWING) break;
            Sleep(1);
        }
        if (SUCCEEDED(hy)) {
            for (int k = 0; k < 400; ++k) {
                hu = ctx_->Map(c.uv.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mu);
                if (hu != DXGI_ERROR_WAS_STILL_DRAWING) break;
                Sleep(1);
            }
        }
        const size_t ySize = size_t(t->w) * t->h;
        if (SUCCEEDED(hy) && SUCCEEDED(hu)) {
            nv12_.resize(ySize + ySize / 2);
            for (int r = 0; r < t->h; ++r) std::memcpy(&nv12_[size_t(r) * t->w], static_cast<const unsigned char*>(my.pData) + size_t(r) * my.RowPitch, size_t(t->w));
            for (int r = 0; r < t->h / 2; ++r)
                std::memcpy(&nv12_[ySize + size_t(r) * t->w], static_cast<const unsigned char*>(mu.pData) + size_t(r) * mu.RowPitch, size_t(t->w));
        }
        if (SUCCEEDED(hu)) ctx_->Unmap(c.uv.Get(), 0);
        if (SUCCEEDED(hy)) ctx_->Unmap(c.y.Get(), 0);
        c.busy = false;
        if (FAILED(hy) || FAILED(hu)) return;
        // The instant replay: the next piece's encoder is opened a moment before the one being written is
        // long enough (and at once when there is none, or a save waits for this piece to end).
        if (replay_.on && replay_.target == t && !isOpening(kPiece) && time >= pieceRetryAt_) {
            Output* cur = current();
            const double lead = std::min(replay_.piece * 0.5, 2.0);
            if (!cur || time - cur->start >= int64_t((replay_.piece - lead) * double(kSecond)) || (replay_.saveWanted && cur->id == replay_.saveAfter))
                open(kPiece, t, time, replay_.game, replay_.mic, replay_.dir + L"\\piece-" + std::to_wstring(++replay_.counter) + L".mp4");
        }
        // A recording in parts: the next part's encoder is opened a moment before the part being written
        // is long or large enough. The one ends and the other begins with the same frame, so no frame is
        // missing between two parts; the part that ended is finished like any recording.
        if (parts_.on()) {
            if (Output* cur = writing(kRecord, t)) {
                // The file's size, asked of the file itself once a second (it grows as it is written).
                if (parts_.limit > 0 && time - parts_.sizeLooked >= parts_.lookEvery) {
                    parts_.sizeLooked = time;
                    HANDLE h = CreateFileW(cur->file.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
                    LARGE_INTEGER size{};
                    if (h != INVALID_HANDLE_VALUE) {
                        if (GetFileSizeEx(h, &size)) parts_.bytes = uint64_t(size.QuadPart);
                        CloseHandle(h);
                    }
                }
                const double age = double(time - cur->start) / double(kSecond);
                const double lead = parts_.seconds > 0 ? std::min(3.0, parts_.seconds * 0.5) : 3.0;
                if (!isOpening(kRecord) && partSoon(age, parts_.bytes, parts_.seconds, parts_.limit, lead, parts_.least)) {
                    const size_t cut = parts_.first.find_last_of(L"\\/");
                    const std::wstring folder = cut == std::wstring::npos ? std::wstring(L".") : parts_.first.substr(0, cut);
                    const std::wstring next = freePath(folder, paths::widen(partName(paths::narrow(baseName(parts_.first)), parts_.number + 1)));
                    if (next.empty()) {
                        parts_.seconds = 0;
                        parts_.limit = 0;
                        note("no file name is free for the recording's next part: it goes on in the same file");
                    } else {
                        open(kRecord, t, time, parts_.game, parts_.mic, next);
                    }
                }
            }
        }
        takeReady(t, time);
        for (auto& o : outputs_)
            if (o->target == t && time >= o->start && time < o->end && o->enc) o->enc->video(nv12_.data(), time - o->start);
    }

    // Room on the drives the open files are written to, looked at every few seconds (RecordPlan.h roomLeft).
    // A recording or a clip is stopped, and saved, while there is still room to finish its file; the
    // instant replay is switched off, which frees what its pieces take.
    void watchRoom() {
        const int64_t now = now100ns();
        if (now - roomLooked_ < (faults_.full ? kSecond / 5 : 3 * kSecond)) return;
        roomLooked_ = now;
        bool any = false, piece = false, low = false, fullRecord = false, fullCompare = false, fullReplay = false;
        uint64_t least = UINT64_MAX;
        for (auto& o : outputs_) {
            if (o->end != INT64_MAX || !o->enc) continue;
            any = true;
            piece = piece || o->kind == kPiece;
            const size_t cut = o->file.find_last_of(L"\\/");
            const std::wstring folder = cut == std::wstring::npos ? std::wstring(L".") : o->file.substr(0, cut);
            ULARGE_INTEGER free{};
            uint64_t bytes = GetDiskFreeSpaceExW(folder.c_str(), &free, nullptr, nullptr) ? uint64_t(free.QuadPart) : UINT64_MAX;
            if (faults_.full && firstOutput_ && now - firstOutput_ > kSecond) bytes = 1000;
            least = std::min(least, bytes);
            const Room room = roomLeft(bytes, o->target->video.mbps);
            if (room == Room::Full) (o->kind == kPiece ? fullReplay : o->kind == kCompare ? fullCompare : fullRecord) = true;
            else if (room == Room::Low) low = true;
        }
        if (!any) toldLow_ = false;
        if (fullRecord) {
            note("the drive is nearly full: the recording was stopped and is being saved");
            stopOutput(kRecord, now);
            shared_->recordFailed = true;
        }
        if (fullCompare) {
            note("the drive is nearly full: the comparison clip was stopped and is being saved");
            stopOutput(kCompare, now);
            shared_->compareFailed = true;
        }
        if (fullReplay && replay_.on) {
            // Said once: the replay is tried again every minute, and a drive that stays full is no news.
            if (!toldReplayFull_) note("the drive is nearly full: the instant replay is off (what it held is freed); it comes back by itself once there is room");
            toldReplayFull_ = true;
            replayOff();
            shared_->replayEnded = true;
        } else if (piece) {
            toldReplayFull_ = false;      // a piece is being written and its drive has room again
        }
        if (low && !toldLow_ && !fullRecord && !fullCompare && !fullReplay) {
            toldLow_ = true;
            char b[160];
            std::snprintf(b, sizeof b, "the drive this is recorded to has %.1f GB left; a recording stops by itself, and is saved, before the drive is full", double(least) / 1e9);
            note(b);
        }
    }

    // The thread.
    void main() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;) {
            std::deque<std::function<void()>> jobs;
            bool quit = false;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait_for(lock, std::chrono::milliseconds(15), [&] { return !queue_.empty() || quit_; });
                jobs.swap(queue_);
                quit = quit_;
            }
            for (auto& j : jobs) j();
            watchRoom();
            pump(now100ns() - kSoundMargin);
            if (quit && quitting_) break;
        }
        // Everything still open ends now: the last sound is taken up to now, and every file is closed.
        const int64_t now = now100ns();
        for (auto& o : outputs_)
            if (o->end == INT64_MAX) o->end = std::max(now, o->start + 1);
        for (int kind : {kRecord, kPiece, kCompare}) discardOpening(kind);
        replay_.saveWanted = false;
        replay_.on = false;
        replay_.closing = true;
        pump(now + kSecond);
        game_.stop();
        mic_.stop();
        CoUninitialize();
    }

private:
    struct Parts {
        double seconds = 0;           // a new file every so many seconds; 0: not by time
        uint64_t limit = 0;           // or bytes; 0: not by size
        double least = kPartLeast;    // no part shorter than this
        int64_t lookEvery = kSecond;  // how often the file's size is asked
        bool game = true, mic = false;
        std::wstring first;           // the recording's first file: the others are named after it
        int number = 1;               // the part being written
        uint64_t bytes = 0;           // its size, as last looked at
        int64_t sizeLooked = 0;
        bool on() const { return seconds > 0 || limit > 0; }
    };
    Parts parts_;
    bool toldUntuned_ = false, toldLow_ = false, toldReplayFull_ = false;
    int64_t roomLooked_ = 0, firstOutput_ = 0;
    std::vector<std::shared_ptr<Opening>> opening_;
    int outputIds_ = 0;
    int64_t pieceRetryAt_ = 0;
    struct Replay {
        bool on = false, closing = false;
        std::shared_ptr<Target> target;
        bool game = true, mic = false;
        double piece = 10, seconds = 60;
        std::wstring dir;
        int counter = 0;
        struct Piece { std::wstring file; int64_t start, end; };
        std::deque<Piece> finished;
        bool saveWanted = false;
        std::wstring savePath;
        int saveAfter = 0;            // the piece (Output::id) whose closing starts the save
        int64_t saveAsked = 0;
    };

    Output* current() {
        for (auto& o : outputs_)
            if (o->kind == kPiece && o->end == INT64_MAX) return o.get();
        return nullptr;
    }

    bool sound(SoundCapture& cap, SoundCapture::Source src, int64_t start) {
        if (cap.running()) return true;
        // Sound that failed is not asked for again for a minute (the replay starts a piece every few seconds).
        int64_t& failedAt = src == SoundCapture::Source::Game ? gameFailedAt_ : micFailedAt_;
        if (failedAt && start - failedAt < 60 * kSecond) return false;
        std::string why;
        if (cap.start(src, start, why)) { failedAt = 0; return true; }
        failedAt = start;
        note(std::string(src == SoundCapture::Source::Game ? "no game sound: " : "no microphone: ") + why);
        return false;
    }
    void stopSoundIfUnused() {
        bool game = false, mic = false;
        for (auto& o : outputs_) {
            game = game || o->gameTrack >= 0;
            mic = mic || o->micTrack >= 0;
        }
        for (auto& p : opening_) {
            game = game || p->gameTrack >= 0;
            mic = mic || p->micTrack >= 0;
        }
        if (!game && game_.running()) game_.stop();
        if (!mic && mic_.running()) mic_.stop();
    }

    // Sound up to `until` to every file that takes it; files that ended and have their sound are closed.
    void pump(int64_t until) {
        // A save of the replay waits for the next piece's encoder, so that nothing is missing between the
        // two pieces; where no frame came for a second to end the piece, it ends here.
        if (replay_.saveWanted && replay_.saveAsked && now100ns() - replay_.saveAsked > kSecond) {
            replay_.saveAsked = 0;
            if (Output* cur = current(); cur && cur->id == replay_.saveAfter) cur->end = cur->start + (cur->enc ? cur->enc->lastVideoTime() + 1 : 0);
        }
        for (int which = 0; which < 2; ++which) {
            SoundCapture& cap = which == 0 ? game_ : mic_;
            if (!cap.running()) continue;
            const int64_t first = cap.take(until, pcm_);
            const int64_t frames = int64_t(pcm_.size() / 2);
            if (frames == 0) continue;
            for (auto& o : outputs_) {
                const int track = which == 0 ? o->gameTrack : o->micTrack;
                if (track < 0 || !o->enc) continue;
                const int64_t s = cap.frameAt(o->start), e = o->end == INT64_MAX ? INT64_MAX : cap.frameAt(o->end);
                const int64_t a = std::max(first, s), b = std::min(first + frames, e);
                if (b > a) o->enc->sound(track, &pcm_[size_t(a - first) * 2], size_t(b - a), (a - s) * kSecond / 48000);
            }
        }
        // Close what ended once its sound is in.
        for (size_t k = 0; k < outputs_.size();) {
            Output& o = *outputs_[k];
            bool soundIn = true;
            if (o.end != INT64_MAX) {
                if (o.gameTrack >= 0 && game_.running() && game_.position() < game_.frameAt(o.end)) soundIn = false;
                if (o.micTrack >= 0 && mic_.running() && mic_.position() < mic_.frameAt(o.end)) soundIn = false;
            }
            if (o.end == INT64_MAX || (!soundIn && until < o.end + 2 * kSecond)) {
                ++k;
                continue;
            }
            close(std::move(outputs_[k]));
            outputs_.erase(outputs_.begin() + ptrdiff_t(k));
        }
        stopSoundIfUnused();
        if (replay_.closing && !current()) {
            bool pieces = false;
            for (auto& o : outputs_) pieces = pieces || o->kind == kPiece;
            if (!pieces) {
                replay_.closing = false;
                const std::wstring dir = replay_.dir;
                replay_.finished.clear();
                if (!dir.empty()) postFile([dir] { clearPieces(dir); });
            }
        }
        std::lock_guard<std::mutex> lock(shared_->mutex);
        double held = 0;
        for (auto& p : replay_.finished) held += double(p.end - p.start) / double(kSecond);
        if (Output* c = current()) held += double(std::max<int64_t>(c->enc ? c->enc->lastVideoTime() : 0, 0)) / double(kSecond);
        shared_->replaySeconds = replay_.on ? std::min(held, replay_.seconds) : 0;
    }

    void close(std::unique_ptr<Output> o) {
        const int kind = o->kind;
        const std::wstring file = o->file, final = o->final;
        std::shared_ptr<Encoder> enc(std::move(o->enc));
        auto shared = shared_;
        Writer* self = this;
        if (kind == kPiece) {
            const int id = o->id;
            const int64_t start = o->start, end = std::min(o->end, o->start + (enc ? enc->lastVideoTime() + 1 : 0));
            postFile([enc] {
                if (enc) enc->close();
            });
            if (end > start) replay_.finished.push_back({file, start, end});
            // Pieces beyond what the replay keeps are deleted (after any join that uses them: one queue).
            const size_t keep = replayKeep(replay_.seconds, replay_.piece) + 1;
            while (replay_.finished.size() > keep) {
                const std::wstring old = replay_.finished.front().file;
                replay_.finished.pop_front();
                postFile([old] { DeleteFileW(old.c_str()); });
            }
            // (Not at the closing of an older piece that was still waiting for its sound: the save would
            // then be made without everything since.)
            if (replay_.saveWanted && id == replay_.saveAfter) startSave();
            return;
        }
        postFile([enc, file, final, self, kind] {
            const Faults faults = self->faults_;
            const unsigned frames = enc ? enc->framesWritten() : 0;
            bool closed = enc && enc->close();
            if (faults.close) closed = false;
            DiskFs fs;
            fs.failMoves = faults.rename;
            if (faults.taken && !fs.exists(final)) paths::writeFileAtomically(final, "another program's file, under the name this recording wanted\n");
            // A standard MP4 (every editor reads it) is made from what the encoder wrote, opened, and only
            // then given the recording's name; the fragmented file goes only after that. It is what is kept
            // when any of that fails, and when the game is closing with a large recording (copying it would
            // hold the game open for long). Every step and what it does when it fails: RecordFinish.h.
            const bool standardWanted = !(self->shuttingDown_.load() && fs.size(file) > 512ull * 1024 * 1024);
            const Finished r = finishRecording(fs, file, final, frames, closed, standardWanted, [&](const std::wstring& to, std::string& why) {
                const bool ok = Encoder::join({file}, {0}, to, why);
                if (ok && faults.standard) {
                    cutShort(to, fs.size(to) / 2);
                    why = "made to fail by the test";
                    return false;
                }
                if (ok && faults.damaged) cutShort(to, 1000);
                return ok;
            });
            self->report(r, kind == kCompare ? "comparison clip" : "recording");
        });
    }

    void startSave() {
        replay_.saveWanted = false;
        replay_.saveAsked = 0;
        std::vector<double> lengths;
        for (auto& p : replay_.finished) lengths.push_back(double(p.end - p.start) / double(kSecond));
        const size_t n = replayPieces(lengths, replay_.seconds);
        if (n == 0) { note("the replay holds nothing yet"); return; }
        std::vector<std::wstring> parts;
        std::vector<int64_t> offsets;
        const int64_t first = replay_.finished[replay_.finished.size() - n].start;
        for (size_t k = replay_.finished.size() - n; k < replay_.finished.size(); ++k) {
            parts.push_back(replay_.finished[k].file);
            offsets.push_back(replay_.finished[k].start - first);
        }
        const std::wstring out = replay_.savePath;
        Writer* self = this;
        postFile([parts, offsets, out, self] {
            const Faults faults = self->faults_;
            DiskFs fs;
            fs.failMoves = faults.rename;
            PFN_LOG("replay: joining %zu pieces", parts.size());
            if (faults.piece) cutShort(parts[0], 64);
            if (faults.taken && !fs.exists(out)) paths::writeFileAtomically(out, "another program's file, under the name this replay wanted\n");
            // Made under a working name, opened, then given its name: never over a file that is there. The
            // pieces it is made from are not touched, so a save that fails can be asked for again.
            const Finished r = finishMade(fs, out, [&](const std::wstring& to, std::string& why) {
                const bool ok = Encoder::join(parts, offsets, to, why);
                if (ok && faults.standard) {
                    cutShort(to, fs.size(to) / 2);
                    why = "made to fail by the test";
                    return false;
                }
                if (ok && faults.damaged) cutShort(to, 1000);
                return ok;
            });
            self->report(r, "replay");
        });
    }

    void fileMain() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;) {
            std::function<void()> f;
            {
                std::unique_lock<std::mutex> lock(fileMutex_);
                fileCv_.wait(lock, [&] { return !fileQueue_.empty() || fileQuit_; });
                if (fileQueue_.empty()) break;
                f = std::move(fileQueue_.front());
                fileQueue_.pop_front();
            }
            f();
        }
        CoUninitialize();
    }

    ComPtr<ID3D11DeviceContext> ctx_;
    std::shared_ptr<Shared> shared_;
    std::thread thread_, files_;
    std::mutex mutex_, fileMutex_;
    std::condition_variable cv_, fileCv_;
    std::deque<std::function<void()>> queue_, fileQueue_;
    bool quit_ = false, fileQuit_ = false;
    const Faults faults_;                  // test mode only; all false otherwise
    bool quitting_ = false;                // set by the last job: everything before it is done
    std::atomic<bool> shuttingDown_{false};
    std::vector<std::unique_ptr<Output>> outputs_;
    SoundCapture game_, mic_;
    int64_t gameFailedAt_ = 0, micFailedAt_ = 0;
    std::vector<unsigned char> nv12_;
    std::vector<int16_t> pcm_;
    Replay replay_;
};

// ---------------------------------------------------------------------------------------------
std::unique_ptr<Recorder> Recorder::create(ID3D11Device* device, ID3D11DeviceContext* ctx) {
    std::unique_ptr<Recorder> r(new Recorder());
    r->device_ = device;
    r->ctx_ = ctx;
    // Media Foundation itself is loaded only when something records; here only whether Windows has it.
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    if (GetFileAttributesW((std::wstring(sys) + L"\\mfplat.dll").c_str()) == INVALID_FILE_ATTRIBUTES) {
        r->available_ = false;
        r->unavailable_ = "Windows' Media Foundation is not installed (an \"N\" edition of Windows needs the Media Feature Pack)";
    }
    if (FAILED(device->CreateComputeShader(g_rec_compose, sizeof g_rec_compose, nullptr, &r->cs_))) return nullptr;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(ComposeConstants);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &r->cb_))) return nullptr;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&sd, &r->linear_))) return nullptr;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = 1;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const uint32_t clear = 0;
    D3D11_SUBRESOURCE_DATA init{&clear, 4, 4};
    if (FAILED(device->CreateTexture2D(&td, &init, &r->black_)) || FAILED(device->CreateShaderResourceView(r->black_.Get(), nullptr, &r->blackSrv_))) return nullptr;
    return r;
}

Recorder::~Recorder() {
    writer_.reset();       // closes every file
}

void Recorder::setTest(const std::wstring& folder, double pieceSeconds, double partSeconds, uint64_t partBytes) {
    testFolder_ = folder;
    pieceSeconds_ = std::max(pieceSeconds, 0.2);
    partSeconds_ = partSeconds > 0 ? std::max(partSeconds, 0.5) : 0;
    partBytes_ = partBytes;
    // What is to go wrong while files are finished (the engine calls this only in test mode).
    wchar_t list[128] = {};
    const DWORD n = GetEnvironmentVariableW(L"PUSHFPS_NATIVE_TEST_RECORD_FAULT", list, 128);
    testFaults_ = n > 0 && n < 128 ? paths::narrow(list) : std::string();
}

std::wstring Recorder::folder() const {
    if (!testFolder_.empty()) return testFolder_;
    std::wstring f = paths::widen(settings_.recordFolder);
    if (f.empty()) {
        PWSTR videos = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, KF_FLAG_CREATE, nullptr, &videos)) && videos) f = std::wstring(videos) + L"\\PushFPS Native";
        if (videos) CoTaskMemFree(videos);
        if (f.empty()) f = paths::dataFolder() + L"\\Recordings";
    }
    SHCreateDirectoryExW(nullptr, f.c_str(), nullptr);
    return f;
}

bool Recorder::picture(Picture& p, UINT w, UINT h) {
    if (p.tex && p.w == w && p.h == h) return true;
    p = Picture{};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &p.tex)) || FAILED(device_->CreateRenderTargetView(p.tex.Get(), nullptr, &p.rtv)) ||
        FAILED(device_->CreateShaderResourceView(p.tex.Get(), nullptr, &p.srv))) {
        p = Picture{};
        return false;
    }
    p.w = w;
    p.h = h;
    return true;
}

std::shared_ptr<Recorder::Target> Recorder::makeTarget(int layout, const Settings& s) {
    auto t = std::make_shared<Target>();
    t->layout = layout;
    t->settings = s;
    if (layout < 0) {
        const Size o = outputSize(int(gameW_), int(gameH_), s.recordSize, s.recordTall);
        t->w = o.w;
        t->h = o.h;
        t->plain = place(float(gameW_), float(gameH_), float(o.w), float(o.h), s.recordTall && s.recordFill);
        t->fps = s.recordFps;
    } else {
        const Size o = compareSize(int(gameW_), int(gameH_), layout, s.compareHeight);
        t->w = o.w;
        t->h = o.h;
        t->fps = s.recordFps;
        t->revealEvery = s.compareRevealEvery;
    }
    const int fps = t->fps > 0 ? t->fps : std::max(int(shownFps_ + 0.5f), 30);
    t->video.width = t->w;
    t->video.height = t->h;
    t->video.fps = std::min(fps, 240);
    t->video.hevc = s.recordHevc;
    if (layout < 0) {
        // A recording (and the replay): the picture quality chosen, or the encoder set by hand.
        const Encoding e = recordEncoding(t->w, t->h, std::min(fps, 240), s.recordHevc, s.recordQuality, s.recordRate, s.recordMbps, s.recordLevel, s.recordKeyframe, s.recordSpeed,
                                          s.recordAudioKbps);
        t->video.mbps = e.mbps;
        t->video.qualityLevel = e.quality;
        t->video.constant = e.constant;
        t->video.keyframeSeconds = e.keyframeSeconds;
        t->video.speed = e.speed;
        t->video.audioKbps = e.audioKbps;
    } else {
        t->video.mbps = autoMbps(t->w, t->h, std::min(fps, 240), s.recordHevc, 100);
        t->video.qualityLevel = compareQualityLevel(s.comparePicture);
        if (s.comparePicture == 0) t->video.mbps = std::min(kMaxMbps, t->video.mbps * 4 / 3);
        t->video.audioKbps = s.recordAudioKbps;
    }

    auto tex = [&](DXGI_FORMAT f, UINT w, UINT h, bool staging, ComPtr<ID3D11Texture2D>& out) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w;
        d.Height = h;
        d.MipLevels = d.ArraySize = 1;
        d.Format = f;
        d.SampleDesc.Count = 1;
        d.Usage = staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
        d.BindFlags = staging ? 0 : D3D11_BIND_UNORDERED_ACCESS;
        d.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
        return SUCCEEDED(device_->CreateTexture2D(&d, nullptr, &out));
    };
    if (!tex(DXGI_FORMAT_R8_UNORM, UINT(t->w), UINT(t->h), false, t->y) || !tex(DXGI_FORMAT_R8G8_UNORM, UINT(t->w / 2), UINT(t->h / 2), false, t->uv) ||
        FAILED(device_->CreateUnorderedAccessView(t->y.Get(), nullptr, &t->yUav)) || FAILED(device_->CreateUnorderedAccessView(t->uv.Get(), nullptr, &t->uvUav)))
        return nullptr;
    for (auto& c : t->copies)
        if (!tex(DXGI_FORMAT_R8_UNORM, UINT(t->w), UINT(t->h), true, c.y) || !tex(DXGI_FORMAT_R8G8_UNORM, UINT(t->w / 2), UINT(t->h / 2), true, c.uv)) return nullptr;

    if (layout >= 0 && s.compareLabels) {
        // The two badges, one above the other in one texture, at the clip's own scale.
        const float k = float(t->h) / 1080.0f * (layout == kVertical ? 0.75f : 1.0f);
        const int bh = std::max(18, int(std::lround(40.0f * k)));
        wchar_t a[96], b[96];
        const int gf = int(std::lround(gameFps_)), sf = int(std::lround(shownFps_));
        if (gf > 0) swprintf(a, 96, L"Original \x00B7 %d FPS", gf);
        else swprintf(a, 96, L"Original");
        if (sf > 0) swprintf(b, 96, L"PushFPS Native \x00B7 %d FPS", sf);
        else swprintf(b, 96, L"PushFPS Native");
        const Badge ba = paintBadge(a, bh, false), bb = paintBadge(b, bh, true);
        if (ba.w > 0 && bb.w > 0) {
            t->labelW = std::max(ba.w, bb.w);
            t->labelH = ba.h + bb.h;
            std::vector<unsigned char> px(size_t(t->labelW) * t->labelH * 4, 0);
            for (int y = 0; y < ba.h; ++y) std::memcpy(&px[size_t(y) * t->labelW * 4], &ba.rgba[size_t(y) * ba.w * 4], size_t(ba.w) * 4);
            for (int y = 0; y < bb.h; ++y) std::memcpy(&px[size_t(y + ba.h) * t->labelW * 4], &bb.rgba[size_t(y) * bb.w * 4], size_t(bb.w) * 4);
            D3D11_TEXTURE2D_DESC d{};
            d.Width = UINT(t->labelW);
            d.Height = UINT(t->labelH);
            d.MipLevels = d.ArraySize = 1;
            d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            d.SampleDesc.Count = 1;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{px.data(), UINT(t->labelW * 4), 0};
            if (SUCCEEDED(device_->CreateTexture2D(&d, &init, &t->labels))) device_->CreateShaderResourceView(t->labels.Get(), nullptr, &t->labelsSrv);
            // Where they go (Rect: x, y, w, h).
            const float m = std::max(12.0f, std::round(24.0f * k)), W = float(t->w), H = float(t->h);
            const CompareGeometry g = compareGeometry(int(gameW_), int(gameH_), layout, s.compareHeight, 0, s.compareRevealEvery);
            Rect l0{m, m, float(ba.w), float(ba.h)}, l1{W - m - float(bb.w), m, float(bb.w), float(bb.h)};
            if (layout == kReveal) {          // PushFPS Native's picture is on the left once the line has passed
                l1 = {m, m, float(bb.w), float(bb.h)};
                l0 = {W - m - float(ba.w), m, float(ba.w), float(ba.h)};
            } else if (layout == kSideBySide) {
                const float top = std::max(m * 0.5f, g.originalDst.y - float(bh) - m);
                l0 = {g.originalDst.x + (g.originalDst.w - float(ba.w)) * 0.5f, top, float(ba.w), float(ba.h)};
                l1 = {g.madeDst.x + (g.madeDst.w - float(bb.w)) * 0.5f, top, float(bb.w), float(bb.h)};
            } else if (layout == kVertical) {
                l0 = {m, m, float(ba.w), float(ba.h)};
                l1 = {m, H * 0.5f + m, float(bb.w), float(bb.h)};
            }
            put(t->label0, l0);
            put(t->label1, l1);
        }
    }
    return t;
}

void Recorder::compose(Target& t, int64_t time) {
    if (t.fps > 0) {
        const int64_t step = kSecond / t.fps;
        if (t.next > 0 && time + step / 4 < t.next) return;          // not due yet
        t.next = (t.next > 0 && time - t.next < step) ? t.next + step : time + step;
    }
    int slot = -1;
    for (int k = 0; k < Target::kCopies; ++k)
        if (!t.copies[k].busy.load()) { slot = k; break; }
    if (slot < 0) {                       // the writer is behind: this frame is left out
        ++t.dropped;
        return;
    }
    ComposeConstants c{};
    c.outW = float(t.w);
    c.outH = float(t.h);
    c.srcW = float(gameW_);
    c.srcH = float(gameH_);
    c.k = float(t.h) / 1080.0f;
    if (t.layout < 0) {
        c.mode = 0;
        put(c.madeDst, t.plain.dst);
        put(c.madeSrc, t.plain.src);
    } else {
        const double seconds = double(time - t.start) / double(kSecond);
        const CompareGeometry g = compareGeometry(int(gameW_), int(gameH_), t.layout, t.settings.compareHeight, seconds, t.revealEvery);
        c.mode = t.layout == kSplit ? 1u : t.layout == kSideBySide ? 2u : t.layout == kVertical ? 3u : 4u;
        put(c.madeDst, g.madeDst);
        put(c.madeSrc, g.madeSrc);
        put(c.origDst, g.originalDst);
        put(c.origSrc, g.originalSrc);
        const float lineWidth = 2.0f * (22.0f + 2.0f) * c.k + 2.0f;
        c.lineCentre = t.layout == kReveal ? revealCentre(g.line, float(t.w), lineWidth) : g.line * float(t.w);
        c.lineX = std::clamp(c.lineCentre, 0.0f, float(t.w));
        std::memcpy(c.label0, t.label0, sizeof c.label0);
        std::memcpy(c.label1, t.label1, sizeof c.label1);
        c.labelTexW = float(t.labelW);
        c.labelTexH = float(t.labelH);
    }
    ctx_->UpdateSubresource(cb_.Get(), 0, nullptr, &c, 0, 0);
    // The engine has just drawn into made_ or original_: a texture still bound as a render target cannot be
    // read (Direct3D replaces the view with nothing, which reads as black), so the targets are let go first.
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    ID3D11ShaderResourceView* srvs[3] = {made_.srv.Get(), original_.srv ? original_.srv.Get() : blackSrv_.Get(),
                                         t.labelsSrv ? t.labelsSrv.Get() : blackSrv_.Get()};
    ID3D11UnorderedAccessView* uavs[2] = {t.yUav.Get(), t.uvUav.Get()};
    ID3D11Buffer* cb = cb_.Get();
    ID3D11SamplerState* smp = linear_.Get();
    ctx_->CSSetShader(cs_.Get(), nullptr, 0);
    ctx_->CSSetConstantBuffers(0, 1, &cb);
    ctx_->CSSetSamplers(0, 1, &smp);
    ctx_->CSSetShaderResources(0, 3, srvs);
    ctx_->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
    ctx_->Dispatch(UINT((t.w / 2 + 7) / 8), UINT((t.h / 2 + 7) / 8), 1);
    ID3D11ShaderResourceView* noSrv[3] = {};
    ID3D11UnorderedAccessView* noUav[2] = {};
    ctx_->CSSetShaderResources(0, 3, noSrv);
    ctx_->CSSetUnorderedAccessViews(0, 2, noUav, nullptr);
    ctx_->CopyResource(t.copies[slot].y.Get(), t.y.Get());
    ctx_->CopyResource(t.copies[slot].uv.Get(), t.uv.Get());
    ctx_->Flush();
    t.copies[slot].busy = true;
    std::shared_ptr<Target> keep = (main_.get() == &t) ? main_ : compare_;
    Writer* w = writer_.get();
    writer_->post([w, keep, slot, time] { w->frame(keep, slot, time); });
}

void Recorder::frameShown(int64_t time, bool real) {
    if (!active_ || !writer_ || !made_.tex) return;
    if (main_ && (recording_ || replay_)) compose(*main_, time);
    if (comparing_ && real) originalReady_ = true;
    if (compare_ && comparing_ && originalReady_) compose(*compare_, time);
}

void Recorder::update(const Settings& s, UINT gameW, UINT gameH, float gameFps, float shownFps) {
    settings_ = s;
    gameFps_ = gameFps;
    shownFps_ = shownFps;
    if (gameW != gameW_ || gameH != gameH_) {
        // The game's picture changed size: what records starts again at the new size.
        const bool rec = recording_, cmp = comparing_;
        if (rec) act(Action::ToggleRecording);
        if (cmp) act(Action::ToggleCompare);
        if (replay_) stopReplay();
        gameW_ = gameW;
        gameH_ = gameH;
        if (rec) act(Action::ToggleRecording);
    }
    if (!available_) return;
    // The instant replay follows its switch, and starts again when what it records changes.
    char cfg[160];
    std::snprintf(cfg, sizeof cfg, "%u %u %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d", gameW_, gameH_, s.recordSize, s.recordTall, s.recordFill, s.recordQuality, s.recordFps,
                  s.recordHevc, s.recordGameSound, s.recordMic, s.replaySeconds, s.recordRate, s.recordMbps, s.recordLevel, s.recordKeyframe, s.recordSpeed, s.recordAudioKbps);
    // (A replay the recorder switched off itself, its drive being full, is tried again after a minute.)
    if (writer_ && writer_->shared()->replayEnded.exchange(false) && replay_) {
        replay_ = false;
        if (!recording_) main_.reset();
        replayRetryAt_ = now100ns() + 60 * kSecond;
    }
    const bool want = s.enabled && s.replay && now100ns() >= replayRetryAt_;
    if (want && (!replay_ || replayConfig_ != cfg) && !recording_) {
        if (replay_) stopReplay();
        replayConfig_ = cfg;
        startReplay();
    } else if (!want && replay_) {
        stopReplay();
    }
    // A recording or a clip whose first file could not be started is not shown as running (the note says why).
    if (writer_) {
        auto sh = writer_->shared();
        if (sh->recordFailed.exchange(false) && recording_) {
            recording_ = false;
            if (!replay_) main_.reset();
        }
        if (sh->compareFailed.exchange(false) && comparing_) {
            comparing_ = false;
            compare_.reset();
            original_ = Picture{};
        }
    }
    // A clip of a set length is counted from its first frame (its encoder opens a moment after it was asked
    // for); one that never got a frame is given five seconds more and then stopped all the same.
    if (comparing_ && compare_ && settings_.compareSeconds > 0 && writer_) {
        const int64_t began = writer_->shared()->compareBegan.load(), from = began ? began : compareStart_ + 5 * kSecond;
        if (now100ns() - from >= int64_t(settings_.compareSeconds) * kSecond) act(Action::ToggleCompare);
    }
    active_ = recording_ || replay_ || comparing_;
}

std::string Recorder::startOf() {
    if (available_) {
        std::string why;
        if (!mediaFoundation(why)) {
            available_ = false;
            unavailable_ = why;
        }
    }
    if (!available_) return "Recording is not available: " + unavailable_;
    if (gameW_ < 16 || gameH_ < 16) return "Nothing to record yet";
    if (!writer_) {
        Faults faults;
        auto has = [&](const char* word) { return ("," + testFaults_ + ",").find(std::string(",") + word + ",") != std::string::npos; };
        faults.standard = has("standard");
        faults.damaged = has("damaged");
        faults.rename = has("rename");
        faults.close = has("close");
        faults.taken = has("taken");
        faults.piece = has("piece");
        faults.full = has("full");
        if (!testFaults_.empty()) PFN_LOG("recording: test faults: %s", testFaults_.c_str());
        writer_ = std::make_unique<Writer>(ctx_, faults);
    }
    if (!protectedDevice_) {
        // The writer thread maps the copies: the engine's device takes its own lock from now on.
        ComPtr<ID3D11Multithread> mt;
        if (SUCCEEDED(ctx_.As(&mt))) mt->SetMultithreadProtected(TRUE);
        protectedDevice_ = true;
    }
    if (!picture(made_, gameW_, gameH_)) return "Recording could not start (no memory for its picture)";
    return {};
}

void Recorder::startReplay() {
    if (!startOf().empty()) return;
    if (!main_ || main_->w == 0) main_ = makeTarget(-1, settings_);
    if (!main_) return;
    replayStart_ = now100ns();
    const std::wstring dir = paths::dataFolder() + L"\\replay\\" + std::to_wstring(GetCurrentProcessId());
    // Pieces left by a game that ended abruptly are deleted.
    const std::wstring root = paths::dataFolder() + L"\\replay";
    CreateDirectoryW(root.c_str(), nullptr);
    writer_->postFile([root] {
        WIN32_FIND_DATAW f{};
        HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &f);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || f.cFileName[0] == L'.') continue;
            const DWORD pid = DWORD(wcstoul(f.cFileName, nullptr, 10));
            if (pid && pid != GetCurrentProcessId() && !processAlive(pid)) clearPieces(root + L"\\" + f.cFileName);
        } while (FindNextFileW(h, &f));
        FindClose(h);
    });
    auto target = main_;
    const bool game = settings_.recordGameSound, mic = settings_.recordMic;
    const double piece = testFolder_.empty() ? 10.0 : pieceSeconds_, seconds = double(settings_.replaySeconds);
    Writer* w = writer_.get();
    writer_->post([w, target, game, mic, piece, seconds, dir] { w->replayOn(target, game, mic, piece, seconds, dir); });
    replay_ = true;
    active_ = true;
    PFN_LOG("replay: on (%d s)", settings_.replaySeconds);
}

void Recorder::stopReplay() {
    if (!replay_) return;
    replay_ = false;
    if (writer_) {
        Writer* w = writer_.get();
        writer_->post([w] { w->replayOff(); });
    }
    if (!recording_) main_.reset();
    active_ = recording_ || comparing_;
}

std::string Recorder::act(Action a) {
    const int64_t now = now100ns();
    switch (a) {
    case Action::ToggleRecording: {
        if (recording_) {
            recording_ = false;
            Writer* w = writer_.get();
            writer_->post([w, now] { w->stopOutput(kRecord, now); });
            if (!replay_) main_.reset();
            active_ = replay_ || comparing_;
            return "Recording stopped: saving";
        }
        const std::string why = startOf();
        if (!why.empty()) return why;
        // The recording and the replay share their picture: a replay of another size starts again.
        auto fresh = makeTarget(-1, settings_);
        if (!fresh) return "Recording could not start (no memory for its copies)";
        if (replay_ && main_ && (main_->w != fresh->w || main_->h != fresh->h || main_->fps != fresh->fps)) {
            stopReplay();
            main_ = fresh;
        } else if (!main_) {
            main_ = fresh;
        }
        const std::wstring final = freePath(folder(), datedName(""));
        if (final.empty()) return "Recording could not start (no file name is free in the recordings folder)";
        auto target = main_;
        const bool game = settings_.recordGameSound, mic = settings_.recordMic;
        Writer* w = writer_.get();
        // In parts, where asked (test mode: every so many seconds, to see a joint in a short run).
        const bool test = !testFolder_.empty() && (partSeconds_ > 0 || partBytes_ > 0);
        const double seconds = test ? partSeconds_ : double(settings_.recordSplitMinutes) * 60.0, least = test ? 0.4 : kPartLeast;
        const uint64_t bytes = test ? partBytes_ : megabytes(settings_.recordSplitMb);
        writer_->shared()->recordBegan = 0;
        writer_->post([w, target, now, game, mic, final, seconds, bytes, least] {
            w->recordInParts(seconds, bytes, least, game, mic, final);
            w->open(kRecord, target, now, game, mic, final);
        });
        recording_ = true;
        recordingStart_ = now;
        active_ = true;
        return "Recording";
    }
    case Action::ToggleCompare: {
        if (comparing_) {
            comparing_ = false;
            Writer* w = writer_.get();
            writer_->post([w, now] { w->stopOutput(kCompare, now); });
            compare_.reset();
            original_ = Picture{};
            active_ = recording_ || replay_;
            return "Comparison clip stopped: saving";
        }
        const std::string why = startOf();
        if (!why.empty()) return why;
        if (!picture(original_, gameW_, gameH_)) return "The comparison clip could not start (no memory)";
        const float black[4] = {0, 0, 0, 1};
        ctx_->ClearRenderTargetView(original_.rtv.Get(), black);     // until the next real frame
        compare_ = makeTarget(settings_.compareLayout, settings_);
        if (!compare_) return "The comparison clip could not start (no memory for its copies)";
        compare_->start = now;
        const char* kinds[] = {"comparison", "comparison side by side", "comparison vertical", "comparison reveal"};
        const std::wstring final = freePath(folder(), datedName(kinds[std::clamp(settings_.compareLayout, 0, 3)]));
        if (final.empty()) {
            compare_.reset();
            original_ = Picture{};
            return "The comparison clip could not start (no file name is free in the recordings folder)";
        }
        auto target = compare_;
        const bool game = settings_.recordGameSound;
        Writer* w = writer_.get();
        writer_->shared()->compareBegan = 0;
        writer_->post([w, target, now, game, final] { w->open(kCompare, target, now, game, false, final); });
        comparing_ = true;
        originalReady_ = false;
        compareStart_ = now;
        active_ = true;
        char t[96];
        if (settings_.compareSeconds > 0) std::snprintf(t, sizeof t, "Comparison clip: %d s", settings_.compareSeconds);
        else std::snprintf(t, sizeof t, "Comparison clip: until you stop it");
        return t;
    }
    case Action::SaveReplay: {
        if (!replay_ || !writer_) return available_ ? "Instant replay is off (turn it on in the menu's Recording tab)" : "Recording is not available: " + unavailable_;
        const std::wstring out = freePath(folder(), datedName("replay"));
        if (out.empty()) return "The replay could not be saved (no file name is free in the recordings folder)";
        Writer* w = writer_.get();
        writer_->post([w, out] { w->saveReplay(out); });
        return "Saving the replay";
    }
    case Action::Marker: {
        if (!recording_ || !writer_) return "Markers are set while recording";
        Writer* w = writer_.get();
        writer_->post([w, now] { w->marker(now); });
        const int64_t began = writer_->shared()->recordBegan.load();
        return "Marker at " + markerTime(began && now > began ? double(now - began) / double(kSecond) : 0.0);
    }
    }
    return {};
}

Status Recorder::status() const {
    Status s;
    s.available = available_;
    s.unavailable = unavailable_;
    const int64_t now = now100ns();
    s.recording = recording_;
    // Counted from the first frame in the file, not from the key press.
    const int64_t recordBegan = writer_ ? writer_->shared()->recordBegan.load() : 0, compareBegan = writer_ ? writer_->shared()->compareBegan.load() : 0;
    s.recordingSeconds = recording_ && recordBegan && now > recordBegan ? double(now - recordBegan) / double(kSecond) : 0;
    s.replay = replay_;
    s.comparing = comparing_;
    s.compareSeconds = comparing_ && compareBegan && now > compareBegan ? double(now - compareBegan) / double(kSecond) : 0;
    s.compareLength = settings_.compareSeconds;
    if (main_) s.dropped += main_->dropped.load();
    if (compare_) s.dropped += compare_->dropped.load();
    if (writer_) {
        auto sh = writer_->shared();
        std::lock_guard<std::mutex> lock(sh->mutex);
        s.lastSaved = sh->lastSaved;
        s.note = sh->note;
        s.notes = sh->notes;
        s.replaySeconds = sh->replaySeconds;
    }
    return s;
}

}  // namespace pfn::rec
