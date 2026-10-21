#pragma once
// The resident mirror (spec M18-D4.13). D4.11 draws a quiet vertex buffer's run where it lies in the guest block, which
// is ordinary cached main memory; the GPU reads that slowly. Razor GPU live metrics of heavy (2026-10-19, group 1, the
// same build with --d3d-resident on and off): vertex jobs 95.2 ms a frame (summed over the cores, USSE vertex 13.9%
// busy) reading the guest block against 38.7 ms (34.3% busy) reading the uncached frame arenas, and the GPU active 33.8
// against 22.1 ms a frame. A resident run cannot change while it is named (D4.11 freezes or drains before any write),
// so the mirror copies each run once into GPU-friendly memory (the device's CDRAM pool "resident-mirror") and draws
// from the copy until the resident epoch moves (rhi::note_resident_write: some named buffer was written), when every
// copy is dropped.
//
// Memory reuse: copies are placed one after another. The pool starts over only when the GPU has passed every scene
// that read it (`pool_retired`, the caller's serial check against last_use_serial()) and no draw of the frame being
// built has used it yet (the frame's draws are not submitted, so the GPU has not read them; overwriting would change
// what they draw). Until then a run that needs a new copy is refused (nullptr) and the caller draws it in place, as
// D4.11 did. A run larger than the pool is always refused. A full pool also starts over at a frame's first run (even a
// run it holds), no sooner than kResetFrames after the last start-over: a frame always begins with hits, so without it
// a full pool would keep its first copies until a write moved the epoch.
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <rhi/address_map.h>

namespace rhi::gxm::m17 {

class ResidentMirror {
public:
    struct Stats {
        uint64_t hits = 0;           // runs drawn from an existing copy
        uint64_t copies = 0;         // runs copied
        uint64_t copied_bytes = 0;
        uint64_t refusals = 0;       // runs drawn in place: no room until the GPU passes the pool
        uint64_t resets = 0;         // times the pool started over
    };
    // `copy` writes `bytes` bytes to `dst` (the device passes rhi::copy_run, 64-byte NEON steps for uncached memory).
    using CopyFunction = void (*)(uint8_t* dst, const uint8_t* src, size_t bytes);

    // `pool`: GPU-readable memory of `bytes` bytes, the last kGuardBytes of which stay unused (the GPU's vertex
    // overfetch past a run's end must stay inside the mapping). `frame_budget`: the most bytes copied in one frame; a run
    // past it is drawn in place and copied in a later frame, so a reset never recopies a whole pool on one frame's time.
    void attach(uint8_t* pool, size_t bytes, CopyFunction copy = nullptr, size_t frame_budget = SIZE_MAX);
    bool attached() const { return pool_ != nullptr; }
    // The copy of the run [run, run + bytes) under resident epoch `epoch`, copied now if it has none; nullptr when the
    // caller must draw the run in place. `pool_retired`: the GPU has passed every scene that read the pool.
    const uint8_t* place(const uint8_t* run, size_t bytes, uint64_t epoch, bool pool_retired);
    // After the frame's scenes are submitted, the newest serial: the frame's copies are read until it passes.
    void frame_submitted(uint32_t serial);
    // The serial of the last submitted frame that read the pool; 0 with no use yet.
    uint32_t last_use_serial() const { return last_use_serial_; }
    bool ever_used() const { return ever_used_; }
    const Stats& stats() const { return stats_; }

    static constexpr size_t kGuardBytes = 64;   // the device's overfetch margin (device_vita.cpp, M17-D5)
    // The fewest frames between two start-overs of a full pool at a frame's first run (place()): a working set larger
    // than the pool is then copied about once a second at most.
    static constexpr uint32_t kResetFrames = 60;
    static constexpr size_t kAlignment = 64;    // as the emitter places runs in its slots (draw_vita.cpp kRunAlignment)

private:
    struct Entry {
        const uint8_t* run = nullptr;
        size_t bytes = 0;
        size_t offset = 0;
    };
    uint8_t* pool_ = nullptr;
    size_t usable_ = 0;
    CopyFunction copy_ = nullptr;
    size_t frame_budget_ = SIZE_MAX;
    size_t copied_this_frame_ = 0;
    size_t top_ = 0;
    uint64_t epoch_ = 0;
    bool epoch_set_ = false;
    bool stale_ = false;            // the epoch moved: the copies are dropped, the memory waits for the GPU
    bool full_ = false;             // a copy did not fit: start over once the GPU has passed
    bool used_this_frame_ = false;
    bool ever_used_ = false;
    uint32_t frames_ = 0;              // frame_submitted calls
    uint32_t last_reset_frame_ = 0;
    uint32_t last_use_serial_ = 0;
    AddressMap<uint64_t, Entry> entries_;   // by run address and length (FNV-1a), checked on lookup; no division per lookup on the Cortex-A9 (rhi/address_map.h)
    Stats stats_;
};

}  // namespace rhi::gxm::m17
