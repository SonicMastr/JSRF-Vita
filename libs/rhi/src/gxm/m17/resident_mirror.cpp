#include "gxm/m17/resident_mirror.h"

#include <cstring>

namespace rhi::gxm::m17 {

namespace {

void copy_with_memcpy(uint8_t* dst, const uint8_t* src, size_t bytes) { std::memcpy(dst, src, bytes); }

// The run's key: its address and length mixed by FNV-1a. The entry repeats both, so a collision is a miss, not a
// wrong copy.
uint64_t key_of(const uint8_t* run, size_t bytes) {
    uint64_t key = 14695981039346656037ull;
    key = (key ^ uint64_t(reinterpret_cast<uintptr_t>(run))) * 1099511628211ull;
    key = (key ^ uint64_t(bytes)) * 1099511628211ull;
    return key;
}

size_t aligned(size_t bytes) { return (bytes + ResidentMirror::kAlignment - 1) & ~(ResidentMirror::kAlignment - 1); }

}  // namespace

void ResidentMirror::attach(uint8_t* pool, size_t bytes, CopyFunction copy, size_t frame_budget) {
    pool_ = bytes > kGuardBytes ? pool : nullptr;
    usable_ = pool_ ? bytes - kGuardBytes : 0;
    copy_ = copy ? copy : copy_with_memcpy;
    frame_budget_ = frame_budget;
}

const uint8_t* ResidentMirror::place(const uint8_t* run, size_t bytes, uint64_t epoch, bool pool_retired) {
    if (!pool_) return nullptr;
    if (!epoch_set_ || epoch != epoch_) {
        // A named buffer was written: no copy may be drawn again. Their memory is reused once the GPU passes it.
        if (epoch_set_ && !entries_.empty()) stale_ = true;
        entries_.clear();
        epoch_ = epoch;
        epoch_set_ = true;
    }
    // A full pool starts over at the frame's first run once the GPU has passed it, at most once in kResetFrames.
    if (full_ && !used_this_frame_ && pool_retired && frames_ - last_reset_frame_ >= kResetFrames) {
        entries_.clear();
        top_ = 0;
        full_ = stale_ = false;
        last_reset_frame_ = frames_;
        ++stats_.resets;
    }
    const uint64_t key = key_of(run, bytes);
    const auto found = entries_.find(key);
    if (found != entries_.end() && found->second.run == run && found->second.bytes == bytes) {
        ++stats_.hits;
        used_this_frame_ = true;
        return pool_ + found->second.offset;
    }
    if (aligned(bytes) > usable_ || bytes > frame_budget_ - copied_this_frame_) {
        // Never fits, or not in this frame's copy budget: drawn in place.
        ++stats_.refusals;
        return nullptr;
    }
    if (stale_ || full_) {
        // Start over only when no scene can still read the pool, and no draw of this frame (not yet submitted) uses it.
        if (!pool_retired || used_this_frame_) {
            ++stats_.refusals;
            return nullptr;
        }
        entries_.clear();
        top_ = 0;
        stale_ = full_ = false;
        last_reset_frame_ = frames_;
        ++stats_.resets;
    }
    if (aligned(bytes) > usable_ - top_) {
        full_ = true;
        ++stats_.refusals;
        return nullptr;
    }
    uint8_t* copy = pool_ + top_;
    copy_(copy, run, bytes);
    copied_this_frame_ += bytes;
    entries_[key] = Entry{run, bytes, top_};
    top_ += aligned(bytes);
    ++stats_.copies;
    stats_.copied_bytes += bytes;
    used_this_frame_ = true;
    return copy;
}

void ResidentMirror::frame_submitted(uint32_t serial) {
    copied_this_frame_ = 0;
    ++frames_;
    if (!used_this_frame_) return;
    last_use_serial_ = serial;
    ever_used_ = true;
    used_this_frame_ = false;
}

}  // namespace rhi::gxm::m17
