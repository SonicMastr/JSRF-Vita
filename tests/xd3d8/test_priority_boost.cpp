// The recorder thread's priority boost (spec M18-D4.6; plan Task T4.2): two raisers, the front waiting on the recorder
// and the recorder holding the FrameQueue's lock, against a fake priority setter that delays its calls so that they
// reach the "kernel" in another order than they were made. Whatever the interleaving, the level left must match the
// final count. The C++17 standard library and doctest only (the portable check and ThreadSanitizer build it).
#include <doctest/doctest.h>

#include <xd3d8_back/priority_boost.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

using xd3d8::detail::PriorityBoost;

namespace {

// The kernel's view of the recorder's priority. Each call waits a random number of turns first, so a call made
// earlier can take effect later than one made after it.
struct FakeKernel {
    std::mutex lock;
    bool boosted = false;
    uint64_t calls = 0;
    std::atomic<uint32_t> seed{1};

    static void set(void* ctx, bool boosted) {
        auto& k = *static_cast<FakeKernel*>(ctx);
        // A small xorshift per call: the delays differ between calls and threads.
        uint32_t x = k.seed.fetch_add(0x9E3779B9u, std::memory_order_relaxed);
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        for (uint32_t turns = x % 64; turns != 0; --turns) std::this_thread::yield();
        std::lock_guard<std::mutex> guard(k.lock);
        k.boosted = boosted;
        ++k.calls;
    }
};

}  // namespace

TEST_CASE("M18-D4.6: two raisers' boosts leave the level the final count asks for, in every interleaving") {
    std::mt19937 random(5);
    for (int scenario = 0; scenario < 2000; ++scenario) {
        FakeKernel kernel;
        kernel.seed = uint32_t(random());
        PriorityBoost boost(&FakeKernel::set, &kernel);
        const int rounds = 1 + int(random() % 50);
        // In a third of the scenarios one raiser ends holding its boost: the level left must then be boosted.
        const bool front_keeps_one = scenario % 3 == 0;
        auto raiser = [&boost, rounds](bool keep_one) {
            for (int i = 0; i < rounds; ++i) {
                boost.raise();
                std::this_thread::yield();
                boost.lower();
            }
            if (keep_one) boost.raise();
        };
        std::thread front(raiser, front_keeps_one);
        std::thread back(raiser, false);
        front.join();
        back.join();
        std::lock_guard<std::mutex> guard(kernel.lock);
        INFO("scenario " << scenario);
        CHECK(kernel.boosted == front_keeps_one);
        CHECK(boost.boosts() >= 1);
        CHECK(kernel.calls >= 2 * boost.boosts() - (front_keeps_one ? 1 : 0));
    }
}

TEST_CASE("M18-D4.6: one raiser boosts once per outermost raise and counts its boosted time") {
    FakeKernel kernel;
    PriorityBoost boost(&FakeKernel::set, &kernel);
    boost.raise();
    boost.raise();   // nested: no second call
    CHECK(kernel.boosted);
    CHECK(kernel.calls == 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    boost.lower();
    CHECK(kernel.boosted);   // still raised once
    boost.lower();
    CHECK_FALSE(kernel.boosted);
    CHECK(kernel.calls == 2);
    CHECK(boost.boosts() == 1);
    CHECK(boost.boosted_ns() >= 4'000'000u);
}
