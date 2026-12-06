// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "SoundCapture.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <cstdio>

#include "../core/Log.h"

using Microsoft::WRL::ComPtr;

namespace pfn::rec {

int64_t now100ns() {
    static const int64_t freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return int64_t(f.QuadPart);
    }();
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return int64_t(t.QuadPart / freq) * 10000000 + int64_t(t.QuadPart % freq) * 10000000 / freq;
}

namespace {

// The completion of ActivateAudioInterfaceAsync (process loopback is only reached that way).
class Activation final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
public:
    Activation() { done_ = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~Activation() { if (done_) CloseHandle(done_); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) *out = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        else if (riid == __uuidof(IAgileObject)) *out = static_cast<IAgileObject*>(this);
        else { *out = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(++refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const long n = --refs_;
        if (n == 0) delete this;
        return ULONG(n);
    }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT hr = E_FAIL;
        ComPtr<IUnknown> unk;
        if (op && SUCCEEDED(op->GetActivateResult(&hr, &unk)) && SUCCEEDED(hr) && unk) unk.As(&client_);
        result_ = hr;
        SetEvent(done_);
        return S_OK;
    }
    HANDLE done_ = nullptr;
    HRESULT result_ = E_FAIL;
    ComPtr<IAudioClient> client_;

private:
    std::atomic<long> refs_{1};
};

// audioclientactivationparams.h's AUDIOCLIENT_ACTIVATION_PARAMS for process loopback (written here:
// not every SDK has the header): the activation type (1), then the process and the mode (0: the process
// and its children).
struct LoopbackParams {
    DWORD activationType = 1;
    DWORD targetProcessId = 0;
    DWORD mode = 0;
};
static_assert(sizeof(LoopbackParams) == 12, "AUDIOCLIENT_ACTIVATION_PARAMS is 12 bytes");
constexpr const wchar_t* kProcessLoopback = L"VAD\\Process_Loopback";

using ActivateFn = HRESULT(WINAPI*)(LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*, IActivateAudioInterfaceAsyncOperation**);

ComPtr<IAudioClient> gameSoundClient(std::string& why) {
    HMODULE mmdev = LoadLibraryExW(L"mmdevapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto activate = mmdev ? reinterpret_cast<ActivateFn>(GetProcAddress(mmdev, "ActivateAudioInterfaceAsync")) : nullptr;
    if (!activate) { why = "this Windows has no process sound capture"; return nullptr; }
    LoopbackParams params;
    params.targetProcessId = GetCurrentProcessId();
    PROPVARIANT pv{};
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof params;
    pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);
    Activation* handler = new Activation();
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    HRESULT hr = activate(kProcessLoopback, __uuidof(IAudioClient), &pv, handler, &op);
    ComPtr<IAudioClient> client;
    if (SUCCEEDED(hr) && WaitForSingleObject(handler->done_, 5000) == WAIT_OBJECT_0 && SUCCEEDED(handler->result_)) client = handler->client_;
    else why = "Windows did not give the game's sound (Windows 10 version 2004 or newer is needed)";
    handler->Release();
    return client;
}

ComPtr<IAudioClient> microphoneClient(std::string& why) {
    ComPtr<IMMDeviceEnumerator> e;
    ComPtr<IMMDevice> d;
    ComPtr<IAudioClient> client;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e))) || FAILED(e->GetDefaultAudioEndpoint(eCapture, eConsole, &d)) ||
        FAILED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf())))) {
        why = "no microphone";
        return nullptr;
    }
    return client;
}

}  // namespace

SoundCapture::~SoundCapture() { stop(); }

bool SoundCapture::start(Source source, int64_t origin, std::string& why) {
    stop();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        timeline_.start(origin);
    }
    quit_ = false;
    state_ = 0;
    why_.clear();
    if (!ready_) ready_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready_) return false;
    ResetEvent(ready_);
    thread_ = std::thread(&SoundCapture::main, this, source);
    WaitForSingleObject(ready_, 10000);
    if (state_.load() != 1) {
        quit_ = true;
        if (thread_.joinable()) thread_.join();      // the thread only writes members, and is gone after this
        why = why_.empty() ? std::string("the sound did not start in time") : why_;
        return false;
    }
    return true;
}

void SoundCapture::stop() {
    quit_ = true;
    if (thread_.joinable()) thread_.join();
    if (ready_) {
        CloseHandle(ready_);
        ready_ = nullptr;
    }
}

int64_t SoundCapture::take(int64_t until, std::vector<int16_t>& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    return timeline_.take(until, out);
}

void SoundCapture::main(Source source) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        std::string w;
        ComPtr<IAudioClient> client = source == Source::Game ? gameSoundClient(w) : microphoneClient(w);
        WAVEFORMATEX f{};
        f.wFormatTag = WAVE_FORMAT_PCM;
        f.nChannels = 2;
        f.nSamplesPerSec = 48000;
        f.wBitsPerSample = 16;
        f.nBlockAlign = 4;
        f.nAvgBytesPerSec = 48000 * 4;
        HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        ComPtr<IAudioCaptureClient> capture;
        bool started = false;
        if (client && event) {
            const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY |
                                (source == Source::Game ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0);
            HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, &f, nullptr);
            if (SUCCEEDED(hr)) hr = client->SetEventHandle(event);
            if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&capture));
            if (SUCCEEDED(hr)) hr = client->Start();
            started = SUCCEEDED(hr);
            if (!started) {
                char code[16];
                std::snprintf(code, sizeof code, "%08lx", static_cast<unsigned long>(hr));
                w = std::string(unsigned(hr) == 0x88890010u ? "Windows' audio service is not running" : "the sound could not be started") + " (0x" + code + ")";
            }
        }
        if (!started) why_ = w;
        state_ = started ? 1 : 2;
        SetEvent(ready_);
        if (started) {
            PFN_LOG("recording: %s sound captured", source == Source::Game ? "the game's" : "the microphone's");
            while (!quit_.load()) {
                WaitForSingleObject(event, 50);
                UINT32 next = 0;
                while (!quit_.load() && SUCCEEDED(capture->GetNextPacketSize(&next)) && next > 0) {
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD bf = 0;
                    UINT64 pos = 0, qpc = 0;
                    if (FAILED(capture->GetBuffer(&data, &frames, &bf, &pos, &qpc))) break;
                    const int64_t at = qpc ? int64_t(qpc) : now100ns() - int64_t(frames) * 10000000 / 48000;
                    {
                        std::lock_guard<std::mutex> lock(mutex_);
                        timeline_.push(at, (bf & AUDCLNT_BUFFERFLAGS_SILENT) ? nullptr : reinterpret_cast<const int16_t*>(data), frames);
                    }
                    capture->ReleaseBuffer(frames);
                }
            }
            client->Stop();
        }
        if (event) CloseHandle(event);
    }
    if (SUCCEEDED(co)) CoUninitialize();
}

}  // namespace pfn::rec
