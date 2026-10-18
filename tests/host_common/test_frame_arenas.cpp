// The PS Vita host's frame arenas (spec M17-D5a items 1 and 6; plan Task 41): which blocks the native host allocates at
// boot for the frame recordings' arenas, and of which memory. The allocation itself is Vita-only
// (host_native/vita/frame_arenas.cpp); this is the decision every host shares.
#include <doctest/doctest.h>

#include "frame_arena_plan.h"

#include <initializer_list>

namespace {
constexpr uint32_t kMiB = 1u << 20;

host::FrameArenaRequest vita_default(host::FrameArenaRenderer renderer) {
    host::FrameArenaRequest r;
    r.vita = true;
    r.renderer = renderer;
    r.recording_budget = 3;   // the Vita's defaults (host_native/boot.cpp, vita/budget.h)
    r.arena_mib = 8;
    return r;
}
}  // namespace

TEST_CASE("the Vita's default plan is three 8 MiB blocks with a 4 KiB guard, uncached for gxm") {
    const host::FrameArenaPlan plan = host::plan_frame_arenas(vita_default(host::FrameArenaRenderer::Gxm));
    CHECK(plan.blocks == 3);
    CHECK(plan.block_bytes == 8 * kMiB);
    CHECK(plan.guard_bytes == 4096);
    CHECK(plan.arena_bytes() == 8384512);   // 8 MiB less the overfetch guard page
    CHECK(plan.uncached);
}

TEST_CASE("GLES2 and the null renderer get cached blocks: vitaGL copies from them, nothing maps them") {
    for (const auto renderer : {host::FrameArenaRenderer::Gles2, host::FrameArenaRenderer::Other}) {
        const host::FrameArenaPlan plan = host::plan_frame_arenas(vita_default(renderer));
        CHECK(plan.blocks == 3);
        CHECK(plan.block_bytes == 8 * kMiB);
        CHECK_FALSE(plan.uncached);
    }
}

TEST_CASE("no blocks without a recording budget, without an arena, for the census or the collector, or on a desktop") {
    host::FrameArenaRequest r = vita_default(host::FrameArenaRenderer::Gxm);
    r.recording_budget = 0;   // the queue never waits and discards recordings: a block would be lost
    CHECK(host::plan_frame_arenas(r).blocks == 0);
    r = vita_default(host::FrameArenaRenderer::Gxm);
    r.arena_mib = 0;   // --recording-arena 0: recordings grow on the heap as they need
    CHECK(host::plan_frame_arenas(r).blocks == 0);
    r = vita_default(host::FrameArenaRenderer::Gxm);
    r.observer = true;   // --rhi-census or --gxm-identities keep every frame on the heap
    CHECK(host::plan_frame_arenas(r).blocks == 0);
    r = vita_default(host::FrameArenaRenderer::Gxm);
    r.vita = false;   // desktop hosts keep growable heap arenas
    CHECK(host::plan_frame_arenas(r).blocks == 0);
}

TEST_CASE("--recording-budget and --recording-arena size the blocks") {
    host::FrameArenaRequest r = vita_default(host::FrameArenaRenderer::Gxm);
    r.recording_budget = 4;
    r.arena_mib = 6;
    const host::FrameArenaPlan plan = host::plan_frame_arenas(r);
    CHECK(plan.blocks == 4);
    CHECK(plan.block_bytes == 6 * kMiB);
    CHECK(plan.arena_bytes() == 6 * kMiB - 4096);
}
