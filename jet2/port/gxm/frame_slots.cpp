#include "frame_slots.h"

#include <algorithm>

namespace jet2gxm {

bool FrameSlots::held_by_gpu(const Slot& slot) const {
    return slot.used && !serial_reached(completed_.load(std::memory_order_acquire), slot.serial);
}

bool FrameSlots::take_next_slot(uint32_t serial) {
    Slot& slot = slots_[next_];
    if (held_by_gpu(slot)) {
        blocking_serial_ = slot.serial;
        waiting_can_help_ = true;
        ++stats_.stalls;
        return false;
    }
    slot.serial = serial;
    slot.used = true;
    current_ = next_;
    next_ = (next_ + 1) % kSlots;
    head_ = 0;
    return true;
}

bool FrameSlots::begin_frame(uint32_t serial) {
    if (!started_) {
        // Nothing before the first frame is in flight; this also fixes the point the wrapping serials start from.
        completed_.store(serial - 1, std::memory_order_release);
        started_ = true;
    }
    frame_slots_ = 0;
    stats_.frame_bytes = 0;
    if (!take_next_slot(serial)) return false;
    frame_ = serial;
    frame_slots_ = 1;
    return true;
}

void* FrameSlots::alloc(size_t bytes, uint32_t align, uint32_t& offset) {
    waiting_can_help_ = false;
    const uint32_t usable = slot_bytes_ - kGuardBytes;
    if (frame_slots_ == 0 || bytes > usable) {
        ++stats_.refused;
        return nullptr;
    }
    // Slots start at multiples of slot_bytes from a page-aligned base, so aligning the offset aligns the pointer.
    uint32_t at = (head_ + align - 1) & ~(align - 1);
    if (at + bytes > usable) {
        if (frame_slots_ == kSlots) {
            ++stats_.refused;
            return nullptr;
        }
        if (!take_next_slot(frame_)) return nullptr;
        ++frame_slots_;
        ++stats_.spilled_slots;
        at = 0;
    }
    stats_.frame_bytes += at + bytes - head_;
    stats_.peak_bytes = std::max(stats_.peak_bytes, stats_.frame_bytes);
    head_ = at + uint32_t(bytes);
    offset = current_ * slot_bytes_ + at;
    return base_ + offset;
}

void FrameSlots::retire(uint32_t serial) {
    uint32_t seen = completed_.load(std::memory_order_acquire);
    while (serial_after(serial, seen)) {
        if (completed_.compare_exchange_weak(seen, serial, std::memory_order_acq_rel)) break;
    }
}

}  // namespace jet2gxm
