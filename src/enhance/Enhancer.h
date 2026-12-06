// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// AI picture enhancement in the engine. For every one of the game's frames the presenter
//
//   1. brings the frame to the size the model works at and encodes it (enh_encode, Direct3D 11);
//   2. hands that picture to the model and waits for its answer, with a deadline;
//   3. turns the answer into what the model changed (enh_decode) and lays that over the full-size frame,
//      shaped by the user's controls (enh_compose).
//
// The model runs on Direct3D 12, on a device of PushFPS Native's own on the game's graphics card, and every
// call into NVIDIA's files is made by one thread of its own (the worker): starting takes seconds and must
// not hold the picture up, and a call that never returns then costs the feature, never the game. The two
// devices share two textures (the picture given, the answer) and two fences (given, answered).
//
// What can go wrong ends in one of two ways: the feature does not start (the menu says why), or it stops
// for the session and the game's frames are shown as they come. Nothing here can fail a frame.
#pragma once
#include <d3d11_4.h>
#include <wrl/client.h>

#include <memory>
#include <string>

#include "../core/Settings.h"
#include "EnhanceRules.h"

namespace pfn::enhance {

struct Status {
    Why why = Why::Off;
    float ms = 0;                   // a frame's whole way through the enhancement on the presenter's thread, smoothed
    float waitMs = 0;               // of that: waiting for the model's answer (its work, and its turn on the graphics card)
    float modelMs = 0;              // the model's own work on the graphics card, as the card's clock measured it (0: not known)
    bool motion = false;            // the model was given the motion between this frame and the one before
    unsigned modelW = 0, modelH = 0;
    Runtime runtime = Runtime::None;
};

// The motion between a frame and the one before, from the frame generation's analysis of the game's own
// frames (FgPipeline): the backward field and the pair's statistics. No field: there is no frame before
// (the first frame, after a pause), and the model starts its history anew.
struct Motion {
    ID3D11ShaderResourceView* field = nullptr;
    ID3D11ShaderResourceView* stats = nullptr;
    unsigned fieldW = 0, fieldH = 0;
    bool cutBefore = false;         // the pair before this one was a new scene (known a frame late): the history starts anew
};

struct Worker;

class Enhancer {
public:
    static constexpr int kSlots = 3;        // one enhanced picture for each of the engine's frame textures
    // `testFolder`: test mode's folder (the first frames' pictures are written there), or empty.
    static std::unique_ptr<Enhancer> create(ID3D11Device5* device, ID3D11DeviceContext4* ctx, const LUID& luid, const std::wstring& testFolder);
    ~Enhancer();

    // The presenter, once for every frame of the game's, before anything else reads it. `source`: the frame
    // (texture `slot` of the engine's). Returns the enhanced picture, or null when the frame is to be shown
    // as it came (off, starting, not possible, stopped). `encoding`: the engine's (0 SDR).
    ID3D11ShaderResourceView* frame(int slot, ID3D11ShaderResourceView* source, unsigned width, unsigned height, unsigned encoding, const Settings& s,
                                    const Motion& motion);
    // Whether the model is to run on a frame like this one: the engine then works out the motion first.
    bool wants(const Settings& s, unsigned width, unsigned height, unsigned encoding) const;
    // The enhanced picture made for the frame now in texture `slot`, or null.
    ID3D11ShaderResourceView* picture(int slot) const { return valid_[slot] ? enhanced_[slot].srv.Get() : nullptr; }
    ID3D11Texture2D* texture(int slot) const { return valid_[slot] ? enhanced_[slot].tex.Get() : nullptr; }
    // The engine's frame textures were made anew: no picture stands for any of them.
    void forget();
    // Off for the rest of the session (the presenter failed, the device is gone, an anti-cheat was loaded).
    void stop();
    Status status() const { return status_; }

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Tex {
        Com<ID3D11Texture2D> tex;
        Com<ID3D11ShaderResourceView> srv;
        Com<ID3D11UnorderedAccessView> uav;
    };
    Enhancer() = default;
    bool init(std::string& why);
    bool make(Tex& t, unsigned w, unsigned h, DXGI_FORMAT format, bool shared);
    bool configure(unsigned width, unsigned height, Size model, int modelChoice);
    void release();                 // the textures and the model's feature go; the next frame that wants them makes them again
    void fail(Why why);
    void priority(bool raised);
    void constants(const void* data, unsigned bytes);
    void run(ID3D11ComputeShader* cs, ID3D11ShaderResourceView* const* srvs, unsigned srvCount, ID3D11UnorderedAccessView* const* uavs, unsigned uavCount,
             unsigned w, unsigned h);
    void dump(int slot, ID3D11ShaderResourceView* source, const Settings& s);

    Com<ID3D11Device5> device_;
    Com<ID3D11DeviceContext4> ctx_;
    LUID luid_{};
    std::wstring testFolder_;
    Com<ID3D11ComputeShader> encode_, decode_, compose_, motionCs_;
    Com<ID3D11Buffer> cb_;
    Com<ID3D11Fence> given_, answered_;         // signalled by Direct3D 11 after its copy; by the model's queue after its answer
    HANDLE givenShared_ = nullptr, answeredShared_ = nullptr;
    HANDLE wake_ = nullptr;                     // the answer has come, or the worker has failed
    Tex proxy_, low_, change_;                  // the model's size
    Tex motion_;                                // the motion the model is given (the model's size, in its pixels)
    Tex proxyShared_, neuralShared_, motionShared_;   // shared with the model's device
    Tex enhanced_[kSlots];                      // the frames' size
    bool valid_[kSlots] = {};
    unsigned width_ = 0, height_ = 0;
    Size model_{};
    int modelChoice_ = -1;
    unsigned config_ = 0;                       // counts configurations; the worker says which one it has ready
    UINT64 value_ = 0;                          // of the two fences
    int framesSinceConfigure_ = 0;
    int framesOff_ = 0;
    double lastFrameAt_ = 0;
    double loggedAt_ = 0;                       // when the timings were last written to the log
    bool raised_ = false;                       // the engine's work is ahead of the game's on the graphics card
    bool stopped_ = false;
    int dumped_ = 0;
    Status status_;
    std::shared_ptr<Worker> worker_;
    HANDLE thread_ = nullptr;
};

}  // namespace pfn::enhance
