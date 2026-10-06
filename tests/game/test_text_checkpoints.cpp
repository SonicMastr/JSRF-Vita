// The checkpoints' take (game/src/text/checkpoints.cpp): the entry at the cursor is taken only when the caller names
// it, and records the two keys.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "text/text.h"

namespace tx = game::text;

namespace {

class CheckpointFixture : public test_support::GuestMemory {
  public:
    static constexpr xmem::GuestAddr kObject = 0x00400000;
    static constexpr xmem::GuestAddr kEntries = 0x00401000;   // four entries of 0x5C bytes

    CheckpointFixture() : GuestMemory(0x00400000, 0x00402000) {
        std::memset(xmem::host<uint8_t>(kEntries), 0xA5, 4 * sizeof(tx::Checkpoint));
        object().entries = kEntries;
        object().count = 4;
        object().cursor = 2;
    }
    tx::Checkpoints& object() { return at<tx::Checkpoints>(kObject); }
    tx::Checkpoint& entry(int i) { return at<tx::Checkpoint>(kEntries + 0x5C * i); }
};

}  // namespace

TEST_CASE("text: take_checkpoint takes the entry at the cursor and moves the cursor on") {
    CheckpointFixture f;
    CHECK(tx::take_checkpoint(&f.object(), 0x11111111, 0x22222222, 2) == 1);
    CHECK(f.object().cursor == 3);
    CHECK(f.entry(2).key_a == 0x11111111);
    CHECK(f.entry(2).key_b == 0x22222222);
    CHECK(f.entry(2).state == tx::kCheckpointTaken);
    // Nothing else in the entry, nor the entries around it, changes.
    CHECK(f.dword(CheckpointFixture::kEntries + 2 * 0x5C + 0x14) == 0xA5A5A5A5);
    CHECK(f.dword(CheckpointFixture::kEntries + 2 * 0x5C + 0x08) == 0xA5A5A5A5);
    CHECK(f.dword(CheckpointFixture::kEntries + 2 * 0x5C + 0x1C) == 0xA5A5A5A5);
    CHECK(f.entry(1).state == 0xA5A5A5A5);
    CHECK(f.entry(3).key_a == 0xA5A5A5A5);
    CHECK(f.object().count == 4);
}

TEST_CASE("text: take_checkpoint refuses any other entry") {
    CheckpointFixture f;
    CHECK(tx::take_checkpoint(&f.object(), 1, 2, 3) == 0);
    CHECK(tx::take_checkpoint(&f.object(), 1, 2, 1) == 0);
    CHECK(f.object().cursor == 2);
    CHECK(f.entry(2).key_a == 0xA5A5A5A5);
    CHECK(f.entry(3).state == 0xA5A5A5A5);
    // In order, each in turn.
    CHECK(tx::take_checkpoint(&f.object(), 7, 8, 2) == 1);
    CHECK(tx::take_checkpoint(&f.object(), 9, 10, 3) == 1);
    CHECK(f.object().cursor == 4);
    CHECK(f.entry(3).key_a == 9);
    CHECK(f.entry(3).key_b == 10);
}
