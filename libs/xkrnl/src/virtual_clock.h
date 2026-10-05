#pragma once
// The virtual clock of deterministic mode (spec M4b-D4). It replaces host time for everything the guest can read:
// interrupt time, KeQueryInterruptTime, the QPC replacement (xapi), KeTickCount, system time (from a fixed epoch),
// dispatcher deadlines (Task 5), KTIMER/DPC expiry and KeStallExecutionProcessor (survey §2, T1-T11). It moves only:
//   (a) when no guest thread can run, to the earliest pending deadline (the run token does this, Task 5), and
//   (b) by kReadStepNs on every guest-visible read, so the guest's QPC-bounded spins (CRI 0x001415E5, 0x00141640;
//       survey §2) end.
// Only the run token's holder moves it (Task 5); other host threads only read it (amendment A5), hence the atomic.
// The moves are atomic read-modify-writes anyway, so no step is lost if two threads ever step at once.
#include <atomic>
#include <cstdint>

namespace xkrnl::detail {

// 2001-11-15 00:00:00 UTC in Xbox system time, 100 ns units since 1601-01-01 (spec M4b-D4's epoch): 11641 days after
// 1970-01-01 (1,005,782,400 s), plus kUnixEpochIn100ns.
constexpr int64_t kDeterministicEpoch100ns = 126'502'560'000'000'000;

class VirtualClock {
public:
    static constexpr uint64_t kReadStepNs = 1'000;   // spec M4b-D4 (b): 1 us per read

    // `tick_count` is KeTickCount's storage (a data export the guest reads directly); it is written whenever the
    // clock moves, with whole milliseconds, instead of by a 1 ms thread.
    explicit VirtualClock(volatile uint32_t* tick_count = nullptr);

    uint64_t now_ns() const { return now_.load(); }
    uint64_t read_ns();             // a guest-visible read: the time now; then the clock moves kReadStepNs on
    void advance_to(uint64_t ns);   // an earlier value is ignored: the clock never goes back
    void advance_by(uint64_t ns);

private:
    void publish_tick_count(uint64_t ns);
    std::atomic<uint64_t> now_{0};
    volatile uint32_t* tick_count_;
};

}  // namespace xkrnl::detail
