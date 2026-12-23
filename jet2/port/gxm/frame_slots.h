#pragma once
// Frame slot allocation: the memory a frame's dynamic vertices, indices and uniform blocks are written into, read by
// the GPU until that frame's fragments are done. Only the Recorder (encode.h) allocates in it; the blocks are written by
// the render thread, from the recorder's fill records (records.h), or by the recorder itself.
//
// Memory: one block of kSlots * slot_bytes, mapped once for the GPU (read), uncached main memory (the CPU writes it
// every frame; memory.h's frame-slot budget). Offsets are from the block's start: base() + offset is the pointer.
//
// Slots are taken in order. begin_frame(serial) takes the next one; a frame that fills its slot continues into the one
// after (our M17 slot ring's rule, libs/rhi/src/gxm/m17/slot_ring.h), which costs no memory that would otherwise
// idle. Overflow policy, so that no draw is dropped silently: a frame that needs a slot the GPU still reads gets
// nullptr with waiting_can_help() true, and the caller waits for blocking_serial() (sceGxmNotificationWait), calls
// retire(), and asks again (a stall, counted). A single request larger than a slot, or a frame that has filled every
// slot, gets nullptr with waiting_can_help() false (counted in stats().refused): the caller must report it.
//
// Threads: one producer calls everything but retire(); retire() may be called from another thread (the one that sees
// the GPU's notifications).
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "memory.h"

namespace jet2gxm {

struct FrameSlotStats {
    uint64_t frame_bytes = 0;     // of the current frame, alignment padding included
    uint64_t peak_bytes = 0;      // of any frame
    uint64_t spilled_slots = 0;   // extra slots taken by frames that overflowed
    uint64_t stalls = 0;          // times a slot was still with the GPU
    uint64_t refused = 0;         // requests that can never be served
};

class FrameSlots {
public:
    static constexpr uint32_t kSlots = 3;
    // The SGX may read 3 bytes past the last attribute, so a slot's end is never used (M17 slot_ring.h).
    static constexpr uint32_t kGuardBytes = 16;

    // `base` is page aligned and holds kSlots * slot_bytes.
    FrameSlots(uint8_t* base, uint32_t slot_bytes) : base_(base), slot_bytes_(slot_bytes) {}

    // Starts frame `serial` (serials rise by one a frame and wrap). False: the next slot is still read by the GPU.
    bool begin_frame(uint32_t serial);
    // Bytes of the current frame, aligned to `align` (a power of two), and their offset from base().
    void* alloc(size_t bytes, uint32_t align, uint32_t& offset);  // one block of any of the three kinds
    void* alloc_vertices(size_t bytes, uint32_t align, uint32_t& offset) { return alloc(bytes, align, offset); }
    void* alloc_indices(size_t bytes, uint32_t align, uint32_t& offset) { return alloc(bytes, align, offset); }
    void* alloc_uniforms(size_t bytes, uint32_t align, uint32_t& offset) { return alloc(bytes, align, offset); }
    // The GPU has finished frame `serial` (and every earlier one). Older reports are ignored.
    void retire(uint32_t serial);

    bool waiting_can_help() const { return waiting_can_help_; }
    uint32_t blocking_serial() const { return blocking_serial_; }   // the frame to wait for after a stall
    uint8_t* base() const { return base_; }
    const FrameSlotStats& stats() const { return stats_; }

private:
    struct Slot {
        uint32_t serial = 0;   // the last frame that used it
        bool used = false;
    };
    bool held_by_gpu(const Slot& slot) const;
    bool take_next_slot(uint32_t serial);   // false: held by the GPU (blocking_serial_ set)

    uint8_t* base_;
    uint32_t slot_bytes_;
    Slot slots_[kSlots];
    uint32_t next_ = 0;            // the slot to take next
    uint32_t current_ = 0;         // the slot being written
    uint32_t head_ = 0;            // bytes used of the current slot
    uint32_t frame_ = 0;           // the current frame's serial
    uint32_t frame_slots_ = 0;     // slots the current frame holds; 0: no frame
    bool started_ = false;
    bool waiting_can_help_ = false;
    uint32_t blocking_serial_ = 0;
    std::atomic<uint32_t> completed_{0};
    FrameSlotStats stats_;
};

}  // namespace jet2gxm
