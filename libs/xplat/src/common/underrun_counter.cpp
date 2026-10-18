#include "common/underrun_counter.h"

namespace xplat::detail {

void UnderrunCounter::queued(uint64_t now_ns) {
    uint64_t none = 0;
    // A clock that reads 0 still starts the count (1 ns later), so the 0 that means "nothing queued" stays unambiguous.
    start_ns_.compare_exchange_strong(none, now_ns ? now_ns : 1, std::memory_order_relaxed);
}

void UnderrunCounter::requested(uint64_t now_ns, int additional_bytes) {
    if (additional_bytes <= 0) return;
    const uint64_t start = start_ns_.load(std::memory_order_relaxed);
    if (start == 0 || now_ns < start + kSettleNs) return;
    underruns_.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace xplat::detail
