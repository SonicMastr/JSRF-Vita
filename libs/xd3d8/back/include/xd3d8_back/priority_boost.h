#pragma once
// The recorder thread's priority boost (spec M18-D4.6): its base priority is the lowest (191 on the Vita), so while the
// game thread waits on it, and while the recorder itself holds the FrameQueue's lock, it runs at 128, the top of the
// common queue, where no common-queue thread can keep it off a CPU. The C++17 standard library only, so the portable
// check builds it (plan Task T4.5).
//
// One count decides the level. Each raiser increments it before it waits (or before the recorder calls the queue) and
// decrements it after; the raiser whose increment found 0 sets the boosted level, the one whose decrement left 0 the base
// level. The front and the recorder can raise at once, and their calls can reach the kernel out of order, so after
// each call the caller re-reads the count and calls again while the level the count asks for differs from the one it
// set. That needs no lock: take the last call to take effect; its caller re-read the count after the call returned
// and stopped only because the level it set matched the count, and a later move of the count to or from 0 would be
// followed by its own raiser's call, which would take effect later still. So the level left always matches the final
// count.
#include <atomic>
#include <cstdint>

namespace xd3d8::detail {

class PriorityBoost {
public:
    // Sets the recorder's level: boosted or its base. Any thread; calls may overlap.
    using Setter = void (*)(void* ctx, bool boosted);
    PriorityBoost(Setter setter, void* ctx) : setter_(setter), ctx_(ctx) {}
    PriorityBoost(const PriorityBoost&) = delete;
    PriorityBoost& operator=(const PriorityBoost&) = delete;

    void raise();
    void lower();

    // The times the count left 0, and the time it spent above 0 (approximate when raisers overlap). Any thread.
    uint64_t boosts() const { return boosts_.load(std::memory_order_relaxed); }
    uint64_t boosted_ns() const { return boosted_ns_.load(std::memory_order_relaxed); }

private:
    // Sets the level the count asks for until a re-read after the call agrees with it.
    void settle();
    static uint64_t now_ns();

    Setter setter_;
    void* ctx_;
    std::atomic<int32_t> count_{0};
    std::atomic<uint64_t> boosts_{0};
    std::atomic<uint64_t> boosted_ns_{0};
    std::atomic<uint64_t> boost_start_ns_{0};
};

}  // namespace xd3d8::detail
