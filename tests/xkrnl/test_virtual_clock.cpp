// The virtual clock (spec M4b-D4; plan Task 4): one clock in the kernel feeds every time source the guest can read in
// deterministic mode. The reads that step the clock are made on a guest thread, which holds the run
// token; the test's main thread only waits for it.
#include <doctest/doctest.h>
#include <xapi/time.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <cstdint>
#include <optional>
#include <thread>

#include "io_constants.h"
#include "kernel_fixture.h"
#include "kernel_state.h"
#include "virtual_clock.h"

using namespace xkrnl;

TEST_CASE("the virtual clock moves only when told to, and a read steps it by 1 us (spec M4b-D4)") {
    volatile uint32_t tick = 0xFFFFFFFF;
    detail::VirtualClock clock(&tick);
    CHECK(clock.now_ns() == 0);
    CHECK(tick == 0);              // KeTickCount is written from the start
    CHECK(clock.read_ns() == 0);   // a read returns the time, then steps
    CHECK(clock.read_ns() == 1000);
    CHECK(clock.now_ns() == 2000);
    clock.advance_to(5'000'000);
    CHECK(clock.now_ns() == 5'000'000);
    CHECK(tick == 5);              // milliseconds
    clock.advance_to(1'000);       // never backwards
    CHECK(clock.now_ns() == 5'000'000);
    clock.advance_by(999'999);
    CHECK(clock.now_ns() == 5'999'999);
    CHECK(tick == 5);              // whole milliseconds only
    clock.advance_by(1);
    CHECK(tick == 6);
}

TEST_CASE("clock steps from several threads are never lost (read-modify-write)") {
    detail::VirtualClock clock;
    constexpr int kStepsPerThread = 20000;
    auto stepper = [&clock] {
        for (int i = 0; i < kStepsPerThread; ++i) {
            clock.read_ns();
            clock.advance_by(3);
        }
    };
    std::thread a(stepper), b(stepper), c(stepper);
    a.join();
    b.join();
    c.join();
    CHECK(clock.now_ns() == uint64_t(3) * kStepsPerThread * (detail::VirtualClock::kReadStepNs + 3));
}

TEST_CASE("the deterministic epoch is 2001-11-15 00:00 UTC in Xbox system time (spec M4b-D4)") {
    // 1970-01-01 to 2001-01-01 is 31 years with 8 leap days (1972 ... 2000) = 11323 days; Jan-Oct 2001 are 304 days
    // and 14 more reach Nov 15: 11641 days.
    CHECK(detail::kDeterministicEpoch100ns == detail::kUnixEpochIn100ns + int64_t(11641) * 86400 * 10'000'000);
    CHECK(detail::kDeterministicEpoch100ns == 126'502'560'000'000'000);
}

namespace {

struct ClockReadings {
    uint64_t interrupt[4] = {};
    int64_t qpc = 0;
    int64_t system = 0;
};
ClockReadings g_readings;

void XBOXAPI read_every_clock(PVOID) {
    ClockReadings& r = g_readings;
    r.interrupt[0] = KeQueryInterruptTime();   // at 0
    r.interrupt[1] = KeQueryInterruptTime();   // 1 us later: 10 in 100 ns units
    xapi::QueryPerformanceCounter(g(&r.qpc));   // at 2 us
    r.interrupt[2] = KeQueryInterruptTime();   // at 3 us
    LARGE_INTEGER now{};
    KeQuerySystemTime(g(&now));                   // at 4 us; system time does not step
    r.system = now.QuadPart;
    KeStallExecutionProcessor(5000);           // 5 ms of virtual time, no host wait
    r.interrupt[3] = KeQueryInterruptTime();   // at 5,004 us
}

int g_dpc_runs = 0;
KIRQL g_dpc_irql = 0;
uint32_t g_dpc_system_time_low = 0;

void XBOXAPI count_dpc(KDPC*, PVOID, PVOID argument1, PVOID) {
    ++g_dpc_runs;
    g_dpc_irql = detail::current_thread().kpcr[kpcr_off::Irql];
    g_dpc_system_time_low = uint32_t(uintptr_t(argument1));
}

}  // namespace

TEST_CASE("in deterministic mode every guest time source reads the virtual clock (spec M4b-D4)") {
    KernelFixture f({}, /*deterministic=*/true);
    g_readings = {};
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0, 0, nullptr, test_support::routine<&read_every_clock>(), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    NtClose(thread);
    CHECK(g_readings.interrupt[0] == 0);
    CHECK(g_readings.interrupt[1] == 10);
    CHECK(g_readings.qpc == 1466);   // 2000 ns at 733,333,333 Hz is 1466.67 ticks, rounded down
    CHECK(g_readings.interrupt[2] == 30);
    CHECK(g_readings.system == detail::kDeterministicEpoch100ns + 40);
    CHECK(g_readings.interrupt[3] == 50'040);
    // KeTickCount follows the clock (5.005 ms now); no 1 ms thread writes it.
    CHECK(*static_cast<volatile uint32_t*>(f.kernel->data_export(156)) == 5);
    CHECK(f.kernel->virtual_time_ns() == std::optional<uint64_t>(5'005'000));
}

TEST_CASE("in deterministic mode no thread expires timers: service() does, at the clock's time (spec M4b-D4, D5)") {
    KernelFixture f({}, /*deterministic=*/true);
    f.kernel->start_services();   // starts nothing in deterministic mode
    g_dpc_runs = 0;
    detail::KernelState& k = detail::state();
    KTIMER& timer = test_support::GuestBlock::current()->object<KTIMER>();
    KDPC& dpc = test_support::GuestBlock::current()->object<KDPC>();
    KeInitializeTimerEx(g(&timer), NotificationTimer);
    KeInitializeDpc(g(&dpc), test_support::routine<&count_dpc>(), 0);
    KeSetTimer(g(&timer), relative_ms(4), g(&dpc));
    CHECK(k.timers.earliest_due_100ns() == std::optional<uint64_t>(40'000));   // the clock is at 0
    xplat_sleep_ns(20'000'000);   // 20 ms of host time pass, but no timer thread runs
    k.timers.service(detail::current_thread(), detail::interrupt_time_100ns(k));
    CHECK(g_dpc_runs == 0);
    CHECK(timer.Header.SignalState == 0);
    k.clock->advance_to(4'000'000);
    // The timer is due now. A timer/DPC thread (started by start_services in normal mode) would notice within its
    // 4 ms poll and run the DPC by itself; in deterministic mode nothing does until service() is called.
    xplat_sleep_ns(20'000'000);
    CHECK(g_dpc_runs == 0);
    CHECK(timer.Header.SignalState == 0);
    k.timers.service(detail::current_thread(), detail::interrupt_time_100ns(k));
    CHECK(g_dpc_runs == 1);
    CHECK(g_dpc_irql == DISPATCH_LEVEL);
    CHECK(timer.Header.SignalState == 1);
    // SystemArgument1 is the low dword of the system time at expiry: the epoch plus 4 ms.
    CHECK(g_dpc_system_time_low == uint32_t((detail::kDeterministicEpoch100ns + 40'000) & 0xFFFFFFFF));
    CHECK_FALSE(k.timers.earliest_due_100ns().has_value());
}

TEST_CASE("service() restores the IRQL it raised from, so a guest thread at APC_LEVEL stays there (pre-flight P20)") {
    KernelFixture f({}, /*deterministic=*/true);
    g_dpc_runs = 0;
    detail::KernelState& k = detail::state();
    KTIMER& timer = test_support::GuestBlock::current()->object<KTIMER>();
    KDPC& dpc = test_support::GuestBlock::current()->object<KDPC>();
    KeInitializeTimerEx(g(&timer), NotificationTimer);
    KeInitializeDpc(g(&dpc), test_support::routine<&count_dpc>(), 0);
    KeSetTimer(g(&timer), relative_ms(1), g(&dpc));
    k.clock->advance_to(1'000'000);
    detail::ThreadContext& self = detail::current_thread();
    REQUIRE(KfRaiseIrql(APC_LEVEL) == PASSIVE_LEVEL);
    k.timers.service(self, detail::interrupt_time_100ns(k));
    CHECK(g_dpc_runs == 1);
    CHECK(g_dpc_irql == DISPATCH_LEVEL);              // the DPC ran at DISPATCH_LEVEL
    CHECK(self.kpcr[kpcr_off::Irql] == APC_LEVEL);    // and the caller is back where it was, not at PASSIVE_LEVEL
    KfLowerIrql(PASSIVE_LEVEL);
}

TEST_CASE("in deterministic mode an absolute due time is measured against the epoch-based system time (spec M4b-D4)") {
    KernelFixture f({}, /*deterministic=*/true);
    detail::KernelState& k = detail::state();
    KTIMER& timer = test_support::GuestBlock::current()->object<KTIMER>();
    KeInitializeTimerEx(g(&timer), NotificationTimer);
    LARGE_INTEGER due;
    due.QuadPart = detail::kDeterministicEpoch100ns + 40'000;   // 4 ms after the epoch, i.e. after the clock's start
    KeSetTimer(g(&timer), due, nullptr);
    CHECK(k.timers.earliest_due_100ns() == std::optional<uint64_t>(40'000));
    KeCancelTimer(g(&timer));
}

namespace {

void check_is_epoch(const char* what, const LARGE_INTEGER& time) {
    INFO(what);
    CHECK(time.QuadPart == detail::kDeterministicEpoch100ns);
}

void check_file_times(const char* path) {
    XPath p(path);
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(g(&h), GENERIC_READ, p.get(), g(&iosb), nullptr, 0, 0, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT) ==
            STATUS_SUCCESS);
    FILE_NETWORK_OPEN_INFORMATION info{};
    REQUIRE(NtQueryInformationFile(h, g(&iosb), g(&info), sizeof info, FileNetworkOpenInformation) == STATUS_SUCCESS);
    check_is_epoch("creation", info.CreationTime);
    check_is_epoch("last access", info.LastAccessTime);
    check_is_epoch("last write", info.LastWriteTime);
    check_is_epoch("change", info.ChangeTime);
    NtClose(h);
}

// Lists the first entry of `path` (a directory) and checks its four times.
void check_listing_times(const char* path) {
    XPath dir(path);
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, dir.get(), g(&iosb), FILE_SHARE_READ, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    alignas(8) uint8_t buffer[0x200];
    XString all("*");
    REQUIRE(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                                 all.get(), FALSE) == STATUS_SUCCESS);
    const auto* e = reinterpret_cast<const FILE_DIRECTORY_INFORMATION*>(buffer);
    check_is_epoch("listing creation", e->CreationTime);
    check_is_epoch("listing last access", e->LastAccessTime);
    check_is_epoch("listing last write", e->LastWriteTime);
    check_is_epoch("listing change", e->ChangeTime);
    NtClose(h);
}

}  // namespace

TEST_CASE("in deterministic mode every file reports the epoch as its times (amendment A3)") {
    KernelFixture f({}, /*deterministic=*/true);
    write_host_file(f.root / "userdata" / "hdd" / "times.txt", "x");
    write_host_file(f.root / "data" / "disc.txt", "y");   // the D: drive, the point of A3: disc files are the game's
    check_file_times("\\Device\\Harddisk0\\Partition1\\times.txt");
    check_file_times("\\Device\\CdRom0\\disc.txt");
    check_listing_times("\\Device\\Harddisk0\\Partition1\\");
    check_listing_times("\\Device\\CdRom0\\");
}

TEST_CASE("in normal mode there is no virtual clock and the QPC replacement reads host time") {
    KernelFixture f;
    CHECK(detail::state().clock == nullptr);
    CHECK_FALSE(read_virtual_clock_ns().has_value());
    CHECK_FALSE(f.kernel->virtual_time_ns().has_value());
    int64_t a = 0, b = 0;
    xapi::QueryPerformanceCounter(g(&a));
    xplat_sleep_ns(2'000'000);
    xapi::QueryPerformanceCounter(g(&b));
    CHECK(b - a >= 1'400'000);   // at least 2 ms at 733 MHz, minus rounding: host time moved it
}
