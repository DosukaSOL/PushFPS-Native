// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// Frame generation on the graphics card: src/fg/FgReference.h's analyze() and interpolate(), pass
// for pass, with the compute shaders in src/shaders/fg_*.hlsl. One analysis a real pair, then one
// interpolation for every frame shown between the two.
#pragma once
#include <d3d11_4.h>
#include <wrl/client.h>

#include <string>

namespace pfn {

class FgPipeline {
public:
    static constexpr UINT kInputs = 10;   // shader inputs a pass may bind (the interpolation's: colours, levels, fields, still, stats, depths)
    bool init(ID3D11Device* device, std::string& why);
    // Sizes of the frames; everything that depends on them is made again, and the history forgotten.
    bool resize(UINT width, UINT height, std::string& why);
    // A new real frame B. `pairWithLast` false when there is no usable frame A (the first frame, after
    // a pause or a resize): only B's luma is made, for the next pair. `backwardOnly`: only the motion from the
    // newer frame to the older is worked out in full (what AI picture enhancement needs when no frames are
    // made in between); interpolate() must not be called for such a pair.
    void analyze(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* colourB, UINT encoding, bool pairWithLast, bool backwardOnly = false);
    // After analyze() of a pair that frames are made for, before interpolate(): the pair goes into the
    // history of pixels that stand still. That history belongs to the pairs frames are made for; a pair
    // analysed only for its motion (AI picture enhancement, with no frame made in between) leaves it alone.
    void feedStill(ID3D11DeviceContext* ctx);
    // After analyze() of a pair: the motion from the newer frame to the older (G, after the median), one
    // vector a block in half-size pixels, and the pair's statistics (whether it is a cut among them).
    ID3D11ShaderResourceView* backward() const { return median_[1].srv.Get(); }
    UINT fieldWidth() const { return median_[1].w; }
    UINT fieldHeight() const { return median_[1].h; }
    ID3D11ShaderResourceView* stats() const { return statsSrv_.Get(); }
    // Whether the pair analysed before the newest one was a cut (a new scene). Read from the graphics card
    // without waiting for it, so it is known a frame late; false while it is not known.
    bool cutBefore() const { return cutBefore_; }
    // The frame at time t between the last two real frames, into `out` (an RGBA16F UAV of the frames' size).
    // `fastMode`: Settings::fastMotion for a pair that cannot be followed. `depthA` / `depthB`: the game's
    // depth buffers of the two frames, read as single floats, with `depthMode` 1 (standard) or 2 (reversed);
    // null and 0 for none.
    void interpolate(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* colourA, ID3D11ShaderResourceView* colourB, float t,
                     bool holdStill, int fastMode, ID3D11ShaderResourceView* depthA, ID3D11ShaderResourceView* depthB, int depthMode,
                     ID3D11UnorderedAccessView* out);
    void forget() { haveLast_ = false; statsCopied_ = false; }
    bool ready() const { return haveLast_; }
    int levels() const { return levels_; }
    // For tests: the statistics buffer (kStatCount floats) and the level-0 fields.
    ID3D11Buffer* statsBuffer() const { return stats_.Get(); }
    ID3D11Texture2D* field(int direction) const { return median_[direction].tex.Get(); }

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Tex {
        Com<ID3D11Texture2D> tex;
        Com<ID3D11ShaderResourceView> srv;
        Com<ID3D11UnorderedAccessView> uav;
        UINT w = 0, h = 0;
    };
    bool make(Tex& t, UINT w, UINT h, DXGI_FORMAT f);
    void constants(ID3D11DeviceContext* ctx, const void* data, UINT bytes);
    void run(ID3D11DeviceContext* ctx, ID3D11ComputeShader* cs, std::initializer_list<ID3D11ShaderResourceView*> srvs,
             std::initializer_list<ID3D11UnorderedAccessView*> uavs, UINT gx, UINT gy);

    static constexpr int kMaxLevels = 5;
    Com<ID3D11Device> device_;
    Com<ID3D11ComputeShader> luma_, down_, stats_cs_, motion_, cut_, median_cs_, still_, interp_;
    Com<ID3D11Buffer> cb_;
    Com<ID3D11Buffer> stats_;
    Com<ID3D11Buffer> statsRead_;     // a copy of the statistics the processor may read, for cutBefore()
    bool statsCopied_ = false, cutBefore_ = false;
    Com<ID3D11ShaderResourceView> statsSrv_;
    Com<ID3D11UnorderedAccessView> statsUav_;
    Com<ID3D11SamplerState> clamp_;
    Tex full_[2];                     // full-size luma of the last two frames
    Tex level_[2][kMaxLevels];        // half size and smaller
    Tex fieldF_[kMaxLevels], fieldB_[kMaxLevels];
    Tex median_[2];                   // level-0 fields after the median: F and G
    Tex still_tex_;
    UINT width_ = 0, height_ = 0;
    int levels_ = 0;
    int cur_ = 0;                     // index of B's luma; A's is 1 - cur_
    bool haveLast_ = false;
};

}  // namespace pfn
