// Clear and Swap: what reaches the render thread (spec M3a §4.3, M3a-D2).
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <atomic>

#include "d3d_fixture.h"

using namespace xd3d8;

TEST_CASE("Clear on the back buffer becomes a clear command in the frame, and Swap hands the frame over") {
    D3dFixture f;
    create_jsrf_device();
    // 0x0014D06E: Clear(0, NULL, 0xF1 = TARGET|ZBUFFER, color, 1.0f, 0).
    D3DDevice_Clear(0, nullptr, 0xF1, 0xFF336699, 1.0f, 0);
    CHECK(D3DDevice_Swap(0) == 1);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK(rhi::validate(frame).empty());
    REQUIRE(frame.pass_count() == 1);
    CHECK_FALSE(frame.pass_clear(0).color);   // the pass itself clears nothing; Clear is a command inside it
    REQUIRE(frame.clears().size() == 1);
    const rhi::ClearOp& clear = frame.clears()[0];
    CHECK(clear.color);
    CHECK(clear.rgba[0] == doctest::Approx(0x33 / 255.0f));
    CHECK(clear.rgba[1] == doctest::Approx(0x66 / 255.0f));
    CHECK(clear.rgba[2] == doctest::Approx(0x99 / 255.0f));
    CHECK(clear.rgba[3] == doctest::Approx(1.0f));
    CHECK(clear.depth);
    CHECK(clear.z == 1.0f);
    CHECK_FALSE(clear.stencil);
    CHECK(frame.frame_number() == 1);
}

TEST_CASE("a frame without a Clear presents with no colour clear") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_Swap(0);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK(frame.clears().empty());
    CHECK_FALSE(frame.pass_clear(0).color);
}

TEST_CASE("Swap with interval ONE blocks until the next field") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_Swap(0);   // align to a field boundary first
    const uint64_t before = xkrnl::KeQueryInterruptTime();
    // The exact field start the second Swap must not return before. A fixed lower bound on after - before would
    // fail whenever the first Swap woke a little late (the test measures from its wake-up, not from the boundary).
    const uint64_t expected = detail::device().vblank.clock().next_field_start(before);
    D3DDevice_Swap(0);
    const uint64_t after = xkrnl::KeQueryInterruptTime();
    CHECK(after >= expected);
    CHECK(after - before <= 250'000);   // and no more than about one field plus wake-up latency
}

TEST_CASE("Swap drops the oldest frame when the render thread falls behind") {
    D3dFixture f;
    create_jsrf_device();
    for (int i = 0; i < 4; ++i) D3DDevice_Swap(0);
    CHECK(f.frames.dropped() == 2);
}

TEST_CASE("the raster-status replacement and BlockUntilVerticalBlank follow the device's field clock") {
    D3dFixture f;
    create_jsrf_device();
    D3DRASTER_STATUS st{};
    CHECK(d3d__FUN_0018D660(g(&st)) == kS_OK);
    CHECK((st.InVBlank == 0 || st.InVBlank == 1));
    const uint64_t before = xkrnl::KeQueryInterruptTime();
    D3DDevice_BlockUntilVerticalBlank();
    D3DDevice_BlockUntilVerticalBlank();
    const uint64_t after = xkrnl::KeQueryInterruptTime();
    CHECK(after - before >= 166'833);   // two waits cover at least one whole field
}

namespace {
std::atomic<int> g_game_vblanks{0};
void XCDECL game_vblank(D3DVBLANKDATA*) { ++g_game_vblanks; }   // like 0x0015F9D0: INC [0x265174]; RET
}  // namespace

TEST_CASE("SetVerticalBlankCallback installs and removes the guest callback") {
    D3dFixture f;
    create_jsrf_device();
    g_game_vblanks = 0;
    D3DDevice_SetVerticalBlankCallback(test_support::routine<&game_vblank>());
    xkrnl::LARGE_INTEGER t;
    t.QuadPart = -1'000'000;   // 100 ms
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, g(&t));
    CHECK(g_game_vblanks >= 4);
    D3DDevice_SetVerticalBlankCallback(0);   // FUN_0015F9E0(-1) passes 0
    // A callback that was already running (it had read the pointer before it was cleared) may still count once, as on
    // the Xbox's DPC; two fields later none can be in flight, so count from there.
    xkrnl::LARGE_INTEGER two_fields;
    two_fields.QuadPart = -300'000;   // 30 ms
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, g(&two_fields));
    const int stopped = g_game_vblanks;
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, g(&t));
    CHECK(g_game_vblanks == stopped);
}

namespace {
std::vector<uint64_t> g_presented;
void record_presented(uint64_t frame) {
    g_presented.push_back(frame);
}
}  // namespace

TEST_CASE("Swap reports each presented frame to the frame_presented hook (spec M4b-D8)") {
    D3dFixture f;
    xd3d8::set_services(xd3d8::Services{&f.frames, f.d3d_globals.data(), f.d3d_tables.data(), &record_presented});
    g_presented.clear();
    create_jsrf_device();
    D3DDevice_Swap(0);
    D3DDevice_Swap(0);
    CHECK(g_presented == std::vector<uint64_t>{1, 2});
}
