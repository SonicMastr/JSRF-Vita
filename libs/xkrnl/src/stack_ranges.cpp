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

void HostStacks::record_current(uint32_t id) {
    uintptr_t low = 0, high = 0;
    if (xplat_thread_host_stack_range(&low, &high)) record(id, low, high);
}

void HostStacks::record(uint32_t id, uintptr_t low, uintptr_t high) {
    size_t committed = 0;
    if (!xplat_stack_committed_bytes(low, high, &committed)) return;
    std::lock_guard<std::mutex> guard(lock_);
    entries_.push_back({id, low, high, committed, false});
}

void HostStacks::finish(uint32_t id) {
    std::lock_guard<std::mutex> guard(lock_);
    for (auto& entry : entries_) if (entry.id == id && !entry.exited) {
        size_t committed = 0;
        if (xplat_stack_committed_bytes(entry.low, entry.high, &committed))
            entry.committed = std::max(entry.committed, committed);
        entry.exited = true;
    }
}

std::vector<HostStackUsage> HostStacks::snapshot() const {
    std::lock_guard<std::mutex> guard(lock_);
    std::vector<HostStackUsage> result;
    for (auto& entry : entries_) {
        size_t committed = 0;
        if (!entry.exited && xplat_stack_committed_bytes(entry.low, entry.high, &committed))
            entry.committed = std::max(entry.committed, committed);
        result.push_back({entry.id, entry.high - entry.low, entry.committed, entry.exited});
    }
    return result;
}

}  // namespace xkrnl::detail
