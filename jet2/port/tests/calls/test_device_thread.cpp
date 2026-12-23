// The device thread and its ring, which publishes records in groups (spec M30-D17): a record that is written and not yet
// published must never look played, and a record that can draw is to be seen at once.
#include <stdint.h>
#include <string.h>

#include <functional>

#include "device_thread.h"
#include "doctest.h"
#include "test_engine.h"   // eventually() and the fake device layer

using jet2::calls::DeviceThread;
using jet2::calls::RecordType;

namespace {

// A device thread over a ring of 4 KB and the fake device layer, started for one test.
struct Device {
    Device() {
        fake::reset();
        REQUIRE(thread.start(platform, 4096));
    }
    ~Device() {
        fake::hold_draws(false);
        thread.stop();
    }
    template <class Record>
    void write(const Record& record, const void* tail = nullptr, uint32_t tail_bytes = 0) {
        REQUIRE(thread.write(Record::kType, &record, sizeof record, tail, tail_bytes) != 0);
    }
    void set_texture(uintptr_t texture) { write(jet2::calls::SetTexture{{}, 0, test::pointer(texture)}); }
    void draw_vertices(uint32_t first) { write(jet2::calls::DrawVertices{{}, 4, first, 3, nullptr}); }

    test::Platform platform;
    DeviceThread thread;
};

// The publish alone wakes nobody, so the test keeps the device thread busy inside a draw while `last` is written: it
// finds `last` when it looks again, if `last` was published, and otherwise sleeps without ever seeing it.
void check_published_at_once(const std::function<void(Device&)>& last) {
    Device device;
    fake::hold_draws(true);
    device.draw_vertices(0);                                                           // the device thread waits in it
    for (uintptr_t texture = 1; texture <= 3; texture++) device.set_texture(texture);   // the fourth record wakes it
    last(device);                                                                      // wakes nobody
    fake::hold_draws(false);
    CHECK(test::eventually([&] { return device.thread.played(); }));
}

}  // namespace

TEST_CASE("device thread: a record written and not yet published does not look played") {
    Device device;
    for (uintptr_t texture = 1; texture <= 3; texture++) device.set_texture(texture);   // fewer than a group, no wake
    CHECK_FALSE(device.thread.played());
    CHECK(fake::device_calls().empty());
    CHECK(device.thread.wait_until_played());
    CHECK(fake::device_calls().size() == 3);
    CHECK(device.thread.played());
    CHECK_FALSE(device.thread.wait_until_played());
}

TEST_CASE("device thread: every record that can draw is published at once") {
    static const uint16_t indices[3] = {0, 1, 2};
    static const uint8_t vertices[3 * 4] = {};
    SUBCASE("DrawVertices") {
        check_published_at_once([](Device& device) { device.draw_vertices(1); });
    }
    SUBCASE("DrawIndexedVertices") {
        check_published_at_once(
            [](Device& device) { device.write(jet2::calls::DrawIndexedVertices{{}, 4, 3, indices, nullptr}); });
    }
    SUBCASE("DrawVerticesUP") {
        check_published_at_once([](Device& device) {
            device.write(jet2::calls::DrawVerticesUP{{}, 4, 3, 4, nullptr}, vertices, sizeof vertices);
        });
    }
    SUBCASE("DrawIndexedVerticesUP, whose tail is filled in place") {
        check_published_at_once([](Device& device) {
            const jet2::calls::DrawIndexedVerticesUP record{{}, 4, 3, 4, sizeof vertices, nullptr};
            const uint64_t index_bytes = jet2::calls::padded_index_bytes(3);
            uint8_t* tail = device.thread.reserve(record.kType, &record, sizeof record, index_bytes + sizeof vertices);
            REQUIRE(tail != nullptr);
            memset(tail, 0, static_cast<size_t>(index_bytes));
            memcpy(tail, indices, sizeof indices);
            memcpy(tail + index_bytes, vertices, sizeof vertices);
            device.thread.commit();
        });
    }
    SUBCASE("End") {
        check_published_at_once([](Device& device) { device.write(jet2::calls::End{{}, nullptr}); });
    }
    SUBCASE("Clear") {
        check_published_at_once(
            [](Device& device) { device.write(jet2::calls::Clear{{}, 0, 1, 0, 1.0f, 0, 0}); });
    }
    SUBCASE("EndScene") {
        check_published_at_once([](Device& device) { device.write(jet2::calls::EndScene{}); });
    }
}
