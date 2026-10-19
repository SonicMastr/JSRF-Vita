// The replaceable global operator new and delete of jsrf_tests (allocation_count.h): malloc and free, counted on the
// calling thread while a ScopedAllocationCount is alive. The nothrow forms are left to the library, which defines them
// through these; the aligned forms ([new.delete] align_val_t) are separate functions with their own storage and are
// not replaced.
#include "allocation_count.h"

#include <cstdlib>
#include <new>

namespace {
// The innermost open scope's count on this thread, or nullptr.
thread_local std::size_t* t_count = nullptr;

void* counted_allocation(std::size_t bytes) {
    if (t_count) ++*t_count;
    // operator new(0) must return a distinct non-null pointer; malloc(0) may return null.
    if (void* p = std::malloc(bytes == 0 ? 1 : bytes)) return p;
    throw std::bad_alloc();
}
}  // namespace

namespace test_support {
ScopedAllocationCount::ScopedAllocationCount() : outer_(t_count) { t_count = &allocations_; }
ScopedAllocationCount::~ScopedAllocationCount() { t_count = outer_; }
}  // namespace test_support

void* operator new(std::size_t bytes) { return counted_allocation(bytes); }
void* operator new[](std::size_t bytes) { return counted_allocation(bytes); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
