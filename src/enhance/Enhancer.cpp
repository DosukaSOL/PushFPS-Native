// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
#include "Enhancer.h"

#include <windows.h>

#include "../core/Log.h"

#if defined(_M_X64) || defined(__x86_64__)

#include <d3d12.h>
#include <dxgi1_6.h>
#include <process.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "../core/Paths.h"
#include "../hooks/Hooks.h"
#include "../proxy/Proxy.h"
#include "NgxRuntime.h"
#include "enh_compose_cs.h"
#include "enh_decode_cs.h"
#include "enh_encode_cs.h"
#include "enh_motion_cs.h"

namespace pfn::enhance {

namespace {

template <class T> using Com = Microsoft::WRL::ComPtr<T>;

constexpr DXGI_FORMAT kPicture = DXGI_FORMAT_R8G8B8A8_UNORM;     // what the model takes and gives
constexpr DWORD kFirstAnswersMs = 4000;      // the first frames after the feature is made (the model warms up)
constexpr DWORD kAnswerMs = 1000;            // every frame after them
constexpr int kOffFramesBeforeRelease = 300;

double seconds() {
    static LARGE_INTEGER frequency = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) / double(frequency.QuadPart);
}

std::wstring environment(const wchar_t* name) {
    wchar_t buf[1024];
    const DWORD n = GetEnvironmentVariableW(name, buf, 1024);
    return n > 0 && n < 1024 ? std::wstring(buf, n) : std::wstring();
}

D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    return b;
}

}  // namespace

// What the presenter asks of the worker.
struct Job {
    enum class Kind { Configure, Frame, Release, Quit };
    Kind kind = Kind::Quit;
    unsigned config = 0;
    HANDLE proxyShared = nullptr, neuralShared = nullptr;      // Configure: the two shared pictures (the worker closes the handles)
    HANDLE motionShared = nullptr;      //            and the shared motion
    unsigned w = 0, h = 0;
    int modelChoice = 0;
    UINT64 value = 0;                   // Frame: the value of the two fences
    float tone = 1, structure = 1;
    bool reset = false;
};

// Everything the worker thread uses. Held by the thread itself as well as by the Enhancer: if a call into
// NVIDIA's code never returns, the Enhancer lets go of the thread and this stays alive under it.
struct Worker {
    // Both threads.
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Job> jobs;
    std::atomic<unsigned> ready{0};             // the configuration the model is ready for (0: none)
    std::atomic<bool> failed{false};
    std::atomic<int> why{int(Why::Starting)};
    std::atomic<int> runtime{int(Runtime::None)};
    HANDLE wake = nullptr;                      // copies of the Enhancer's handles, this block's own
    HANDLE givenShared = nullptr, answeredShared = nullptr;
    LUID luid{};

    // The worker thread only.
    static constexpr int kLists = 4;            // setting up, the picture in, the model, the answer out
    RuntimeFiles files;
    NgxRuntime ngx;
    Com<ID3D12Device> device;
    Com<ID3D12CommandQueue> queue;
    Com<ID3D12CommandAllocator> allocator[kLists];
    Com<ID3D12GraphicsCommandList> list[kLists];
    Com<ID3D12Fence> given, answered, idle;
    Com<ID3D12DescriptorHeap> targets;
    Com<ID3D12Resource> proxyShared12, neuralShared12, motionShared12, proxy12, neural12, motion12, depth12;
    // The model's own time on the graphics card: two readings of the card's clock around it, read a frame later.
    Com<ID3D12QueryHeap> clock;
    Com<ID3D12Resource> clockRead;
    UINT64 clockHz = 0;
    bool clockPending = false;
    std::atomic<float> modelMs{0};
    HANDLE idleEvent = nullptr;
    UINT64 idleValue = 0;
    unsigned config = 0, w = 0, h = 0;
    bool started = false;

    ~Worker() {
        for (const Job& j : jobs) closeHandles(j);
        if (wake) CloseHandle(wake);
        if (givenShared) CloseHandle(givenShared);
        if (answeredShared) CloseHandle(answeredShared);
        if (idleEvent) CloseHandle(idleEvent);
    }
    static void closeHandles(const Job& j) {
        if (j.proxyShared) CloseHandle(j.proxyShared);
        if (j.neuralShared) CloseHandle(j.neuralShared);
        if (j.motionShared) CloseHandle(j.motionShared);
    }
    void post(const Job& j) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            jobs.push_back(j);
        }
        cv.notify_all();
    }
    bool fail(Why reason, const std::string& detail) {
        PFN_LOG("AI picture enhancement: %s", detail.c_str());
        log::flush();
        why.store(int(reason));
        failed.store(true);
        if (wake) SetEvent(wake);
        return false;
    }
    // Everything queued on the model's queue has finished (false: not within `ms`).
    bool waitIdle(DWORD ms) {
        if (!queue || !idle) return true;
        const UINT64 v = ++idleValue;
        if (FAILED(queue->Signal(idle.Get(), v))) return false;
        if (idle->GetCompletedValue() >= v) return true;
        return SUCCEEDED(idle->SetEventOnCompletion(v, idleEvent)) && WaitForSingleObject(idleEvent, ms) == WAIT_OBJECT_0;
    }
    bool open(int k) { return SUCCEEDED(allocator[k]->Reset()) && SUCCEEDED(list[k]->Reset(allocator[k].Get(), nullptr)); }
    bool execute(int k) {
        if (FAILED(list[k]->Close())) return false;
        ID3D12CommandList* lists[] = {list[k].Get()};
        queue->ExecuteCommandLists(1, lists);
        return true;
    }
    bool texture(Com<ID3D12Resource>& out, unsigned width, unsigned height, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = width;
        d.Height = height;
        d.DepthOrArraySize = 1;
        d.MipLevels = 1;
        d.Format = format;
        d.SampleDesc.Count = 1;
        d.Flags = flags;
        const FLOAT zero[4] = {};
        D3D12_CLEAR_VALUE clear{};
        clear.Format = format;
        memcpy(clear.Color, zero, sizeof zero);
        return SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, state, (flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ? &clear : nullptr,
                                                         IID_PPV_ARGS(&out)));
    }

    bool start();
    void configure(const Job& j);
    void frame(const Job& j);
    void release();
    void shutdown();
    void loop();
};

bool Worker::start() {
    if (started) return true;
    HMODULE sys = proxy::systemDxgi();
    const auto createFactory2 = sys ? reinterpret_cast<HRESULT(WINAPI*)(UINT, REFIID, void**)>(GetProcAddress(sys, "CreateDXGIFactory2")) : nullptr;
    Com<IDXGIFactory4> factory;
    Com<IDXGIAdapter1> adapter;
    if (!createFactory2 || FAILED(createFactory2(0, IID_PPV_ARGS(&factory))) || FAILED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter))))
        return fail(Why::StartFailed, "the game's graphics card was not found");
    DXGI_ADAPTER_DESC1 card{};
    adapter->GetDesc1(&card);
    std::string detail;
    const Why found = findFiles(card.VendorId, card.Description, files, detail);
    runtime.store(int(files.kind));
    if (found != Why::Ok) return fail(found, detail);
    PFN_LOG("AI picture enhancement: %s; using %s", detail.c_str(), files.kind == Runtime::Original ? "NVIDIA's original" : "the cross-generation copy");

    // Direct3D 12 from Windows' own folder, by its full path (a file of that name beside the game is another mod's).
    wchar_t system[MAX_PATH];
    const UINT n = GetSystemDirectoryW(system, MAX_PATH);
    HMODULE d3d12 = n && n < MAX_PATH ? LoadLibraryExW((std::wstring(system, n) + L"\\d3d12.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) : nullptr;
    const auto createDevice =
        d3d12 ? reinterpret_cast<HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**)>(GetProcAddress(d3d12, "D3D12CreateDevice")) : nullptr;
    // The device the driver's core is already started for in this game, if there is one (the picture was
    // set up anew); else a new one.
    device = NgxRuntime::keptDevice(luid);
    if (!device) {
        hooks::Internal guard;
        if (!createDevice || FAILED(createDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
            return fail(Why::StartFailed, "no Direct3D 12 device on the game's graphics card");
    }
    // Ahead of the game's own queues on the graphics card (a priority among the queues of this process): the
    // presenter waits for the model's answer, and the game's next frames are already in line when it asks.
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
    if (FAILED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) {
        qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        if (FAILED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) return fail(Why::StartFailed, "no Direct3D 12 queue");
        PFN_LOG("AI picture enhancement: its queue could not be put ahead of the game's; it waits its turn");
    }
    queue->SetName(L"PushFPS Native AI picture enhancement");
    {
        // The card's clock, for the model's own time (missing: that time is simply not known).
        D3D12_QUERY_HEAP_DESC ch{};
        ch.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        ch.Count = 2;
        D3D12_HEAP_PROPERTIES rh{};
        rh.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = 2 * sizeof(UINT64);
        rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
        rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(queue->GetTimestampFrequency(&clockHz)) || clockHz == 0 || FAILED(device->CreateQueryHeap(&ch, IID_PPV_ARGS(&clock))) ||
            FAILED(device->CreateCommittedResource(&rh, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&clockRead)))) {
            clock.Reset();
            clockRead.Reset();
        }
    }
    for (int k = 0; k < kLists; ++k) {
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator[k]))) ||
            FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator[k].Get(), nullptr, IID_PPV_ARGS(&list[k]))))
            return fail(Why::StartFailed, "no Direct3D 12 command list");
        list[k]->Close();
    }
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 2;
    idleEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!idleEvent || FAILED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&targets))) || FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&idle))) ||
        FAILED(device->OpenSharedHandle(givenShared, IID_PPV_ARGS(&given))) || FAILED(device->OpenSharedHandle(answeredShared, IID_PPV_ARGS(&answered))))
        return fail(Why::StartFailed, "the fences shared with Direct3D 11 could not be opened on Direct3D 12");
    std::string why;
    if (!ngx.start(device.Get(), files, why)) return fail(Why::StartFailed, why);
    started = true;
    return true;
}

void Worker::configure(const Job& j) {
    // The handles are this job's own: closed whatever happens below.
    struct Close {
        const Job& job;
        ~Close() { Worker::closeHandles(job); }
    } close{j};
    ready.store(0);
    if (!start()) return;
    if (!waitIdle(5000)) {
        fail(Why::Stopped, "the model's queue did not finish within 5 s");
        return;
    }
    ngx.releaseFeature();
    proxyShared12.Reset();
    neuralShared12.Reset();
    motionShared12.Reset();
    proxy12.Reset();
    neural12.Reset();
    motion12.Reset();
    depth12.Reset();
    clockPending = false;
    if (FAILED(device->OpenSharedHandle(j.proxyShared, IID_PPV_ARGS(&proxyShared12))) || FAILED(device->OpenSharedHandle(j.neuralShared, IID_PPV_ARGS(&neuralShared12))) ||
        FAILED(device->OpenSharedHandle(j.motionShared, IID_PPV_ARGS(&motionShared12)))) {
        fail(Why::StartFailed, "the pictures shared with Direct3D 11 could not be opened on Direct3D 12");
        return;
    }
    // The model's own input and output, and the motion and depth it is given. The motion comes with every
    // frame (zero where there is none); a finished frame has no depth, so that is zero (cleared here once).
    if (!texture(proxy12, j.w, j.h, kPicture, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) ||
        !texture(neural12, j.w, j.h, kPicture, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS) ||
        !texture(motion12, j.w, j.h, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RENDER_TARGET) ||
        !texture(depth12, j.w, j.h, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RENDER_TARGET)) {
        fail(Why::StartFailed, "the model's textures could not be made (not enough memory on the graphics card?)");
        return;
    }
    proxy12->SetName(L"PushFPS Native: the picture given to the model");
    neural12->SetName(L"PushFPS Native: the model's answer");
    if (!open(0)) {
        fail(Why::StartFailed, "a Direct3D 12 command list could not be started");
        return;
    }
    {
        const UINT step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_CPU_DESCRIPTOR_HANDLE at = targets->GetCPUDescriptorHandleForHeapStart();
        const FLOAT zero[4] = {};
        ID3D12Resource* cleared[] = {motion12.Get(), depth12.Get()};
        for (ID3D12Resource* r : cleared) {
            device->CreateRenderTargetView(r, nullptr, at);
            list[0]->ClearRenderTargetView(at, zero, 0, nullptr);
            at.ptr += step;
        }
        D3D12_RESOURCE_BARRIER b[] = {transition(motion12.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                                      transition(depth12.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
        list[0]->ResourceBarrier(2, b);
    }
    if (!execute(0)) {
        fail(Why::StartFailed, "a Direct3D 12 command list could not be closed");
        return;
    }
    // The feature, in a list of its own.
    const int preset = renderPreset(files.kind, j.modelChoice);
    std::string why;
    if (!open(2)) {
        fail(Why::StartFailed, "a Direct3D 12 command list could not be started");
        return;
    }
    const double t0 = seconds();
    const bool made = ngx.create(list[2].Get(), j.w, j.h, preset, why);
    if (!execute(2) || !made) {
        fail(Why::StartFailed, made ? "a Direct3D 12 command list could not be closed" : why);
        return;
    }
    if (!waitIdle(60000)) {
        fail(Why::StartFailed, "making the feature did not finish within 60 s");
        return;
    }
    if (FAILED(device->GetDeviceRemovedReason())) {
        fail(Why::StartFailed, "the Direct3D 12 device was lost while the feature was made");
        return;
    }
    config = j.config;
    w = j.w;
    h = j.h;
    PFN_LOG("AI picture enhancement: ready for pictures of %ux%u (%.1f s)", w, h, seconds() - t0);
    ready.store(j.config);
}

void Worker::frame(const Job& j) {
    if (!ngx.running() || j.config != config) {     // never expected: the presenter asks only for what is ready
        fail(Why::Stopped, "a frame was asked for before the model was ready for it");
        return;
    }
    // The picture in: from the texture shared with Direct3D 11 into the model's own, once Direct3D 11 has
    // finished writing it.
    if (!open(1)) {
        fail(Why::Stopped, "a Direct3D 12 command list could not be started");
        return;
    }
    {
        D3D12_RESOURCE_BARRIER b[] = {transition(proxyShared12.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE),
                                      transition(proxy12.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST)};
        list[1]->ResourceBarrier(2, b);
        list[1]->CopyResource(proxy12.Get(), proxyShared12.Get());
        std::swap(b[0].Transition.StateBefore, b[0].Transition.StateAfter);
        std::swap(b[1].Transition.StateBefore, b[1].Transition.StateAfter);
        list[1]->ResourceBarrier(2, b);
        // The motion in, the same way.
        D3D12_RESOURCE_BARRIER m[] = {transition(motionShared12.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE),
                                      transition(motion12.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST)};
        list[1]->ResourceBarrier(2, m);
        list[1]->CopyResource(motion12.Get(), motionShared12.Get());
        std::swap(m[0].Transition.StateBefore, m[0].Transition.StateAfter);
        std::swap(m[1].Transition.StateBefore, m[1].Transition.StateAfter);
        list[1]->ResourceBarrier(2, m);
        // The card's clock as the model's work begins (read again as the answer is copied out).
        if (clock) list[1]->EndQuery(clock.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
    }
    // The frame before has been answered (the presenter waited for it): its two readings of the card's clock
    // are there to be read.
    if (clockPending && clockRead) {
        const D3D12_RANGE whole{0, 2 * sizeof(UINT64)}, none{0, 0};
        void* at = nullptr;
        if (SUCCEEDED(clockRead->Map(0, &whole, &at)) && at) {
            UINT64 t[2];
            memcpy(t, at, sizeof t);
            clockRead->Unmap(0, &none);
            if (t[1] > t[0] && clockHz) {
                const float ms = float(double(t[1] - t[0]) * 1000.0 / double(clockHz));
                const float was = modelMs.load();
                modelMs.store(was > 0 ? was * 0.9f + ms * 0.1f : ms);
            }
        }
        clockPending = false;
    }
    queue->Wait(given.Get(), j.value);
    if (!execute(1)) {
        fail(Why::Stopped, "a Direct3D 12 command list could not be closed");
        return;
    }
    // The model, in a list that holds nothing else.
    if (!open(2)) {
        fail(Why::Stopped, "a Direct3D 12 command list could not be started");
        return;
    }
    NgxRuntime::Frame f;
    f.color = proxy12.Get();
    f.output = neural12.Get();
    f.motion = motion12.Get();
    f.depth = depth12.Get();
    f.w = w;
    f.h = h;
    f.reset = j.reset;
    f.tone = j.tone;
    f.structure = j.structure;
    std::string why;
    const bool evaluated = ngx.evaluate(list[2].Get(), f, why);
    if (!evaluated) {
        list[2]->Close();           // what was recorded is not run
        fail(Why::Stopped, why);
        return;
    }
    if (!execute(2)) {
        fail(Why::Stopped, "a Direct3D 12 command list could not be closed");
        return;
    }
    // The answer out, and the word that it is there.
    if (!open(3)) {
        fail(Why::Stopped, "a Direct3D 12 command list could not be started");
        return;
    }
    {
        if (clock) list[3]->EndQuery(clock.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
        D3D12_RESOURCE_BARRIER b[] = {transition(neural12.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE),
                                      transition(neuralShared12.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST)};
        list[3]->ResourceBarrier(2, b);
        list[3]->CopyResource(neuralShared12.Get(), neural12.Get());
        std::swap(b[0].Transition.StateBefore, b[0].Transition.StateAfter);
        std::swap(b[1].Transition.StateBefore, b[1].Transition.StateAfter);
        list[3]->ResourceBarrier(2, b);
        if (clock && clockRead) {
            list[3]->ResolveQueryData(clock.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, clockRead.Get(), 0);
            clockPending = true;
        }
    }
    if (!execute(3)) {
        fail(Why::Stopped, "a Direct3D 12 command list could not be closed");
        return;
    }
    queue->Signal(answered.Get(), j.value);
    if (FAILED(device->GetDeviceRemovedReason())) fail(Why::Stopped, "the Direct3D 12 device was lost");
}

void Worker::release() {
    ready.store(0);
    config = 0;
    if (!started) return;
    waitIdle(5000);
    ngx.releaseFeature();
    proxyShared12.Reset();
    neuralShared12.Reset();
    motionShared12.Reset();
    clockPending = false;
    proxy12.Reset();
    neural12.Reset();
    motion12.Reset();
    depth12.Reset();
}

void Worker::shutdown() {
    ready.store(0);
    if (queue) waitIdle(3000);
    ngx.stop();
    proxyShared12.Reset();
    neuralShared12.Reset();
    motionShared12.Reset();
    clock.Reset();
    clockRead.Reset();
    proxy12.Reset();
    neural12.Reset();
    motion12.Reset();
    depth12.Reset();
    for (int k = 0; k < kLists; ++k) {
        list[k].Reset();
        allocator[k].Reset();
    }
    targets.Reset();
    given.Reset();
    answered.Reset();
    idle.Reset();
    queue.Reset();
    device.Reset();
}

void Worker::loop() {
    for (;;) {
        Job j;
        bool overtaken = false;
        {
            std::unique_lock<std::mutex> lock(mutex);
            cv.wait(lock, [&] { return !jobs.empty(); });
            j = jobs.front();
            jobs.pop_front();
            // A size that has already been replaced by another (a window being dragged larger) is not set up
            // at all: the feature is made for the newest one only.
            if (j.kind == Job::Kind::Configure)
                for (const Job& later : jobs) overtaken = overtaken || later.kind != Job::Kind::Frame;
        }
        if (j.kind == Job::Kind::Quit) return;
        if (failed.load() || overtaken) {       // after a failure nothing more is asked of NVIDIA's files
            closeHandles(j);
            continue;
        }
        if (j.kind == Job::Kind::Configure) configure(j);
        else if (j.kind == Job::Kind::Frame) frame(j);
        else if (j.kind == Job::Kind::Release) release();
    }
}

namespace {

// A fault on the worker thread outside the guarded calls (a graphics driver's own code, say) ends the
// feature, not the game. No object that needs destroying may live in a function with __try.
bool guardedLoop(Worker* w, unsigned long& code) {
    code = 0;
#if defined(_MSC_VER)
    __try {
        w->loop();
        return true;
    } __except (code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    w->loop();
    return true;
#endif
}

unsigned __stdcall workerMain(void* parameter) {
    auto* handed = static_cast<std::shared_ptr<Worker>*>(parameter);
    const std::shared_ptr<Worker> w = *handed;
    delete handed;
    using SetDescriptionFn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    if (const auto setDescription = reinterpret_cast<SetDescriptionFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")))
        setDescription(GetCurrentThread(), L"PushFPS Native AI picture enhancement");
    unsigned long code = 0;
    if (!guardedLoop(w.get(), code)) {
        char text[96];
        std::snprintf(text, sizeof text, "stopped by exception 0x%08lx on its own thread", code);
        w->fail(Why::Stopped, text);
    }
    w->shutdown();
    return 0;
}

// Written whole or not at all (test mode).
void writeFile(const std::wstring& path, const void* data, size_t bytes) {
    const std::wstring part = path + L".part";
    HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    const bool ok = WriteFile(f, data, DWORD(bytes), &written, nullptr) && written == bytes;
    CloseHandle(f);
    if (!ok || !MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(part.c_str());
}

}  // namespace

std::unique_ptr<Enhancer> Enhancer::create(ID3D11Device5* device, ID3D11DeviceContext4* ctx, const LUID& luid, const std::wstring& testFolder) {
    auto e = std::unique_ptr<Enhancer>(new Enhancer());
    e->device_ = device;
    e->ctx_ = ctx;
    e->luid_ = luid;
    e->testFolder_ = testFolder;
    std::string why;
    if (!e->init(why)) {
        PFN_LOG("AI picture enhancement is unavailable: %s", why.c_str());
        return nullptr;
    }
    return e;
}

bool Enhancer::init(std::string& why) {
    if (FAILED(device_->CreateComputeShader(g_enh_encode, sizeof g_enh_encode, nullptr, &encode_)) ||
        FAILED(device_->CreateComputeShader(g_enh_decode, sizeof g_enh_decode, nullptr, &decode_)) ||
        FAILED(device_->CreateComputeShader(g_enh_compose, sizeof g_enh_compose, nullptr, &compose_)) ||
        FAILED(device_->CreateComputeShader(g_enh_motion, sizeof g_enh_motion, nullptr, &motionCs_))) {
        why = "its shaders could not be made";
        return false;
    }
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = 64;
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&cb, nullptr, &cb_))) {
        why = "a constant buffer";
        return false;
    }
    if (FAILED(device_->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&given_))) || FAILED(device_->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&answered_))) ||
        FAILED(given_->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &givenShared_)) ||
        FAILED(answered_->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &answeredShared_))) {
        why = "shared fences";
        return false;
    }
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake_) {
        why = "an event";
        return false;
    }
    return true;
}

Enhancer::~Enhancer() {
    if (worker_) {
        Job quit;
        quit.kind = Job::Kind::Quit;
        worker_->post(quit);
        // The worker lets go of NVIDIA's files in order. If it is inside a call that never returns, the game
        // is not kept from closing: the thread is left to itself with everything it uses.
        if (thread_ && WaitForSingleObject(thread_, 5000) != WAIT_OBJECT_0) {
            PFN_LOG("AI picture enhancement: its thread did not end within 5 s and is left behind");
            log::flush();
        }
    }
    if (thread_) CloseHandle(thread_);
    if (givenShared_) CloseHandle(givenShared_);
    if (answeredShared_) CloseHandle(answeredShared_);
    if (wake_) CloseHandle(wake_);
}

bool Enhancer::make(Tex& t, unsigned w, unsigned h, DXGI_FORMAT format, bool shared) {
    t = Tex{};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    // Shared with Direct3D 12 the way the engine's frame textures are (the combination every card shares).
    d.BindFlags = shared ? D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET : D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    d.MiscFlags = shared ? D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE : 0;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &t.tex)) || FAILED(device_->CreateShaderResourceView(t.tex.Get(), nullptr, &t.srv))) return false;
    return shared || SUCCEEDED(device_->CreateUnorderedAccessView(t.tex.Get(), nullptr, &t.uav));
}

bool Enhancer::configure(unsigned width, unsigned height, Size model, int modelChoice) {
    for (bool& v : valid_) v = false;
    width_ = height_ = 0;
    model_ = Size{};
    if (!make(proxy_, model.w, model.h, kPicture, false) || !make(low_, model.w, model.h, DXGI_FORMAT_R16G16B16A16_FLOAT, false) ||
        !make(change_, model.w, model.h, DXGI_FORMAT_R16G16B16A16_FLOAT, false) || !make(proxyShared_, model.w, model.h, kPicture, true) ||
        !make(neuralShared_, model.w, model.h, kPicture, true) || !make(motion_, model.w, model.h, DXGI_FORMAT_R16G16_FLOAT, false) ||
        !make(motionShared_, model.w, model.h, DXGI_FORMAT_R16G16_FLOAT, true)) {
        PFN_LOG("AI picture enhancement: its textures could not be made");
        return false;
    }
    for (Tex& t : enhanced_) {
        if (!make(t, width, height, kPicture, false)) {
            PFN_LOG("AI picture enhancement: the enhanced frames' textures could not be made");
            return false;
        }
    }
    Job j;
    j.kind = Job::Kind::Configure;
    Com<IDXGIResource1> a, b, c;
    if (FAILED(proxyShared_.tex.As(&a)) || FAILED(neuralShared_.tex.As(&b)) || FAILED(motionShared_.tex.As(&c)) ||
        FAILED(a->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &j.proxyShared)) ||
        FAILED(b->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &j.neuralShared)) ||
        FAILED(c->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &j.motionShared))) {
        Worker::closeHandles(j);
        PFN_LOG("AI picture enhancement: its textures could not be shared");
        return false;
    }
    if (!worker_) {
        auto w = std::make_shared<Worker>();
        w->luid = luid_;
        const HANDLE self = GetCurrentProcess();
        if (!DuplicateHandle(self, wake_, self, &w->wake, 0, FALSE, DUPLICATE_SAME_ACCESS) ||
            !DuplicateHandle(self, givenShared_, self, &w->givenShared, 0, FALSE, DUPLICATE_SAME_ACCESS) ||
            !DuplicateHandle(self, answeredShared_, self, &w->answeredShared, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            Worker::closeHandles(j);
            return false;
        }
        auto* handed = new std::shared_ptr<Worker>(w);
        thread_ = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &workerMain, handed, 0, nullptr));
        if (!thread_) {
            delete handed;
            Worker::closeHandles(j);
            return false;
        }
        worker_ = w;
    }
    j.config = ++config_;
    j.w = model.w;
    j.h = model.h;
    j.modelChoice = modelChoice;
    worker_->post(j);
    width_ = width;
    height_ = height;
    model_ = model;
    modelChoice_ = modelChoice;
    framesSinceConfigure_ = 0;
    return true;
}

void Enhancer::release() {
    for (bool& v : valid_) v = false;
    for (Tex& t : enhanced_) t = Tex{};
    proxy_ = low_ = change_ = motion_ = proxyShared_ = neuralShared_ = motionShared_ = Tex{};
    width_ = height_ = 0;
    model_ = Size{};
    modelChoice_ = -1;
    if (worker_) {
        Job j;
        j.kind = Job::Kind::Release;
        worker_->post(j);
    }
}

// While the model runs, the engine's own work goes ahead of the game's on the graphics card (a priority
// among this program's own contexts, not over other programs). Each frame waits for three short pieces of
// work, on two devices, and each would otherwise take its turn behind what the game has already queued.
// Only while the model runs: with it off, everything is scheduled as it always was.
void Enhancer::priority(bool raised) {
    if (raised == raised_) return;
    raised_ = raised;
    Com<IDXGIDevice> dxgi;
    const HRESULT hr = SUCCEEDED(device_.As(&dxgi)) ? dxgi->SetGPUThreadPriority(raised ? 7 : 0) : E_NOINTERFACE;
    if (FAILED(hr)) PFN_LOG("AI picture enhancement: the engine's place in line on the graphics card could not be changed (0x%08lx)", static_cast<unsigned long>(hr));
}

void Enhancer::fail(Why why) {
    priority(false);
    stopped_ = true;
    status_.why = why;
    status_.ms = 0;
    for (bool& v : valid_) v = false;
    // The frames' textures go; the worker is told to end (it lets go of the model in its own time).
    for (Tex& t : enhanced_) t = Tex{};
    proxy_ = low_ = change_ = motion_ = proxyShared_ = neuralShared_ = motionShared_ = Tex{};
    if (worker_) {
        Job quit;
        quit.kind = Job::Kind::Quit;
        worker_->post(quit);
    }
}

void Enhancer::stop() {
    if (stopped_) return;
    PFN_LOG("AI picture enhancement: off for the rest of this session");
    fail(Why::Stopped);
}

void Enhancer::forget() {
    for (bool& v : valid_) v = false;
}

void Enhancer::constants(const void* data, unsigned bytes) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx_->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memset(m.pData, 0, 64);
        memcpy(m.pData, data, bytes);
        ctx_->Unmap(cb_.Get(), 0);
    }
}

void Enhancer::run(ID3D11ComputeShader* cs, ID3D11ShaderResourceView* const* srvs, unsigned srvCount, ID3D11UnorderedAccessView* const* uavs, unsigned uavCount,
                   unsigned w, unsigned h) {
    ID3D11Buffer* cb = cb_.Get();
    ctx_->CSSetShader(cs, nullptr, 0);
    ctx_->CSSetConstantBuffers(0, 1, &cb);
    ctx_->CSSetShaderResources(0, srvCount, srvs);
    ctx_->CSSetUnorderedAccessViews(0, uavCount, uavs, nullptr);
    ctx_->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
    ID3D11ShaderResourceView* noSrv[4] = {};
    ID3D11UnorderedAccessView* noUav[2] = {};
    ctx_->CSSetShaderResources(0, srvCount, noSrv);
    ctx_->CSSetUnorderedAccessViews(0, uavCount, noUav, nullptr);
}

bool Enhancer::wants(const Settings& s, unsigned width, unsigned height, unsigned encoding) const {
    return !stopped_ && s.enabled && s.enhance && encoding == 0 && sizeSuits(width, height) && !(worker_ && worker_->failed.load());
}

ID3D11ShaderResourceView* Enhancer::frame(int slot, ID3D11ShaderResourceView* source, unsigned width, unsigned height, unsigned encoding, const Settings& s,
                                          const Motion& motion) {
    if (slot < 0 || slot >= kSlots || !source) return nullptr;
    valid_[slot] = false;
    if (stopped_) return nullptr;
    const auto off = [&](Why why) -> ID3D11ShaderResourceView* {
        status_.why = why;
        status_.ms = 0;
        priority(false);
        // Off for a while: the model's memory on the graphics card is given back.
        if (width_ && ++framesOff_ >= kOffFramesBeforeRelease) release();
        return nullptr;
    };
    if (!s.enabled || !s.enhance) return off(Why::Off);
    if (encoding != 0) return off(Why::GameHdr);
    if (!sizeSuits(width, height)) return off(Why::TooSmall);
    framesOff_ = 0;
    if (worker_ && worker_->failed.load()) {
        fail(Why(worker_->why.load()));
        return nullptr;
    }
    unsigned cap = linesFor(s.enhanceSize);
    if (!testFolder_.empty()) {         // test mode: a small picture can be given a smaller model size, for the path that brings it back up
        const std::wstring lines = environment(L"PUSHFPS_NATIVE_TEST_ENHANCE_LINES");
        if (!lines.empty()) cap = unsigned(_wtoi(lines.c_str()));
    }
    const Size model = modelSizeWithin(width, height, cap);
    if (width != width_ || height != height_ || !(model == model_) || s.enhanceModel != modelChoice_) {
        if (!configure(width, height, model, s.enhanceModel)) {
            fail(Why::StartFailed);
            return nullptr;
        }
    }
    status_.modelW = model_.w;
    status_.modelH = model_.h;
    status_.runtime = Runtime(worker_->runtime.load());
    if (worker_->ready.load() != config_) {
        status_.why = Why::Starting;
        return nullptr;
    }

    priority(true);
    const double t0 = seconds();
    // The model's history starts anew at its first frame, after a pause, and whenever this frame does not
    // follow the one before (there is no motion to tell it where things were).
    const bool hasMotion = motion.field && motion.stats && motion.fieldW && motion.fieldH;
    const bool reset = framesSinceConfigure_ == 0 || t0 - lastFrameAt_ > 0.5 || !hasMotion || motion.cutBefore;
    // 1. The frame at the model's size, in linear light and as the model takes it.
    {
        const UINT c[4] = {model_.w, model_.h, width, height};
        constants(c, sizeof c);
        ID3D11ShaderResourceView* in[] = {source};
        ID3D11UnorderedAccessView* out[] = {proxy_.uav.Get(), low_.uav.Get()};
        run(encode_.Get(), in, 1, out, 2, model_.w, model_.h);
    }
    ctx_->CopyResource(proxyShared_.tex.Get(), proxy_.tex.Get());
    // 1b. The motion: where each of the model's pixels was in the frame before (EnhanceRules.h, motionFor).
    {
        struct {
            UINT modelW, modelH, fullW, fullH;
            INT fieldW, fieldH;
            UINT hasField, pad;
        } c{model_.w, model_.h, width, height, INT(motion.fieldW), INT(motion.fieldH), hasMotion ? 1u : 0u, 0};
        constants(&c, sizeof c);
        ID3D11ShaderResourceView* in[] = {hasMotion ? motion.field : nullptr, hasMotion ? motion.stats : nullptr};
        ID3D11UnorderedAccessView* out[] = {motion_.uav.Get()};
        run(motionCs_.Get(), in, 2, out, 1, model_.w, model_.h);
    }
    ctx_->CopyResource(motionShared_.tex.Get(), motion_.tex.Get());
    const UINT64 value = ++value_;
    ctx_->Signal(given_.Get(), value);
    ctx_->Flush();
    // 2. The model. Waited for here, with a deadline, before anything is queued behind its answer.
    const Controls look = s.look.clamped();
    Job j;
    j.kind = Job::Kind::Frame;
    j.config = config_;
    j.value = value;
    j.tone = float(look.tone) / 100.0f;
    j.structure = float(look.detail) / 100.0f;
    j.reset = reset;
    worker_->post(j);
    const DWORD limit = framesSinceConfigure_ < 3 ? kFirstAnswersMs : kAnswerMs;
    const double asked = seconds();
    bool answered = false;
    if (SUCCEEDED(answered_->SetEventOnCompletion(value, wake_))) {
        const ULONGLONG deadline = GetTickCount64() + limit;
        for (;;) {
            const UINT64 reached = answered_->GetCompletedValue();
            if (reached == UINT64_MAX) break;               // the device is gone
            if (reached >= value) {
                answered = true;
                break;
            }
            if (worker_->failed.load()) break;
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline) break;
            WaitForSingleObject(wake_, DWORD(deadline - now));
        }
    }
    if (!answered) {
        const bool workerFailed = worker_->failed.load();
        if (!workerFailed) PFN_LOG("AI picture enhancement: the model did not answer within %lu ms; off for the rest of this session", static_cast<unsigned long>(limit));
        log::flush();
        fail(workerFailed ? Why(worker_->why.load()) : Why::Stopped);
        return nullptr;
    }
    const float waited = float((seconds() - asked) * 1000.0);
    ctx_->Wait(answered_.Get(), value);
    // 3. What the model changed, and that laid over the frame.
    {
        const UINT c[4] = {model_.w, model_.h, 0, 0};
        constants(c, sizeof c);
        ID3D11ShaderResourceView* in[] = {low_.srv.Get(), proxy_.srv.Get(), neuralShared_.srv.Get()};
        ID3D11UnorderedAccessView* out[] = {change_.uav.Get()};
        run(decode_.Get(), in, 3, out, 1, model_.w, model_.h);
    }
    {
        struct {
            UINT modelW, modelH, fullW, fullH;
            float total, brighten, darken, color;
            float shadows, midtones, highlights, hue;
            float maxBrighten, maxDarken;
            UINT splitX, shape;
        } c{};
        static_assert(sizeof c == 64, "the compose pass's constants are 64 bytes, as in enh_compose.hlsl");
        c.modelW = model_.w;
        c.modelH = model_.h;
        c.fullW = width;
        c.fullH = height;
        c.total = float(look.total) / 100.0f;
        c.brighten = float(look.brighten) / 100.0f;
        c.darken = float(look.darken) / 100.0f;
        c.color = float(look.color) / 100.0f;
        c.shadows = float(look.shadows) / 100.0f;
        c.midtones = float(look.midtones) / 100.0f;
        c.highlights = float(look.highlights) / 100.0f;
        c.hue = float(look.hue) / 100.0f;
        c.maxBrighten = float(look.maxBrighten) / 100.0f;
        c.maxDarken = float(look.maxDarken) / 100.0f;
        c.splitX = s.compare ? width / 2 : 0;       // the menu's split view: the left half as the game made it
        c.shape = look.shadows != 100 || look.midtones != 100 || look.highlights != 100 || look.hue != 100 || look.maxBrighten != 0 || look.maxDarken != 0;
        constants(&c, sizeof c);
        ID3D11ShaderResourceView* in[] = {source, low_.srv.Get(), change_.srv.Get()};
        ID3D11UnorderedAccessView* out[] = {enhanced_[slot].uav.Get()};
        run(compose_.Get(), in, 3, out, 1, width, height);
    }
    valid_[slot] = true;
    const double t1 = seconds();
    const float ms = float((t1 - t0) * 1000.0);
    status_.ms = status_.ms > 0 ? status_.ms * 0.9f + ms * 0.1f : ms;
    status_.waitMs = status_.waitMs > 0 ? status_.waitMs * 0.9f + waited * 0.1f : waited;
    status_.modelMs = worker_->modelMs.load();
    status_.motion = hasMotion;
    status_.why = Why::Ok;
    lastFrameAt_ = t1;
    ++framesSinceConfigure_;
    // Where the time goes, for whoever reads the log: after the first second, then every half minute.
    if ((framesSinceConfigure_ == 60 || t1 - loggedAt_ > 30.0) && framesSinceConfigure_ >= 60) {
        loggedAt_ = t1;
        PFN_LOG("AI picture enhancement: a %ux%u picture, the model at %ux%u: %.1f ms a frame on the presenter's thread, of which %.1f ms waiting for the model's answer; "
                "the model's own work on the graphics card %.1f ms; motion %s",
                width, height, model_.w, model_.h, double(status_.ms), double(status_.waitMs), double(status_.modelMs), hasMotion ? "given" : "none (no frame before)");
    }
    if (!testFolder_.empty()) dump(slot, source, s);
    return enhanced_[slot].srv.Get();
}

// Test mode: the first frames' pictures (the game's frame, what the model was given, its answer, the result)
// as raw pixels, for tests/integration/CheckEnhance.cpp.
void Enhancer::dump(int slot, ID3D11ShaderResourceView* source, const Settings& s) {
    if (dumped_ >= 4) return;
    ++dumped_;
    Com<ID3D11Resource> sourceResource;
    source->GetResource(&sourceResource);
    Com<ID3D11Texture2D> sourceTexture;
    if (FAILED(sourceResource.As(&sourceTexture))) return;
    const auto write = [&](ID3D11Texture2D* tex, const wchar_t* what) {
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d.MiscFlags = 0;
        Com<ID3D11Texture2D> staging;
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &staging))) return;
        ctx_->CopyResource(staging.Get(), tex);
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(ctx_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return;
        std::vector<unsigned char> px(size_t(d.Width) * d.Height * 4);
        for (UINT y = 0; y < d.Height; ++y) memcpy(px.data() + size_t(y) * d.Width * 4, static_cast<unsigned char*>(m.pData) + size_t(y) * m.RowPitch, size_t(d.Width) * 4);
        ctx_->Unmap(staging.Get(), 0);
        wchar_t name[96];
        swprintf(name, 96, L"\\enh_%ls_%04d_%ux%u_fmt%u.raw", what, dumped_, d.Width, d.Height, unsigned(d.Format));
        writeFile(testFolder_ + name, px.data(), px.size());
    };
    write(sourceTexture.Get(), L"game");
    write(proxy_.tex.Get(), L"given");
    write(motion_.tex.Get(), L"motion");
    write(neuralShared_.tex.Get(), L"answer");
    // The controls this frame was made with, then the result last: the checker finds a frame by that file.
    const Controls c = s.look.clamped();
    char text[256];
    const int n = std::snprintf(text, sizeof text, "%d %d %d %d %d %d %d %d %d %d %d %d %d\n", c.tone, c.detail, c.total, c.brighten, c.darken, c.color, c.shadows, c.midtones,
                                c.highlights, c.hue, c.maxBrighten, c.maxDarken, s.compare ? 1 : 0);
    wchar_t name[64];
    swprintf(name, 64, L"\\enh_controls_%04d.txt", dumped_);
    writeFile(testFolder_ + name, text, size_t(n));
    write(enhanced_[slot].tex.Get(), L"result");
}

}  // namespace pfn::enhance

#else  // 32-bit games: NVIDIA's files exist for 64-bit programs only.

namespace pfn::enhance {

struct Worker {};

std::unique_ptr<Enhancer> Enhancer::create(ID3D11Device5*, ID3D11DeviceContext4*, const LUID&, const std::wstring&) { return nullptr; }
Enhancer::~Enhancer() = default;
ID3D11ShaderResourceView* Enhancer::frame(int, ID3D11ShaderResourceView*, unsigned, unsigned, unsigned, const Settings&, const Motion&) { return nullptr; }
bool Enhancer::wants(const Settings&, unsigned, unsigned, unsigned) const { return false; }
void Enhancer::forget() {}
void Enhancer::stop() {}

}  // namespace pfn::enhance

#endif
