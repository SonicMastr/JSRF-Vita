// Per-frame slots: bump allocation, the second slot when a frame overflows, and reuse only after the GPU is done.
#include <doctest.h>

#include <cstring>
#include <thread>
#include <vector>

#include "frame_slots.h"

using namespace jet2gxm;

namespace {
constexpr uint32_t kSlot = 1024;
struct Fixture {
    alignas(256) uint8_t memory[3 * kSlot]{};
    FrameSlots slots{memory, kSlot};
};
}  // namespace

TEST_CASE("a frame's allocations are aligned, follow each other and report their offset") {
    Fixture f;
    REQUIRE(f.slots.begin_frame(1));
    uint32_t a = 99, b = 99, c = 99;
    void* vertices = f.slots.alloc_vertices(100, 4, a);
    void* indices = f.slots.alloc_indices(6, 2, b);
    void* uniforms = f.slots.alloc_uniforms(64, 64, c);
    CHECK(a == 0);
    CHECK(b == 100);
    CHECK(c == 128);
    CHECK(vertices == f.memory + a);
    CHECK(indices == f.memory + b);
    CHECK(uniforms == f.memory + c);
    CHECK(f.slots.stats().frame_bytes == 192);
}

TEST_CASE("three frames in flight take three slots, the fourth waits for the first") {
    Fixture f;
    uint32_t offset = 0;
    for (uint32_t serial = 1; serial <= 3; ++serial) {
        REQUIRE(f.slots.begin_frame(serial));
        REQUIRE(f.slots.alloc_vertices(16, 4, offset) != nullptr);
        CHECK(offset == (serial - 1) * kSlot);
    }
    CHECK_FALSE(f.slots.begin_frame(4));
    CHECK(f.slots.blocking_serial() == 1);
    CHECK(f.slots.stats().stalls == 1);
    f.slots.retire(1);
    REQUIRE(f.slots.begin_frame(4));
    REQUIRE(f.slots.alloc_vertices(16, 4, offset) != nullptr);
    CHECK(offset == 0);
}

TEST_CASE("a full slot continues in the next one if the GPU has finished it, else says to wait") {
    Fixture f;
    uint32_t offset = 0;
    REQUIRE(f.slots.begin_frame(1));
    REQUIRE(f.slots.alloc_vertices(900, 4, offset));
    REQUIRE(f.slots.alloc_vertices(200, 4, offset));   // second slot
    CHECK(offset == kSlot);
    CHECK(f.slots.stats().spilled_slots == 1);
    CHECK(f.slots.stats().frame_bytes == 1100);

    // Frame 1 took two slots, so frame 2 takes the third; frame 3 must wait for frame 1.
    REQUIRE(f.slots.begin_frame(2));
    REQUIRE(f.slots.alloc_vertices(16, 4, offset));
    CHECK(offset == 2 * kSlot);
    CHECK_FALSE(f.slots.begin_frame(3));
    CHECK(f.slots.blocking_serial() == 1);
    f.slots.retire(1);
    REQUIRE(f.slots.begin_frame(3));

    // Frame 3 overflows into slot 1, still frame 1's: free because frame 1 is done; a further overflow would reach
    // slot 2, which frame 2 still holds.
    REQUIRE(f.slots.alloc_vertices(1000, 4, offset));
    REQUIRE(f.slots.alloc_vertices(1000, 4, offset));
    CHECK(offset == kSlot);
    CHECK(f.slots.alloc_vertices(1000, 4, offset) == nullptr);
    CHECK(f.slots.blocking_serial() == 2);
    f.slots.retire(2);
    REQUIRE(f.slots.alloc_vertices(1000, 4, offset));
    CHECK(offset == 2 * kSlot);
}

TEST_CASE("a frame that has used every slot cannot get more, and waiting does not help") {
    Fixture f;
    uint32_t offset = 0;
    REQUIRE(f.slots.begin_frame(1));
    for (int i = 0; i < 3; ++i) REQUIRE(f.slots.alloc_vertices(1000, 4, offset));
    CHECK(f.slots.alloc_vertices(1000, 4, offset) == nullptr);
    CHECK_FALSE(f.slots.waiting_can_help());
    CHECK(f.slots.stats().refused == 1);
}

TEST_CASE("a request larger than a slot is refused and counted") {
    Fixture f;
    uint32_t offset = 7;
    REQUIRE(f.slots.begin_frame(1));
    CHECK(f.slots.alloc_vertices(kSlot, 4, offset) == nullptr);   // the 16-byte guard at the slot's end
    CHECK_FALSE(f.slots.waiting_can_help());
    CHECK(f.slots.stats().refused == 1);
    CHECK(f.slots.alloc_vertices(kSlot - 16, 4, offset) != nullptr);
    CHECK(f.slots.alloc_vertices(0, 4, offset) != nullptr);   // nothing to write: a valid pointer, no bytes
}

TEST_CASE("serials wrap around") {
    Fixture f;
    uint32_t offset = 0;
    f.slots.retire(0xFFFFFFFCu);
    for (uint32_t serial : {0xFFFFFFFDu, 0xFFFFFFFEu, 0xFFFFFFFFu}) REQUIRE(f.slots.begin_frame(serial));
    CHECK_FALSE(f.slots.begin_frame(0));
    f.slots.retire(0xFFFFFFFDu);
    REQUIRE(f.slots.begin_frame(0));
    f.slots.retire(0);   // newer than 0xFFFFFFFF, so every earlier frame is done
    f.slots.retire(0xFFFFFFFEu);   // an older report does not go back
    REQUIRE(f.slots.begin_frame(1));
    REQUIRE(f.slots.begin_frame(2));
    REQUIRE(f.slots.alloc_vertices(8, 4, offset));
}

TEST_CASE("retire may come from another thread") {
    Fixture f;
    uint32_t offset = 0;
    for (uint32_t serial = 1; serial <= 3; ++serial) REQUIRE(f.slots.begin_frame(serial));
    std::thread gpu([&] { f.slots.retire(3); });
    while (!f.slots.begin_frame(4)) std::this_thread::yield();
    gpu.join();
    REQUIRE(f.slots.alloc_vertices(8, 4, offset));
}
