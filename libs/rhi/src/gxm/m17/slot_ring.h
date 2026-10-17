#pragma once
// M17 native GXM renderer: the three frame slots and their wrap-safe serials (spec M17-D5; plan Task 7).
//
// The backend copies each frame's vertex runs, index runs, generated indices and uniform blocks into one of three
// slots of uncached contiguous memory, and the GPU reads them while the frame renders. A slot may be written again
// only after the fragment notification of the last scene that used it has been reached, and that is all this class
// decides: it hands out byte ranges and says which slots are free. It owns no memory and calls no libgxm, so the
// Vita core maps a Span (slot, offset) onto its own mapped block.
//
// Serials. Every scene that signals a notification carries a serial; the GPU stores the serial of each scene it
// finishes into one notification word, and scenes finish in submission order. A serial is *pending* while the word has
// not reached it, compared wrap-safe (spec M17-D5):
//     uint32_t(notified - submitted) >= 0x80000000u
//
// A frame. begin_frame(serial) takes the serial of the frame's LAST scene (the backend knows it, because it plans
// every scene of the frame before executing any). The frame fills its first slot, and when a reservation does not fit
// it continues into the next slot of the ring, after that slot's own wait; a frame may span two slots and no more.
// end_frame() tags every slot the frame touched with that serial, so both retire together when its last scene is done.
// There is no mid-scene flush: it would retire only the vertex data while the slot also holds the fragment uniforms.
//
// Waiting. reserve() never blocks. When it needs a slot that is still pending it returns nullopt and
// waiting_can_help() is true; the caller waits for the NEWEST submitted serial (sceGxmNotificationWait completes only
// when the word equals the value, so a wait on an older serial the GPU has passed never returns, spec M17-D2), calls
// retired() with the notification word it read, and reserves again. This class names no serial to wait on, on purpose.
// When the frame can never fit (a request over one slot, a frame over two slots), it returns nullopt with
// waiting_can_help() false, and stats() names the bytes (spec M17-D5: "fails execute() with the bytes named").
//
// Every slot ends in a guard of `guard_bytes` (16, spec M17-D5): the SGX may read up to 3 bytes past an attribute, so
// no reservation may reach into it. The caller zeroes the guard once; guard_offset() says where it starts.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace rhi::gxm::m17 {

// The zero guard that ends every frame slot (spec M17-D5): the SGX may read up to 3 bytes past an attribute (gxm/defs.h),
// so these bytes must exist and be defined. vita::write_static_memory zeroes them once; nothing else writes them.
constexpr size_t kSlotGuardBytes = 16;

// True while the scene with serial `submitted` has not finished, given the notification word `notified`.
inline bool serial_pending(uint32_t notified, uint32_t submitted) {
    return uint32_t(notified - submitted) >= 0x80000000u;
}

// One slot's size in bytes. The caller keeps the slot's base address; offsets in a Span are relative to it.
struct Region {
    size_t size = 0;
};

struct Span {
    size_t slot = 0;
    size_t offset = 0;
    size_t size = 0;
};

enum class SlotState : uint8_t {
    Free,      // may be written
    Open,      // the current frame is writing it
    Pending,   // a finished frame's scenes may still read it until `slot_serial` is reached
};

struct SlotStats {
    uint64_t frames = 0;             // begin_frame calls
    uint64_t overflows = 0;          // frames' continuations into a second slot (spec log: "GXM slots: overflows")
    uint64_t blocked = 0;            // reserve() calls that had to wait for a pending slot
    uint64_t failures = 0;           // reserve() calls that can never fit
    size_t failed_bytes = 0;         // the last failure: the frame's bytes so far plus the request
    size_t peak_frame_bytes = 0;     // the largest frame, counting requested bytes (not alignment padding)
};

class SlotRing {
public:
    static constexpr size_t kSlots = 3;

    explicit SlotRing(std::array<Region, kSlots> regions, size_t guard_bytes = kSlotGuardBytes);

    // Starts a frame whose last scene carries `last_scene_serial`. A frame that was never ended is ended first.
    void begin_frame(uint32_t last_scene_serial);
    // Reserves `bytes` aligned to `align` (a power of two) in the current slot, or in the next one when it does not
    // fit. Returns nullopt when it cannot: see waiting_can_help() and stats(). A refused call changes nothing else.
    std::optional<Span> reserve(size_t bytes, size_t align);
    // Tags the slots the frame used with its serial. A frame that reserved nothing uses no slot.
    void end_frame();

    // After a reserve() that returned nullopt: true when a slot it needs is pending, so waiting for the GPU (on the
    // newest submitted serial, see above) and calling retired() can help. False after a success and after a failure
    // that no wait can cure.
    bool waiting_can_help() const { return waiting_can_help_; }
    // Frees every pending slot whose serial `notified` has reached. Never frees a slot of the open frame.
    void retired(uint32_t notified);

    SlotState slot_state(size_t slot) const { return slots_[slot].state; }
    uint32_t slot_serial(size_t slot) const { return slots_[slot].serial; }
    // The bytes a reservation may use, and where the guard starts (both relative to the slot).
    size_t usable_bytes(size_t slot) const { return regions_[slot].size - guard_bytes_; }
    size_t guard_offset(size_t slot) const { return usable_bytes(slot); }
    SlotStats stats() const { return stats_; }

private:
    struct Slot {
        SlotState state = SlotState::Free;
        uint32_t serial = 0;
    };

    bool fail(size_t bytes);

    std::array<Region, kSlots> regions_;
    size_t guard_bytes_;
    std::array<Slot, kSlots> slots_{};
    size_t next_slot_ = 0;           // the slot the next frame starts in: the one after the last slot used
    bool in_frame_ = false;
    uint32_t frame_serial_ = 0;
    std::array<size_t, 2> frame_slots_{};   // slots the open frame uses, in order
    size_t frame_slot_count_ = 0;
    size_t offset_ = 0;              // next free byte of the frame's last slot
    size_t frame_bytes_ = 0;
    bool waiting_can_help_ = false;
    SlotStats stats_;
};

}  // namespace rhi::gxm::m17
