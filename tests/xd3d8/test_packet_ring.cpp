// The Direct3D recorder's packet ring alone (spec M18-D4.2, plan Task T2.3), with test bodies: the C++17 standard
// library and doctest only, so the portable check can build it for every target (plan Task T4.5).
#include <doctest/doctest.h>

#include <xd3d8_back/packet_ring.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <random>
#include <thread>
#include <vector>

using xd3d8::detail::PacketHeader;
using xd3d8::detail::PacketRing;

namespace {

struct TestBody {
    uint64_t value = 0;
    uint32_t payload_bytes = 0;
};

// The payload byte at `i` of packet `sequence`: a pattern no two packets share at the same offset.
uint8_t pattern(uint64_t sequence, size_t i) {
    return uint8_t((sequence * 131 + i * 7 + 3) & 0xFF);
}

// Writes one packet of `payload` bytes; false when it does not fit now.
bool push(PacketRing& ring, uint16_t type, uint64_t value, size_t payload) {
    uint8_t* bytes = nullptr;
    TestBody* body = ring.begin<TestBody>(type, payload, bytes);
    if (!body) return false;
    body->value = value;
    body->payload_bytes = uint32_t(payload);
    for (size_t i = 0; i < payload; ++i) bytes[i] = pattern(ring.produced(), i);
    ring.commit();
    return true;
}

// Reads one packet and checks it against `value` and its pattern; false when there is none.
bool pop(PacketRing& ring, uint16_t type, uint64_t value, size_t payload) {
    const PacketHeader* header = ring.peek();
    if (!header) return false;
    CHECK(header->type == type);
    const auto* body = static_cast<const TestBody*>(PacketRing::body(header));
    CHECK(body->value == value);
    CHECK(body->payload_bytes == payload);
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(body) + 16;   // a TestBody is one unit
    size_t wrong = 0;
    for (size_t i = 0; i < payload; ++i) wrong += bytes[i] != pattern(header->sequence, i);
    CHECK(wrong == 0);
    CHECK(header->bytes == PacketRing::packet_bytes(sizeof(TestBody), payload));
    ring.release();
    return true;
}

}  // namespace

TEST_CASE("M18-D4.2: packets of 0 to 200,000 payload bytes round-trip through one ring") {
    PacketRing ring(1u << 20);
    uint64_t value = 0;
    for (const size_t payload : {size_t(0), size_t(1), size_t(15), size_t(16), size_t(17), size_t(4096), size_t(200000)}) {
        CAPTURE(payload);
        REQUIRE(push(ring, 7, ++value, payload));
        CHECK(ring.peek() == nullptr);   // committed, not yet published
        ring.publish();
        REQUIRE(pop(ring, 7, value, payload));
        CHECK(ring.peek() == nullptr);
        CHECK(ring.empty());
    }
    CHECK(ring.produced() == 7);
    CHECK(ring.consumed() == 7);
}

TEST_CASE("M18-D4.2: a packet that would cross the end starts at the start, after a padding packet") {
    PacketRing ring(256);
    // 16 header + 16 body + 48 payload = 80 bytes: three fill 240 of the 256, the fourth cannot fit before the end.
    for (int i = 0; i < 3; ++i) REQUIRE(push(ring, 1, uint64_t(i), 48));
    ring.publish();
    CHECK_FALSE(push(ring, 1, 3, 48));   // 16 bytes left before the end and none freed
    REQUIRE(pop(ring, 1, 0, 48));        // frees the 80 bytes at the start
    CHECK(ring.free_bytes() == 96);      // the 16-byte tail and the 80 freed
    REQUIRE(push(ring, 1, 3, 48));       // padding over the tail, then the packet at the ring's start
    CHECK(ring.free_bytes() == 0);
    CHECK_FALSE(push(ring, 1, 4, 0));
    ring.publish();
    REQUIRE(pop(ring, 1, 1, 48));
    REQUIRE(pop(ring, 1, 2, 48));
    REQUIRE(pop(ring, 1, 3, 48));        // the padding is skipped, never shown
    CHECK(ring.peek() == nullptr);
    CHECK(ring.empty());
}

TEST_CASE("M18-D4.2: begin refuses a packet that does not fit now and takes it once the consumer frees room") {
    PacketRing ring(1024);
    size_t pushed = 0;
    while (push(ring, 2, pushed, 100)) ++pushed;
    CHECK(pushed > 0);
    CHECK(ring.free_bytes() < PacketRing::packet_bytes(sizeof(TestBody), 100));
    ring.publish();
    REQUIRE(pop(ring, 2, 0, 100));
    CHECK(push(ring, 2, pushed, 100));
}

TEST_CASE("M18-D4.2: fits_ever is half the ring, and a packet past it is refused even when the ring is empty") {
    PacketRing ring(4096);
    CHECK(ring.fits_ever(2048));
    CHECK_FALSE(ring.fits_ever(2049));
    const size_t largest = 2048 - PacketRing::packet_bytes(sizeof(TestBody), 0);
    CHECK(PacketRing::packet_bytes(sizeof(TestBody), largest) == 2048);
    CHECK(push(ring, 3, 1, largest));
    ring.publish();
    REQUIRE(pop(ring, 3, 1, largest));
    CHECK_FALSE(push(ring, 3, 2, largest + 1));
    CHECK(ring.empty());
}

namespace {

// A body that owns something: the consumer destroys it after the packet ran, once.
struct OwningBody {
    std::shared_ptr<int> owned;
};

}  // namespace

TEST_CASE("M18-D4.2: an owning body is destroyed exactly once, by the consumer") {
    PacketRing ring(1024);
    int destroyed = 0;
    {
        std::shared_ptr<int> value(new int(5), [&destroyed](int* p) {
            ++destroyed;
            delete p;
        });
        uint8_t* payload = nullptr;
        OwningBody* body = ring.begin<OwningBody>(4, 0, payload, OwningBody{value});
        REQUIRE(body);
        ring.commit();
        ring.publish();
    }
    CHECK(destroyed == 0);   // the ring's body holds it
    const PacketHeader* header = ring.peek();
    REQUIRE(header);
    auto* body = static_cast<OwningBody*>(PacketRing::body(header));
    CHECK(*body->owned == 5);
    body->~OwningBody();
    ring.release();
    CHECK(destroyed == 1);
}

TEST_CASE("M18-D4.2: a spinning consumer on another thread sees 1,000,000 packets in order with their bytes") {
    PacketRing ring(1u << 16);
    constexpr uint64_t kPackets = 1000000;
    std::atomic<uint64_t> wrong{0};
    std::thread consumer([&] {
        uint64_t next = 0;
        while (next < kPackets) {
            const PacketHeader* header = ring.peek();
            if (!header) {
                std::this_thread::yield();
                continue;
            }
            const auto* body = static_cast<const TestBody*>(PacketRing::body(header));
            const uint8_t* bytes = reinterpret_cast<const uint8_t*>(body) + 16;
            bool ok = header->sequence == next && body->value == next * 3 && header->type == 9;
            for (size_t i = 0; i < body->payload_bytes; ++i) ok = ok && bytes[i] == pattern(header->sequence, i);
            if (!ok) wrong.fetch_add(1);
            ring.release();
            ++next;
        }
    });
    std::mt19937 random(12345);
    for (uint64_t i = 0; i < kPackets; ++i) {
        const size_t payload = random() % 600;
        while (!push(ring, 9, i * 3, payload)) {
            ring.publish();
            std::this_thread::yield();
        }
        if (random() % 4 == 0) ring.publish();   // publication in batches, as the recorder's check points do
    }
    ring.publish();
    consumer.join();
    CHECK(wrong.load() == 0);
    CHECK(ring.empty());
    CHECK(ring.consumed() == kPackets);
}

TEST_CASE("M22: deferred releases free no bytes for the producer until the consumer flushes them") {
    PacketRing ring(1u << 12);
    const size_t each = PacketRing::packet_bytes(sizeof(TestBody), 0);
    uint64_t pushed = 0;
    while (push(ring, 7, ++pushed, 0)) {}   // fill the ring
    --pushed;
    ring.publish();
    CHECK(pushed == (1u << 12) / each);
    // The consumer runs three packets and gives them back to itself only.
    for (int i = 0; i < 3; ++i) {
        REQUIRE(ring.peek() != nullptr);
        ring.release_deferred();
    }
    CHECK(ring.own_read_position() == 3 * each);
    CHECK(ring.read_position() == 0);   // nothing published yet
    CHECK(ring.consumed() == 0);
    CHECK_FALSE(push(ring, 7, 99, 0));  // the producer sees a full ring
    ring.flush_released();
    CHECK(ring.read_position() == 3 * each);
    CHECK(ring.consumed() == 3);
    CHECK(push(ring, 7, 100, 0));       // and now room for the three it was given back
    ring.flush_released();              // a second flush with nothing new changes nothing
    CHECK(ring.read_position() == 3 * each);
    CHECK(ring.consumed() == 3);
}

TEST_CASE("M22: deferred and immediate releases mix, and a padding packet's skip is published at once") {
    PacketRing ring(1u << 10);
    uint64_t value = 0;
    // Enough packets with payloads to wrap the ring several times, releasing a mix and flushing every few.
    uint64_t popped = 0;
    for (int round = 0; round < 200; ++round) {
        while (push(ring, 7, ++value, 100 + size_t(round % 5) * 40)) {}
        --value;
        ring.publish();
        int released = 0;
        while (ring.peek()) {
            if (released++ % 2) ring.release(); else ring.release_deferred();
            ++popped;
        }
        ring.flush_released();
        CHECK(ring.read_position() == ring.own_read_position());
        CHECK(ring.empty());
    }
    CHECK(ring.consumed() == popped);
    CHECK(popped == value);
}
