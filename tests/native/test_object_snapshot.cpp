// Spec M19-D8 (host_native/runtime/object_snapshot.h): the animated objects are copied at the post and the draw method's `this`
// is the copy; a constructor call registers its object, and an object whose vtable is gone is forgotten.
#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <object_snapshot.h>
#include <snapshot_gate.h>
#include <recomp_generated.h>
#include <xmem/guest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

#include "native_fixture.h"

namespace {

using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;

constexpr uint32_t kFixtureConstructor = 0x00011000;   // fixture slots with a bare RET, standing for 0x000AD4B0
constexpr uint32_t kFixtureDestructor = 0x00011100;    // and 0x000ACFB0
constexpr native::SnapshotClass kClass = {0x001CD6E8, 0x21C, kFixtureConstructor, kFixtureDestructor, 0x000AD040};

game::recomp::Function slot_of(uint32_t address) {
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return *entries[i].slot;
    return nullptr;
}

// A constructor call: the object in ECX, the return address on the stack.
void construct(Cpu& c, uint32_t object) {
    c.ecx = object;
    c.esp -= 4;
    store32(c.esp, 0x00012345);
    slot_of(kFixtureConstructor)(c);
}

void destroy(Cpu& c, uint32_t object) {
    c.ecx = object;
    c.esp -= 4;
    store32(c.esp, 0x00012345);
    slot_of(kFixtureDestructor)(c);
}

}  // namespace

TEST_CASE("M19-D8: the post copies the registered live animated objects, forgets a freed one, and the copy is what the draw is handed") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    REQUIRE(native::install_object_snapshot(error, &kClass, 1));
    const uint32_t a = xmem::guest(guest.bytes(kClass.size));
    const uint32_t b = xmem::guest(guest.bytes(kClass.size));
    for (const uint32_t object : {a, b}) {
        store32(object, kClass.vtable);
        store32(object + 0x44, 0x11111111);
    }
    construct(c, a);
    construct(c, b);
    construct(c, a);   // registered once
    CHECK(native::object_snapshot_copy_of(a) == a);   // nothing copied before a post
    native::object_snapshot_post();
    CHECK(native::object_snapshot_counts().copied == 2);
    const uint32_t copy_a = native::object_snapshot_copy_of(a);
    const uint32_t copy_b = native::object_snapshot_copy_of(b);
    REQUIRE(copy_a != a);
    REQUIRE(copy_b != b);
    CHECK(copy_a != copy_b);
    CHECK(load32(copy_a + 0x44) == 0x11111111u);
    store32(a + 0x44, 0x22222222);   // the update writes the object while the draw reads the copy
    CHECK(load32(copy_a + 0x44) == 0x11111111u);
    CHECK(load32(copy_a) == kClass.vtable);
    destroy(c, b);   // b's destructor ran: forgotten at once
    native::object_snapshot_post();
    CHECK(native::object_snapshot_counts().registered == 1);
    CHECK(native::object_snapshot_copy_of(b) == b);
    construct(c, b);   // (a new object at the address)
    // b is freed (the allocator overwrote its first word): the next post copies one and b maps to itself.
    store32(b, 0xDEADBEEF);
    native::object_snapshot_post();
    CHECK(native::object_snapshot_counts().registered == 1);
    CHECK(native::object_snapshot_copy_of(b) == b);
    CHECK(load32(native::object_snapshot_copy_of(a) + 0x44) == 0x22222222u);   // the new post took the new word
    native::clear_object_snapshot();
}

TEST_CASE("M19-D8: a merge_back object's copy is stored into the live object at the join where the update has not stored it") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    constexpr native::SnapshotClass merged = {0x001CDAE0, 0x40, kFixtureConstructor, kFixtureDestructor, 0x000BDFD0, 0, 0, 0, true};
    REQUIRE(native::install_object_snapshot(error, &merged, 1));
    const uint32_t object = xmem::guest(guest.bytes(0x40));
    store32(object, merged.vtable);
    for (uint32_t i = 1; i < 16; ++i) store32(object + 4 * i, 0x100 + i);
    construct(c, object);
    native::object_snapshot_post();
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    // The draw stores two words into its copy; the update stores one of them (and another word) into the live object.
    store32(copy + 0x10, 0xAAAA0001);
    store32(copy + 0x14, 0xAAAA0002);
    store32(object + 0x14, 0xBBBB0002);
    store32(object + 0x18, 0xBBBB0003);
    native::object_snapshot_merge();
    CHECK(load32(object + 0x10) == 0xAAAA0001u);   // the draw's store, the live word was still as copied
    CHECK(load32(object + 0x14) == 0xBBBB0002u);   // the update's store wins
    CHECK(load32(object + 0x18) == 0xBBBB0003u);   // a word the draw never touched
    CHECK(native::object_snapshot_counts().merged_words == 1);
    CHECK(native::object_snapshot_counts().merge_conflicts == 1);
    native::clear_object_snapshot();
}

TEST_CASE("M19-D8: a merge does not write into a block that was freed and reused since the post") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    constexpr native::SnapshotClass merged = {0x001CDAE0, 0x40, kFixtureConstructor, kFixtureDestructor, 0x000BDFD0, 0, 0, 0, true};
    REQUIRE(native::install_object_snapshot(error, &merged, 1));
    const uint32_t object = xmem::guest(guest.bytes(0x40));
    store32(object, merged.vtable);
    for (uint32_t i = 1; i < 16; ++i) store32(object + 4 * i, 0x100 + i);
    construct(c, object);
    native::object_snapshot_post();
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    store32(copy + 0x10, 0xAAAA0001);   // the draw's store
    store32(object, 0x001CDB00);        // the block is another object's now (another vtable), its word 0x10 still the copied value
    native::object_snapshot_merge();
    CHECK(load32(object + 0x10) == 0x104u);   // untouched: the draw's word did not land in the other object
    CHECK(native::object_snapshot_counts().merged_words == 0);
    CHECK(native::object_snapshot_counts().merge_dead == 1);
    native::clear_object_snapshot();
}

TEST_CASE("M19-D12: merging one class merges its entries once, and the join leaves them alone") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    constexpr native::SnapshotClass merged = {0x001CDAE0, 0x40, kFixtureConstructor, kFixtureDestructor, 0x000BDFD0, 0, 0, 0, true};
    REQUIRE(native::install_object_snapshot(error, &merged, 1));
    const uint32_t object = xmem::guest(guest.bytes(0x40));
    store32(object, merged.vtable);
    for (uint32_t i = 1; i < 16; ++i) store32(object + 4 * i, 0x100 + i);
    construct(c, object);
    native::object_snapshot_post();
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    store32(copy + 0x10, 0xAAAA0001);   // the draw's store
    native::object_snapshot_merge_class(0x001CD730);   // another class: nothing to merge
    CHECK(load32(object + 0x10) == 0x104u);
    native::object_snapshot_merge_class(merged.vtable);
    CHECK(load32(object + 0x10) == 0xAAAA0001u);
    CHECK(native::object_snapshot_counts().merged_words == 1);
    store32(object + 0x10, 0xBBBB0001);   // the update's next store
    native::object_snapshot_merge_class(merged.vtable);   // already done: the draw's word does not land again
    native::object_snapshot_merge();                       // the join: nor here
    CHECK(load32(object + 0x10) == 0xBBBB0001u);
    CHECK(native::object_snapshot_counts().merged_words == 1);
    CHECK(native::object_snapshot_counts().merge_conflicts == 0);
    native::clear_object_snapshot();
}

TEST_CASE("M19-D8: the snapshot gate holds the draw thread's first read until the game thread has made the copies") {
    REQUIRE(native::install_snapshot_gate());
    native::snapshot_gate_wait();   // nothing pending: returns at once
    native::snapshot_gate_begin();
    std::atomic<bool> passed{false};
    std::thread draw([&] {
        native::snapshot_gate_wait();
        passed = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    CHECK_FALSE(passed.load());   // the copies are not done
    native::snapshot_gate_end();
    draw.join();
    CHECK(passed.load());
    // The copies finished before the draw looked: no wait.
    native::snapshot_gate_begin();
    native::snapshot_gate_end();
    native::snapshot_gate_wait();
    native::remove_snapshot_gate();
}

TEST_CASE("M19-D8: a merge_back class with records: the draw's stores into the records' copy are merged back too") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    constexpr native::SnapshotClass pooled = {0x001CD838, 0x4C, kFixtureConstructor, kFixtureDestructor, 0x000B2D20, 0x44, 0x48, 0x20, true};
    REQUIRE(native::install_object_snapshot(error, &pooled, 1));
    const uint32_t object = xmem::guest(guest.bytes(0x4C));
    const uint32_t records = xmem::guest(guest.bytes(3 * 0x20));
    store32(object, pooled.vtable);
    store32(object + 0x44, records);
    store32(object + 0x48, 3);
    for (uint32_t i = 0; i < 24; ++i) store32(records + 4 * i, 0x500 + i);
    construct(c, object);
    native::object_snapshot_post();
    const uint32_t copy = native::object_snapshot_copy_of(object);
    const uint32_t records_copy = load32(copy + 0x44);
    REQUIRE(records_copy != records);
    CHECK(load32(records_copy + 0x24) == 0x509u);
    store32(records_copy + 0x24, 0xD0D0D0D0);   // the draw stores into a record
    store32(records + 0x28, 0xBBBBBBBB);        // the update stores another
    native::object_snapshot_merge();
    CHECK(load32(records + 0x24) == 0xD0D0D0D0u);
    CHECK(load32(records + 0x28) == 0xBBBBBBBBu);
    CHECK(load32(object + 0x44) == records);   // the live object still names its own records
    native::clear_object_snapshot();
}

TEST_CASE("M19-D8: a child's parent pointer is aimed at the parent's copy, and the merge's copy as made includes it") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    constexpr native::SnapshotClass child = {0x001CD518, 0x40, kFixtureConstructor, kFixtureDestructor, 0x000A2960, 0, 0, 0, true, {0x24}};
    REQUIRE(native::install_object_snapshot(error, &child, 1));
    const uint32_t parent = xmem::guest(guest.bytes(0x40));
    const uint32_t kid = xmem::guest(guest.bytes(0x40));
    store32(parent, child.vtable);   // (the parent is of the same fixture class, for the registry)
    store32(kid, child.vtable);
    store32(kid + 0x24, parent);
    construct(c, parent);
    construct(c, kid);
    native::object_snapshot_post();
    const uint32_t kid_copy = native::object_snapshot_copy_of(kid);
    const uint32_t parent_copy = native::object_snapshot_copy_of(parent);
    REQUIRE(kid_copy != kid);
    CHECK(load32(kid_copy + 0x24) == parent_copy);
    CHECK(load32(kid + 0x24) == parent);   // the live object still names the live parent
    native::object_snapshot_merge();       // nothing the draw stored: the live pointer is not overwritten with a copy's
    CHECK(load32(kid + 0x24) == parent);
    native::clear_object_snapshot();
}
