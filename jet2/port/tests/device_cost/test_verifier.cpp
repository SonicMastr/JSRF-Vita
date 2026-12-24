// The verification off the game thread (verifier.h). The worker is run here by the test itself, or on a thread of its
// own for the races with memory being released. Those release with munmap, so a worker that read a released block
// would end the test with a fault.
#include "doctest.h"

#include <sys/mman.h>

#include <atomic>
#include <thread>
#include <vector>

#include "fast_hash.h"
#include "verifier.h"

using namespace jet2::device;

namespace {

Job job_of(const std::vector<uint8_t> & data, const void * key) {
    Job job;
    job.kind = Resource::Texture;
    job.key = key;
    job.base = reinterpret_cast<uintptr_t>(data.data());
    job.generation = 5;
    job.ranges[0] = { data.data(), data.size(), hash_bytes(data.data(), data.size()) };
    return job;
}

uint8_t * map_block(size_t bytes) {
    void * block = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    REQUIRE(block != MAP_FAILED);
    return static_cast<uint8_t *>(block);
}

}  // namespace

TEST_CASE("a job is reported only when its data no longer has the hash it was queued with") {
    static Verifier verifier;
    std::vector<uint8_t> same(100000, 1), changed(100000, 2);
    int same_key = 0, changed_key = 0;
    REQUIRE(verifier.submit(job_of(same, &same_key)));
    REQUIRE(verifier.submit(job_of(changed, &changed_key)));
    changed[70000] = 9;
    verifier.run();
    Report report;
    REQUIRE(verifier.next_report(report));
    CHECK(report.key == &changed_key);
    CHECK(report.base == reinterpret_cast<uintptr_t>(changed.data()));
    CHECK(report.generation == 5);
    CHECK(report.kind == Resource::Texture);
    CHECK_FALSE(verifier.next_report(report));
    const VerifierCounts counts = verifier.take_counts();
    CHECK(counts.bytes == 200000);
    CHECK(counts.released == 0);
    CHECK(verifier.take_counts().bytes == 0);
}

TEST_CASE("a job of two ranges is reported when either changed") {
    static Verifier verifier;
    std::vector<uint8_t> vertices(3000, 3), indices(600, 4);
    for (int changed = 0; changed < 2; changed++) {
        Job job = job_of(vertices, &changed);
        job.kind = Resource::Geometry;
        job.ranges[1] = { indices.data(), indices.size(), hash_bytes(indices.data(), indices.size()) };
        REQUIRE(verifier.submit(job));
        (changed ? indices : vertices)[100]++;
        verifier.run();
        Report report;
        CHECK(verifier.next_report(report));
        CHECK(report.kind == Resource::Geometry);
    }
}

TEST_CASE("a job queued before a large block was released is not read") {
    static Verifier verifier;
    const size_t bytes = 1 << 20;
    uint8_t * block = map_block(bytes);
    Job job;
    job.ranges[0] = { block, bytes, 0 };
    REQUIRE(verifier.submit(job));
    verifier.releasing(bytes);
    REQUIRE(munmap(block, bytes) == 0);
    verifier.run();
    Report report;
    CHECK_FALSE(verifier.next_report(report));
    CHECK(verifier.take_counts().released == 1);
}

TEST_CASE("releasing a block too small to be unmapped leaves the queue as it is") {
    static Verifier verifier;
    std::vector<uint8_t> data(1000, 6);
    REQUIRE(verifier.submit(job_of(data, &data)));
    verifier.releasing(Verifier::UNMAPPABLE - 1);
    verifier.run();
    const VerifierCounts counts = verifier.take_counts();
    CHECK(counts.released == 0);
    CHECK(counts.bytes == 1000);
}

TEST_CASE("a full queue refuses a job and takes one again once it is run") {
    static Verifier verifier;
    std::vector<uint8_t> data(32, 7);
    unsigned queued = 0;
    while (verifier.submit(job_of(data, &data)) && queued < 100000) queued++;
    CHECK(queued == Verifier::QUEUE - 1);
    verifier.run();
    CHECK(verifier.submit(job_of(data, &data)));
}

TEST_CASE("memory released while the worker reads it is not unmapped under it") {
    static Verifier verifier;
    std::atomic<bool> stop{ false };
    std::thread worker([&] {
        while (!stop.load()) verifier.run();
    });
    const size_t bytes = 512 * 1024;
    unsigned released = 0;
    for (int round = 0; round < 1500; round++) {
        uint8_t * block = map_block(bytes);
        for (size_t at = 0; at < bytes; at += 4096) block[at] = uint8_t(round);
        Job job;
        job.ranges[0] = { block, bytes, 0 };
        REQUIRE(verifier.submit(job));
        for (volatile int spin = 0; spin < (round % 50) * 400; spin++) {}   // released at different points of the read
        verifier.releasing(bytes);
        REQUIRE(munmap(block, bytes) == 0);
        released += verifier.take_counts().released;
        Report report;
        while (verifier.next_report(report)) {}
    }
    stop = true;
    worker.join();
    CHECK(released > 0);
}

TEST_CASE("a sample noted before a large block was released is not read") {
    static Verifier verifier;
    const size_t bytes = 1 << 20;
    uint8_t * block = map_block(bytes);
    Look look;
    look.vertex = block;
    look.vertex_was = 1;   // differs, so reading it would report it
    look.key = &verifier;
    REQUIRE(verifier.note(look));
    verifier.publish_looks();
    verifier.releasing(bytes);
    REQUIRE(munmap(block, bytes) == 0);
    verifier.run();
    Report report;
    CHECK_FALSE(verifier.next_report(report));
    CHECK(verifier.take_counts().released == 1);
}

TEST_CASE("memory released while the worker looks at samples is not unmapped under it") {
    static Verifier verifier;
    std::atomic<bool> stop{ false };
    std::thread worker([&] {
        while (!stop.load()) verifier.run();
    });
    const size_t bytes = 512 * 1024;
    unsigned released = 0;
    for (int round = 0; round < 1500; round++) {
        uint8_t * block = map_block(bytes);
        Look look;
        look.key = &verifier;
        for (size_t at = 0; at + 4 <= bytes; at += 4096) {
            look.vertex = block + at;
            REQUIRE(verifier.note(look));
        }
        verifier.publish_looks();
        for (volatile int spin = 0; spin < (round % 50) * 40; spin++) {}
        verifier.releasing(bytes);
        REQUIRE(munmap(block, bytes) == 0);
        while (verifier.looks_waiting()) std::this_thread::yield();
        released += verifier.take_counts().released;
    }
    stop = true;
    worker.join();
    CHECK(released > 0);
}
