// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Recording, instant replay and comparison clips, as PushFPS records them, inside the game: the engine
// draws every frame it shows (and, for a comparison clip, the game's own frame) into the recorder's
// targets; a compute pass lays them out at the recording's size as NV12, copied to the processor a few
// frames later; a writer thread encodes them with the game's sound and the microphone into MP4 files
// in Videos\PushFPS Native. Recordings are written as fragmented MP4 (playable even if the game ends
// abruptly) and made a standard MP4 when they stop. The instant replay keeps the last minutes as
// pieces in %LOCALAPPDATA%\PushFPS Native\replay and joins the newest when saved.
//
// The presenter thread calls everything here; the writer thread and a file thread do the rest. The
// engine's device is made multithread-protected the first time anything records, so the writer thread
// may map its copies.
#pragma once
#include <d3d11_4.h>
#include <wrl/client.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "../core/Settings.h"

namespace pfn::rec {

struct Status {
    bool available = true;
    std::string unavailable;      // why not (no Media Foundation)
    bool recording = false;
    double recordingSeconds = 0;
    bool replay = false;
    double replaySeconds = 0;     // how much the replay holds now
    bool comparing = false;
    double compareSeconds = 0;
    int compareLength = 0;        // 0: until stopped
    std::string lastSaved;        // the file name of the last file finished
    std::string note;             // the last thing worth knowing (no game sound, a file that failed)
    unsigned notes = 0;           // how many notes there have been (the same words twice are two)
    unsigned dropped = 0;         // frames left out because the encoder fell behind
};

class Recorder {
public:
    enum class Action { ToggleRecording, SaveReplay, ToggleCompare, Marker };
    static std::unique_ptr<Recorder> create(ID3D11Device* device, ID3D11DeviceContext* ctx);
    ~Recorder();

    // Once a real frame: the settings, the game's and the shown frame rates (for the clips' labels).
    void update(const Settings& s, UINT gameW, UINT gameH, float gameFps, float shownFps);
    // A key or the menu; returns the text to show (a toast), empty for nothing.
    std::string act(Action a);
    // Whether frames are wanted: the engine then draws each frame it shows into madeTarget() and, for a
    // comparison clip, each real frame into originalTarget(), and calls frameShown().
    bool wantsFrames() const { return active_; }
    bool wantsOriginal() const { return comparing_; }
    ID3D11RenderTargetView* madeTarget() const { return made_.rtv.Get(); }
    ID3D11RenderTargetView* originalTarget() const { return original_.rtv.Get(); }
    // `real`: the frame is one of the game's own (drawn into originalTarget() while comparing).
    void frameShown(int64_t time, bool real);
    Status status() const;
    // Test mode: files go to this folder, and the replay's pieces are this long.
    void setTest(const std::wstring& folder, double pieceSeconds, double partSeconds = 0, uint64_t partBytes = 0);

    struct Target;     // one output layout and its copies (Recorder.cpp)
    class Writer;

private:
    Recorder() = default;
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Picture {
        Com<ID3D11Texture2D> tex;
        Com<ID3D11RenderTargetView> rtv;
        Com<ID3D11ShaderResourceView> srv;
        UINT w = 0, h = 0;
    };
    bool picture(Picture& p, UINT w, UINT h);
    std::shared_ptr<Target> makeTarget(int layout, const Settings& s);
    void compose(Target& t, int64_t time);
    void startReplay();
    void stopReplay();
    std::wstring folder() const;
    std::string startOf();

    Com<ID3D11Device> device_;
    Com<ID3D11DeviceContext> ctx_;
    Com<ID3D11ComputeShader> cs_;
    Com<ID3D11Buffer> cb_;
    Com<ID3D11SamplerState> linear_;
    Picture made_, original_;
    Com<ID3D11Texture2D> black_;
    Com<ID3D11ShaderResourceView> blackSrv_;
    std::shared_ptr<Target> main_, compare_;   // main: recording and replay; compare: the comparison clip
    std::unique_ptr<Writer> writer_;
    Settings settings_;
    UINT gameW_ = 0, gameH_ = 0;
    float gameFps_ = 0, shownFps_ = 0;
    bool active_ = false, recording_ = false, comparing_ = false, replay_ = false;
    bool originalReady_ = false;     // a comparison clip starts at its first real frame
    int64_t recordingStart_ = 0, compareStart_ = 0, replayStart_ = 0;
    std::string replayConfig_;
    bool protectedDevice_ = false;
    bool available_ = true;
    std::string unavailable_;
    std::wstring testFolder_;
    std::string testFaults_;         // test mode: what is to go wrong while files are finished
    double pieceSeconds_ = 10.0;
    int64_t replayRetryAt_ = 0;   // the replay is not started again before this (its drive was full)
    double partSeconds_ = 0;      // test mode: a recording in parts of so many seconds,
    uint64_t partBytes_ = 0;      // or of so many bytes
};

}  // namespace pfn::rec
