#include "stack_ranges.h"

#include <xplat/xplat.h>

#include <algorithm>

namespace xkrnl::detail {

void StackRanges::record(uint32_t id, uint32_t low, uint32_t high) {
    if (low >= high) return;
    std::lock_guard<std::mutex> guard(lock_);
    ranges_.erase(std::remove_if(ranges_.begin(), ranges_.end(),
                                 [low, high](const StackRange& r) { return r.low < high && low < r.high; }),
                  ranges_.end());
    ranges_.push_back({id, low, high});
    std::sort(ranges_.begin(), ranges_.end(), [](const StackRange& a, const StackRange& b) { return a.low < b.low; });
}

std::vector<StackRange> StackRanges::snapshot() const {
    std::lock_guard<std::mutex> guard(lock_);
    return ranges_;
}

void record_current_stack(StackRanges& ranges, uint32_t id) {
    uint32_t low = 0;
    uint32_t high = 0;
    if (xplat_thread_stack_range(&low, &high)) ranges.record(id, low, high);
}

}  // namespace xkrnl::detail
