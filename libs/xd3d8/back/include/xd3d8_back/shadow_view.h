#pragma once
// The D3D state a draw's production reads (spec M18-D4.1, D4.2): the 1,096 bytes from D3D_g_DeferredTextureState
// (0x0019DEE0) through D3D_g_RenderState[145] (0x0019E327), as one snapshot. The front compares the live shadow bytes at
// every draw and sends a snapshot packet when they changed (draw_snapshot.h); the back keeps its own copy of the last one
// (back_recorder.h) and reads it through this view. Every shadow word production reads lies in this range: render
// states 0-145 and the four stages' 32 states each (render_state_ids.h). A read outside it is a bug, so it aborts.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "xd3d8_back/render_state_ids.h"

namespace xd3d8::detail {

class ShadowView {
public:
    // `snapshot` holds kSnapshotBytes bytes, the guest's 0x0019DEE0-0x0019E327 in order. It must outlive the view.
    explicit ShadowView(const uint8_t* snapshot) : bytes_(snapshot) {}

    // Whether a state lies in the snapshot: render states 0-145, stages 0-3 with their 32 states.
    static constexpr bool render_state_in_snapshot(DWORD state) { return state <= kRsLast; }
    static constexpr bool stage_state_in_snapshot(DWORD stage, DWORD t) { return stage < kStages && t < kTssCount; }

    // D3D_g_RenderState[state] (0x0019E0E0 + 4 * state), state 0-145.
    DWORD render_state(DWORD state) const {
        if (!render_state_in_snapshot(state)) out_of_range("render state", state);
        return word(kRenderStateBase + state * 4);
    }
    // D3D_g_DeferredTextureState[stage * 32 + t] (0x0019DEE0 + stage * 0x80 + t * 4), stage 0-3, t 0-31.
    DWORD stage_state(DWORD stage, DWORD t) const {
        if (!stage_state_in_snapshot(stage, t)) out_of_range("stage state", stage * 32 + t);
        return word(kTextureStateBase + stage * kTextureStageStride + t * 4);
    }
    const uint8_t* bytes() const { return bytes_; }

private:
    DWORD word(DWORD address) const {
        DWORD v;
        std::memcpy(&v, bytes_ + (address - kSnapshotBegin), sizeof v);   // the snapshot has no alignment guarantee
        return v;
    }
    [[noreturn]] static void out_of_range(const char* what, DWORD index) {
        std::fprintf(stderr, "xd3d8: a %s read (%u) outside the draw snapshot\n", what, unsigned(index));
        std::abort();
    }
    const uint8_t* bytes_;
};

}  // namespace xd3d8::detail
