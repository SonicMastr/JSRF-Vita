#pragma once
// The draw state a run of draws shares (M16 plan, survey item 8 "draw-recording slimming"): the pipeline, the pixel
// key, the pixel and combiner uniforms and the samplers that draw_state.cpp computes from the shadow globals, kept from
// one draw to the next while everything they are computed from stays the same.
//
// The key is a copy of the guest bytes, not a version number that the setters bump: the game writes
// D3D_g_RenderState and D3D_g_DeferredTextureState itself (the mirror after SetRenderState_Simple, its inlined
// SetTextureStageState; notes 2026-10-02-m3a-surface.md §2.1, facts §11), so no setter sees every change. Each draw
// compares the slots those functions read, 0x0019DEE0-0x0019E327, with the copy, and the host inputs the pixel key
// also reads (whether a pixel shader is set, which stages have a texture). The draw snapshot still reads the slots
// (AGENTS.md rendering rules): a cached value is one computed from bytes equal to the current ones.
#include <rhi/rhi.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "shadows.h"

namespace xd3d8::detail {

// kSnapshotBegin, kSnapshotEnd and kSnapshotBytes: xd3d8_back/render_state_ids.h.

// Whether two kSnapshotBytes buffers hold the same bytes; neither needs any alignment. It runs at every draw (spec
// M18-D4a item 2: 2.23 us a draw on the Vita with the portable loop). On ARMv7 it is snapshot_blocks_equal over NEON
// lanes; elsewhere the portable loop, 32 bytes a branch.
bool snapshot_bytes_equal(const uint8_t* a, const uint8_t* b);

// The block compare: 64 bytes a step, as four 16-byte lanes whose XORs are ORed into one lane for all 17 blocks, tested
// once at the end, then the last 8 bytes as one word (1,096 = 17 x 64 + 8). One test, not one a block: on the Cortex-A9
// a test moves a NEON result to the core registers, which waits for the NEON pipeline to drain, and with a test a block
// 87% of this function's samples sat at the loop's head (the w3 heavy Razor capture, 2026-10-19). Both buffers are
// in the cache (the front builds one at each draw and keeps the other), so reading the blocks after a difference costs
// less than the 16 stalls it saves. `Lanes` supplies the lane operations:
//   V difference(a, b)       the XOR of 16 unaligned bytes at a and at b
//   V either(V x, V y)       x | y
//   bool any(V v)            whether a bit of v is set
// NeonLanes (draw_snapshot.cpp) on ARMv7; PortableLanes for the tests, which check the block logic on any host.
template <typename Lanes>
bool snapshot_blocks_equal(const uint8_t* a, const uint8_t* b) {
    static_assert(kSnapshotBytes == 17 * 64 + 8, "17 blocks of 64 bytes and an 8-byte tail");
    auto differences = Lanes::either(Lanes::difference(a, b), Lanes::difference(a + 16, b + 16));
    differences = Lanes::either(differences, Lanes::either(Lanes::difference(a + 32, b + 32),
                                                           Lanes::difference(a + 48, b + 48)));
    for (size_t i = 64; i < 17 * 64; i += 64) {
        const auto first = Lanes::either(Lanes::difference(a + i, b + i), Lanes::difference(a + i + 16, b + i + 16));
        const auto second =
            Lanes::either(Lanes::difference(a + i + 32, b + i + 32), Lanes::difference(a + i + 48, b + i + 48));
        differences = Lanes::either(differences, Lanes::either(first, second));
    }
    uint64_t tail_a, tail_b;
    std::memcpy(&tail_a, a + 17 * 64, sizeof tail_a);
    std::memcpy(&tail_b, b + 17 * 64, sizeof tail_b);
    const bool blocks_equal = !Lanes::any(differences);
    return blocks_equal && tail_a == tail_b;
}

// Two 8-byte words a lane, loaded with memcpy: the lanes of snapshot_blocks_equal on any host.
struct PortableLanes {
    struct V {
        uint64_t low, high;
    };
    static V difference(const uint8_t* a, const uint8_t* b) {
        uint64_t a0, a1, b0, b1;
        std::memcpy(&a0, a, 8);
        std::memcpy(&a1, a + 8, 8);
        std::memcpy(&b0, b, 8);
        std::memcpy(&b1, b + 8, 8);
        return V{a0 ^ b0, a1 ^ b1};
    }
    static V either(V x, V y) { return V{x.low | y.low, x.high | y.high}; }
    static bool any(V v) { return (v.low | v.high) != 0; }
};

// The host inputs of the pixel key (draw_state.cpp pixel_key): bit 0, a pixel shader is set; bit 1 + n, stage n has a
// texture. Nothing else outside the guarded bytes reaches the cached values.
uint32_t snapshot_host_inputs(bool pixel_shader_set, const bool (&stage_has_texture)[4]);

// The front's snapshot of the draw state (spec M18-D4.1): the guarded bytes and host inputs the previous draw saw, a
// generation that counts their changes, and the two decisions computed from them, the pipeline (with its unmapped
// flag) and the pixel key. Each is computed on first use after the inputs change (draw_state.cpp), never before: the
// functions that compute them warn once about values they cannot map, and a draw that never needs a value must not warn
// about it. The back keeps its own copy of each generation's bytes, sent once as a snapshot packet, and computes the
// pixel half's uniforms and the samplers from it.
class FrontSnapshot {
public:
    // True when `guarded` (kSnapshotBytes bytes, the guest's 0x0019DEE0-0x0019E327) and `host` are byte for byte what
    // the previous call saw. Otherwise the snapshot keeps them as its new inputs, starts a new generation, forgets its
    // decisions, and returns false.
    bool same_inputs(const uint8_t* guarded, uint32_t host);

    // Counts the changes (1 after the first call); a snapshot packet carries it, and the back keys its values by it.
    uint64_t generation() const { return generation_; }
    uint32_t host_inputs() const { return host_; }
    // The guarded bytes of this generation: equal to the live ones whenever a draw reads them.
    const uint8_t* bytes() const { return guarded_; }

    // Set by draw_state.cpp's cached_* functions. `has_*` is false after same_inputs returned false.
    bool has_pipeline = false;
    bool pipeline_unmapped = false;
    rhi::PipelineState pipeline;
    bool has_pixel_key = false;
    rhi::ProgramKey pixel_key;          // pixel_key() applied to a default ProgramKey

private:
    bool primed_ = false;               // false until the first call: there is no previous input to match
    uint64_t generation_ = 0;
    uint32_t host_ = 0;
    uint8_t guarded_[kSnapshotBytes] = {};
};

}  // namespace xd3d8::detail
