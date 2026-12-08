// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// What shows the game's frames. PushFPS Native has its own Direct3D 11 device on the game's graphics
// card and its own swapchain on the game's window. The game's frames come to it through three shared
// textures (the game copies each finished frame into a free one); its presenter thread makes the frames
// in between, applies HDR, sharpening and colour, lays the menu over them and shows them, paced.
//
// Shared fences order the two devices: the game signals `ready` after its copy, PushFPS Native waits
// for it on its own GPU queue; PushFPS Native signals `free` when it no longer reads a texture, and the
// game's copy into that texture waits for it on the game's queue.
#pragma once
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../core/Pacing.h"
#include "../core/SessionReport.h"
#include "../core/Settings.h"
#include "../core/SlotOwnership.h"
#include "../enhance/Enhancer.h"
#include "../record/Recorder.h"
#include "FgPipeline.h"
#include "Overlay.h"
#include "PresentPass.h"

namespace pfn {

class TestDump;

class Engine {
public:
    static constexpr int kSlots = 3;
    static constexpr int kMaxGenerated = 4;   // made frames between two real ones (adaptive mode at 4X: up to four)
    struct Init {
        LUID luid{};
        HWND hwnd = nullptr;
        UINT width = 0, height = 0;
        DXGI_FORMAT storage = DXGI_FORMAT_R8G8B8A8_UNORM;    // typed, never sRGB: how the frames are stored
        DXGI_COLOR_SPACE_TYPE colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullscreen{};
        IDXGIOutput* output = nullptr;
        const char* api = "";
        // Direct3D 10 cannot open shared fences: its frames come through textures with a keyed mutex
        // (key 0: the game may write, key 1: PushFPS Native may read), shared by legacy handles.
        bool keyedMutex = false;
        // A library without DXGI's own fullscreen calls (Direct3D 9) asked for fullscreen: it is
        // entered again whenever the game's window comes back to the front after alt-tab.
        bool reenterFullscreen = false;
    };
    static std::unique_ptr<Engine> create(const Init& init, std::string& why);
    ~Engine();

    // Shared objects; the game side opens them again whenever generation() changes (after a resize).
    HANDLE slotHandle(int i) const { return slots_[i].shared; }
    HANDLE readyFenceHandle() const { return readyShared_; }
    HANDLE freeFenceHandle() const { return freeShared_; }
    unsigned generation() const { return generation_; }
    // The game's depth buffer (when the game side found one): each shared texture gets a twin, 32-bit
    // floats, which the game side draws the game's depth into beside the colour. False when they cannot
    // be made (frames then go without depth). The game's thread; changes generation() when it makes them.
    bool enableDepth();
    bool depthEnabled() const { return depthOn_; }
    HANDLE depthHandle(int i) const { return slots_[i].depthShared; }

    // The game's thread. acquire() gives a texture no longer in use (and the `free` value its copy must
    // wait for), or -1 after `timeoutMs`; submit() hands it over with the `ready` value signalled after the copy.
    // Every hand-over goes through src/core/SlotOwnership.h: a step that is not allowed is refused and counted.
    int acquire(DWORD timeoutMs, UINT64& freeValue);
    void giveBack(int slot);
    // Waits (at most `timeoutMs`) until the free fence has reached `value`: the presenter's last reading of
    // that texture is finished. The game side asks this before it queues its own wait on its graphics
    // queue, so a presenter that never finishes can never hold the game's queue up.
    bool waitFree(UINT64 value, DWORD timeoutMs);
    // The texture the game took is still being read and the deadline passed: it is set aside (the presenter
    // gives it back once its reading is done) and this frame is not handed over.
    void busy(int slot, UINT64 freeValue);
    // Nothing is read or shown, and the game's Present answers with status(): PushFPS Native's own graphics
    // device is gone (removed or reset), or the frame textures could not be made for the size the game now
    // has (unusable(): a later resize() that works ends that).
    bool lost() const { return lost_.load() || unusable_.load(); }
    bool unusable() const { return unusable_.load(); }
    // Test mode: whether the failure `kind` was asked for at this count (PUSHFPS_NATIVE_TEST_FAULT), for the
    // game side's own steps.
    bool actOut(const char* kind, int count) { return testFault(kind, count); }
    // What went wrong in this session, counted (the log has the same at the end).
    own::Counters faults();
    UINT64 nextReadyValue() { return ++readyCounter_; }
    // `depth`: the depth twin holds this frame's depth: 1 standard (near 0, far 1), 2 reversed (near 1); 0 none.
    void submit(int slot, UINT64 readyValue, UINT syncInterval, UINT flags, int depth = 0);
    // A frame copied through the processor (OpenGL and Vulkan without sharing between the two
    // libraries): the presenter uploads `pixels` (rows `pitch` bytes apart, the storage format) into
    // the texture before it is used.
    void submitPixels(int slot, std::shared_ptr<std::vector<unsigned char>> pixels, UINT pitch, UINT syncInterval, UINT flags);
    // Waits (at most `timeoutMs`) until the ready fence has reached `value`: the game's copy of that
    // frame, and so everything the game drew before it, is finished.
    bool waitReady(UINT64 value, DWORD timeoutMs);
    // The keyed mutex of a shared texture (Init::keyedMutex), for the game side; null otherwise.
    bool keyedMutex() const { return keyed_; }
    // Direct3D 10 on a card without keyed mutexes: the game side waits for its copy to finish before it
    // hands a frame over, and the engine for its reading before it gives a texture back.
    bool processorSync() const { return cpuSync_; }
    // The game's Direct3D 10 could not open the keyed-mutex textures: plain shared ones from now on (the
    // game's thread, before its first frame). False with why if those cannot be made either.
    bool fallBackToProcessorSync(std::string& why);
    DXGI_FORMAT storage() const { return storage_; }
    HRESULT status() const { return status_.load(); }
    UINT presentCount() const { return presents_.load(); }
    // How many of the game's frames have been handed over and have not reached the screen yet (waiting for
    // the presenter, or being worked on by it): what a game's own count of presents is ahead of the screen by.
    unsigned framesWaiting();

    // The game's thread, with the presenter paused: everything about the swapchain's structure.
    //
    // resize() is all or nothing. When any step of it fails, everything is put back as it was before the
    // call (the old size's textures are made again) and the failure is returned: the game goes on at its old
    // size. `putBack` false is for the libraries whose game has changed size already (Direct3D 9 after a
    // Reset, OpenGL, Vulkan): the old size is of no use to them. Then, and when putting back fails as well,
    // the engine is left unusable(): no frame is taken or shown, the game is told (lost()), and the next
    // resize() that works ends it. DXGI_ERROR_WAS_STILL_DRAWING: the presenter did not stop; nothing changed.
    HRESULT resize(UINT width, UINT height, DXGI_FORMAT storage, bool putBack = true);
    HRESULT setFullscreenState(BOOL fullscreen, IDXGIOutput* target);
    HRESULT getFullscreenState(BOOL* fullscreen, IDXGIOutput** target);
    HRESULT setColorSpace(DXGI_COLOR_SPACE_TYPE cs);
    HRESULT setHdrMetadata(DXGI_HDR_METADATA_TYPE type, UINT size, void* data);
    // Called by the game side at every Present: applies a change of output format (Native HDR on or
    // off) on the game's thread.
    void maintain();
    IDXGISwapChain4* realSwapChain() const { return swap_.Get(); }
    void setLatencySemaphore(HANDLE s) { latencySemaphore_ = s; }
    // One of the game's presents handed no frame over (nothing was free, its copy failed, a texture was
    // still being read, the device is gone). A game that waits for its latency object before every frame
    // is let through as if the frame had been shown: it must never wait for a frame that will not come.
    void notHanded() {
        if (latencySemaphore_) ReleaseSemaphore(latencySemaphore_, 1, nullptr);
    }
    UINT width() const { return width_; }
    UINT height() const { return height_; }

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Slot {
        Com<ID3D11Texture2D> tex;
        Com<ID3D11ShaderResourceView> srv;
        HANDLE shared = nullptr;           // an NT handle (closed with the slot), or a legacy one (never closed)
        Com<IDXGIKeyedMutex> mutex;        // with Init::keyedMutex
        Com<ID3D11Texture2D> depth;        // the depth twin (enableDepth)
        Com<ID3D11ShaderResourceView> depthSrv;
        HANDLE depthShared = nullptr;
        own::Slot own;                     // who may touch it, and who holds its keyed mutex
    };
    struct Frame {
        int slot = -1;
        UINT64 ready = 0;
        UINT sync = 1, flags = 0;
        double time = 0;
        std::shared_ptr<std::vector<unsigned char>> pixels;   // a frame copied through the processor
        UINT pitch = 0;
        int depth = 0;                     // as submit()
        unsigned epoch = 0;                // of the textures it was copied into: a frame from before they were made anew is not read
    };
    Engine() = default;
    bool start(const Init& init, std::string& why);
    bool makeSlots(std::string& why);
    bool makeDepth(std::string& why);
    void dropSlots();
    bool makeSwapChain(const Init& init, std::string& why);
    bool makeBackBufferView();
    bool makeGenerated(int count, std::string& why);
    HRESULT reshape(UINT width, UINT height, DXGI_FORMAT storage, DXGI_COLOR_SPACE_TYPE colorSpace, bool putBack);
    HRESULT applyShape(UINT width, UINT height, DXGI_FORMAT storage, DXGI_COLOR_SPACE_TYPE colorSpace, bool hdr, int failAt);
    DXGI_FORMAT outputFormat(bool hdr) const;
    void applyOutputFormat();
    // Stops the presenter between two frames and empties the queue. False when it did not stop in time
    // (five seconds): the caller then changes nothing and calls resume().
    bool pause();
    void resume();
    void reclaimStuck();           // the presenter: textures a failed hand-over set aside, tried again
    bool takeFrame(const Frame& f);    // the presenter: true when it owns the frame's texture and may read it
    own::Key takeKey(Slot& s, DWORD timeoutMs);      // AcquireSync(1), told apart
    void noteFault(const char* what);                // a line in the log, a few times and then every so often
    bool testFault(const char* kind, int count);     // test mode: a failure asked for at this count
    void presenterMain();
    bool guarded(void (Engine::*loop)(), unsigned long& code);
    void presenterLoop();
    void plainLoop();              // after an exception: every frame shown untouched
    // The menu gives the game its input back and a recording in progress is finished. `forGood`: AI picture
    // enhancement ends for the session too (the presenter failed or the device is gone).
    void stopExtras(bool forGood = true);
    void deviceGone(HRESULT hr);   // the presenter: the graphics device was removed or reset
    void process(const Frame& f, const Settings& s);
    // `original`: the game's own frame when `src` shows it (a comparison clip takes those as its original
    // side); null for a made frame. With AI picture enhancement `src` is the enhanced picture of that frame.
    void show(ID3D11ShaderResourceView* src, const Settings& s, bool overlay, UINT sync, UINT flags, ID3D11ShaderResourceView* original);
    // The picture of the frame in texture `slot` as it is shown and as frames are made from it: the enhanced
    // one when AI picture enhancement made one for it, else the game's own.
    ID3D11ShaderResourceView* picture(int slot) const;
    ID3D11Texture2D* pictureTexture(int slot) const;
    void releaseSlot(int slot);
    bool waitFreeDone();           // processor sync: the engine's reading of a texture has finished (false: not within 2 s)
    void dropQueued(const Frame& f);
    void updateDisplay();
    double now() const;
    void waitUntil(double t);

    Com<ID3D11Device5> device_;
    Com<ID3D11DeviceContext4> ctx_;
    Com<IDXGIFactory2> factory_;
    Com<IDXGISwapChain4> swap_;
    Com<ID3D11RenderTargetView> backRtv_;
    Com<ID3D11Fence> readyFence_, freeFence_;
    HANDLE readyShared_ = nullptr, freeShared_ = nullptr;
    Slot slots_[kSlots];
    Com<ID3D11Texture2D> generated_[kMaxGenerated];
    Com<ID3D11ShaderResourceView> generatedSrv_[kMaxGenerated];
    Com<ID3D11UnorderedAccessView> generatedUav_[kMaxGenerated];
    int generatedCount_ = 0;          // made on demand: only as many as the multiplier needs (memory at 4K)
    FgPipeline fg_;
    PresentPass present_;
    std::unique_ptr<Overlay> overlay_;
    std::unique_ptr<rec::Recorder> recorder_;
    std::unique_ptr<enhance::Enhancer> enhancer_;     // AI picture enhancement; null where it cannot exist (32-bit)
    std::string lastSaved_;
    unsigned recordNotes_ = 0;       // how many of the recorder's notes have been shown
    int realFrames_ = 0;
    std::unique_ptr<TestDump> test_;
    HWND hwnd_ = nullptr;
    HANDLE realWaitable_ = nullptr;
    HANDLE latencySemaphore_ = nullptr;
    HANDLE timer_ = nullptr;
    UINT width_ = 0, height_ = 0;
    DXGI_FORMAT storage_ = DXGI_FORMAT_UNKNOWN;
    DXGI_FORMAT output_ = DXGI_FORMAT_UNKNOWN;
    bool depthOn_ = false;
    bool depthRefused_ = false;
    DXGI_COLOR_SPACE_TYPE gameColorSpace_ = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    DXGI_COLOR_SPACE_TYPE outputColorSpace_ = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    UINT encoding_ = 0;
    bool tearing_ = false;
    bool keyed_ = false;
    bool cpuSync_ = false;         // Direct3D 10 without keyed mutexes: shared frames synchronised on the processor
    bool reenterFullscreen_ = false;
    bool wantFullscreen_ = false;
    double fullscreenTriedAt_ = 0;
    std::atomic<bool> fullscreen_{false};
    std::atomic<bool> hdrWanted_{false};
    bool hdrActive_ = false;
    const char* api_ = "";
    unsigned generation_ = 0;
    unsigned epoch_ = 0;                 // counts every making of the frame textures (makeSlots)
    std::atomic<UINT64> readyCounter_{0};
    UINT64 freeCounter_ = 0;
    std::atomic<HRESULT> status_{S_OK};
    std::atomic<UINT> presents_{0};

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Frame> queue_;
    bool quit_ = false;
    bool pauseWanted_ = false;
    bool paused_ = false;
    bool ended_ = false;                 // the presenter thread has ended (nobody else uses ctx_ then)
    std::thread thread_;
    int held_ = -1;                      // the last real frame, kept as A for the next pair
    double heldTime_ = 0;
    double lastReal_ = 0;            // when the frame before this one came (0: none): two frames close together are a pair for motion
    int heldDepth_ = 0;                  // the held frame's depth (Frame::depth)
    OutputClock clock_;                  // adaptive mode: the moments frames are shown at
    float ratio_ = 0;                    // adaptive mode: frames shown per game frame
    FramePacer pacer_;
    PresentPhase phase_;                 // Even frame timing: how long after its arrival a pair's first frame is shown
    double startedFrom_ = 0;             // when the presenter could begin this frame: its arrival, or when it was free
    double evenLogged_ = 0;              // when Even frame timing's delay was last written to the log
    bool evenLearned_ = false;           // it has learned a delay since it was switched on (said once in the log)
    LARGE_INTEGER freq_{};
    // Display and readout
    bool displayHdr_ = false;
    float displayPeak_ = 0;
    float refreshHz_ = 0;
    double displayCheckedAt_ = -10;
    double fpsWindowStart_ = 0;
    int fpsGameFrames_ = 0, fpsShown_ = 0;
    float gameFps_ = 0, shownFps_ = 0;
    // What this session ran at, for the app's page of the game and "Optimise this game" (SessionReport.h):
    // a sample a second (the presenter), written every half minute and when the presenter ends.
    session_report::Collector session_;
    session_report::Report sessionFacts_;      // the card (read once at the start)
    double sessionWrittenAt_ = 0;
    bool sessionPair_ = false, sessionAdaptive_ = false, sessionHdr_ = false;
    int sessionMultiplier_ = 1;
    std::shared_ptr<std::atomic<bool>> sessionWriting_ = std::make_shared<std::atomic<bool>>(false);
    void sampleSession(double now);
    void writeSession(bool atEnd);
    void writeSessionAtEnd() { writeSession(true); }
    Com<ID3D11Query> tsDisjoint_[4], tsStart_[4], tsEnd_[4];
    Com<ID3D11Query> tsAnalysed_[4], tsMaking_[4];   // the end of the motion analysis, and the start of the frames made after the model
    int tsIndex_ = 0;
    bool tsPending_[4] = {};
    float fgMs_ = 0;
    static constexpr int kFrameTimes = 120;
    float frameTimes_[kFrameTimes] = {};      // ring of the intervals between frames shown
    float frameTimesOrdered_[kFrameTimes] = {};
    int frameTimeNext_ = 0, frameTimeCount_ = 0;
    double lastShown_ = 0;
    std::atomic<bool> failed_{false};
    std::atomic<bool> lost_{false};
    std::atomic<bool> unusable_{false};  // no frame textures for the game's size: waiting for a resize that works
    int resizes_ = 0;                    // the game's thread: resizes asked for (test faults)
    int outputChanges_ = 0;              // the game's thread: changes of the output's format asked for (test faults)
    double hdrTriedAt_ = -10;            // the game's thread: when a change of the output format last failed
    own::Counters counters_;             // under mutex_
    std::atomic<unsigned> faultLines_{0};
    int keyFailuresInARow_ = 0;
    std::atomic<bool> wantProcessorSync_{false};   // the keyed mutex keeps failing: hand frames over on the processor (maintain())
    std::string testFaults_;             // test mode: PUSHFPS_NATIVE_TEST_FAULT, as "ready@12,lost@30"
    int processed_ = 0;                  // real frames the presenter has taken from the queue
    int freeAsked_ = 0;                  // the game's thread: its questions about the free fence (test faults)
    int pauses_ = 0;                     // the game's thread: pauses asked for (test faults)
};

}  // namespace pfn
