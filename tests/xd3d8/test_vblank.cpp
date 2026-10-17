// The vblank source (spec M3a §4.6): a 59.94 Hz field clock, a DPC that runs the guest's vblank callback, waits for
// the next field, and Swap's flip queue (spec M16-D11).
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <atomic>
#include <vector>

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

// Swap's flip queue (spec M16-D11): the original's two-entry fence ring (D3DDevice_Swap 0x00198F10) makes Swap n wait
// for flip n-2 only, and every flip happens at its own field start. These tests drive it with made-up times.
using xd3d8::detail::FlipQueue;

namespace {

// The start of field k of a clock that starts at 0.
uint64_t field(uint64_t k) {
    return FieldClock(0).field_start(k);
}

// One Swap called at `now`: what it waits for (0 for nothing), when it returns, and the flip it queues then.
struct SwapResult {
    uint64_t wait_until;
    uint64_t returns_at;
    uint64_t flip;
};
SwapResult swap_at(FlipQueue& q, const FieldClock& clock, uint64_t now) {
    SwapResult r{};
    r.wait_until = q.wait_target();
    r.returns_at = r.wait_until > now ? r.wait_until : now;
    r.flip = q.queue_flip(clock, r.returns_at);
    return r;
}

}  // namespace

TEST_CASE("FlipQueue: the first two Swaps wait for nothing, and each flip takes its own field") {
    const FieldClock clock(0);
    FlipQueue q;
    // Both Swaps come early in field 0. The NV2A's FLIP_STALL makes each flip wait for a vblank, so the second flip
    // cannot share the first one's field: flip 0 is at field 1 and flip 1 at field 2.
    const SwapResult s0 = swap_at(q, clock, 1'000);
    CHECK(s0.wait_until == 0);
    CHECK(s0.flip == field(1));
    const SwapResult s1 = swap_at(q, clock, 2'000);
    CHECK(s1.wait_until == 0);
    CHECK(s1.flip == field(2));
    // Swap 2 waits for flip 0 (the ring entry Swap 0 wrote), not for flip 1 and not for the next field after its call.
    CHECK(q.wait_target() == field(1));
}

TEST_CASE("FlipQueue: a game faster than the display is held to one frame per field, two flips ahead") {
    const FieldClock clock(0);
    FlipQueue q;
    uint64_t now = 0;
    std::vector<uint64_t> returns;
    for (int n = 0; n < 12; ++n) {
        const SwapResult s = swap_at(q, clock, now);
        returns.push_back(s.returns_at);
        now = s.returns_at + 20'000;   // 2 ms of game work per frame
    }
    // From Swap 2 on, Swap n returns at flip n-2, which is at field n-1: one frame per field (59.94 Hz).
    for (size_t n = 2; n < returns.size(); ++n) CHECK(returns[n] == field(n - 1));
}

TEST_CASE("FlipQueue: a game slower than the display never waits and keeps its own frame time") {
    const FieldClock clock(0);
    FlipQueue q;
    // 50 ms of game work per frame, 0.05 ms short of three fields. The old rule (wait for the next field after each
    // Swap) rounded that up to four fields, 66.7 ms; with the ring the game runs at 20 fps.
    const uint64_t frame = 500'000;
    uint64_t now = 0;
    for (int n = 0; n < 20; ++n) {
        const SwapResult s = swap_at(q, clock, now);
        CHECK(s.returns_at == now);   // flip n-2 is always in the past
        CHECK(s.flip == clock.next_field_start(now));
        now += frame;
    }
}

TEST_CASE("FlipQueue: after a long stall the next flip is at the next field, not behind an old one") {
    const FieldClock clock(0);
    FlipQueue q;
    swap_at(q, clock, 0);
    swap_at(q, clock, 10);
    const uint64_t late = field(300) + 5'000;   // five seconds with no Swap, like a load
    const SwapResult s = swap_at(q, clock, late);
    CHECK(s.returns_at == late);
    CHECK(s.flip == field(301));
    // A Swap right after it waits for nothing (flip 1, at field 2, is long past) but flips one field later.
    const SwapResult t = swap_at(q, clock, late + 1'000);
    CHECK(t.returns_at == late + 1'000);
    CHECK(t.flip == field(302));
    // The next one waits for the flip queued after the stall.
    CHECK(q.wait_target() == field(301));
}

TEST_CASE("FlipQueue: a Swap exactly at a field start flips at the next one, and the following Swap one later") {
    const FieldClock clock(0);
    FlipQueue q;
    // next_field_start is strictly after its argument, so a Swap called exactly at field 3's start flips at field 4.
    CHECK(swap_at(q, clock, field(3)).flip == field(4));
    // The next Swap comes before that flip has happened: it takes field 5, not field 4 again.
    CHECK(swap_at(q, clock, field(3) + 1).flip == field(5));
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
