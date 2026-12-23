// The byte ring on its own: order, wrap-around, back-pressure, the one-frame-ahead rule, drain, the batched wake.
#include <cstdlib>
#include <memory>
#include <random>
#include <thread>
#include <vector>

#include "doctest.h"
#include "ring_test_support.h"

using jet2::gxm::RecordHeader;
using jet2::gxm::Ring;
using ring_test::CountingSignal;
using ring_test::eventually;
using ring_test::record_is;
using ring_test::settle;
using ring_test::write_record;

namespace {

// A ring over its own memory and signals.
struct Fixture {
    explicit Fixture(uint32_t capacity, uint32_t wake_every = 16)
        : memory(capacity / 4), ring(memory.data(), capacity, consumer, producer, wake_every) {}
    std::vector<uint32_t> memory;
    CountingSignal consumer, producer;
    Ring ring;

    bool inside(const RecordHeader* record) const {
        const auto* at = reinterpret_cast<const uint8_t*>(record);
        const auto* begin = reinterpret_cast<const uint8_t*>(memory.data());
        return at >= begin && at + record->size <= begin + memory.size() * 4;
    }
};

}  // namespace

TEST_CASE("ring: records come out in the order and with the bytes they went in") {
    Fixture f(1024);
    CHECK(f.ring.front() == nullptr);
    write_record(f.ring, 1, 8);
    write_record(f.ring, 2, 64);
    write_record(f.ring, 3, 4);
    const uint32_t sizes[3] = {8, 64, 4};
    for (uint32_t n = 0; n < 3; n++) {
        const RecordHeader* record = f.ring.front();
        REQUIRE(record != nullptr);
        CHECK(record_is(record, n + 1, sizes[n]));
        f.ring.pop();
    }
    CHECK(f.ring.front() == nullptr);
}

TEST_CASE("ring: a record is never split, wherever in the ring it starts") {
    constexpr uint32_t kCapacity = 256;
    for (uint32_t start = 0; start < kCapacity; start += 4) {
        for (uint32_t bytes = 4; bytes <= kCapacity / 2; bytes += 4) {
            Fixture f(kCapacity);
            // Move the positions to `start` with small records, consumed at once.
            for (uint32_t at = 0; at < start; at += 4) {
                write_record(f.ring, at, 4);
                REQUIRE(f.ring.front() != nullptr);
                f.ring.pop();
            }
            for (uint32_t n = 0; n < 3; n++) {
                write_record(f.ring, n, bytes);
                const RecordHeader* record = f.ring.front();
                REQUIRE(record != nullptr);
                CHECK(f.inside(record));
                CHECK(record_is(record, n, bytes));
                f.ring.pop();
            }
        }
    }
}

TEST_CASE("ring: the largest record is half the ring and at most what a header can say") {
    Fixture small(256);
    CHECK(small.ring.max_record_bytes() == 128);
    Fixture large(1u << 20);
    CHECK(large.ring.max_record_bytes() == 65532);
}

TEST_CASE("ring: a producer faster than the consumer waits for room, and nothing is lost") {
    Fixture f(256);
    constexpr uint32_t kRecords = 500;
    std::thread producer([&] {
        for (uint32_t n = 0; n < kRecords; n++) write_record(f.ring, n, 32);
        f.ring.wake();  // the last batch is not full
    });
    settle();  // long enough for the producer to fill the ring
    uint32_t wrong = 0;
    for (uint32_t n = 0; n < kRecords; n++) {
        while (f.ring.front() == nullptr) f.ring.sleep();
        if (!record_is(f.ring.front(), n, 32)) wrong++;
        f.ring.pop();
    }
    producer.join();
    CHECK(wrong == 0);
    CHECK(f.ring.stats().full_waits > 0);
    CHECK(f.ring.stats().full_wait_ns > 0);
}

TEST_CASE("ring: the producer runs at most one frame ahead") {
    Fixture f(4096);
    std::atomic<int> frames_ended{0};
    std::thread producer([&] {
        for (uint32_t frame = 0; frame < 3; frame++) {
            write_record(f.ring, frame, 16);
            f.ring.end_frame();
            frames_ended++;
        }
    });
    // Frame 0 ends at once. Frame 1 may be recorded but its end waits for frame 0 to be consumed.
    REQUIRE(eventually([&] { return frames_ended.load() == 1; }));
    settle();
    CHECK(frames_ended.load() == 1);
    REQUIRE(eventually([&] { return f.ring.front() != nullptr; }));
    f.ring.pop();  // frame 0 done
    REQUIRE(eventually([&] { return frames_ended.load() == 2; }));
    settle();
    CHECK(frames_ended.load() == 2);
    REQUIRE(eventually([&] { return f.ring.front() != nullptr; }));
    f.ring.pop();  // frame 1 done
    producer.join();
    CHECK(frames_ended.load() == 3);
    CHECK(f.ring.stats().frame_waits == 2);
}

TEST_CASE("ring: drain returns only when every record has been popped") {
    Fixture f(1024);
    std::atomic<bool> drained{false};
    std::thread producer([&] {
        for (uint32_t n = 0; n < 3; n++) write_record(f.ring, n, 16);
        f.ring.drain();
        drained = true;
    });
    for (uint32_t n = 0; n < 3; n++) {
        REQUIRE(eventually([&] { return f.ring.front() != nullptr; }));
        settle();
        CHECK_FALSE(drained.load());
        f.ring.pop();
    }
    producer.join();
    CHECK(drained.load());
    CHECK(f.ring.stats().drains == 1);
}

TEST_CASE("ring: drained() tells the producer that every record has been popped") {
    Fixture f(256);
    CHECK(f.ring.drained());
    write_record(f.ring, 0, 16);
    CHECK_FALSE(f.ring.drained());
    REQUIRE(f.ring.front() != nullptr);
    CHECK_FALSE(f.ring.drained());   // looking at it is not popping it
    f.ring.pop();
    CHECK(f.ring.drained());
}

TEST_CASE("ring: a sleeping consumer is woken once per batch of records, and by wake()") {
    Fixture f(4096, 8);
    std::atomic<uint32_t> popped{0};
    std::thread consumer([&] {
        while (popped < 9) {
            while (f.ring.front() != nullptr) {
                f.ring.pop();
                popped++;
            }
            if (popped < 9) f.ring.sleep();
        }
    });
    REQUIRE(eventually([&] { return f.consumer.waits.load() == 1; }));
    for (uint32_t n = 0; n < 7; n++) write_record(f.ring, n, 16);
    settle();
    CHECK(f.consumer.posts.load() == 0);
    CHECK(popped.load() == 0);
    write_record(f.ring, 7, 16);  // the eighth: the batch is full
    REQUIRE(eventually([&] { return popped.load() == 8; }));
    CHECK(f.consumer.posts.load() == 1);
    REQUIRE(eventually([&] { return f.consumer.waits.load() == 2; }));
    write_record(f.ring, 8, 16);
    f.ring.wake();
    consumer.join();
    CHECK(popped.load() == 9);
}

TEST_CASE("ring: a consumer told to stop leaves its sleep with no record") {
    Fixture f(4096, 8);
    std::atomic<bool> stop{false};
    std::thread consumer([&] { f.ring.sleep(&stop); });
    REQUIRE(eventually([&] { return f.consumer.waits.load() == 1; }));
    stop = true;
    f.ring.wake_consumer();
    consumer.join();
    CHECK(f.ring.front() == nullptr);
}

TEST_CASE("ring: two threads, millions of records of every size, with frames and drains") {
    Fixture f(4096);
    const char* asked = std::getenv("RING_STRESS_RECORDS");
    const uint32_t records = asked ? static_cast<uint32_t>(std::strtoul(asked, nullptr, 10)) : 4000000u;
    // Both sides draw the same sizes from the same generator.
    const auto size_of = [](std::minstd_rand& random) { return 4u * (1u + random() % 64u); };
    uint32_t wrong = 0;
    std::thread consumer([&] {
        std::minstd_rand random(1);
        for (uint32_t n = 0; n < records; n++) {
            while (f.ring.front() == nullptr) f.ring.sleep();
            const uint32_t bytes = size_of(random);
            if (!record_is(f.ring.front(), n, bytes)) wrong++;
            f.ring.pop();
        }
    });
    std::minstd_rand random(1);
    for (uint32_t n = 0; n < records; n++) {
        write_record(f.ring, n, size_of(random));
        if (n % 1000 == 999) f.ring.end_frame();
        if (n % 100000 == 99999) f.ring.drain();
    }
    f.ring.drain();
    consumer.join();
    CHECK(wrong == 0);
}
