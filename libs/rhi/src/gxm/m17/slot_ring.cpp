#include "gxm/m17/slot_ring.h"

#include <algorithm>

namespace rhi::gxm::m17 {

namespace {
// Rounds `value` up to a multiple of `align`, a power of two.
size_t align_up(size_t value, size_t align) {
    return (value + align - 1) & ~(align - 1);
}
}  // namespace

SlotRing::SlotRing(std::array<Region, kSlots> regions, size_t guard_bytes)
    : regions_(regions), guard_bytes_(guard_bytes) {}

void SlotRing::begin_frame(uint32_t last_scene_serial) {
    if (in_frame_) end_frame();
    in_frame_ = true;
    frame_serial_ = last_scene_serial;
    frame_slot_count_ = 0;
    offset_ = 0;
    frame_bytes_ = 0;
    wait_target_.reset();
    ++stats_.frames;
}

std::optional<uint32_t> SlotRing::oldest_pending() const {
    std::optional<uint32_t> oldest;
    // Walk in ring order from the slot the next frame would take, so equal serials keep ring order.
    for (size_t step = 0; step < kSlots; ++step) {
        const Slot& slot = slots_[(next_slot_ + step) % kSlots];
        if (slot.state != SlotState::Pending) continue;
        // `slot` is older than `oldest` when the notification at `slot.serial` has not reached `*oldest` yet.
        if (!oldest || serial_pending(slot.serial, *oldest)) oldest = slot.serial;
    }
    return oldest;
}

bool SlotRing::fail(size_t bytes) {
    ++stats_.failures;
    stats_.failed_bytes = frame_bytes_ + bytes;
    wait_target_.reset();
    return false;
}

std::optional<Span> SlotRing::reserve(size_t bytes, size_t align) {
    wait_target_.reset();
    if (!in_frame_) {
        // A reservation outside begin_frame/end_frame is a caller bug: refuse it rather than hand out a slot that no
        // frame would ever tag for retirement.
        fail(bytes);
        return std::nullopt;
    }
    if (align == 0) align = 1;

    // Slot the frame is writing, or the one it would open first.
    const bool opened = frame_slot_count_ != 0;
    const size_t current = opened ? frame_slots_[frame_slot_count_ - 1] : next_slot_;
    if (opened) {
        const size_t start = align_up(offset_, align);
        if (start + bytes <= usable_bytes(current)) {
            offset_ = start + bytes;
            frame_bytes_ += bytes;
            stats_.peak_frame_bytes = std::max(stats_.peak_frame_bytes, frame_bytes_);
            return Span{current, start, bytes};
        }
    }

    // Continue (or begin) in a fresh slot: a request that does not fit an empty slot never will.
    const size_t fresh = opened ? (current + 1) % kSlots : current;
    if (bytes > usable_bytes(fresh)) {
        fail(bytes);
        return std::nullopt;
    }
    if (opened && frame_slot_count_ == frame_slots_.size()) {
        // A third slot: the frame is larger than two slots (spec M17-D5).
        fail(bytes);
        return std::nullopt;
    }
    if (slots_[fresh].state != SlotState::Free) {
        // Still read by an earlier frame's scenes: the caller waits for the oldest and retries.
        ++stats_.blocked;
        wait_target_ = oldest_pending();
        return std::nullopt;
    }

    slots_[fresh].state = SlotState::Open;
    frame_slots_[frame_slot_count_++] = fresh;
    if (opened) ++stats_.overflows;
    next_slot_ = (fresh + 1) % kSlots;
    offset_ = bytes;
    frame_bytes_ += bytes;
    stats_.peak_frame_bytes = std::max(stats_.peak_frame_bytes, frame_bytes_);
    return Span{fresh, 0, bytes};
}

void SlotRing::end_frame() {
    if (!in_frame_) return;
    for (size_t i = 0; i < frame_slot_count_; ++i) {
        Slot& slot = slots_[frame_slots_[i]];
        slot.state = SlotState::Pending;
        slot.serial = frame_serial_;
    }
    frame_slot_count_ = 0;
    in_frame_ = false;
    wait_target_.reset();
}

void SlotRing::retired(uint32_t notified) {
    for (Slot& slot : slots_)
        if (slot.state == SlotState::Pending && !serial_pending(notified, slot.serial)) slot.state = SlotState::Free;
}

}  // namespace rhi::gxm::m17
