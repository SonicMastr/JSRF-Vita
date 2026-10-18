// The vertex-program worker pool (spec M3b §4.5 "Cost", risk M3b-R1): every part of a job runs exactly once, parts
// really run on several threads at once, and run() returns only when all of them are finished.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstdint>
#include <vector>

#include <xd3d8_back/vertex_workers.h>

using xd3d8::detail::VertexWorkers;

namespace {

// Counts how often each item was covered and which threads ran parts.
struct Coverage {
    std::vector<std::atomic<int>> hits;
    std::atomic<uint32_t> threads_seen{0};   // bit t: thread t ran a part
    std::atomic<int> bad_thread{0};
    size_t thread_limit = 0;

    explicit Coverage(size_t items) : hits(items) {}
};

void cover(void* context, uint32_t first, uint32_t count, size_t thread) {
    auto& c = *static_cast<Coverage*>(context);
    if (thread >= c.thread_limit) c.bad_thread = 1;
    c.threads_seen |= 1u << (thread & 31);
    for (uint32_t i = first; i < first + count; ++i) ++c.hits[i];
}

// Two parts that each wait until both have started: they can only both finish if two threads run them at once.
struct Rendezvous {
    std::atomic<int> started{0};
    std::atomic<int> met{0};
};

void meet(void* context, uint32_t, uint32_t, size_t) {
    auto& r = *static_cast<Rendezvous*>(context);
    ++r.started;
    const uint64_t deadline = xplat_monotonic_ns() + 5'000'000'000ull;   // 5 s: generous, never reached when it works
    while (r.started.load() < 2 && xplat_monotonic_ns() < deadline) {
    }
    if (r.started.load() >= 2) ++r.met;
}

}  // namespace

TEST_CASE("VertexWorkers runs every part of every job exactly once, job after job") {
    VertexWorkers pool(3);
    REQUIRE(pool.worker_count() == 3);
    // Back to back, as draws come: a straggler from one job must never run a part of the next one twice or miss one.
    for (int job = 0; job < 300; ++job) {
        CAPTURE(job);
        const uint32_t total = 1 + uint32_t(job * 37 % 1000);
        Coverage c(total);
        c.thread_limit = pool.worker_count() + 1;
        pool.run(&cover, &c, total, 7);
        for (uint32_t i = 0; i < total; ++i) REQUIRE(c.hits[i].load() == 1);
        CHECK(c.bad_thread.load() == 0);
    }
}

TEST_CASE("VertexWorkers runs parts on several threads at once") {
    VertexWorkers pool(1);
    Rendezvous r;
    pool.run(&meet, &r, 2, 1);   // two parts: the calling thread takes one, the worker the other
    CHECK(r.met.load() == 2);
}

TEST_CASE("VertexWorkers publishes plain results before returning across back-to-back jobs") {
    struct Results {
        uint32_t generation = 0;
        uint32_t values[257]{};
        std::atomic<bool> worker_used{false};
    } results;
    const auto write = [](void* context, uint32_t first, uint32_t count, size_t thread) {
        auto& r = *static_cast<Results*>(context);
        if (thread) r.worker_used.store(true, std::memory_order_relaxed);
        else xplat_yield(); // Let workers claim parts; their ordinary stores are what this case checks.
        for (uint32_t i = first; i < first + count; ++i) r.values[i] = r.generation ^ (i * 37);
    };
    VertexWorkers pool(2);
    REQUIRE(pool.worker_count() == 2);
    for (uint32_t generation = 1; generation <= 200; ++generation) {
        results.generation = generation;
        pool.run(write, &results, 257, 3);
        for (uint32_t i = 0; i < 257; ++i) REQUIRE(results.values[i] == (generation ^ (i * 37)));
    }
    CHECK(results.worker_used.load(std::memory_order_relaxed));
}

TEST_CASE("VertexWorkers without workers runs every part on the calling thread") {
    VertexWorkers pool(0);
    Coverage c(100);
    c.thread_limit = 1;
    pool.run(&cover, &c, 100, 9);
    for (uint32_t i = 0; i < 100; ++i) CHECK(c.hits[i].load() == 1);
    CHECK(c.threads_seen.load() == 1u);   // only thread 0
    pool.run(&cover, &c, 0, 9);           // nothing to do: returns at once
}

TEST_CASE("the game's pool has one worker per core beyond the game thread, at most four") {
    using xd3d8::detail::default_worker_count;
    CHECK(default_worker_count(1) == 0);
    CHECK(default_worker_count(2) == 1);
    CHECK(default_worker_count(3) == 2);   // M15-D5 Vita application cores
    CHECK(default_worker_count(4) == 3);
    CHECK(default_worker_count(5) == 4);
    CHECK(default_worker_count(32) == 4);
    CHECK(default_worker_count(0) == 0);   // a CPU count that could not be read
}
