// A spot's definition (game/src/graffiti/definition.cpp) and the spot task's tracking table
// (game/src/graffiti/spot_task.cpp).
#include <doctest/doctest.h>

#include <cstdint>

#include "graffiti/graffiti.h"
#include "graffiti_fixture.h"
#include "kernel_fake.h"
#include "math_fixture.h"

namespace g = game::graffiti;
using test_support::bits_of;
using test_support::GraffitiFixture;

TEST_CASE("graffiti: relocating a definition adds its address to each nonzero part offset, wrapping") {
    GraffitiFixture f;
    const xmem::GuestAddr d = GraffitiFixture::kSpare;
    for (uint32_t offset = 0x98; offset < 0xBC; offset += 4) f.at<uint32_t>(d + offset) = 0x11111111;
    f.at<uint32_t>(d + 0x9C) = 0xB8;         // the slot definitions, right after the header
    f.at<uint32_t>(d + 0xAC) = 0;            // no points: stays 0
    f.at<uint32_t>(d + 0xB0) = 0x400;
    f.at<uint32_t>(d + 0xB4) = 0xFFFF0000;   // wraps around 2^32
    g::relocate_definition(xmem::host<g::SpotDefinition>(d));
    CHECK(f.dword(d + 0x9C) == d + 0xB8);
    CHECK(f.dword(d + 0xAC) == 0u);
    CHECK(f.dword(d + 0xB0) == d + 0x400);
    CHECK(f.dword(d + 0xB4) == d - 0x10000);
    for (uint32_t offset : {0x98u, 0xA0u, 0xA4u, 0xA8u, 0xB8u}) CHECK(f.dword(d + offset) == 0x11111111u);
}

namespace {

// The spot task at kTask, its object at kObject (position at +0x90), the task manager's tracked object at kTracked
// (position at +0x44), and spot 0 with key kKey in the registry.
constexpr xmem::GuestAddr kTask = GraffitiFixture::kSpare;
constexpr xmem::GuestAddr kObject = GraffitiFixture::kSpare + 0x400;
constexpr xmem::GuestAddr kTracked = GraffitiFixture::kSpare + 0x600;
constexpr uint32_t kKey = 0x230;
constexpr uint32_t kId = 0x00001234;

struct TaskSetup {
    GraffitiFixture f;
    g::SpotTask& task;
    game::task::TaskManager& manager;

    TaskSetup()
        : task(f.at<g::SpotTask>(kTask)), manager(f.at<game::task::TaskManager>(GraffitiFixture::kManager)) {
        f.empty_registry();
        f.at<uint32_t>(game::task::kManagerPointer) = GraffitiFixture::kManager;
        manager.tracked_object = kTracked;
        manager.tracked_id = kId;
        manager.tracked_value = 0xCAFE;
        f.at<game::Vector3>(kTracked + 0x44) = {4.0f, 1.0f, 3.0f};
        f.at<game::Vector3>(kObject + 0x90) = {1.0f, 1.0f, -1.0f};   // 3, 0, 4 away: 5
        task.object = kObject;
        task.spot_key = kKey;
        for (uint32_t offset = 0x94; offset < 0x184; offset += 4) f.at<uint32_t>(kTask + offset) = 0xEEEEEEEE;
    }
};

}  // namespace

TEST_CASE("graffiti: a tracked id already in the table gets its distance to the task's object") {
    TaskSetup s;
    s.task.entry_count = 2;
    s.task.entries[0].id = 0x999;
    s.task.entries[1].id = kId;
    g::track_current_object(&s.task);
    CHECK(bits_of(s.task.entries[1].distance) == bits_of(5.0f));
    CHECK(s.f.at<float>(0x00264BB4) == 5.0f);   // math::distance's result dword
    CHECK(s.task.entry_count == 2u);
    CHECK(s.task.entries[1].in_use == 0xEEEEEEEEu);   // nothing else is touched
    CHECK(bits_of(s.task.entries[0].distance) == 0xEEEEEEEEu);
}

TEST_CASE("graffiti: a new tracked id gets the next entry, 1000 away, with 1.0 for each empty slot of the spot") {
    TaskSetup s;
    g::Spot& spot = s.f.add_spot(0, kKey);
    spot.slot_count = 3;
    spot.marks = 0xFFFFFF00 | (7u << 6) | (2u << 3) | 7u;   // slots 7, 2, 7; slot 3's bits are 7 too, but not read
    s.task.entry_count = 1;
    s.task.entries[0].id = 0x999;
    g::track_current_object(&s.task);
    const g::TrackedEntry& e = s.task.entries[1];
    CHECK(e.in_use == 1u);
    CHECK(e.id == kId);
    CHECK(e.value == 0xCAFEu);
    CHECK(e.cleared == 0u);
    CHECK(bits_of(e.distance) == bits_of(1000.0f));
    CHECK(bits_of(e.slot_empty[0]) == 0x3F800000u);
    CHECK(bits_of(e.slot_empty[1]) == 0u);
    CHECK(bits_of(e.slot_empty[2]) == 0x3F800000u);
    CHECK(bits_of(e.slot_empty[3]) == 0xEEEEEEEEu);
    CHECK(s.task.entry_count == 2u);
    CHECK(s.task.entries[0].in_use == 0xEEEEEEEEu);
    CHECK(s.f.at<uint32_t>(0x00264BB4) == 0u);   // no distance computed
}

TEST_CASE("graffiti: an empty table takes the first entry without searching") {
    TaskSetup s;
    s.f.add_spot(0, kKey).slot_count = 0;
    s.task.entry_count = 0;
    s.task.entries[0].id = kId;   // stale: an empty table is not searched
    g::track_current_object(&s.task);
    CHECK(s.task.entries[0].in_use == 1u);
    CHECK(bits_of(s.task.entries[0].distance) == bits_of(1000.0f));
    CHECK(bits_of(s.task.entries[0].slot_empty[0]) == 0xEEEEEEEEu);   // no slots
    CHECK(s.task.entry_count == 1u);
}

TEST_CASE("graffiti: a full table of four ignores a new id") {
    TaskSetup s;
    s.f.add_spot(0, kKey);
    s.task.entry_count = 4;
    for (g::TrackedEntry& e : s.task.entries) e.id = 0x999;
    g::track_current_object(&s.task);
    CHECK(s.task.entry_count == 4u);
    for (const g::TrackedEntry& e : s.task.entries) CHECK(e.in_use == 0xEEEEEEEEu);
}

TEST_CASE("graffiti: the slots of the last entry are written by index from the table's start, past 10 slots too") {
    TaskSetup s;
    g::Spot& spot = s.f.add_spot(0, kKey);
    spot.slot_count = 11;   // the 11th slot's float lands on the entry count, as the original's address arithmetic does
    spot.marks = 0;         // every slot marked: 0.0
    s.task.entry_count = 3;
    for (uint32_t i = 0; i < 3; ++i) s.task.entries[i].id = 0x999;
    g::track_current_object(&s.task);
    CHECK(bits_of(s.task.entries[3].slot_empty[9]) == 0u);
    // Slot 10 of entry 3 is at +0xA8 + (3 * 15 + 10) * 4 = +0x184: it wrote 0 over entry_count, which the INC made 1.
    CHECK(s.task.entry_count == 1u);
}

TEST_CASE("graffiti: a spot task whose spot is missing stops: the original reads address 0x98") {
    TaskSetup s;
    test_support::FakeKernel kernel(s.f, GraffitiFixture::kKernelLow, GraffitiFixture::kKernelHigh);
    s.task.entry_count = 0;
    CHECK(test_support::stop_message([&] { g::track_current_object(&s.task); }).find("0x0003EBC0") !=
          std::string::npos);
}
