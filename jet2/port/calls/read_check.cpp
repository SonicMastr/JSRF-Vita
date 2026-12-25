#include "read_check.h"

#include <stdio.h>

#include <algorithm>

namespace jet2::calls {
namespace {

// FNV-1a, 64 bits.
uint64_t hash_of(const void* memory, size_t bytes) {
    const uint8_t* at = static_cast<const uint8_t*>(memory);
    uint64_t hash = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < bytes; i++) hash = (hash ^ at[i]) * 0x100000001b3ull;
    return hash;
}

}  // namespace

void ReadCheck::note(const void* memory, size_t bytes, uint32_t draw, const void* caller) {
    for (auto range = frame_.rbegin(); range != frame_.rend() && range->draw == draw; ++range)
        if (range->memory == memory && range->bytes == bytes) return;
    frame_.push_back(Range{memory, bytes, hash_of(memory, bytes), caller, draw});
}

uint32_t ReadCheck::check(Platform& platform) {
    const uint32_t before = check_and_forget(frame_before_, platform);
    return before + check_and_forget(frame_, platform);
}

uint32_t ReadCheck::end_frame(Platform& platform) {
    const uint32_t changed = check_and_forget(frame_before_, platform);
    frame_before_.swap(frame_);   // the emptied list takes the next frame's reads
    return changed;
}

uint32_t ReadCheck::check_and_forget(std::vector<Range>& ranges, Platform& platform) {
    uint32_t changed = 0;
    for (const Range& range : ranges) {
        if (hash_of(range.memory, range.bytes) == range.hash) continue;
        changed++;
        if (std::find(logged_callers_.begin(), logged_callers_.end(), range.caller) != logged_callers_.end()) continue;
        logged_callers_.push_back(range.caller);
        char line[160];
        snprintf(line, sizeof line, "calls: check: %u bytes at %p changed after the draw called from %p",
                 static_cast<unsigned>(range.bytes), range.memory, range.caller);
        platform.log(line);
    }
    ranges.clear();
    return changed;
}

void ReadCheck::clear() {
    frame_.clear();
    frame_before_.clear();
    logged_callers_.clear();
}

}  // namespace jet2::calls
