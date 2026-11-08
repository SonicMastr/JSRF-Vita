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

// Spec M19-D18: a class whose draw computes its models' world matrices ([model+0x20], one 0x40-byte matrix a bone, [model+0x1C] bones;
// the walker 0x0005E9B0 under 0x00047970) while the update computes them too. The copy's model fields name proxies: each model's bytes
// with +0x20 aimed at a copy of its matrices, so the draw computes and reads its own; the live object and model are untouched.
TEST_CASE("M19-D18: a copied object's models are proxied: the draw's matrices are its own, the update's stay live") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    native::SnapshotClass character = {0x001CCFF8, 0x60, kFixtureConstructor, kFixtureDestructor, 0x00082770};
    character.models = 0x40;
    character.model_count = 4;
    REQUIRE(native::install_object_snapshot(error, &character, 1));
    const native::ModelClass kCharacterModel = native::kModelClasses[1];   // 0x001CA5CC, 0x8C bytes
    const uint32_t object = xmem::guest(guest.bytes(0x60));
    const uint32_t model = xmem::guest(guest.bytes(kCharacterModel.size));
    const uint32_t bare = xmem::guest(guest.bytes(kCharacterModel.size));   // a model with no bone tree or matrices of its own
    const uint32_t matrices = xmem::guest(guest.bytes(2 * 0x40));
    store32(model, kCharacterModel.vtable);
    store32(model + 0x08, 0x0BADB0D0);   // the bone nodes: shared, read only
    store32(model + 0x1C, 2);
    store32(model + 0x20, matrices);
    store32(model + 0x88, 0x88888888);   // a word of the derived class's part
    for (uint32_t i = 0; i < 32; ++i) store32(matrices + 4 * i, 0x3F000000 + i);
    store32(bare, kCharacterModel.vtable);
    store32(bare + 0x1C, 2);
    store32(bare + 0x20, 0);
    store32(bare + 0x24, 4);
    store32(object, character.vtable);
    store32(object + 0x40, model);   // model 0
    store32(object + 0x44, 0);       // no model 1
    store32(object + 0x48, model);   // model 2: the same model, one proxy
    store32(object + 0x4C, bare);    // model 3: nothing to compute, left live
    construct(c, object);
    const native::ObjectSnapshotCounts before = native::object_snapshot_counts();
    native::object_snapshot_post();
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    const uint32_t proxy = load32(copy + 0x40);
    REQUIRE(proxy != model);
    CHECK(proxy != 0u);
    CHECK(load32(copy + 0x44) == 0u);
    CHECK(load32(copy + 0x48) == proxy);
    CHECK(load32(copy + 0x4C) == bare);
    CHECK(load32(proxy) == kCharacterModel.vtable);
    CHECK(load32(proxy + 0x08) == 0x0BADB0D0u);
    CHECK(load32(proxy + 0x1C) == 2u);
    CHECK(load32(proxy + 0x88) == 0x88888888u);
    const uint32_t matrices_copy = load32(proxy + 0x20);
    REQUIRE(matrices_copy != matrices);
    CHECK(load32(matrices_copy + 0x7C) == 0x3F00001Fu);   // the matrices as the update left them
    store32(matrices_copy + 0x40, 0xD0D0D0D0);   // the draw computes bone 1
    store32(matrices + 0x44, 0xBBBBBBBB);        // the update computes it too
    CHECK(load32(matrices + 0x40) == 0x3F000010u);
    CHECK(load32(matrices_copy + 0x44) == 0x3F000011u);
    CHECK(load32(object + 0x40) == model);   // the live object names the live model
    CHECK(load32(model + 0x20) == matrices);
    CHECK(native::object_snapshot_counts().models == before.models + 1);
    CHECK(native::object_snapshot_counts().models_refused == before.models_refused);
    native::clear_object_snapshot();
}

TEST_CASE("M19-D18: a model field that is not a known model, or one with an implausible bone count, is left live") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    native::SnapshotClass character = {0x001CCFF8, 0x60, kFixtureConstructor, kFixtureDestructor, 0x00082770};
    character.models = 0x40;
    character.model_count = 2;
    REQUIRE(native::install_object_snapshot(error, &character, 1));
    const uint32_t object = xmem::guest(guest.bytes(0x60));
    const uint32_t other = xmem::guest(guest.bytes(0x100));
    const uint32_t huge = xmem::guest(guest.bytes(0x100));
    store32(other, 0x001C0000);   // another class
    store32(huge, native::kModelClasses[0].vtable);
    store32(huge + 0x1C, 100000);
    store32(huge + 0x20, other);
    store32(object, character.vtable);
    store32(object + 0x40, other);
    store32(object + 0x44, huge);
    construct(c, object);
    const native::ObjectSnapshotCounts before = native::object_snapshot_counts();
    native::object_snapshot_post();
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    CHECK(load32(copy + 0x40) == other);
    CHECK(load32(copy + 0x44) == huge);
    CHECK(native::object_snapshot_counts().models == before.models);
    CHECK(native::object_snapshot_counts().models_refused == before.models_refused + 2);
    native::clear_object_snapshot();
}

TEST_CASE("M19-D18: the character class's copy proxies its thirteen models (+0xF20 to +0xF50) and its ten chains (+0xF5C to +0xF80)") {
    bool found = false;
    for (const native::SnapshotClass& cls : native::kSnapshotClasses) {
        if (cls.vtable != 0x001CCFF8) continue;
        found = true;
        CHECK(cls.models == 0xF20u);
        CHECK(cls.model_count == 13u);
        CHECK(cls.chains == 0xF5Cu);
        CHECK(cls.chain_count == 10u);
    }
    CHECK(found);
}

// Spec M19-D18, the hair and hood chains: the character's draw (0x00082070..0x00082137) draws each chain object of [this+0xF5C..+0xF80]
// through 0x00015F90 and 0x00015BA0, which read the chain's root matrix (+0x44) and its points ([+0x84], 0x5C bytes each, one a bone of
// the model at +0x38), which the update's chain step (0x00015520) rewrites. The copy's chain fields name read-only copies: the chain's
// bytes with +0x84 aimed at a copy of its points; the model at +0x38 stays live (the draw computes into it, the update does not).
TEST_CASE("M19-D18: a copied object's chains are the draw's own copies, points included; the live chains and models are untouched") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    native::SnapshotClass character = {0x001CCFF8, 0x60, kFixtureConstructor, kFixtureDestructor, 0x00082770};
    character.chains = 0x50;
    character.chain_count = 3;
    REQUIRE(native::install_object_snapshot(error, &character, 1));
    const uint32_t object = xmem::guest(guest.bytes(0x60));
    const uint32_t chain = xmem::guest(guest.bytes(native::kChainSize));
    const uint32_t model = xmem::guest(guest.bytes(native::kModelClasses[1].size));
    const uint32_t points = xmem::guest(guest.bytes(3 * native::kChainPointBytes));
    const uint32_t other = xmem::guest(guest.bytes(native::kChainSize));
    store32(model, native::kModelClasses[1].vtable);
    store32(model + 0x1C, 3);   // three bones: three points
    store32(chain, native::kChainVtable);
    store32(chain + 0x38, model);
    store32(chain + 0x44, 0x3F800000);   // the root matrix's first word
    store32(chain + 0x84, points);
    store32(chain + 0x10C, 2);
    store32(chain + 0x114, 0x11411411);   // the last word of the object
    for (uint32_t i = 0; i < 3 * native::kChainPointBytes / 4; ++i) store32(points + 4 * i, 0x40000000 + i);
    store32(other, 0x001C0000);   // not a chain
    store32(object, character.vtable);
    store32(object + 0x50, chain);
    store32(object + 0x54, 0);
    store32(object + 0x58, other);
    construct(c, object);
    const native::ObjectSnapshotCounts before = native::object_snapshot_counts();
    native::object_snapshot_post();
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    const uint32_t proxy = load32(copy + 0x50);
    REQUIRE(proxy != chain);
    CHECK(proxy != 0u);
    CHECK(load32(copy + 0x54) == 0u);
    CHECK(load32(copy + 0x58) == other);   // left live, counted
    CHECK(load32(proxy) == native::kChainVtable);
    CHECK(load32(proxy + 0x38) == model);   // the model stays live
    CHECK(load32(proxy + 0x10C) == 2u);
    CHECK(load32(proxy + 0x114) == 0x11411411u);
    const uint32_t points_copy = load32(proxy + 0x84);
    REQUIRE(points_copy != points);
    CHECK(load32(points_copy) == 0x40000000u);
    CHECK(load32(points_copy + 3 * native::kChainPointBytes - 4) == 0x40000000u + 3 * native::kChainPointBytes / 4 - 1);
    // The update's chain step rewrites the root and the points while the draw reads the copies.
    store32(chain + 0x44, 0xC0000000);
    store32(points + 0x30, 0xDEADBEEF);
    CHECK(load32(proxy + 0x44) == 0x3F800000u);
    CHECK(load32(points_copy + 0x30) == 0x4000000Cu);
    CHECK(load32(object + 0x50) == chain);   // the live object names the live chain
    CHECK(load32(chain + 0x84) == points);
    CHECK(native::object_snapshot_counts().chains == before.chains + 1);
    CHECK(native::object_snapshot_counts().chains_refused == before.chains_refused + 1);
    native::clear_object_snapshot();
}

TEST_CASE("M19-D18: a chain whose model has an implausible bone count, or whose points are unreadable, is left live") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& c = native::thread_cpu();
    std::string error;
    native::SnapshotClass character = {0x001CCFF8, 0x60, kFixtureConstructor, kFixtureDestructor, 0x00082770};
    character.chains = 0x50;
    character.chain_count = 2;
    REQUIRE(native::install_object_snapshot(error, &character, 1));
    const uint32_t object = xmem::guest(guest.bytes(0x60));
    const uint32_t huge = xmem::guest(guest.bytes(native::kChainSize));
    const uint32_t lost = xmem::guest(guest.bytes(native::kChainSize));
    const uint32_t model = xmem::guest(guest.bytes(native::kModelClasses[1].size));
    const uint32_t big_model = xmem::guest(guest.bytes(native::kModelClasses[1].size));
    store32(model, native::kModelClasses[1].vtable);
    store32(model + 0x1C, 2);
    store32(big_model, native::kModelClasses[1].vtable);
    store32(big_model + 0x1C, 100000);
    store32(huge, native::kChainVtable);
    store32(huge + 0x38, big_model);
    store32(huge + 0x84, model);
    store32(lost, native::kChainVtable);
    store32(lost + 0x38, model);
    store32(lost + 0x84, 0xFFFFF000);   // outside the guest block
    store32(object, character.vtable);
    store32(object + 0x50, huge);
    store32(object + 0x54, lost);
    construct(c, object);
    const native::ObjectSnapshotCounts before = native::object_snapshot_counts();
    native::object_snapshot_post();
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    CHECK(load32(copy + 0x50) == huge);
    CHECK(load32(copy + 0x54) == lost);
    CHECK(native::object_snapshot_counts().chains == before.chains);
    CHECK(native::object_snapshot_counts().chains_refused == before.chains_refused + 2);
    native::clear_object_snapshot();
}
