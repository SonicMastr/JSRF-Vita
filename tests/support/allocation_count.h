// Counts the global operator new calls one thread makes while a ScopedAllocationCount is alive, so a test can show that
// a path allocates nothing (the mix clock's DPC, spec M6-D2). jsrf_tests replaces the global operator new and delete
// with counting forms over malloc and free (allocation_count.cpp); outside a scope they only forward.
//
//     test_support::ScopedAllocationCount count;
//     detail::mix_until(t);
//     CHECK(count.allocations() == 0);
//
// The count is per thread: allocations other threads make while the scope is open are not counted.
#pragma once

#include <cstddef>

namespace test_support {

class ScopedAllocationCount {
public:
    ScopedAllocationCount();
    ~ScopedAllocationCount();
    ScopedAllocationCount(const ScopedAllocationCount&) = delete;
    ScopedAllocationCount& operator=(const ScopedAllocationCount&) = delete;
    // The operator new calls (any size, scalar or array) this thread made since the scope opened.
    std::size_t allocations() const { return allocations_; }

private:
    std::size_t allocations_ = 0;
    std::size_t* outer_;   // the scope this one is nested in, restored when it closes
};

}  // namespace test_support
