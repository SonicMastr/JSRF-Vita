// Change detection: resource generations, the geometry hash and the verification schedule.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <cstring>
#include <vector>

#include "fast_hash.h"
#include "generations.h"
#include "verify.h"

using namespace jet2::device;

TEST_CASE("a write changes the generation of the resource written and of no other") {
    Generations generations;
    const uintptr_t a = 0x82000000, b = 0x82010000;
    const uint32_t a0 = generations.of(a), b0 = generations.of(b);
    CHECK(a0 != 0);
    CHECK(b0 != 0);
    generations.written(a);
    CHECK(generations.of(a) != a0);
    CHECK(generations.of(b) == b0);
}

TEST_CASE("every write is a new generation, and a loaded mission is one for every resource") {
    Generations generations;
    const uintptr_t a = 0x82000000, b = 0x93456780;
    uint32_t last = generations.of(a);
    for (int i = 0; i < 100; i++) {
        generations.written(a);
        CHECK(generations.of(a) != last);
        last = generations.of(a);
    }
    const uint32_t b0 = generations.of(b), epoch = generations.epoch();
    generations.everything_written();
    CHECK(generations.of(a) != last);
    CHECK(generations.of(b) != b0);
    CHECK(generations.epoch() != epoch);
}

// 99th Street on the Vita, 2026-12-24: a big mesh whose address shared its slot with a buffer the game fills every
// frame looked written every frame and was never kept, 3 ms a frame.
TEST_CASE("a buffer written every frame settles: no resource looks written with it for good") {
    Generations generations;
    const uintptr_t busy = 0x82345670;
    for (int frame = 0; frame < 1000; frame++) generations.written(0x90000000 + frame * 0x1230);   // a stage was loaded
    unsigned looks_written = 0;
    for (uintptr_t base = 0x81000000; base < 0x81000000 + (16u << 20); base += 16) {
        for (int frame = 0; frame < 4; frame++) generations.written(busy);
        const uint32_t before = generations.of(base);
        generations.written(busy);
        looks_written += generations.of(base) != before;
    }
    CHECK(looks_written == 0);
}

TEST_CASE("a change of any one bit changes the hash, at every length") {
    // Lengths cover whole 16-byte blocks, leftover words and leftover bytes.
    for (size_t length = 1; length <= 80; length++) {
        std::vector<uint8_t> data(length);
        for (size_t i = 0; i < length; i++) data[i] = uint8_t(i * 37 + 11);
        const uint64_t before = hash_bytes(data.data(), length);
        for (size_t i = 0; i < length; i++)
            for (int bit = 0; bit < 8; bit++) {
                data[i] ^= uint8_t(1 << bit);
                REQUIRE_MESSAGE(hash_bytes(data.data(), length) != before, "length ", length, " byte ", i);
                data[i] ^= uint8_t(1 << bit);
            }
        CHECK(hash_bytes(data.data(), length) == before);
    }
}

TEST_CASE("the hash does not depend on the alignment of the data and tells lengths apart") {
    std::vector<uint8_t> buffer(200, 0);
    for (size_t i = 0; i < 100; i++) buffer[i] = uint8_t(i);
    std::vector<uint8_t> moved(201, 0);
    memcpy(moved.data() + 1, buffer.data(), 100);
    CHECK(hash_bytes(buffer.data(), 100) == hash_bytes(moved.data() + 1, 100));
    CHECK(hash_bytes(buffer.data(), 100) != hash_bytes(buffer.data(), 101));
    const std::vector<uint8_t> zeros(64, 0);
    CHECK(hash_bytes(zeros.data(), 32) != hash_bytes(zeros.data(), 48));
}

TEST_CASE("a hash made in pieces is the hash of the whole, at every length and piece size") {
    std::vector<uint8_t> data(3 * 4096 + 100);
    for (size_t i = 0; i < data.size(); i++) data[i] = uint8_t(i * 37 + (i >> 8));
    for (size_t length : { size_t(0), size_t(3), size_t(16), size_t(17), size_t(63), size_t(4096), data.size() }) {
        for (size_t piece : { size_t(16), size_t(64), size_t(4096) }) {
            Hasher hasher;
            size_t done = 0;
            for (; length - done > piece; done += piece) hasher.blocks(data.data() + done, piece);
            CHECK(hasher.finish(data.data() + done, length - done) == hash_bytes(data.data(), length));
        }
    }
}

TEST_CASE("the sample sees the first and last words and the words a third and two thirds in") {
    std::vector<uint32_t> words(300, 7);
    const size_t bytes = words.size() * 4;
    const uint64_t before = sample_bytes(words.data(), bytes);
    for (size_t at : {size_t(0), words.size() - 1, words.size() / 3, words.size() * 2 / 3}) {
        words[at] ^= 1;
        CHECK(sample_bytes(words.data(), bytes) != before);
        words[at] ^= 1;
    }
    uint8_t small[3] = {1, 2, 3};
    const uint64_t short_before = sample_bytes(small, 3);
    small[2] = 9;
    CHECK(sample_bytes(small, 3) != short_before);
}

TEST_CASE("a resource used every frame is verified again within the interval, never later") {
    const unsigned interval = 8;
    Schedule schedule(interval);
    std::vector<Verify> entries(20);
    for (Verify & entry : entries) schedule.start(entry);
    std::vector<unsigned> since(entries.size(), 0), longest(entries.size(), 0), per_frame(100, 0);
    for (unsigned frame = 0; frame < 100; frame++) {
        schedule.next_frame();
        for (size_t i = 0; i < entries.size(); i++) {
            since[i]++;
            if (schedule.due(entries[i])) {
                longest[i] = since[i] > longest[i] ? since[i] : longest[i];
                since[i] = 0;
                per_frame[frame]++;
            }
        }
    }
    for (size_t i = 0; i < entries.size(); i++) {
        CHECK(longest[i] <= interval);
        CHECK(since[i] <= interval);
    }
    // The entries are spread over the interval: no frame verifies them all.
    for (unsigned frame = 16; frame < 100; frame++) CHECK(per_frame[frame] <= 3);
}

TEST_CASE("a resource that keeps passing waits twice as long each time, up to the longest wait") {
    Schedule schedule(8, 64);
    Verify entry;
    schedule.start(entry);
    std::vector<unsigned> gaps;
    unsigned since = 0;
    for (unsigned frame = 0; frame < 600; frame++) {
        schedule.next_frame();
        since++;
        if (schedule.due(entry)) {
            gaps.push_back(since);
            since = 0;
        }
    }
    REQUIRE(gaps.size() >= 6);
    CHECK(gaps[0] <= 8);    // its first turn comes within the interval
    // Then each wait is at most twice the one before and never past the longest; half of the resources take one
    // turn early at every doubling, which keeps the turns of many spread (the next case).
    unsigned longest = 0;
    for (size_t i = 1; i < gaps.size(); i++) {
        CHECK(gaps[i] <= 64);
        longest = gaps[i] > longest ? gaps[i] : longest;
    }
    CHECK(longest == 64);
    for (size_t i = gaps.size() - 3; i < gaps.size(); i++) CHECK(gaps[i] == 64);   // and there it stays
    // Hashed for another reason (written with notice): it starts again at the interval.
    schedule.start(entry);
    since = 0;
    for (unsigned frame = 0; frame < 9; frame++) {
        schedule.next_frame();
        since++;
        if (schedule.due(entry)) break;
    }
    CHECK(since <= 8);
}

TEST_CASE("the turns of resources that wait longer stay spread over the longer wait") {
    const unsigned interval = 8, longest_wait = 64, count = 320;
    Schedule schedule(interval, longest_wait);
    std::vector<Verify> entries(count);
    for (Verify & entry : entries) schedule.start(entry);
    std::vector<unsigned> since(count, 0), per_frame(1000, 0);
    for (unsigned frame = 0; frame < 1000; frame++) {
        schedule.next_frame();
        for (size_t i = 0; i < count; i++) {
            since[i]++;
            if (schedule.due(entries[i])) {
                CHECK(since[i] <= longest_wait);   // never later than the longest wait
                since[i] = 0;
                per_frame[frame]++;
            }
        }
    }
    // 320 resources once every 64 frames is 5 a frame. Without the spreading they would all come within 8 frames
    // of every 64: 40 a frame there and none between.
    unsigned total = 0;
    for (unsigned frame = 300; frame < 1000; frame++) {
        CHECK(per_frame[frame] <= 10);
        total += per_frame[frame];
    }
    CHECK(total >= 700 * 5 - 320);
    CHECK(total <= 700 * 5 + 320);
}

TEST_CASE("a longest wait below the interval, or none, leaves every wait the interval") {
    for (unsigned longest_wait : {0u, 4u, 8u}) {
        Schedule schedule(8, longest_wait);
        Verify entry;
        schedule.start(entry);
        unsigned since = 0, turns = 0;
        for (unsigned frame = 0; frame < 200; frame++) {
            schedule.next_frame();
            since++;
            if (schedule.due(entry)) {
                if (turns++) CHECK(since == 8);
                since = 0;
            }
        }
        CHECK(turns >= 24);
    }
}

TEST_CASE("a resource not used for a while is verified at its next use") {
    Schedule schedule(32);
    Verify entry;
    schedule.start(entry);
    for (int i = 0; i < 500; i++) schedule.next_frame();
    CHECK(schedule.due(entry));
    CHECK_FALSE(schedule.due(entry));
}

TEST_CASE("the schedule counts frames, never 0") {
    Schedule schedule(32);
    const uint32_t first = schedule.frame();
    CHECK(first != 0);
    schedule.next_frame();
    CHECK(schedule.frame() == first + 1);
}

TEST_CASE("verify all verifies at every use, verify off never") {
    Schedule all(1, 256), off(0, 256);   // the longest wait changes neither
    Verify a, b;
    all.start(a);
    off.start(b);
    CHECK(all.due(a));
    CHECK(all.due(a));
    all.next_frame();
    CHECK(all.due(a));
    for (int i = 0; i < 100; i++) off.next_frame();
    CHECK_FALSE(off.due(b));
}

TEST_CASE("a demoted address stays demoted until cleared") {
    Demoted demoted;
    CHECK_FALSE(demoted.contains(0x82000000));
    CHECK(demoted.insert(0x82000000));
    CHECK(demoted.insert(0x82000000));
    CHECK(demoted.contains(0x82000000));
    CHECK_FALSE(demoted.contains(0x82000010));
    CHECK(demoted.size() == 1);
    demoted.clear();
    CHECK_FALSE(demoted.contains(0x82000000));
}

TEST_CASE("a full demotion set refuses more and keeps what it has") {
    Demoted demoted;
    size_t taken = 0;
    for (uintptr_t i = 1; i <= Demoted::SLOTS; i++) taken += demoted.insert(i * 4096) ? 1 : 0;
    CHECK(taken < Demoted::SLOTS);
    CHECK(taken == demoted.size());
    CHECK(demoted.contains(4096));
}
