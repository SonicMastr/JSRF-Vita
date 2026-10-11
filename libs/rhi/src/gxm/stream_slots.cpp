#include "stream_slots.h"

#include <limits>

namespace rhi::gxm {

StreamSlots::StreamSlots(uint32_t count, size_t slot_bytes, CompletionStage stage)
    : slot_bytes_(slot_bytes), stage_(stage) {
    // SDK graphics guide 3.7: 512 notification entries; reserve two per slot
    // so vertex and fragment completion can be observed independently.
    if (count && count <= 256 && slot_bytes &&
        slot_bytes <= std::numeric_limits<size_t>::max() / count)
        slots_.resize(count);
}

bool StreamSlots::acquire(StreamLease& lease) {
    for (uint32_t i = 0; i < count(); ++i) {
        const uint32_t index = (cursor_ + i) % count();
        auto& slot = slots_[index];
        if (slot.state != State::Free || slot.generation == std::numeric_limits<uint64_t>::max()) continue;
        slot.state = State::Writing;
        slot.used = 0;
        ++slot.generation;
        // A slot is idle before its notification value wraps. Zero is the
        // region's initial value, so never submit it as a completion token.
        ++slot.notification;
        if (!slot.notification) ++slot.notification;
        lease = {index, slot.generation, slot.notification};
        cursor_ = (index + 1) % count();
        return true;
    }
    return false;
}

StreamSlots::Slot* StreamSlots::writing(const StreamLease& lease) {
    if (lease.slot >= count()) return nullptr;
    auto& slot = slots_[lease.slot];
    return slot.state == State::Writing && slot.generation == lease.generation &&
        slot.notification == lease.notification ? &slot : nullptr;
}

std::optional<StreamRange> StreamSlots::allocate(const StreamLease& lease, size_t bytes, size_t alignment) {
    auto* slot = writing(lease);
    if (!slot || !bytes || !alignment || (alignment & (alignment - 1))) return std::nullopt;
    const size_t mask = alignment - 1;
    if (slot->used > std::numeric_limits<size_t>::max() - mask) return std::nullopt;
    const size_t start = (slot->used + mask) & ~mask;
    if (start > slot_bytes_ || bytes > slot_bytes_ - start) return std::nullopt;
    slot->used = start + bytes;
    return StreamRange{lease.slot * slot_bytes_ + start, bytes};
}

bool StreamSlots::submit(const StreamLease& lease) {
    auto* slot = writing(lease);
    if (!slot) return false;
    slot->state = State::Submitted;
    return true;
}

std::optional<size_t> StreamSlots::remaining(const StreamLease& lease) const {
    if (lease.slot >= count()) return std::nullopt;
    const auto& slot = slots_[lease.slot];
    if (slot.state != State::Writing || slot.generation != lease.generation ||
        slot.notification != lease.notification) return std::nullopt;
    return slot_bytes_ - slot.used;
}

bool StreamSlots::abort(const StreamLease& lease) {
    auto* slot = writing(lease);
    if (!slot) return false;
    slot->state = State::Free;
    return true;
}

void StreamSlots::observe(uint32_t index, CompletionStage stage, uint32_t notification) {
    if (index >= count() || stage != stage_) return;
    auto& slot = slots_[index];
    // Equality is intentional: each slot address has at most one submitted
    // scene. No wrap-sensitive comparison or completion from another slot.
    if (slot.state == State::Submitted && slot.notification == notification)
        slot.state = State::Free;
}

std::optional<StreamLease> StreamSlots::pending(uint32_t index) const {
    if (index >= count() || slots_[index].state != State::Submitted) return std::nullopt;
    const auto& slot = slots_[index];
    return StreamLease{index, slot.generation, slot.notification};
}

} // namespace rhi::gxm
