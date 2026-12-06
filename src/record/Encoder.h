// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// One video file, written by Windows' Media Foundation: H.264 or HEVC (the graphics card's own encoder
// where Windows offers one, else Windows' software encoder) and AAC sound tracks, in MP4. Media
// Foundation is looked up when first needed and never linked: an "N" edition of Windows without it
// still starts every game, it only cannot record.
#pragma once
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

struct IMFSinkWriter;

namespace pfn::rec {

// Media Foundation, started once for the process; false (with why) where Windows has none.
bool mediaFoundation(std::string& why);

class Encoder {
public:
    struct Video {
        int width = 1920, height = 1080;
        int fps = 60;                 // nominal; frames carry their own times
        int mbps = 30;
        int qualityLevel = 0;         // 0: the bit rate; else constant quality at this level of the encoder's scale (to 100)
        bool constant = false;        // a constant bit rate instead of one that may rise for a moment
        int keyframeSeconds = 0;      // 0: the encoder's own choice
        int speed = -1;               // -1: the encoder's own; 0 fastest to 100 best
        int audioKbps = 192;          // 96, 128, 160 or 192
        bool hevc = false;
        bool fragmented = false;      // fragmented MP4: playable up to the last few seconds even if the game ends abruptly
    };
    ~Encoder();
    // Opens `path` for writing (an existing file is replaced). `soundTracks`: 0, 1 or 2 tracks of
    // 48 kHz stereo 16-bit PCM. HEVC that cannot be made falls back to H.264.
    bool open(const std::wstring& path, const Video& v, int soundTracks, std::string& why);
    // A frame: NV12 (the Y plane, then the UV plane, rows `width` bytes apart), shown at `time` (100 ns
    // from the file's start).
    bool video(const unsigned char* nv12, int64_t time);
    // Sound for track `track`, `frames` frames from `time` (100 ns from the file's start).
    bool sound(int track, const int16_t* pcm, size_t frames, int64_t time);
    // Writes the file's index and closes it. False when the file is not usable.
    bool close();
    bool isOpen() const { return writer_ != nullptr; }
    bool hevc() const { return hevc_; }
    // Whether the encoder took the settings it was asked for (rate control, quality, keyframes, speed). False:
    // it refused them and encodes with its own; the file is good, and the caller says so.
    bool tuned() const { return tuned_; }
    int64_t lastVideoTime() const { return lastVideo_; }
    unsigned framesWritten() const { return frames_; }

    // Joins finished files of the same kind into one, without encoding again (the instant replay; one
    // file alone becomes a standard MP4): each file's samples are moved by `offsets[i]` (100 ns). `out`
    // must be a name nothing has (a file there would be replaced). When it fails, part of `out` may be
    // left behind: the caller takes it away.
    static bool join(const std::vector<std::wstring>& parts, const std::vector<int64_t>& offsets, const std::wstring& out, std::string& why);
    // Whether a finished file opens as a video and its first frame can be read (nothing is decoded).
    static bool plays(const std::wstring& path, std::string& why);

private:
    bool openWith(const std::wstring& path, const Video& v, int soundTracks, bool hevc, bool hardware, std::string& why);
    IMFSinkWriter* writer_ = nullptr;
    DWORD videoStream_ = 0;
    DWORD soundStream_[2] = {};
    int soundTracks_ = 0;
    int width_ = 0, height_ = 0;
    bool hevc_ = false;
    bool tuned_ = true;
    int64_t lastVideo_ = -1;
    unsigned frames_ = 0;
    int64_t frameDuration_ = 166667;
};

}  // namespace pfn::rec
