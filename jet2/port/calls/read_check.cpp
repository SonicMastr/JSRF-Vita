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
    for (auto range = ranges_.rbegin(); range != ranges_.rend() && range->draw == draw; ++range)
        if (range->memory == memory && range->bytes == bytes) return;
    ranges_.push_back(Range{memory, bytes, hash_of(memory, bytes), caller, draw});
}

uint32_t ReadCheck::check(Platform& platform) {
    uint32_t changed = 0;
    for (const Range& range : ranges_) {
        if (hash_of(range.memory, range.bytes) == range.hash) continue;
        changed++;
        if (std::find(logged_callers_.begin(), logged_callers_.end(), range.caller) != logged_callers_.end()) continue;
        logged_callers_.push_back(range.caller);
        char line[160];
        snprintf(line, sizeof line, "calls: check: %zu bytes at %p changed after the draw called from %p", range.bytes,
                 range.memory, range.caller);
        platform.log(line);
    }
    ranges_.clear();
    return changed;
}

void ReadCheck::clear() {
    ranges_.clear();
    logged_callers_.clear();
}

}  // namespace jet2::calls
