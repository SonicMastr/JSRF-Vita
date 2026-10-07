#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <cstdint>
#include <cstring>

#include "kernel_fixture.h"
#include "kernel_state.h"
#include "time_util.h"

using namespace xkrnl;

namespace {
int g_apc_calls = 0;
void XBOXAPI count_apc(PVOID, IO_STATUS_BLOCK*, ULONG) {
    ++g_apc_calls;
}
}  // namespace

TEST_CASE("KeQuerySystemTime is UTC in 100 ns units since 1601") {
    KernelFixture f;
    LARGE_INTEGER now{};
    KeQuerySystemTime(g(&now));
    const int64_t expected = detail::system_time_100ns();
    CHECK(now.QuadPart > 132223104000000000);   // later than 2020-01-01
    CHECK(now.QuadPart <= expected);
    CHECK(expected - now.QuadPart < 10'000'000);   // within a second of the host clock
}

TEST_CASE("KeQueryInterruptTime counts 100 ns from kernel start, and KeStallExecutionProcessor busy-waits") {
    KernelFixture f;
    const uint64_t a = KeQueryInterruptTime();
    KeStallExecutionProcessor(2000);   // 2 ms
    const uint64_t b = KeQueryInterruptTime();
    CHECK(b - a >= 19'000);   // at least ~1.9 ms in 100 ns units
}

TEST_CASE("KeDelayExecutionThread sleeps, and an alertable user-mode delay runs queued APCs") {
    KernelFixture f;
    LARGE_INTEGER twenty_ms = relative_ms(20);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeDelayExecutionThread(kUserMode, FALSE, g(&twenty_ms)) == STATUS_SUCCESS);
    CHECK(xplat_monotonic_ns() - before >= 19'000'000);

    g_apc_calls = 0;
    IO_STATUS_BLOCK& iosb = f.block.object<IO_STATUS_BLOCK>();
    detail::state().dispatcher.queue_user_apc(detail::current_thread(),
                                              detail::UserApc{test_support::routine<&count_apc>(), 0,
                                                              test_support::GuestBlock::ptr(&iosb)});
    LARGE_INTEGER one_second = relative_ms(1000);
    CHECK(KeDelayExecutionThread(kUserMode, TRUE, g(&one_second)) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
}

TEST_CASE("a kernel-mode alertable delay does not run user APCs") {
    KernelFixture f;
    g_apc_calls = 0;
    IO_STATUS_BLOCK& iosb = f.block.object<IO_STATUS_BLOCK>();
    detail::state().dispatcher.queue_user_apc(detail::current_thread(),
                                              detail::UserApc{test_support::routine<&count_apc>(), 0,
                                                              test_support::GuestBlock::ptr(&iosb)});
    LARGE_INTEGER ten_ms = relative_ms(10);
    CHECK(KeDelayExecutionThread(kKernelMode, TRUE, g(&ten_ms)) == STATUS_SUCCESS);
    CHECK(g_apc_calls == 0);
}

TEST_CASE("KeTickCount advances once a millisecond after start_services") {
    KernelFixture f;
    void* tick_storage = f.kernel->data_export(156);
    REQUIRE(tick_storage != nullptr);
    auto* tick = static_cast<volatile uint32_t*>(tick_storage);
    f.kernel->start_services();
    f.kernel->start_services();   // a second call does nothing
    xplat_sleep_ns(20'000'000);
    const uint32_t a = *tick;
    xplat_sleep_ns(100'000'000);
    const uint32_t b = *tick;
    CHECK(b - a >= 80);
    // About 100 for a 100 ms sleep. The upper bound only has to catch a clock that runs far too fast (say 10 ticks a
    // millisecond); it is wide because a loaded machine can stretch the sleep itself.
    CHECK(b - a <= 1000);
}

// The conversion KeWaitForSingleObject timeouts and KeSetTimer due times share (spec M2 §4.2).
TEST_CASE("ticks_from_now_100ns: relative, absolute, past and extreme timeouts") {
    CHECK(detail::ticks_from_now_100ns(-5) == 5);                          // relative: the magnitude
    CHECK(detail::ticks_from_now_100ns(0) == 0);                           // zero is "now"
    CHECK(detail::ticks_from_now_100ns(INT64_MIN) == uint64_t(1) << 63);   // -INT64_MIN overflows if done signed
    CHECK(detail::ticks_from_now_100ns(1) == 0);                           // an absolute time long past
    const int64_t ten_seconds = 10 * 10'000'000;
    const uint64_t ahead = detail::ticks_from_now_100ns(detail::system_time_100ns() + ten_seconds);
    CHECK(ahead > uint64_t(ten_seconds) - 10'000'000);   // within a second of 10 s, whatever the machine's load
    CHECK(ahead <= uint64_t(ten_seconds));
}
