// The byte ring on its own: order, wrap-around, back-pressure, the one-frame-ahead rule, drain, the batched wake and
// the groups in which records and pops are published (spec M30-D17).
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

// A ring over its own memory and signals. publish_every 1: every record is published as it is committed, so that a test
// that steps both sides by hand sees each at once; the tests of the groups name another.
struct Fixture {
    explicit Fixture(uint32_t capacity, uint32_t wake_every = 16, uint32_t publish_every = 1)
        : memory(capacity / 4), ring(memory.data(), capacity, consumer, producer, wake_every, publish_every) {}
    std::vector<uint32_t> memory;
    CountingSignal consumer, producer;
    Ring ring;

    // The byte `offset` bytes into the ring's memory.
    const uint8_t* at(uint32_t offset) const { return reinterpret_cast<const uint8_t*>(memory.data()) + offset; }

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

// reserve() has a short way in ring.h for a record that needs no padding and fits the room last seen, and everything
// else goes on in ring.cpp. These are its borders.
TEST_CASE("ring: a record that ends exactly at the end of the memory has no padding before it") {
    Fixture f(256);
    for (uint32_t n = 0; n < 7; n++) {   // to offset 224
        write_record(f.ring, n, 32);
        REQUIRE(f.ring.front() != nullptr);
        f.ring.pop();
    }
    write_record(f.ring, 7, 32);
    const RecordHeader* last = f.ring.front();
    REQUIRE(last != nullptr);
    CHECK(reinterpret_cast<const uint8_t*>(last) == f.at(224));
    CHECK(record_is(last, 7, 32));
    f.ring.pop();
    write_record(f.ring, 8, 32);   // the next one starts the ring again
    REQUIRE(f.ring.front() != nullptr);
    CHECK(reinterpret_cast<const uint8_t*>(f.ring.front()) == f.at(0));
}

TEST_CASE("ring: a record that does not fit before the end starts the ring again, behind a padding record") {
    Fixture f(256);
    // The room as the producer last saw it has to be large, so that only the end of the memory stands in the way: the
    // fifth record makes it look at the consumer's position when the producer is at offset 192.
    const uint32_t sizes[5] = {96, 96, 96, 96, 32};
    for (uint32_t n = 0; n < 5; n++) {
        write_record(f.ring, n, sizes[n]);
        REQUIRE(f.ring.front() != nullptr);
        f.ring.pop();
    }
    write_record(f.ring, 5, 64);   // at offset 224, with 32 bytes to the end and 224 free
    RecordHeader padding;
    std::memcpy(&padding, f.at(224), sizeof padding);
    CHECK(padding.type == jet2::gxm::kPaddingType);
    CHECK(padding.size == 32);
    const RecordHeader* record = f.ring.front();   // passes the padding
    REQUIRE(record != nullptr);
    CHECK(reinterpret_cast<const uint8_t*>(record) == f.at(0));
    CHECK(record_is(record, 5, 64));
}

TEST_CASE("ring: a record that fits before the end but not in the free room waits, and overwrites nothing") {
    Fixture f(64);
    for (uint32_t n = 0; n < 4; n++) write_record(f.ring, n, 16);   // full, and the producer at offset 0 again
    std::thread producer([&] { write_record(f.ring, 4, 16); });
    CHECK(eventually([&] { return f.producer.waits.load() == 1; }));
    for (uint32_t n = 0; n < 4; n++) {
        REQUIRE(f.ring.front() != nullptr);
        CHECK(record_is(f.ring.front(), n, 16));
        f.ring.pop();
    }
    producer.join();
    CHECK(f.ring.stats().full_waits == 1);
    f.ring.wake();
    REQUIRE(f.ring.front() != nullptr);
    CHECK(record_is(f.ring.front(), 4, 16));
}

TEST_CASE("ring: a record that takes exactly the room left is written without a wait") {
    Fixture f(64);
    for (uint32_t n = 0; n < 4; n++) write_record(f.ring, n, 16);   // the fourth fills the ring to the last byte
    CHECK(f.ring.stats().full_waits == 0);
    CHECK(f.producer.waits.load() == 0);
}

TEST_CASE("ring: the producer looks at the consumer's position again when the room it last saw is too small") {
    Fixture f(128);
    for (uint32_t n = 0; n < 3; n++) write_record(f.ring, n, 32);
    for (uint32_t n = 0; n < 3; n++) {
        REQUIRE(f.ring.front() != nullptr);
        f.ring.pop();
    }
    write_record(f.ring, 3, 32);   // the room as last seen: 32 bytes, exactly enough
    write_record(f.ring, 4, 32);   // the room as last seen: none; there are 96 bytes
    CHECK(f.ring.stats().full_waits == 0);
    CHECK(f.producer.waits.load() == 0);
    for (uint32_t n = 3; n < 5; n++) {
        REQUIRE(f.ring.front() != nullptr);
        CHECK(record_is(f.ring.front(), n, 32));
        f.ring.pop();
    }
}

TEST_CASE("ring: the padding before a record counts for the room it needs") {
    Fixture f(64);
    write_record(f.ring, 0, 16);
    REQUIRE(f.ring.front() != nullptr);
    f.ring.pop();                     // the consumer is at 16
    write_record(f.ring, 1, 16);
    write_record(f.ring, 2, 16);      // the producer is at 48: 16 bytes to the end, 32 bytes free
    std::atomic<bool> written{false};
    std::thread producer([&] {
        write_record(f.ring, 3, 24);  // 24 fit the free 32, with the padding's 16 they do not
        written = true;
    });
    REQUIRE(eventually([&] { return f.producer.waits.load() == 1; }));
    CHECK_FALSE(written.load());
    for (uint32_t n = 1; n < 3; n++) {
        REQUIRE(f.ring.front() != nullptr);
        CHECK(record_is(f.ring.front(), n, 16));
        f.ring.pop();
    }
    producer.join();
    CHECK(f.ring.stats().full_waits == 1);
    f.ring.wake();
    REQUIRE(f.ring.front() != nullptr);
    CHECK(record_is(f.ring.front(), 3, 24));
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
    REQUIRE(eventually([&] { return f.consumer.waits.load() >= 1; }));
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
    REQUIRE(eventually([&] { return f.consumer.waits.load() >= 1; }));
    stop = true;
    f.ring.wake_consumer();
    consumer.join();
    CHECK(f.ring.front() == nullptr);
}

TEST_CASE("ring: two threads, millions of records of every size, with frames and drains") {
    Fixture f(4096, 16, Ring::kDefaultPublishEvery);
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

TEST_CASE("ring: a committed record is published with its group of publish_every") {
    Fixture f(1024, 16, 4);
    for (uint32_t group = 0; group < 2; group++) {
        for (uint32_t n = 0; n < 3; n++) {
            write_record(f.ring, group * 4 + n, 16);
            CHECK(f.ring.front() == nullptr);
        }
        write_record(f.ring, group * 4 + 3, 16);
        for (uint32_t n = 0; n < 4; n++) {
            REQUIRE(f.ring.front() != nullptr);
            CHECK(record_is(f.ring.front(), group * 4 + n, 16));
            f.ring.pop();
        }
        CHECK(f.ring.front() == nullptr);
    }
    CHECK(f.consumer.posts.load() == 0);
}

TEST_CASE("ring: publish() and wake() make a committed record visible at once") {
    Fixture f(1024, 16, 8);
    write_record(f.ring, 0, 16);
    CHECK(f.ring.front() == nullptr);
    f.ring.publish();
    REQUIRE(f.ring.front() != nullptr);
    CHECK(record_is(f.ring.front(), 0, 16));
    f.ring.pop();
    CHECK(f.consumer.posts.load() == 0);   // publish() wakes nobody
    write_record(f.ring, 1, 16);
    CHECK(f.ring.front() == nullptr);
    f.ring.wake();
    REQUIRE(f.ring.front() != nullptr);
    CHECK(record_is(f.ring.front(), 1, 16));
}

TEST_CASE("ring: publish() starts the next group") {
    Fixture f(1024, 16, 4);
    write_record(f.ring, 0, 16);
    f.ring.publish();
    REQUIRE(f.ring.front() != nullptr);
    f.ring.pop();
    for (uint32_t n = 1; n < 4; n++) write_record(f.ring, n, 16);
    CHECK(f.ring.front() == nullptr);   // three records since the publish()
    write_record(f.ring, 4, 16);
    CHECK(f.ring.front() != nullptr);
}

TEST_CASE("ring: a record not yet published does not look played, and drain() waits until it is popped") {
    Fixture f(1024, 16, 8);
    write_record(f.ring, 0, 16);
    CHECK_FALSE(f.ring.drained());
    std::atomic<bool> popped{false};
    std::thread consumer([&] {
        while (f.ring.front() == nullptr) f.ring.sleep();
        settle();   // long enough for a drain() that did not wait for the pop to return
        popped = true;
        f.ring.pop();   // and no further look: the pop alone must tell the producer
    });
    f.ring.drain();
    CHECK(popped.load());
    CHECK(f.ring.drained());
    consumer.join();
}

TEST_CASE("ring: a consumer that has popped all it saw has published it, however few that were") {
    Fixture f(64);   // four records of 16 bytes fill it
    for (uint32_t n = 0; n < 4; n++) write_record(f.ring, n, 16);
    for (uint32_t n = 0; n < 4; n++) {
        REQUIRE(f.ring.front() != nullptr);
        f.ring.pop();
    }
    CHECK(f.ring.front() == nullptr);
    CHECK(f.ring.drained());
    for (uint32_t n = 4; n < 8; n++) write_record(f.ring, n, 16);   // the room is the producer's, without a wait
    CHECK(f.ring.stats().full_waits == 0);
}

TEST_CASE("ring: pops are published in groups of kPublishPops") {
    Fixture f(256);   // 64 records of 4 bytes fill it
    for (uint32_t n = 0; n < 64; n++) write_record(f.ring, n, 4);
    REQUIRE(f.ring.front() != nullptr);   // the consumer has seen all 64
    for (uint32_t n = 0; n < Ring::kPublishPops; n++) f.ring.pop();
    for (uint32_t n = 0; n < Ring::kPublishPops; n++) write_record(f.ring, 64 + n, 4);
    CHECK(f.ring.stats().full_waits == 0);
}

TEST_CASE("ring: a producer that asks before a group of pops is full finds no room yet, and is woken by the next pop") {
    Fixture f(256);
    for (uint32_t n = 0; n < 64; n++) write_record(f.ring, n, 4);
    REQUIRE(f.ring.front() != nullptr);
    for (uint32_t n = 0; n < Ring::kPublishPops - 1; n++) f.ring.pop();
    std::thread producer([&] { write_record(f.ring, 64, 4); });
    CHECK(eventually([&] { return f.producer.waits.load() == 1; }));   // fifteen pops are not yet the producer's
    f.ring.pop();   // the sixteenth
    producer.join();
    CHECK(f.ring.stats().full_waits == 1);
}

// Without this a frame's end would wait for up to a group of records into the next frame.
TEST_CASE("ring: a sleeping producer is woken by the pop that reaches what it waits for, before the group is full") {
    Fixture f(256);
    for (uint32_t n = 0; n < 64; n++) write_record(f.ring, n, 4);
    REQUIRE(f.ring.front() != nullptr);
    std::thread producer([&] { write_record(f.ring, 64, 4); });
    REQUIRE(eventually([&] { return f.producer.waits.load() == 1; }));
    f.ring.pop();   // the first pop: exactly the room asked for
    CHECK(eventually([&] { return f.producer.posts.load() == 1; }));
    // Should it not have been posted: a full group of pops lets the producer go, and the test fails instead of hanging.
    for (uint32_t n = 1; n < Ring::kPublishPops; n++) f.ring.pop();
    producer.join();
}

TEST_CASE("ring: two threads on a ring smaller than a group of pops, publishing at every rate") {
    for (const uint32_t publish_every : {1u, 3u, 8u, 64u}) {
        CAPTURE(publish_every);
        Fixture f(64, 5, publish_every);   // 16 records of 4 bytes fill it, and the largest is 32
        constexpr uint32_t kRecords = 20000;
        const auto size_of = [](std::minstd_rand& random) { return 4u * (1u + random() % 8u); };
        uint32_t wrong = 0;
        std::thread consumer([&] {
            std::minstd_rand random(7);
            for (uint32_t n = 0; n < kRecords; n++) {
                while (f.ring.front() == nullptr) f.ring.sleep();
                const uint32_t bytes = size_of(random);
                if (!record_is(f.ring.front(), n, bytes)) wrong++;
                f.ring.pop();
            }
        });
        std::minstd_rand random(7), events(8);
        for (uint32_t n = 0; n < kRecords; n++) {
            write_record(f.ring, n, size_of(random));
            const uint32_t event = events() % 64;
            if (event == 0) f.ring.publish();
            else if (event == 1) f.ring.wake();
            else if (event == 2) f.ring.end_frame();
            else if (event == 3) f.ring.drain();
        }
        f.ring.drain();
        consumer.join();
        CHECK(wrong == 0);
    }
}

TEST_CASE("ring: with a stage, a record reaches the consumer only past it, and as the stage left it") {
    Fixture f(1024, 16, 4);
    CountingSignal stage;
    f.ring.add_stage(stage);
    write_record(f.ring, 0, 16);
    CHECK(f.ring.stage_front() == nullptr);
    write_record(f.ring, 1, 16);
    f.ring.publish();
    CHECK(f.ring.front() == nullptr);
    RecordHeader* first = f.ring.stage_front();
    REQUIRE(first != nullptr);
    first->type = 100;   // as the stage may
    f.ring.stage_pass();
    CHECK(f.ring.front() == nullptr);   // neither its group full nor all the stage saw passed
    REQUIRE(f.ring.stage_front() != nullptr);
    f.ring.stage_pass();                // all it saw
    REQUIRE(f.ring.front() != nullptr);
    CHECK(f.ring.front()->type == 100);
    f.ring.pop();
    CHECK(record_is(f.ring.front(), 1, 16));
    f.ring.pop();
    CHECK(f.consumer.posts.load() == 0);
    CHECK(f.ring.drained());
}

TEST_CASE("ring: the producer's wake() wakes the stage, and the stage wakes the consumer before it sleeps") {
    Fixture f(1024, 32, 8);
    CountingSignal stage;
    f.ring.add_stage(stage);
    std::atomic<uint32_t> popped{0};
    std::thread consumer([&] {
        while (popped.load() < 2) {
            if (f.ring.front() == nullptr) {
                f.ring.sleep();
                continue;
            }
            f.ring.pop();
            popped++;
        }
    });
    std::thread staging([&] {
        for (uint32_t n = 0; n < 2; n++) {
            while (f.ring.stage_front() == nullptr) f.ring.stage_sleep();
            f.ring.stage_pass();
        }
        f.ring.stage_flush();
    });
    REQUIRE(eventually([&] { return stage.waits.load() >= 1; }));
    REQUIRE(eventually([&] { return f.consumer.waits.load() >= 1; }));
    write_record(f.ring, 0, 16);
    write_record(f.ring, 1, 16);
    f.ring.drain();   // wakes the stage, which wakes the consumer
    staging.join();
    consumer.join();
    CHECK(popped.load() == 2);
    CHECK(stage.posts.load() >= 1);
}

TEST_CASE("ring: three threads, a stage that changes every record, with frames and drains, at every rate") {
    const char* asked = std::getenv("RING_STRESS_RECORDS");
    const uint32_t records = asked ? static_cast<uint32_t>(std::atoi(asked)) / 10 : 20000;
    for (const uint32_t publish_every : {1u, 3u, 8u, 64u}) {
        CAPTURE(publish_every);
        Fixture f(256, 5, publish_every);
        CountingSignal stage;
        f.ring.add_stage(stage);
        const auto size_of = [](std::minstd_rand& random) { return 8u + 4u * (random() % 8u); };
        uint32_t wrong = 0;
        std::thread staging([&] {
            std::minstd_rand events(9);
            for (uint32_t n = 0; n < records; n++) {
                RecordHeader* record;
                while ((record = f.ring.stage_front()) == nullptr) f.ring.stage_sleep();
                uint32_t word;
                std::memcpy(&word, record + 1, 4);
                word ^= 0x5A5A5A5Au;
                std::memcpy(record + 1, &word, 4);
                f.ring.stage_pass();
                if (events() % 1024 == 0) std::this_thread::yield();
            }
            f.ring.stage_flush();
        });
        std::thread consumer([&] {
            std::minstd_rand random(7);
            for (uint32_t n = 0; n < records; n++) {
                while (f.ring.front() == nullptr) f.ring.sleep();
                const uint32_t bytes = size_of(random);
                uint32_t word;
                std::memcpy(&word, f.ring.front() + 1, 4);
                if (f.ring.front()->size != bytes || word != ((n * 2654435761u + 4) ^ 0x5A5A5A5Au)) wrong++;
                f.ring.pop();
            }
        });
        std::minstd_rand random(7), events(8);
        for (uint32_t n = 0; n < records; n++) {
            write_record(f.ring, n, size_of(random));
            const uint32_t event = events() % 64;
            if (event == 0) f.ring.publish();
            else if (event == 1) f.ring.wake();
            else if (event == 2) f.ring.end_frame();
            else if (event == 3) f.ring.drain();
        }
        f.ring.drain();
        staging.join();
        consumer.join();
        CHECK(wrong == 0);
    }
}
