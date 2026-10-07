// The vblank source (spec M3a §4.6): a 59.94 Hz field clock, a DPC that runs the guest's vblank callback, and waits
// for the next field.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <atomic>

#include "d3d_fixture.h"
#include "vblank.h"

using xd3d8::detail::FieldClock;

TEST_CASE("FieldClock: 60 fields take exactly 1.001 s, and next_field_start is always in the future") {
    FieldClock c(1'000);
    CHECK(c.field_start(0) == 1'000);
    CHECK(c.field_start(60) == 1'000 + 10'010'000);   // 60 fields at 59.94 Hz = 1.001 s, in 100 ns units
    CHECK(c.field_start(1) == 1'000 + 166'833);        // 10,010,000 / 60 = 166,833.33..., rounded down
    CHECK(c.field_at(999) == 0);                       // before t0 counts as field 0
    CHECK(c.field_at(1'000 + 166'833) == 1);
    for (uint64_t t = 1'000; t < 1'000 + 10'010'000; t += 7'919) {
        const uint64_t next = c.next_field_start(t);
        CHECK(next > t);
        CHECK(next - t <= 166'834);
        CHECK(c.field_at(next) == c.field_at(t) + 1);
    }
}

namespace {

std::atomic<int> g_callbacks{0};
std::atomic<uint32_t> g_last_vblank{0};

void XCDECL count_vblank(xd3d8::D3DVBLANKDATA* data) {
    g_last_vblank = data->VBlank;
    ++g_callbacks;
}

}  // namespace

TEST_CASE("the vblank source calls the guest callback about 60 times a second, with the field count") {
    D3dFixture f;
    g_callbacks = 0;
    xd3d8::detail::VblankSource v;
    v.set_callback(test_support::routine<&count_vblank>());
    v.start();
    xkrnl::LARGE_INTEGER half_second;
    half_second.QuadPart = -5'000'000;
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, g(&half_second));
    v.stop();
    const int n = g_callbacks;
    CHECK(n >= 25);   // 29.97 expected; the margins absorb timer-thread scheduling on a loaded machine
    CHECK(n <= 32);
    CHECK(g_last_vblank == uint32_t(n));
    const int after_stop = g_callbacks;
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, g(&half_second));
    CHECK(g_callbacks == after_stop);   // stop() really stops the DPC
}

TEST_CASE("wait_for_next_field returns at the start of the next field") {
    D3dFixture f;
    xd3d8::detail::VblankSource v;
    v.start();
    for (int i = 0; i < 5; ++i) {
        const uint64_t before = xkrnl::KeQueryInterruptTime();
        const uint64_t expected = v.clock().next_field_start(before);
        v.wait_for_next_field();
        const uint64_t after = xkrnl::KeQueryInterruptTime();
        CHECK(after >= expected);
        CHECK(after - before <= 166'834 + 50'000);   // at most one field plus 5 ms of wake-up latency
    }
    v.stop();
}

TEST_CASE("raster status reports InVBlank for line 0 and lines past the active 480") {
    FieldClock c(0);
    using xd3d8::detail::raster_status_at;
    // 525 lines per field at 480p: line = phase * 525. Phase 0 is line 0, which is in vblank.
    CHECK(raster_status_at(c, 0).InVBlank == 1);
    CHECK(raster_status_at(c, 0).ScanLine == 0);
    const uint64_t line_100 = 166'833 * 100 / 525 + 1;
    CHECK(raster_status_at(c, line_100).InVBlank == 0);
    CHECK(raster_status_at(c, line_100).ScanLine == 100);
    const uint64_t line_500 = 166'833 * 500 / 525 + 1;
    CHECK(raster_status_at(c, line_500).InVBlank == 1);
    CHECK(raster_status_at(c, line_500).ScanLine == 0);
}

namespace {

std::atomic<bool> g_in_callback{false};
std::atomic<int> g_slow_callbacks{0};

void XCDECL slow_vblank(xd3d8::D3DVBLANKDATA*) {
    g_in_callback = true;
    xplat_sleep_ns(3'000'000);   // the DPC holds the dispatch lock (DISPATCH_LEVEL) for this whole time
    g_in_callback = false;
    ++g_slow_callbacks;
}

}  // namespace

TEST_CASE("stop() waits for a running vblank callback, and the source can be destroyed right after it") {
    D3dFixture f;
    for (int round = 0; round < 40; ++round) {
        auto* v = new xd3d8::detail::VblankSource();   // freed below, while the timer/DPC thread may still be around
        v->set_callback(test_support::routine<&slow_vblank>());
        v->start();
        for (int i = 0; i < 200 && !g_in_callback; ++i) xplat_sleep_ns(1'000'000);
        v->stop();
        CHECK_MESSAGE(!g_in_callback, "stop() returned while the callback was still running (round ", round, ")");
        const int calls = g_slow_callbacks;
        delete v;   // a DPC still touching the source after stop() would write into freed memory here
        xplat_sleep_ns(20'000'000);   // more than one field: a timer left armed would call back by now
        CHECK(g_slow_callbacks == calls);
    }
}
