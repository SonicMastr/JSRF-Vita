#pragma once
// The vblank source (spec M3a §4.6): a 59.94 Hz field clock on kernel interrupt time, a KTIMER + KDPC that run the
// guest's vblank callback once per field on the kernel's timer/DPC thread, waits until the next field starts, and
// Swap's flip queue (spec M16-D11).
#include <xkrnl/xbox_types.h>

#include <atomic>
#include <cstdint>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

// Field n starts at t0 + n * 10,010,000 / 60 (100 ns units): 60 fields take 1.001 s, which is 59.94 Hz (NTSC). The
// product is computed before dividing, so the rounding of one field never adds up over many.
class FieldClock {
public:
    static constexpr uint64_t kTicksPer60Fields = 10'010'000;   // 1.001 s in 100 ns units
    explicit FieldClock(uint64_t t0 = 0) : t0_(t0) {}
    uint64_t t0() const { return t0_; }
    uint64_t field_start(uint64_t n) const { return t0_ + n * kTicksPer60Fields / 60; }
    // The field that contains time t (0 before t0): the largest n with field_start(n) <= t. field_start rounds down,
    // so the plain (t - t0) * 60 / K would be one field short exactly at a rounded-down start; the largest n with
    // floor(n * K / 60) <= d is floor((60 * (d + 1) - 1) / K) for d = t - t0.
    uint64_t field_at(uint64_t t) const {
        return t < t0_ ? 0 : (60 * (t - t0_ + 1) - 1) / kTicksPer60Fields;
    }
    // The start of the first field that begins strictly after t.
    uint64_t next_field_start(uint64_t t) const;

private:
    uint64_t t0_;
};

// The original Swap's two-entry fence ring (spec M16-D11), on the field clock with an infinitely fast GPU.
// D3DDevice_Swap (0x00198F10) keeps two fence times at device +0x2068, indexed by its swap counter (device +0x2ABC):
// Swap n waits (D3D_BlockOnTime, 0x00191440) for the fence Swap n-2 stored after pushing its flip (0x00198ED0, after
// 0x00198DC0's FLIP_STALL), then pushes its own flip and stores its own fence in the same entry. So Swap n waits only
// until flip n-2 has happened, never for the next field, and the first two Swaps wait for nothing. FLIP_STALL holds
// the GPU until a vblank, so every flip takes a field of its own: flip n happens at the first field start after both
// Swap n and flip n-1. Only the thread that calls Swap uses a FlipQueue (no lock).
class FlipQueue {
public:
    // The time the next Swap must wait until before it flips: flip n-2 for Swap n, 0 (nothing) for the first two.
    // Swap waits only when this is later than now.
    uint64_t wait_target() const { return flips_[swaps_ & 1]; }
    // Queues the next Swap's flip, called at `now` once its wait is over, and returns the flip's time. A flip time is
    // never 0 (next_field_start is strictly after a time >= 0), so 0 can mean "no flip" in wait_target().
    uint64_t queue_flip(const FieldClock& clock, uint64_t now);

private:
    // flips_[n & 1] is Swap n's flip, for the latest two Swaps: the ring's two entries, read and written with the
    // same parity as the original's (swaps - 1) & 1 before and swaps & 1 after its increment.
    uint64_t flips_[2] = {0, 0};
    uint64_t swaps_ = 0;
};

// The scan position at time t, as D3D's raster-status function reports it (FUN_0018D660, notes §1 row 0x0018D660):
// 525 lines per field at 480p, line = phase * 525; InVBlank with ScanLine 0 for line 0 and lines from 480 on.
D3DRASTER_STATUS raster_status_at(const FieldClock& clock, uint64_t t);

class VblankSource {
public:
    VblankSource() = default;
    VblankSource(const VblankSource&) = delete;
    VblankSource& operator=(const VblankSource&) = delete;

    // Starts the field clock at the current interrupt time and arms the timer for field 1. The timer, its DPC and
    // the callback's D3DVBLANKDATA come from the kernel pool (spec M14-D5: kernel objects live in guest memory).
    void start();
    // Cancels the timer and removes the DPC at DISPATCH_LEVEL. DPCs run under the dispatch lock, so this waits for one
    // that is running and none can start afterwards; then it gives the pool memory back, and the source may be
    // destroyed once it returns. Safe to call when not started.
    void stop();
    void set_callback(D3DVBLANKCALLBACK callback) { callback_ = callback; }
    void note_swap() { ++swaps_; }

    const FieldClock& clock() const { return clock_; }
    uint32_t fields() const { return fields_; }
    // Blocks the calling guest thread until the next field starts (KeDelayExecutionThread, kernel mode, not alertable).
    void wait_for_next_field() const;
    // Swap's wait with PresentationInterval ONE, on the Swap caller's thread only. With flip_queue_pacing(), the
    // original's fence ring: it waits until flip n-2 when that is still ahead (and makes no kernel call otherwise),
    // then queues flip n (spec M16-D11). Without it (deterministic mode), M3a's wait for the next field, call for call.
    void wait_for_swap();
    // Whether Swap paces with the flip queue: decided by start(), true in normal mode, false in deterministic mode
    // (a kernel with a virtual clock, spec M4b-D4), whose hash logs depend on every wait staying as it was.
    bool flip_queue_pacing() const { return flip_queue_pacing_; }
    const FlipQueue& flip_queue() const { return flips_; }

private:
    // The DPC routine, a host routine (spec M14-D5): args are the KDPC, its context (this source's host context id)
    // and the two system arguments.
    static uint32_t on_dpc(const uint32_t* args, uint32_t count);
    void arm_next();

    FieldClock clock_;
    // In the kernel pool while started, else null.
    xkrnl::KTIMER* timer_ = nullptr;
    xkrnl::KDPC* dpc_ = nullptr;
    D3DVBLANKDATA* data_ = nullptr;
    uint32_t context_ = 0;   // xkrnl::host_context(this)
    std::atomic<bool> running_{false};
    std::atomic<D3DVBLANKCALLBACK> callback_{0};
    std::atomic<uint32_t> fields_{0};
    std::atomic<uint32_t> swaps_{0};
    // Touched only by start() and the thread that calls Swap (the game's main thread), never by the DPC.
    bool flip_queue_pacing_ = false;
    FlipQueue flips_;
};

}  // namespace xd3d8::detail
