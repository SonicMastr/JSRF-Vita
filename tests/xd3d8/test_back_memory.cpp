// The back's own memory (spec M18-D4.6 "Memory", D4.7; plan Task T4.3): its private block and the counts of every
// allocation that would reach newlib's heap on the draw path, by kind, and their sum after the back produced frame 600.
#include <doctest/doctest.h>

#include <xd3d8_back/back_memory.h>

#include <map>
#include <memory_resource>
#include <vector>

#include "d3d_fixture.h"
#include "recorder.h"

using namespace xd3d8;

namespace {

struct ColorVertex {
    float x, y, z;
    uint32_t diffuse;
};

// A device with no vblank wait, so hundreds of frames take no time.
void create_unpaced_device() {
    D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    p.FullScreen_PresentationInterval = kPresentIntervalImmediate;
    xmem::GuestAddr device = 0;
    REQUIRE(Direct3D_CreateDevice(0, 1, 0, 0x40, g(&p), g(&device)) == kS_OK);
}

// One frame of the same lit and unlit draws: lights (the back's map), a pre-transformed draw (clip scratch) and a
// converted strip (index scratch). `vertices` sizes the pre-transformed draw.
void steady_frame(D3dFixture& f, uint32_t vertices) {
    D3DLIGHT8 light{};
    light.Type = 3;   // DIRECTIONAL
    light.Direction = {0, 0, 1};
    for (DWORD index = 0; index < 4; ++index) {
        D3DDevice_SetLight(index, g(&light));
        D3DDevice_LightEnable(index, 1);
    }
    f.set_render_state(92, 0);   // LIGHTING off
    D3DDevice_SetVertexShader(0x042);
    const ColorVertex quad[4] = {{0, 0, 0.5f, 0xFFFFFFFF}, {1, 0, 0.5f, 0xFFFFFFFF}, {0, 1, 0.5f, 0xFFFFFFFF},
                                 {1, 1, 0.5f, 0xFFFFFFFF}};
    D3DDevice_DrawVerticesUP(8, 4, g_as<BYTE>(quad), sizeof(ColorVertex));   // QUADLIST: converted indices
    struct ScreenVertex {
        float x, y, z, rhw;
        uint32_t diffuse;
    };
    std::vector<ScreenVertex> screen(vertices);
    for (uint32_t i = 0; i < vertices; ++i) screen[i] = {float(i % 64), float(i / 64), 0.5f, 1, 0xFF00FF00};
    D3DDevice_SetVertexShader(0x044);   // XYZRHW | DIFFUSE: the back's clip scratch
    D3DDevice_DrawVerticesUP(4, vertices / 3 * 3,
                             test_support::GuestCopy<const BYTE>(reinterpret_cast<const BYTE*>(screen.data()),
                                                                 screen.size() * sizeof(ScreenVertex)),
                             sizeof(ScreenVertex));
    D3DDevice_Swap(0);
}

}  // namespace

TEST_CASE("M18-D4.6: the back's block serves its containers, and counts what it cannot as misses") {
    detail::BackMemory memory(4096);
    {
        std::pmr::map<uint32_t, uint64_t> lights(memory.resource());
        for (uint32_t i = 0; i < 8; ++i) lights[i] = i;
        CHECK(memory.block().misses() == 0);
        CHECK(memory.block().used() > 0);
        CHECK(memory.block().used() <= memory.block().size());
    }
    // A container far past the block: the heap serves it, and each such allocation counts.
    detail::BackMemory tiny(256);
    std::pmr::vector<uint8_t> big(tiny.resource());
    big.resize(100000);
    CHECK(tiny.block().misses() >= 1);
}

TEST_CASE("M18-D4.6: a steady sequence of 1,000 frames makes no back allocation after its first frames") {
    for (const RecorderMode mode : {RecorderMode::Inline, RecorderMode::Thread}) {
        INFO(int(mode));
        set_recorder_mode(mode, 1u << 20);
        {
            D3dFixture f;
            create_unpaced_device();
            for (int frame = 0; frame < 10; ++frame) steady_frame(f, 300);
            stop_recorder();
            // The scratch is reserved at the routes' peak x 1.5 (BackRecorder::kScratch*): these draws fit it.
            const detail::BackAllocations warm = detail::device().back_recorder.allocations();
            CHECK(warm.scratch_growths == 0);
            for (int frame = 10; frame < 1000; ++frame) steady_frame(f, 300);
            stop_recorder();
            const detail::BackAllocations after = detail::device().back_recorder.allocations();
            CHECK(after.scratch_growths == warm.scratch_growths);
            CHECK(after.block_misses == 0);
            CHECK(after.pool_fallbacks == warm.pool_fallbacks);
            CHECK(after.after_frame_600 == 0);
            CHECK(detail::device().back_recorder.block_peak() > 0);   // the light map lives in the block
            // A draw larger than any before grows the scratch once, and frame 1,001 is after frame 600.
            steady_frame(f, 3000);
            stop_recorder();
            const detail::BackAllocations grown = detail::device().back_recorder.allocations();
            CHECK(grown.scratch_growths == after.scratch_growths + 1);
            CHECK(grown.after_frame_600 == 1);
        }
        set_recorder_mode(RecorderMode::Inline, 0);
    }
}

TEST_CASE("M18-D4.6: the frame-600 sum counts only what the back allocated after it produced frame 600") {
    set_recorder_mode(RecorderMode::Deferred, 1u << 20);
    {
        D3dFixture f;
        create_unpaced_device();
        for (int frame = 1; frame < 599; ++frame) steady_frame(f, 30);
        steady_frame(f, 600);    // frame 599 grows the scratch: before frame 600, not counted
        steady_frame(f, 30);     // frame 600
        stop_recorder();         // the back has produced both
        CHECK(detail::device().back_recorder.allocations().after_frame_600 == 0);
        steady_frame(f, 6000);   // frame 601 grows it again: counted
        stop_recorder();
        CHECK(detail::device().back_recorder.allocations().after_frame_600 == 1);
    }
    set_recorder_mode(RecorderMode::Inline, 0);
}
