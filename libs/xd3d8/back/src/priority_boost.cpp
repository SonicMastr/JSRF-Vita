// The recorder thread's priority boost (spec M18-D4.6; priority_boost.h says why it needs no lock).
#include "xd3d8_back/priority_boost.h"

#include <chrono>

namespace xd3d8::detail {

uint64_t PriorityBoost::now_ns() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
}

void PriorityBoost::raise() {
    if (count_.fetch_add(1, std::memory_order_acq_rel) != 0) return;
    boosts_.fetch_add(1, std::memory_order_relaxed);
    boost_start_ns_.store(now_ns(), std::memory_order_relaxed);
    settle();
}

void PriorityBoost::lower() {
    if (count_.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    const uint64_t start = boost_start_ns_.load(std::memory_order_relaxed);
    const uint64_t now = now_ns();
    if (now > start) boosted_ns_.fetch_add(now - start, std::memory_order_relaxed);
    settle();
}

void PriorityBoost::settle() {
    bool want = count_.load(std::memory_order_acquire) > 0;
    for (;;) {
        setter_(ctx_, want);
        const bool now_wanted = count_.load(std::memory_order_acquire) > 0;
        if (now_wanted == want) return;
        want = now_wanted;
    }
}

}  // namespace xd3d8::detail
