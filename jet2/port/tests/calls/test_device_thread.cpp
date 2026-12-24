// The device thread and its ring, which publishes records in groups (spec M30-D17): a record that is written and not yet
// published must never look played.
#include <stdint.h>

#include <chrono>
#include <thread>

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
    ~Device() { thread.stop(); }
    template <class Record>
    void write(const Record& record) {
        REQUIRE(thread.write(Record::kType, &record, sizeof record, nullptr, 0) != 0);
    }
    void set_texture(uintptr_t texture) { write(jet2::calls::SetTexture{{}, 0, test::pointer(texture)}); }
    void draw_vertices(uint32_t first) { write(jet2::calls::DrawVertices{{}, 4, first, 3, nullptr}); }

    test::Platform platform;
    DeviceThread thread;
};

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

// The barriers of a publication cost the game thread more than the record (Razor capture m31i-crowd: 0.8 ms a frame when
// every fourth record woke and every draw published), so nothing but a full group, a frame's end or a wait publishes.
TEST_CASE("device thread: records are played in groups, and a draw does not end a group early") {
    Device device;
    for (uint32_t n = 1; n < DeviceThread::kGroup; n++) device.draw_vertices(n);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(fake::device_calls().empty());
    device.draw_vertices(DeviceThread::kGroup);
    CHECK(test::eventually([&] { return device.thread.played(); }));
    CHECK(fake::device_calls().size() == DeviceThread::kGroup);
}

TEST_CASE("device thread: a frame's end is played at once") {
    Device device;
    device.draw_vertices(1);
    device.write(jet2::calls::PresentFrame{});
    CHECK(test::eventually([&] { return device.thread.played(); }));
}
