// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Encoder.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>

#include "../core/Log.h"

using Microsoft::WRL::ComPtr;

namespace pfn::rec {
namespace {

// The encoder settings Media Foundation takes as ICodecAPI values (codecapi.h's GUIDs, written here so
// nothing else needs linking).
constexpr GUID kRateControlMode = {0x1c0608e9, 0x370c, 0x4710, {0x8a, 0x58, 0xcb, 0x61, 0x81, 0xc4, 0x24, 0x23}};
constexpr GUID kQuality = {0xfcbf57a3, 0x7ea5, 0x4b0c, {0x96, 0x44, 0x69, 0xb4, 0x0c, 0x39, 0xc3, 0x91}};
constexpr GUID kMeanBitRate = {0xf7222374, 0x2144, 0x4815, {0xb5, 0x50, 0xa3, 0x7f, 0x8e, 0x12, 0xee, 0x52}};
constexpr GUID kMaxBitRate = {0x9651eae4, 0x39b9, 0x4ebf, {0x85, 0xef, 0xd7, 0xf4, 0x44, 0xec, 0x74, 0x65}};
constexpr GUID kBFrames = {0x8d390aac, 0xdc5c, 0x4200, {0xb5, 0x7f, 0x81, 0x4d, 0x04, 0xba, 0xba, 0xb2}};   // CODECAPI_AVEncMPVDefaultBPictureCount
constexpr GUID kGopSize = {0x95f31b26, 0x95a4, 0x41aa, {0x93, 0x03, 0x24, 0x6a, 0x7f, 0xc6, 0xee, 0xf1}};   // CODECAPI_AVEncMPVGOPSize (frames)
constexpr GUID kQualityVsSpeed = {0x98332df8, 0x03cd, 0x476b, {0x89, 0xfa, 0x3f, 0x9e, 0x44, 0x2d, 0xec, 0x9f}};   // CODECAPI_AVEncCommonQualityVsSpeed (0 fastest, 100 best)
constexpr UINT32 kConstantBitRate = 0, kPeakConstrainedVbr = 1, kQualityMode = 3;
// mfidl.h's MFTranscodeContainerType_FMPEG4 (Windows 8 and newer; not in every SDK's headers).
constexpr GUID kFragmentedMp4 = {0x9ba876f1, 0x419f, 0x4b77, {0xa1, 0xe0, 0x35, 0x95, 0x9d, 0x9d, 0x40, 0x04}};

struct Mf {
    bool ok = false;
    std::string why;
    HRESULT(WINAPI* startup)(ULONG, DWORD) = nullptr;
    HRESULT(WINAPI* createAttributes)(IMFAttributes**, UINT32) = nullptr;
    HRESULT(WINAPI* createMediaType)(IMFMediaType**) = nullptr;
    HRESULT(WINAPI* createSample)(IMFSample**) = nullptr;
    HRESULT(WINAPI* createMemoryBuffer)(DWORD, IMFMediaBuffer**) = nullptr;
    HRESULT(WINAPI* createSinkWriter)(LPCWSTR, IMFByteStream*, IMFAttributes*, IMFSinkWriter**) = nullptr;
    HRESULT(WINAPI* createSourceReader)(LPCWSTR, IMFAttributes*, IMFSourceReader**) = nullptr;
};

HMODULE system32(const wchar_t* name) { return LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); }

Mf& mf() {
    static Mf m;
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE plat = system32(L"mfplat.dll"), rw = system32(L"mfreadwrite.dll");
        if (!plat || !rw) { m.why = "Windows' Media Foundation is not installed (an \"N\" edition needs the Media Feature Pack)"; return; }
        auto get = [](HMODULE h, const char* n) { return reinterpret_cast<void*>(GetProcAddress(h, n)); };
        m.startup = reinterpret_cast<decltype(m.startup)>(get(plat, "MFStartup"));
        m.createAttributes = reinterpret_cast<decltype(m.createAttributes)>(get(plat, "MFCreateAttributes"));
        m.createMediaType = reinterpret_cast<decltype(m.createMediaType)>(get(plat, "MFCreateMediaType"));
        m.createSample = reinterpret_cast<decltype(m.createSample)>(get(plat, "MFCreateSample"));
        m.createMemoryBuffer = reinterpret_cast<decltype(m.createMemoryBuffer)>(get(plat, "MFCreateMemoryBuffer"));
        m.createSinkWriter = reinterpret_cast<decltype(m.createSinkWriter)>(get(rw, "MFCreateSinkWriterFromURL"));
        m.createSourceReader = reinterpret_cast<decltype(m.createSourceReader)>(get(rw, "MFCreateSourceReaderFromURL"));
        if (!m.startup || !m.createAttributes || !m.createMediaType || !m.createSample || !m.createMemoryBuffer || !m.createSinkWriter || !m.createSourceReader) {
            m.why = "Windows' Media Foundation is missing functions";
            return;
        }
        // Started for the rest of the process (never shut down: other threads may still be closing a file).
        const HRESULT hr = m.startup(MF_VERSION, MFSTARTUP_LITE);
        if (FAILED(hr)) { m.why = "Media Foundation did not start"; return; }
        m.ok = true;
    });
    return m;
}

ComPtr<IMFMediaType> videoType(const GUID& subtype, int w, int h, int fps) {
    ComPtr<IMFMediaType> t;
    if (FAILED(mf().createMediaType(&t))) return nullptr;
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE, subtype);
    t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, UINT32(w), UINT32(h));
    MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, UINT32(fps), 1);
    MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    return t;
}

ComPtr<IMFMediaType> soundType(const GUID& subtype, int kbps = 192) {
    ComPtr<IMFMediaType> t;
    if (FAILED(mf().createMediaType(&t))) return nullptr;
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    t->SetGUID(MF_MT_SUBTYPE, subtype);
    t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
    t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    if (subtype == MFAudioFormat_AAC) {
        // Windows' AAC encoder takes four rates: 96, 128, 160 and 192 kbit/s.
        t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kbps <= 96 ? 12000u : kbps <= 128 ? 16000u : kbps <= 160 ? 20000u : 24000u);
        t->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);
    } else {
        t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 48000 * 4);
    }
    return t;
}

}  // namespace

bool mediaFoundation(std::string& why) {
    Mf& m = mf();
    if (!m.ok) why = m.why;
    return m.ok;
}

Encoder::~Encoder() { close(); }

bool Encoder::open(const std::wstring& path, const Video& vIn, int soundTracks, std::string& why) {
    if (!mediaFoundation(why)) return false;
    Video v = vIn;
    if (v.fragmented) {
        Video f = v;
        f.fragmented = true;
        // Fragmented first; a Windows that refuses it gets a standard MP4.
        for (const bool hevc : {v.hevc, false}) {
            for (const bool hardware : {true, false}) {
                if (hevc && !hardware) continue;
                std::string w;
                if (openWith(path, f, soundTracks, hevc, hardware, w)) return true;
                why = w;
                DeleteFileW(path.c_str());
            }
            if (!v.hevc) break;
        }
        PFN_LOG("recording: fragmented MP4 refused (%s); a standard MP4 instead", why.c_str());
        v.fragmented = false;
    }
    // The graphics card's encoder first, then Windows' own; HEVC only from a graphics card.
    for (const bool hevc : {v.hevc, false}) {
        if (!hevc && v.hevc) PFN_LOG("recording: HEVC could not be encoded here; H.264 instead");
        for (const bool hardware : {true, false}) {
            if (hevc && !hardware) continue;
            std::string w;
            if (openWith(path, v, soundTracks, hevc, hardware, w)) return true;
            why = w;
            DeleteFileW(path.c_str());
        }
        if (!v.hevc) break;
    }
    return false;
}

bool Encoder::openWith(const std::wstring& path, const Video& v, int soundTracks, bool hevc, bool hardware, std::string& why) {
    Mf& m = mf();
    ComPtr<IMFAttributes> a;
    if (FAILED(m.createAttributes(&a, 4))) { why = "attributes"; return false; }
    a->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware ? TRUE : FALSE);
    a->SetGUID(MF_TRANSCODE_CONTAINERTYPE, v.fragmented ? kFragmentedMp4 : MFTranscodeContainerType_MPEG4);
    ComPtr<IMFSinkWriter> w;
    HRESULT hr = m.createSinkWriter(path.c_str(), nullptr, a.Get(), &w);
    if (FAILED(hr)) { why = "the file could not be made (0x" + std::to_string(unsigned(hr)) + ")"; return false; }

    const int fpsTries[] = {std::clamp(v.fps, 1, 240), 60, 30};
    bool videoOk = false;
    for (int fps : fpsTries) {
        if (fps > fpsTries[0]) continue;
        ComPtr<IMFMediaType> out = videoType(hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264, v.width, v.height, fps);
        ComPtr<IMFMediaType> in = videoType(MFVideoFormat_NV12, v.width, v.height, fps);
        if (!out || !in) break;
        out->SetUINT32(MF_MT_AVG_BITRATE, UINT32(std::clamp(v.mbps, 1, 400)) * 1000000u);
        out->SetUINT32(MF_MT_MPEG2_PROFILE, hevc ? 1u /* Main */ : 100u /* High */);
        in->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(v.width));
        DWORD stream = 0;
        if (FAILED(w->AddStream(out.Get(), &stream))) continue;
        ComPtr<IMFAttributes> params;
        m.createAttributes(&params, 8);
        if (v.qualityLevel > 0) {
            params->SetUINT32(kRateControlMode, kQualityMode);
            params->SetUINT32(kQuality, UINT32(std::clamp(v.qualityLevel, 1, 100)));
        } else if (v.constant) {
            params->SetUINT32(kRateControlMode, kConstantBitRate);
            params->SetUINT32(kMeanBitRate, UINT32(v.mbps) * 1000000u);
        } else {
            params->SetUINT32(kRateControlMode, kPeakConstrainedVbr);
            params->SetUINT32(kMeanBitRate, UINT32(v.mbps) * 1000000u);
            params->SetUINT32(kMaxBitRate, UINT32(std::min(v.mbps * 2, 400)) * 1000000u);
        }
        if (v.keyframeSeconds > 0) params->SetUINT32(kGopSize, UINT32(std::clamp(v.keyframeSeconds, 1, 10) * fps));
        if (v.speed >= 0) params->SetUINT32(kQualityVsSpeed, UINT32(std::clamp(v.speed, 0, 100)));
        // No B-frames: frames stay in the order they are shown, which joining files (the replay) needs.
        params->SetUINT32(kBFrames, 0);
        bool tuned = true;
        hr = w->SetInputMediaType(stream, in.Get(), params.Get());
        if (FAILED(hr) && (v.keyframeSeconds > 0 || v.speed >= 0)) {
            // The same without the two finer settings, which not every encoder knows.
            ComPtr<IMFAttributes> plain;
            m.createAttributes(&plain, 6);
            UINT32 value = 0;
            for (const GUID* key : {&kRateControlMode, &kQuality, &kMeanBitRate, &kMaxBitRate, &kBFrames})
                if (SUCCEEDED(params->GetUINT32(*key, &value))) plain->SetUINT32(*key, value);
            hr = w->SetInputMediaType(stream, in.Get(), plain.Get());
            tuned = false;
        }
        if (FAILED(hr)) {
            ComPtr<IMFAttributes> order;
            m.createAttributes(&order, 1);
            order->SetUINT32(kBFrames, 0);
            hr = w->SetInputMediaType(stream, in.Get(), order.Get());
            tuned = false;
        }
        if (FAILED(hr)) hr = w->SetInputMediaType(stream, in.Get(), nullptr);     // an encoder that takes none of those settings
        if (SUCCEEDED(hr)) {
            tuned_ = tuned;
            videoStream_ = stream;
            frameDuration_ = 10000000 / fps;
            videoOk = true;
            break;
        }
        // A stream once added cannot be taken out: start again with a new writer for the next frame rate.
        w.Reset();
        hr = m.createSinkWriter(path.c_str(), nullptr, a.Get(), &w);
        if (FAILED(hr)) break;
    }
    if (!videoOk || !w) { why = std::string(hevc ? "HEVC" : "H.264") + (hardware ? " (graphics card)" : " (Windows)") + " encoder refused the format"; return false; }

    for (int k = 0; k < std::clamp(soundTracks, 0, 2); ++k) {
        ComPtr<IMFMediaType> out = soundType(MFAudioFormat_AAC, v.audioKbps), in = soundType(MFAudioFormat_PCM);
        DWORD stream = 0;
        if (!out || !in || FAILED(w->AddStream(out.Get(), &stream)) || FAILED(w->SetInputMediaType(stream, in.Get(), nullptr))) {
            why = "the AAC sound encoder refused the format";
            return false;
        }
        soundStream_[k] = stream;
    }
    hr = w->BeginWriting();
    if (FAILED(hr)) { why = "writing could not begin (0x" + std::to_string(unsigned(hr)) + ")"; return false; }
    writer_ = w.Detach();
    soundTracks_ = std::clamp(soundTracks, 0, 2);
    width_ = v.width;
    height_ = v.height;
    hevc_ = hevc;
    lastVideo_ = -1;
    frames_ = 0;
    const size_t slash = path.find_last_of(L"\\/");
    // What it was asked for, in words; and whether the encoder took it.
    char asked[160];
    if (v.qualityLevel > 0) std::snprintf(asked, sizeof asked, "constant quality %d", std::clamp(v.qualityLevel, 1, 100));
    else std::snprintf(asked, sizeof asked, "%d Mbit/s%s", v.mbps, v.constant ? " constant" : "");
    std::string more = asked;
    if (v.keyframeSeconds > 0) more += ", a keyframe every " + std::to_string(v.keyframeSeconds) + " s";
    if (v.speed >= 0) more += ", encoder speed " + std::to_string(v.speed);
    if (!tuned_) more += " (asked for; the encoder refused part of it and uses its own)";
    PFN_LOG("recording: %ls, %dx%d %s%s, %s, %d sound tracks", path.c_str() + (slash == std::wstring::npos ? 0 : slash + 1), v.width, v.height, hevc ? "HEVC" : "H.264",
            hardware ? " (graphics card if Windows has one)" : " (Windows' encoder)", more.c_str(), soundTracks_);
    return true;
}

bool Encoder::video(const unsigned char* nv12, int64_t time) {
    if (!writer_) return false;
    Mf& m = mf();
    const DWORD bytes = DWORD(width_) * DWORD(height_) * 3 / 2;
    ComPtr<IMFMediaBuffer> b;
    ComPtr<IMFSample> s;
    if (FAILED(m.createMemoryBuffer(bytes, &b)) || FAILED(m.createSample(&s))) return false;
    BYTE* dst = nullptr;
    if (FAILED(b->Lock(&dst, nullptr, nullptr))) return false;
    std::memcpy(dst, nv12, bytes);
    b->Unlock();
    b->SetCurrentLength(bytes);
    s->AddBuffer(b.Get());
    if (time <= lastVideo_) time = lastVideo_ + 1;       // strictly increasing, as the file needs
    s->SetSampleTime(time);
    s->SetSampleDuration(frameDuration_);
    if (FAILED(writer_->WriteSample(videoStream_, s.Get()))) return false;
    lastVideo_ = time;
    ++frames_;
    return true;
}

bool Encoder::sound(int track, const int16_t* pcm, size_t frames, int64_t time) {
    if (!writer_ || track < 0 || track >= soundTracks_ || frames == 0) return false;
    Mf& m = mf();
    const DWORD bytes = DWORD(frames * 4);
    ComPtr<IMFMediaBuffer> b;
    ComPtr<IMFSample> s;
    if (FAILED(m.createMemoryBuffer(bytes, &b)) || FAILED(m.createSample(&s))) return false;
    BYTE* dst = nullptr;
    if (FAILED(b->Lock(&dst, nullptr, nullptr))) return false;
    std::memcpy(dst, pcm, bytes);
    b->Unlock();
    b->SetCurrentLength(bytes);
    s->AddBuffer(b.Get());
    s->SetSampleTime(time);
    s->SetSampleDuration(int64_t(frames) * 10000000 / 48000);
    return SUCCEEDED(writer_->WriteSample(soundStream_[track], s.Get()));
}

bool Encoder::close() {
    if (!writer_) return true;
    bool ok = frames_ > 0;
    if (ok) {
        const HRESULT hr = writer_->Finalize();
        ok = SUCCEEDED(hr);
        if (!ok) PFN_LOG("recording: the file could not be finished (0x%08lx)", static_cast<unsigned long>(hr));
    }
    writer_->Release();
    writer_ = nullptr;
    return ok;
}

bool Encoder::join(const std::vector<std::wstring>& parts, const std::vector<int64_t>& offsets, const std::wstring& out, std::string& why) {
    if (!mediaFoundation(why)) return false;
    if (parts.empty() || parts.size() != offsets.size()) { why = "nothing to join"; return false; }
    Mf& m = mf();
    ComPtr<IMFSinkWriter> w;
    std::map<DWORD, DWORD> streamOf;      // the parts' stream numbers -> the output's
    size_t streams = 0;
    int64_t written = 0;
    int64_t first = 0;                    // the first part that could be read starts the file (parts before it left out)
    for (size_t p = 0; p < parts.size(); ++p) {
        ComPtr<IMFSourceReader> r;
        if (FAILED(m.createSourceReader(parts[p].c_str(), nullptr, &r))) { PFN_LOG("replay: a piece could not be read; left out"); continue; }
        r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), TRUE);
        size_t count = 0;
        for (DWORD i = 0;; ++i) {
            ComPtr<IMFMediaType> t;
            if (FAILED(r->GetNativeMediaType(i, 0, &t))) break;
            ++count;
        }
        if (!w) {
            ComPtr<IMFAttributes> a;
            m.createAttributes(&a, 1);
            a->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
            if (FAILED(m.createSinkWriter(out.c_str(), nullptr, a.Get(), &w))) { why = "the file could not be created"; return false; }
            for (DWORD i = 0; i < count; ++i) {
                ComPtr<IMFMediaType> t;
                DWORD o = 0;
                if (FAILED(r->GetNativeMediaType(i, 0, &t)) || FAILED(w->AddStream(t.Get(), &o)) || FAILED(w->SetInputMediaType(o, t.Get(), nullptr))) {
                    why = "one of its streams could not be copied";
                    return false;
                }
                streamOf[i] = o;
            }
            streams = count;
            first = offsets[p];
            if (FAILED(w->BeginWriting())) { why = "the file could not be started"; return false; }
        } else if (count != streams) {
            PFN_LOG("replay: a piece has other streams; left out");
            continue;
        }
        for (;;) {
            DWORD index = 0, flags = 0;
            LONGLONG ts = 0;
            ComPtr<IMFSample> s;
            if (FAILED(r->ReadSample(DWORD(MF_SOURCE_READER_ANY_STREAM), 0, &index, &flags, &ts, &s))) break;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                // One stream ended; the others may still have samples.
                bool all = true;
                for (DWORD i = 0; i < streams; ++i) {
                    BOOL sel = FALSE;
                    if (SUCCEEDED(r->GetStreamSelection(i, &sel)) && sel && i != index) all = false;
                }
                r->SetStreamSelection(index, FALSE);
                if (all) break;
                continue;
            }
            if (!s) continue;
            auto it = streamOf.find(index);
            if (it == streamOf.end()) continue;
            s->SetSampleTime(ts + offsets[p] - first);
            // A sample that cannot be written is the end of this file: one with a hole in it is not a copy.
            const HRESULT hr = w->WriteSample(it->second, s.Get());
            if (FAILED(hr)) {
                PFN_LOG("recording: a sample could not be written (0x%08lx)", static_cast<unsigned long>(hr));
                why = "it could not be written (is the disk full?)";
                return false;
            }
            ++written;
        }
    }
    if (!w || written == 0) { why = "nothing could be read from what was written"; return false; }
    const HRESULT hr = w->Finalize();
    if (FAILED(hr)) {
        PFN_LOG("recording: the file could not be finished (0x%08lx)", static_cast<unsigned long>(hr));
        why = "the file could not be finished (is the disk full?)";
        return false;
    }
    return true;
}

bool Encoder::plays(const std::wstring& path, std::string& why) {
    if (!mediaFoundation(why)) return false;
    Mf& m = mf();
    ComPtr<IMFSourceReader> r;
    const HRESULT open = m.createSourceReader(path.c_str(), nullptr, &r);
    if (FAILED(open)) {
        PFN_LOG("recording: a file does not open (0x%08lx)", static_cast<unsigned long>(open));
        why = "Windows cannot open it as a video";
        return false;
    }
    // Its picture's stream.
    DWORD video = 0;
    bool found = false;
    for (DWORD i = 0; i < 16 && !found; ++i) {
        ComPtr<IMFMediaType> t;
        GUID major{};
        if (FAILED(r->GetNativeMediaType(i, 0, &t))) break;
        if (SUCCEEDED(t->GetGUID(MF_MT_MAJOR_TYPE, &major)) && major == MFMediaType_Video) {
            video = i;
            found = true;
        }
    }
    if (!found) { why = "it has no picture"; return false; }
    r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    r->SetStreamSelection(video, TRUE);
    // Its first frame, as it is stored.
    for (int tries = 0; tries < 16; ++tries) {
        DWORD index = 0, flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> s;
        const HRESULT hr = r->ReadSample(video, 0, &index, &flags, &ts, &s);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR)) {
            PFN_LOG("recording: a file's first frame cannot be read (0x%08lx)", static_cast<unsigned long>(hr));
            why = "its first frame cannot be read";
            return false;
        }
        if (s) return true;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    why = "it holds no frame";
    return false;
}

}  // namespace pfn::rec
