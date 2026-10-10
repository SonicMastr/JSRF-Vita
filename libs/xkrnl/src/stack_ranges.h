#pragma once
// The host stack range of every guest thread the kernel ever ran (spec M4b-D12). Those stacks come from the OS and sit
// somewhere different on every run (M4b-R2), so the lockstep hash replaces pointers into them by their depth below the
// stack top. Exited threads stay listed: pointers to their stacks can outlive them in game memory.
#include <cstdint>
#include <mutex>
#include <vector>

#include "xkrnl/kernel.h"

namespace xkrnl::detail {

class StackRanges {
public:
    // Records [low, high) as thread `id`'s stack. A range that overlaps an older one means the OS reused the address
    // after that thread ended: the older range goes (the newest wins). An empty range is ignored.
    void record(uint32_t id, uint32_t low, uint32_t high);
    // Every recorded range, in the order of their addresses.
    std::vector<StackRange> snapshot() const;

private:
    // A leaf lock: nothing else is taken or called while it is held.
    mutable std::mutex lock_;
    std::vector<StackRange> ranges_;
};

// Records the calling host thread's stack range under `id`, if the platform can tell it (xplat_thread_stack_range).
// Called by every guest thread right after it is bound.
void record_current_stack(StackRanges& ranges, uint32_t id);

// Independent of the 32-bit hash ranges: native host stacks can be above 4 GB (M15-D5).
class HostStacks {
public:
    void record_current(uint32_t id);
    void record(uint32_t id, uintptr_t low, uintptr_t high);
    // Sample before the OS releases the stack; retain the result without querying a reused address later.
    void finish(uint32_t id);
    std::vector<HostStackUsage> snapshot() const;
private:
    struct Entry { uint32_t id; uintptr_t low, high; size_t committed; bool exited; };
    // Leaf: the only calls under this lock query OS memory mappings; no kernel locks or callbacks.
    mutable std::mutex lock_;
    mutable std::vector<Entry> entries_;
};

}  // namespace xkrnl::detail
