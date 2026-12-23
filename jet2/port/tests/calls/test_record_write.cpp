// The record written inline (calls/recording.h, record_write.h; CPU capture m30i-cpu2): the bytes it leaves in the
// ring, when the device thread sees it, what is counted, and when nothing is written.
//
// recorded() writes into the ring that detail::engine names. To read the bytes, a test points that at a ring of its own
// over memory it holds; the engine's device thread keeps its ring and has nothing to play.
#include <stdint.h>
#include <string.h>

#include <atomic>
#include <thread>
#include <type_traits>
#include <vector>

#include "doctest.h"
#include "engine.h"
#include "recording.h"
#include "test_engine.h"

using jet2::calls::DrawVertices;
using jet2::calls::Mode;
using jet2::calls::RecordHeader;
using jet2::calls::RecordType;
using jet2::calls::SetLight;
using jet2::calls::SetTexture;
using jet2::calls::SetVertexShaderConstant;
using jet2::calls::detail::engine;
using test::Engine;
using test::pointer;

namespace {

constexpr uint8_t kUntouched = 0xAA;

// A signal that counts the posts and the waits begun.
class CountingSignal : public jet2::gxm::WakeSignal {
public:
    void post() override {
        posts++;
        inner_.post();
    }
    void wait() override {
        waits++;
        inner_.wait();
    }
    std::atomic<uint32_t> posts{0}, waits{0};

private:
    jet2::gxm::CvWakeSignal inner_;
};

// The engine in thread mode, with recorded() writing into a ring of the test's own, filled with kUntouched. It wakes its
// consumer and publishes a group only after 1000 records, so that what is seen earlier was published or woken for.
class OwnRing {
public:
    explicit OwnRing(uint32_t capacity = 4096)
        : memory_(capacity / 4), ring(memory_.data(), capacity, consumer, producer, 1000, 1000) {
        memset(memory_.data(), kUntouched, capacity);
        engines_ring_ = engine.ring;
        engine.ring = &ring;
    }
    ~OwnRing() { engine.ring = engines_ring_; }

    const uint8_t* bytes() const { return reinterpret_cast<const uint8_t*>(memory_.data()); }
    bool untouched(uint32_t from) const {
        for (size_t i = from; i < memory_.size() * 4; i++)
            if (bytes()[i] != kUntouched) return false;
        return true;
    }

private:
    Engine engine_{Mode::Thread};
    std::vector<uint32_t> memory_;
    jet2::gxm::Ring* engines_ring_ = nullptr;

public:
    CountingSignal consumer, producer;
    jet2::gxm::Ring ring;
};

// A record's bytes as the ring is to hold them: the fixed part under a header of its type and `size`, then the tail,
// and kUntouched for what rounding the size up adds.
template <class Record>
std::vector<uint8_t> in_ring(const Record& record, const void* tail = nullptr, uint32_t tail_bytes = 0) {
    const uint32_t size = (uint32_t(sizeof record) + tail_bytes + 3) / 4 * 4;
    std::vector<uint8_t> bytes(size, kUntouched);
    memcpy(bytes.data(), &record, sizeof record);
    const RecordHeader header{static_cast<uint16_t>(Record::kType), static_cast<uint16_t>(size)};
    memcpy(bytes.data(), &header, sizeof header);
    if (tail_bytes != 0) memcpy(bytes.data() + sizeof record, tail, tail_bytes);
    return bytes;
}

bool starts_with(const OwnRing& ring, const std::vector<uint8_t>& expected) {
    return memcmp(ring.bytes(), expected.data(), expected.size()) == 0 &&
           ring.untouched(static_cast<uint32_t>(expected.size()));
}

}  // namespace

TEST_CASE("record write: a record without a tail is its fixed part under a header") {
    OwnRing ring;
    const SetTexture record{{}, 3, pointer(0x1234)};
    REQUIRE(jet2::calls::recorded(record));
    CHECK(starts_with(ring, in_ring(record)));
}

TEST_CASE("record write: a tail of a multiple of 4 bytes follows the fixed part") {
    OwnRing ring;
    float registers[8];
    for (int i = 0; i < 8; i++) registers[i] = 1.5f * static_cast<float>(i + 1);
    const SetVertexShaderConstant record{{}, -96, 2};
    REQUIRE(jet2::calls::recorded(record, registers, sizeof registers));
    CHECK(starts_with(ring, in_ring(record, registers, sizeof registers)));
}

TEST_CASE("record write: a tail that is no multiple of 4 rounds the size up and leaves the ring's bytes there") {
    OwnRing ring;
    const uint8_t light[5] = {1, 2, 3, 4, 5};
    const SetLight record{{}, 7, sizeof light};
    REQUIRE(jet2::calls::recorded(record, light, sizeof light));
    const std::vector<uint8_t> expected = in_ring(record, light, sizeof light);
    CHECK(expected.size() % 4 == 0);
    CHECK(expected.size() == sizeof record + 8);
    CHECK(starts_with(ring, expected));
}

TEST_CASE("record write: a record follows the one before it, and both are counted") {
    OwnRing ring;
    const SetTexture record{{}, 0, pointer(1)};
    REQUIRE(jet2::calls::recorded(record));
    REQUIRE(jet2::calls::recorded(record));
    CHECK(memcmp(ring.bytes() + sizeof record, in_ring(record).data(), sizeof record) == 0);
    CHECK(ring.untouched(2 * sizeof record));
    CHECK(jet2::calls::counters().records == 2);
    CHECK(jet2::calls::counters().record_bytes == 2 * sizeof record);
}

TEST_CASE("record write: a record that can draw is published at once, any other with its group") {
    OwnRing ring;
    REQUIRE(jet2::calls::recorded(SetTexture{{}, 0, nullptr}));
    CHECK(ring.ring.front() == nullptr);
    const auto seen_at_once = [&ring](const auto& record) {
        REQUIRE(jet2::calls::recorded(record));
        for (const RecordHeader* seen = ring.ring.front(); seen != nullptr; seen = ring.ring.front()) {
            const auto type = static_cast<RecordType>(seen->type);
            ring.ring.pop();
            if (type == std::remove_reference_t<decltype(record)>::kType) return true;
        }
        return false;
    };
    CHECK(seen_at_once(DrawVertices{{}, 4, 0, 3, nullptr}));
    CHECK(seen_at_once(jet2::calls::DrawIndexedVertices{{}, 4, 3, nullptr, nullptr}));
    CHECK(seen_at_once(jet2::calls::DrawVerticesUP{{}, 4, 0, 12, nullptr}));
    CHECK(seen_at_once(jet2::calls::DrawIndexedVerticesUP{{}, 4, 0, 12, 0, nullptr}));
    CHECK(seen_at_once(jet2::calls::End{{}, nullptr}));
    CHECK(seen_at_once(jet2::calls::Clear{{}, 0, 1, 0, 1.0f, 0, 0}));
    CHECK(seen_at_once(jet2::calls::EndScene{{}}));
    CHECK(ring.consumer.posts.load() == 0);   // publishing wakes nobody
}

TEST_CASE("record write: a frame's end wakes a sleeping device thread") {
    OwnRing ring;
    std::thread sleeper([&ring] {
        while (ring.ring.front() == nullptr) ring.ring.sleep();
        ring.ring.pop();
    });
    REQUIRE(test::eventually([&ring] { return ring.consumer.waits.load() == 1; }));
    CHECK(jet2::calls::recorded(jet2::calls::PresentFrame{{}}));
    CHECK(test::eventually([&ring] { return ring.consumer.posts.load() == 1; }));
    if (ring.consumer.posts.load() == 0) ring.ring.wake();   // so that a failure does not hang the test
    sleeper.join();
}

TEST_CASE("record write: a record larger than the ring takes is not written, and the caller makes the call") {
    OwnRing ring(64);   // records of 32 bytes at most
    const uint8_t registers[32] = {};
    CHECK_FALSE(jet2::calls::recorded(SetVertexShaderConstant{{}, 0, 2}, registers, sizeof registers));
    CHECK(ring.untouched(0));
    CHECK(jet2::calls::counters().records == 0);
}

TEST_CASE("record write: a record is seen by the engine's device thread without another record or a wake") {
    Engine engine_under_test(Mode::Thread);
    fake::hold_draws(true);
    REQUIRE(jet2::calls::recorded(DrawVertices{{}, 4, 0, 3, nullptr}));   // the device thread waits in it
    for (uintptr_t texture = 1; texture <= 3; texture++)                  // the fourth record wakes it
        REQUIRE(jet2::calls::recorded(SetTexture{{}, 0, pointer(texture)}));
    REQUIRE(jet2::calls::recorded(DrawVertices{{}, 4, 1, 3, nullptr}));   // wakes nobody
    fake::hold_draws(false);
    CHECK(test::eventually([] { return engine.ring->drained(); }));
}

TEST_CASE("record write: the engine has a ring only while it records for a device thread") {
    for (const Mode mode : {Mode::Inline, Mode::Check}) {
        Engine engine_under_test(mode);
        CHECK(engine.ring == nullptr);
        CHECK_FALSE(jet2::calls::recorded(SetTexture{{}, 0, nullptr}));
    }
    {
        Engine engine_under_test(Mode::Thread);
        CHECK(engine.ring != nullptr);
    }
    CHECK(engine.ring == nullptr);
    CHECK_FALSE(jet2::calls::recorded(SetTexture{{}, 0, nullptr}));
}
