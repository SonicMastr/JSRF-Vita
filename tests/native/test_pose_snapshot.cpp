// Spec M19-D8 step 3 (host_native/runtime/pose_snapshot.h): a call of a pose entry registers its model; the post copies the output bone
// records and the three arrays; on the draw thread the walker's loads are rebased into the copy, anywhere else they are not.
#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <pose_snapshot.h>
#include <recomp_generated.h>
#include <xmem/guest.h>
#include <xkrnl/kernel.h>
#include <xmem/thread_tag.h>

#include <cstdint>
#include <string>

#include "native_fixture.h"

namespace {

using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;

constexpr uint32_t kFixtureEntry = 0x00011000;   // a fixture slot with a bare RET, standing for 0x0005E7B0
constexpr uint32_t kFixtureEntries[] = {kFixtureEntry};

game::recomp::Function slot_of(uint32_t address) {
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return *entries[i].slot;
    return nullptr;
}

}  // namespace

TEST_CASE("M19-D8: the post copies a registered model's bone records and arrays; the draw thread's loads are rebased into them") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    REQUIRE(native::install_pose_snapshot(error, kFixtureEntries, 1));

    // Two bones: a root with a child (child at +0x64, sibling at +0x68), their records, and three arrays of five slots each.
    const uint32_t root = xmem::guest(guest.bytes(0x70));
    const uint32_t child = xmem::guest(guest.bytes(0x70));
    store32(root + 0x64, child);
    const uint32_t records = xmem::guest(guest.bytes(32));
    const uint32_t translation = xmem::guest(guest.bytes(2 * 60));
    const uint32_t rotation = xmem::guest(guest.bytes(2 * 32));
    const uint32_t scale = xmem::guest(guest.bytes(2 * 60));
    for (uint32_t bone = 0; bone < 2; ++bone) {
        store32(records + 16 * bone, 0x15);
        store32(records + 16 * bone + 4, translation + 60 * bone);
        store32(records + 16 * bone + 8, rotation + 32 * bone);
        store32(records + 16 * bone + 12, scale + 60 * bone);
    }
    store32(rotation + 32, 0x11111111);
    const uint32_t pose = xmem::guest(guest.bytes(16));
    store32(pose + 4, records);

    // The entry's call: the return address, the tree, the pose object.
    c.esp -= 12;
    store32(c.esp, 0x00012345);
    store32(c.esp + 4, root);
    store32(c.esp + 8, pose);
    slot_of(kFixtureEntry)(c);
    c.esp += 12;
    native::pose_snapshot_post();
    CHECK(native::pose_snapshot_counts().models == 1);
    CHECK(native::pose_snapshot_counts().refused == 0);
    store32(rotation + 32, 0x22222222);   // the update writes the slot, the flags and a record meanwhile
    store32(records, 0x00);

    // The game thread reads the live memory.
    CHECK(native::pose_snapshot_rebase(rotation + 32) == rotation + 32);
    // The draw thread reads the copies.
    xmem::set_thread_tag(xmem::kDrawThreadTag);
    const uint32_t copy_record = native::pose_snapshot_rebase(records);
    const uint32_t copy_rotation = native::pose_snapshot_rebase(rotation + 32);
    xmem::set_thread_tag(0);
    REQUIRE(copy_record != records);
    REQUIRE(copy_rotation != rotation + 32);
    CHECK(load32(copy_record) == 0x15);
    CHECK(load32(copy_rotation) == 0x11111111u);
    // An address outside every block maps to itself.
    xmem::set_thread_tag(xmem::kDrawThreadTag);
    CHECK(native::pose_snapshot_rebase(root) == root);
    xmem::set_thread_tag(0);
    native::clear_pose_snapshot();
}

// Spec M19-D13: a model whose layout is cached and whose last bone record has been released since (a stage unload decommits the pages): the
// next post must not read it. The PC's stage route died of the load in the layout check (pose_snapshot.cpp, key_of, tick 17,309).
TEST_CASE("M19-D13: a model whose last bone record was decommitted since the layout was cached is refused, not read") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    REQUIRE(native::install_pose_snapshot(error, kFixtureEntries, 1));
    xmem::GuestAddr base = 0;
    uint32_t size = 0x2000;
    REQUIRE(xkrnl::allocate_virtual_memory(base, 0, size, 0x3000, 0x04) >= 0);   // MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE
    // Bone 0's record ends page 0, bone 1's starts page 1.
    const uint32_t records = base + 0x1000 - 16;
    const uint32_t root = xmem::guest(guest.bytes(0x70));
    const uint32_t child = xmem::guest(guest.bytes(0x70));
    store32(root + 0x64, child);
    const uint32_t translation = xmem::guest(guest.bytes(2 * 60));
    const uint32_t rotation = xmem::guest(guest.bytes(2 * 32));
    const uint32_t scale = xmem::guest(guest.bytes(2 * 60));
    for (uint32_t bone = 0; bone < 2; ++bone) {
        store32(records + 16 * bone, 0x15);
        store32(records + 16 * bone + 4, translation + 60 * bone);
        store32(records + 16 * bone + 8, rotation + 32 * bone);
        store32(records + 16 * bone + 12, scale + 60 * bone);
    }
    const uint32_t pose = xmem::guest(guest.bytes(16));
    store32(pose + 4, records);
    c.esp -= 12;
    store32(c.esp, 0x00012345);
    store32(c.esp + 4, root);
    store32(c.esp + 8, pose);
    slot_of(kFixtureEntry)(c);
    c.esp += 12;
    native::pose_snapshot_post();   // the layout is found and cached
    CHECK(native::pose_snapshot_counts().models == 1);
    xmem::GuestAddr second_page = base + 0x1000;
    uint32_t second_size = 0x1000;
    REQUIRE(xkrnl::free_virtual_memory(second_page, second_size, 0x4000) >= 0);   // MEM_DECOMMIT
    native::pose_snapshot_post();   // reads bone 1's record for the layout key unless it checks first
    CHECK(native::pose_snapshot_counts().refused == 1);
    native::clear_pose_snapshot();
    uint32_t release_size = 0;
    xmem::GuestAddr release_base = base;
    xkrnl::free_virtual_memory(release_base, release_size, 0x8000);   // MEM_RELEASE
}
