#pragma once
// The frame recordings' arenas the PS Vita host allocates at boot (spec M17-D5a items 1 and 6). Every recording of the
// Vita's FrameQueue records into a memblock of its own outside the newlib heap, lent to it for the run
// (rhi::FrameReservation::blocks) and never freed: uncached USER_RW_UNCACHE memory when the gxm renderer draws, which
// it maps READ and draws the vertex and index runs from in place, and cached USER_RW memory otherwise (vitaGL copies
// from it, and a prefetching reader reads cached memory at 2.2 ms/MiB against 7.6 uncached, spikes note S6). The last
// 4 KiB page of each block is the GPU's overfetch guard (the SGX may read up to 3 bytes past an attribute, M17-D5),
// never part of the arena. Desktop hosts, tests and the observers (the census, the identity collector) keep growable
// heap arenas.
//
// This is the decision; host_native/vita/frame_arenas.cpp makes the allocations.
#include <cstdint>

namespace host {

// One page: the granule of a user memblock and of sceGxmMapMemory (Sony's gxm/memory.h), and more than the 3 bytes the
// SGX may read past the last attribute of a run that ends at the arena's end.
inline constexpr uint32_t kFrameArenaGuardBytes = 4096;

// The renderer the run uses, as far as the arenas care.
enum class FrameArenaRenderer { Gxm, Gles2, Other };

struct FrameArenaRequest {
    bool vita = false;                  // the host runs on the PS Vita
    FrameArenaRenderer renderer = FrameArenaRenderer::Other;
    uint32_t recording_budget = 0;      // --recording-budget: the fresh recordings the queue makes (0: never waits)
    uint32_t arena_mib = 0;             // --recording-arena: each recording's arena (0: grows on the heap)
    bool observer = false;              // --rhi-census or --gxm-identities: every frame kept on the heap
};

struct FrameArenaPlan {
    uint32_t blocks = 0;                // 0: the recordings keep heap arenas
    uint32_t block_bytes = 0;           // each memblock, the guard included
    uint32_t guard_bytes = kFrameArenaGuardBytes;
    bool uncached = false;              // USER_RW_UNCACHE (gxm reads them in place); otherwise cached USER_RW
    uint32_t arena_bytes() const { return block_bytes - guard_bytes; }
};

// One block per fresh recording of `arena_mib` MiB, on the Vita, when the queue has a recording budget and a fixed arena
// (a queue that never waits discards recordings, and a lent block would be lost with one) and no observer runs.
inline FrameArenaPlan plan_frame_arenas(const FrameArenaRequest& request) {
    FrameArenaPlan plan;
    if (!request.vita || request.observer || request.recording_budget == 0 || request.arena_mib == 0) return plan;
    plan.blocks = request.recording_budget;
    plan.block_bytes = request.arena_mib << 20;
    plan.uncached = request.renderer == FrameArenaRenderer::Gxm;
    return plan;
}

}  // namespace host
