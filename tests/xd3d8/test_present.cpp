// Clear and Swap: what reaches the render thread (spec M3a §4.3, M3a-D2).
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <atomic>
#include <regex>
#include <string>
#include <vector>

#include "d3d_fixture.h"
#include "recorder.h"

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

// Spec M16-D11: in normal mode Swap n with interval ONE waits only for flip n-2, the entry of the original's two-entry
// fence ring (D3DDevice_Swap 0x00198F10) that Swap n-2 wrote.
TEST_CASE("Swap with interval ONE waits for the flip two Swaps back, not for the next field") {
    D3dFixture f;
    create_jsrf_device();
    const detail::VblankSource& vblank = detail::device().vblank;
    REQUIRE(vblank.flip_queue_pacing());   // a normal-mode kernel (no virtual clock)
    const uint64_t start = xkrnl::KeQueryInterruptTime();
    D3DDevice_Swap(0);
    D3DDevice_Swap(0);
    // The first two Swaps wait for nothing: both return before the second field after the first call (the old rule
    // waited for the next field after each, so the second could not return before then).
    const uint64_t two_swaps = xkrnl::KeQueryInterruptTime();
    CHECK(two_swaps < vblank.clock().field_start(vblank.clock().field_at(start) + 2));
    // Swap 2 waits for flip 0, the first field start after Swap 0, and not much longer.
    const uint64_t flip0 = vblank.flip_queue().wait_target();
    CHECK(flip0 == vblank.clock().next_field_start(start));
    D3DDevice_Swap(0);
    const uint64_t after = xkrnl::KeQueryInterruptTime();
    CHECK(after >= flip0);
    CHECK(after - flip0 <= 80'000);   // wake-up latency
}

TEST_CASE("Swap with interval ONE does not wait when the flip two Swaps back is past") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_Swap(0);
    D3DDevice_Swap(0);
    // A game frame longer than two fields: three waits for the next field put the clock past both flips queued above.
    for (int i = 0; i < 3; ++i) D3DDevice_BlockUntilVerticalBlank();
    const detail::VblankSource& vblank = detail::device().vblank;
    const uint64_t before = xkrnl::KeQueryInterruptTime();
    REQUIRE(vblank.flip_queue().wait_target() <= before);
    D3DDevice_Swap(0);
    const uint64_t after = xkrnl::KeQueryInterruptTime();
    // The old rule would have slept until the next field; this Swap returns within the field it was called in.
    CHECK(after < vblank.clock().next_field_start(before));
}

TEST_CASE("Swap with interval IMMEDIATE never waits and queues no flip") {
    D3dFixture f;
    D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    p.FullScreen_PresentationInterval = kPresentIntervalImmediate;
    xmem::GuestAddr device = 0;
    REQUIRE(Direct3D_CreateDevice(0, 1, 0, 0x40, g(&p), g(&device)) == kS_OK);
    const uint64_t before = xkrnl::KeQueryInterruptTime();
    for (int i = 0; i < 5; ++i) D3DDevice_Swap(0);
    const uint64_t after = xkrnl::KeQueryInterruptTime();
    CHECK(after - before < 166'833);   // five Swaps in less than one field
    CHECK(detail::device().vblank.flip_queue().wait_target() == 0);
}

TEST_CASE("the vblank source paces Swap with the flip queue only in normal mode (spec M16-D11)") {
    {
        D3dFixture f;
        detail::VblankSource v;
        v.start();
        CHECK(v.flip_queue_pacing());
        v.stop();
    }
    {
        // Deterministic mode (a virtual clock, spec M4b-D4) keeps M3a's wait for the next field, so hash logs stay
        // what they were.
        KernelFixture f({}, /*deterministic=*/true);
        detail::VblankSource v;
        v.start();
        CHECK_FALSE(v.flip_queue_pacing());
        v.stop();
    }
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

namespace {
std::vector<std::string> g_swap_events;
void swap_began() { g_swap_events.push_back("began"); }
void swap_ended(uint64_t frame) { g_swap_events.push_back("ended " + std::to_string(frame)); }
}  // namespace

// Spec M18-D1 (--game-phase-timers): the draw phase ends at Swap's entry, and the swap phase at its exit, after the
// pacing wait; the exit reports the frame Swap presented.
TEST_CASE("M18-D1: Swap calls its observers first and last, once each, with the frame it presented") {
    D3dFixture f;
    create_jsrf_device();
    g_swap_events.clear();
    xd3d8::set_swap_observers(&swap_began, &swap_ended);
    const DWORD first = D3DDevice_Swap(0);
    const DWORD second = D3DDevice_Swap(0);
    xd3d8::set_swap_observers(nullptr, nullptr);
    D3DDevice_Swap(0);   // none once cleared
    CHECK(g_swap_events == std::vector<std::string>{"began", "ended " + std::to_string(first), "began",
                                                     "ended " + std::to_string(second)});
}

namespace {
std::vector<uint64_t> g_finished;
rhi::FrameQueue* g_finished_queue = nullptr;
bool g_finished_before_push = true;
void record_finished(const rhi::FrameList& frame) {
    g_finished.push_back(frame.frame_number());
    // The test pops every frame after its Swap, so a queue that holds a frame here means the push came first.
    if (g_finished_queue->queued_for_ns() != 0) g_finished_before_push = false;
}
}  // namespace

// Spec M18-D10 (--frame-digest-log): the frame is digested before the FrameQueue sees it, so a dropped frame has its
// line too.
TEST_CASE("M18-D10: Swap reports each finished frame to frame_finished once, before the push") {
    D3dFixture f;
    create_jsrf_device();
    g_finished.clear();
    g_finished_queue = &f.frames;
    g_finished_before_push = true;
    xd3d8::set_frame_finished(&record_finished);
    rhi::FrameList popped;
    for (int i = 0; i < 3; ++i) {
        D3DDevice_Clear(0, nullptr, 0xF0, 0, 1.0f, 0);
        D3DDevice_Swap(0);
        REQUIRE(f.frames.pop_wait(popped, 0));
    }
    xd3d8::set_frame_finished(nullptr);
    D3DDevice_Swap(0);   // none once cleared
    CHECK(g_finished == std::vector<uint64_t>{1, 2, 3});
    CHECK(g_finished_before_push);
}

// Spec M18-D10: the recorder's three lines, logged every 600 frames, at census windows' edges and at exit, in each mode.
// Every count has its place whatever the mode; a count the mode does not have reads 0. In thread mode the recorder
// thread is in the census registry as "d3d recorder" (spec M18-D10's census row).
TEST_CASE("M18-D10: the d3d recorder lines name the mode and every count, in each mode") {
    const std::regex recorder_line(
        R"(d3d recorder: (inline|deferred|thread), ring \d+ KiB, packets \d+ \(\d+\.\d\d MiB\), check points \d+, )"
        R"(waits: room \d+ \(\d+\.\d\d ms\), oversize \d+ \(\d+\.\d\d ms\), lag \d+ \(\d+\.\d\d ms\); )"
        R"(boosts \d+ \(\d+\.\d\d ms\), timeout wakes \d+, log drops \d+, back block peak \d+, scratch peak \d+, )"
        R"(vertex pool peak \d+/\d+)");
    const std::regex wakes_line(
        R"(d3d recorder wakes: frame \d+, check points \d+, posts \d+, held posts \d+, back sleeps \d+, )"
        R"(front waits \d+ \(\d+\.\d\d ms\), timeout wakes \d+, oversize \d+ \(\d+\.\d\d MiB\))");
    const std::regex faults_line(
        R"(d3d recorder faults: lost wakes 0, foreign entries 0, back heap allocations after frame 600 0 )"
        R"(\(pool \d+, scratch 0, block 0\))");
    const struct {
        xd3d8::RecorderMode mode;
        const char* name;
    } modes[] = {{xd3d8::RecorderMode::Inline, "inline"},
                 {xd3d8::RecorderMode::Deferred, "deferred"},
                 {xd3d8::RecorderMode::Thread, "thread"}};
    for (const auto& m : modes) {
        INFO(m.name);
        xd3d8::set_recorder_mode(m.mode, 1u << 20);
        {
            D3dFixture f;
            create_jsrf_device();
            D3DDevice_Clear(0, nullptr, 0x1, 0, 1.0f, 0);
            D3DDevice_Swap(0);
            D3DDevice_Swap(0);
            xd3d8::stop_recorder();
            const detail::Device& d = detail::device();
            const std::string line = detail::format_recorder_line(d);
            INFO(line);
            CHECK(std::regex_match(line, recorder_line));
            CHECK(line.find(std::string("d3d recorder: ") + m.name + ",") == 0);
            CHECK((line.find("ring 0 KiB") != std::string::npos) == (m.mode == xd3d8::RecorderMode::Inline));
            const std::string wakes = detail::format_recorder_wakes_line(d);
            INFO(wakes);
            CHECK(std::regex_match(wakes, wakes_line));
            CHECK(wakes.find("frame 2,") != std::string::npos);   // the last Swap's frame
            // The front's Present check points post a sleeping back; inline and deferred modes have no handshake.
            CHECK((wakes.find("check points 0,") != std::string::npos) == (m.mode != xd3d8::RecorderMode::Thread));
            const std::string faults = detail::format_recorder_faults_line(d);
            INFO(faults);
            CHECK(std::regex_match(faults, faults_line));
            bool registered = false;
            std::vector<xplat_thread_record> records(xplat_thread_registry(nullptr, 0));
            records.resize(xplat_thread_registry(records.data(), records.size()));
            for (const xplat_thread_record& r : records) registered = registered || std::string(r.name) == "d3d recorder";
            CHECK(registered == (m.mode == xd3d8::RecorderMode::Thread));
        }
        xd3d8::set_recorder_mode(xd3d8::RecorderMode::Inline, 0);
    }
}
