// The checkpoints' task methods (game/src/text/checkpoints_task.cpp): the destructor 0x0003BB10, the deleting
// destructor 0x0003C040, the update 0x0003BBA0, the animation step 0x0003BC80 and kill_checkpoints_in_game 0x0003BE60.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "collision/collision.h"
#include "crt/malloc.h"
#include "guest_memory.h"
#include "motion/motion.h"
#include "task/task.h"
#include "task_fixture.h"
#include "text/text.h"
#include "text_fixture.h"
#include "text_task_fixture.h"

namespace tx = game::text;
using test_support::float_bits;
using test_support::TaskFixture;
using test_support::TextTaskFixture;

namespace {

constexpr uint32_t kEntryBytes = sizeof(tx::Checkpoint);

// Checkpoints on the heap with `count` entries whose handles are blocks of their own (0 for none), each block with a
// block in use after it, so a freed one is not merged with a neighbour and the next malloc of its size gets it back.
struct HeapCheckpoints {
    tx::Checkpoints* object;
    xmem::GuestAddr entries;
    xmem::GuestAddr handles[3];
};

HeapCheckpoints make_checkpoints(TextTaskFixture& f, uint32_t count, const bool with_handle[3]) {
    HeapCheckpoints out{};
    out.object = f.allocate<tx::Checkpoints>(sizeof(tx::Checkpoints), 0);
    game::crt::malloc(0x10);
    out.entries = count != 0 ? xmem::guest(f.allocate<uint8_t>(count * kEntryBytes, 0)) : 0;
    game::crt::malloc(0x10);
    for (uint32_t i = 0; i < count; ++i) {
        if (!with_handle[i]) continue;
        out.handles[i] = game::crt::malloc(0x20 + 0x20 * i);   // sizes 0x20, 0x40, 0x60: each its own free list
        game::crt::malloc(0x10);
        xmem::host<tx::Checkpoint>(out.entries + i * kEntryBytes)->handle = out.handles[i];
    }
    out.object->entries = out.entries;
    out.object->count = count;
    out.object->task.vtable = tx::kCheckpointsVtable;
    out.object->task.parent = xmem::GuestPtr<game::task::Task>();
    out.object->task.previous = xmem::GuestPtr<game::task::Task>();
    out.object->task.next = xmem::GuestPtr<game::task::Task>();
    return out;
}

}  // namespace

TEST_CASE("text: destroy_checkpoints frees each entry's handle and the entries, then runs the task destructor") {
    TextTaskFixture f;
    const bool handles[3] = {true, false, true};
    HeapCheckpoints c = make_checkpoints(f, 3, handles);
    f.manager().first_root = xmem::GuestPtr<game::task::Task>::from(&c.object->task);
    f.manager().task_count = 5;
    CHECK(tx::destroy_checkpoints(c.object) == TextTaskFixture::kManager);
    CHECK(c.object->task.vtable == game::task::kTaskVtable);   // the checkpoints' vtable, then the root class's
    CHECK(f.manager().task_count == 4u);
    CHECK(f.manager().first_root.address() == 0u);
    // Every block it freed is the next allocation of its size; the entry without a handle freed nothing.
    CHECK(f.reused_by_next_malloc(c.handles[0], 0x20));
    CHECK(f.reused_by_next_malloc(c.handles[2], 0x60));
    CHECK(f.reused_by_next_malloc(c.entries, 3 * kEntryBytes));
}

TEST_CASE("text: destroy_checkpoints without entries frees nothing; with no count it frees only the entries") {
    TextTaskFixture f;
    const bool none[3] = {false, false, false};
    HeapCheckpoints c = make_checkpoints(f, 0, none);
    f.manager().task_count = 1;
    CHECK(tx::destroy_checkpoints(c.object) == TextTaskFixture::kManager);
    CHECK(f.manager().task_count == 0u);
    CHECK(c.object->task.vtable == game::task::kTaskVtable);

    TextTaskFixture g;
    const bool one[3] = {true, false, false};
    HeapCheckpoints d = make_checkpoints(g, 1, one);
    d.object->count = 0;   // the loop runs `count` times: the handle stays allocated
    tx::destroy_checkpoints(d.object);
    CHECK(g.reused_by_next_malloc(d.entries, kEntryBytes));
    CHECK_FALSE(g.reused_by_next_malloc(d.handles[0], 0x20));
}

TEST_CASE("text: delete_checkpoints destroys, and frees the object only when bit 0 of the flags is set") {
    TextTaskFixture f;
    const bool none[3] = {false, false, false};
    HeapCheckpoints c = make_checkpoints(f, 0, none);
    CHECK(tx::delete_checkpoints(c.object, 2) == c.object);
    CHECK(c.object->task.vtable == game::task::kTaskVtable);
    CHECK(f.manager().task_count == 0xFFFFFFFFu);   // the destructor ran (DEC from 0)
    CHECK_FALSE(f.reused_by_next_malloc(xmem::guest(c.object), sizeof(tx::Checkpoints)));
    CHECK(tx::delete_checkpoints(c.object, 1) == c.object);
    CHECK(f.reused_by_next_malloc(xmem::guest(c.object), sizeof(tx::Checkpoints)));
}

namespace {

// The update's memory: the text fixture's (0x001C4000-0x00350000) holds the constants and the collision world at
// 0x0022FCE8; the object at 0x002E0000 has its entries at 0x002E1000.
class UpdateFixture : public test_support::TextFixture {
  public:
    static constexpr xmem::GuestAddr kObject = 0x002E0000;
    static constexpr xmem::GuestAddr kEntries = 0x002E1000;
    static constexpr xmem::GuestAddr kWorldHead = game::collision::kWorld + 0x2C;

    UpdateFixture() {
        at<uint32_t>(0x001CA428) = 0x40A00000;   // 5.0f
        at<uint32_t>(0x001CA42C) = 0x3F7AE148;   // 0.98f
        at<uint32_t>(0x001CA430) = 0x3D088889;   // 1/30 as a float
        at<uint32_t>(0x001C4558) = 0x4F800000;   // 2^32
        world().first_list_last_link = kWorldHead;
        object().entries = kEntries;
        std::memset(&at<uint8_t>(kEntries), 0, 6 * kEntryBytes);
    }
    tx::Checkpoints& object() { return at<tx::Checkpoints>(kObject); }
    tx::Checkpoint& entry(uint32_t i) { return at<tx::Checkpoint>(kEntries + i * kEntryBytes); }
    game::collision::World& world() { return at<game::collision::World>(game::collision::kWorld); }
    static xmem::GuestAddr collision_entry(uint32_t i) { return kEntries + i * kEntryBytes + 0x38; }
};

}  // namespace

TEST_CASE("text: update_checkpoints makes the entry at the cursor current and puts it on the world's list") {
    UpdateFixture f;
    f.object().count = 3;
    f.object().cursor = 1;
    CHECK(tx::update_checkpoints(&f.object()) == 3u);
    CHECK(f.entry(1).state == tx::kCheckpointCurrent);
    CHECK(f.dword(UpdateFixture::kWorldHead) == UpdateFixture::collision_entry(1));
    CHECK(f.world().first_list_last_link == UpdateFixture::collision_entry(1) + 0x20);
    CHECK(f.entry(0).state == tx::kCheckpointWaiting);   // the others are not at the cursor
    CHECK(f.entry(2).state == tx::kCheckpointWaiting);
    // Current already: it goes on the list again (the test empties the list first), and stays current.
    f.world().first_list_last_link = UpdateFixture::kWorldHead;
    CHECK(tx::update_checkpoints(&f.object()) == 3u);
    CHECK(f.entry(1).state == tx::kCheckpointCurrent);
    CHECK(f.dword(UpdateFixture::kWorldHead) == UpdateFixture::collision_entry(1));
    // Taken or gone at the cursor: nothing, and no countdown.
    f.world().first_list_last_link = UpdateFixture::kWorldHead;
    f.at<uint32_t>(UpdateFixture::kWorldHead) = 0;
    f.entry(1).state = tx::kCheckpointTaken;
    f.entry(1).timer = 5;
    tx::update_checkpoints(&f.object());
    CHECK(f.entry(1).timer == 5u);
    CHECK(f.dword(UpdateFixture::kWorldHead) == 0u);
}

TEST_CASE("text: update_checkpoints counts a taken entry's timer down and sets its scale and fades from it") {
    UpdateFixture f;
    f.object().count = 4;
    f.object().cursor = 3;
    f.entry(0).state = tx::kCheckpointTaken;
    f.entry(0).timer = 10;
    f.entry(1).state = tx::kCheckpointTaken;
    f.entry(1).timer = 0x80000001;   // the count read back with FILD: a negative dword gets 2^32 added
    f.entry(2).state = tx::kCheckpointTaken;
    f.entry(2).timer = 0;
    f.entry(3).state = tx::kCheckpointGone;   // at the cursor, but gone: nothing
    f.entry(3).timer = 7;
    CHECK(tx::update_checkpoints(&f.object()) == 4u);
    // a = 1 - 9 * (1/30), in double: scale = float(a^2 * 5 + 1), fades = float(1 - 0.98 * a^2).
    CHECK(f.entry(0).timer == 9u);
    CHECK(float_bits(f.entry(0).scale) == 0x405CCCCCu);     // 3.4499998
    CHECK(float_bits(f.entry(0).fade[0]) == 0x3F05119Du);   // 0.5198
    CHECK(float_bits(f.entry(0).fade[1]) == 0x3F05119Du);
    CHECK(f.entry(0).state == tx::kCheckpointTaken);
    CHECK(f.entry(1).timer == 0x80000000u);
    CHECK(float_bits(f.entry(1).scale) == 0x5AB60B62u);     // a = 1 - 2^31 / 30
    CHECK(float_bits(f.entry(1).fade[0]) == 0xD98EB90Du);
    CHECK(f.entry(2).state == tx::kCheckpointGone);         // its timer had run out
    CHECK(f.entry(2).scale == 0.0f);
    CHECK(f.entry(3).timer == 7u);
    CHECK(f.dword(UpdateFixture::kWorldHead) == 0u);
}

TEST_CASE("text: update_checkpoints with no entries returns 0") {
    UpdateFixture f;
    f.object().count = 0;
    f.object().cursor = 0;
    CHECK(tx::update_checkpoints(&f.object()) == 0u);
    CHECK(f.entry(0).state == tx::kCheckpointWaiting);
}

TEST_CASE("text: animate_checkpoints steps every entry's frame by 0.5, looping, and clears +0x20") {
    UpdateFixture f;
    constexpr xmem::GuestAddr kAnimation = 0x002E2000;
    f.at<int16_t>(kAnimation + 2) = 4;   // four frames
    f.object().animation = kAnimation;
    f.object().count = 2;
    f.entry(0).frame = 1.0f;
    f.entry(0).dword_0x20 = 0x12345678;
    f.entry(1).frame = 3.75f;
    f.entry(1).dword_0x20 = 1;
    f.entry(2).frame = 2.0f;   // past the count: left alone
    f.entry(2).dword_0x20 = 5;
    CHECK(tx::animate_checkpoints(&f.object()) == 2u);
    CHECK(f.entry(0).frame == 1.5f);
    CHECK(f.entry(0).dword_0x20 == 0u);
    CHECK(f.entry(1).frame == 0.25f);   // 4.25 loops back by the four frames
    CHECK(f.entry(1).dword_0x20 == 0u);
    CHECK(f.entry(2).frame == 2.0f);
    CHECK(f.entry(2).dword_0x20 == 5u);
    f.object().count = 0;
    CHECK(tx::animate_checkpoints(&f.object()) == 0u);
}

TEST_CASE("text: kill_checkpoints_in_game kills the task 0x19B5 and its children, if it exists") {
    TaskFixture f;
    game::task::Task* checkpoints = f.task(1);
    game::task::Task* child = f.task(2);
    game::task::Task* grandchild = f.task(3);
    game::task::Task* other = f.task(4);
    checkpoints->id = tx::kCheckpointsTask;
    child->id = 0x20;
    grandchild->id = 0x21;
    other->id = 0x22;
    f.manager().tasks[tx::kCheckpointsTask] = xmem::GuestPtr<game::task::Task>::from(checkpoints);
    f.manager().tasks[0x20] = xmem::GuestPtr<game::task::Task>::from(child);
    f.manager().tasks[0x21] = xmem::GuestPtr<game::task::Task>::from(grandchild);
    f.manager().tasks[0x22] = xmem::GuestPtr<game::task::Task>::from(other);
    checkpoints->first_child = xmem::GuestPtr<game::task::Task>::from(child);
    child->first_child = xmem::GuestPtr<game::task::Task>::from(grandchild);
    tx::kill_checkpoints_in_game();
    CHECK((checkpoints->flags & game::task::kFlagKilled) != 0u);
    CHECK((child->flags & game::task::kFlagKilled) != 0u);
    CHECK((grandchild->flags & game::task::kFlagKilled) != 0u);
    CHECK(other->flags == 0u);
    CHECK(f.manager().tasks[tx::kCheckpointsTask].address() == 0u);
    CHECK(f.manager().tasks[0x20].address() == 0u);
    CHECK(f.manager().tasks[0x21].address() == 0u);
    CHECK(f.manager().tasks[0x22].address() == TaskFixture::address(4));
    tx::kill_checkpoints_in_game();   // gone from the table now: nothing to do
    CHECK(other->flags == 0u);
}
