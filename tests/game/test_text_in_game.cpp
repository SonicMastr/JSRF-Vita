// The cdecl functions that find the checkpoints (task 0x19B5) or the text printer (task 0x1166) in the game's task
// table and call or read them (game/src/text/checkpoints.cpp, printer_layout.cpp, printer_measure.cpp). On the text
// fixture (text_fixture.h), with a task table of the test's own at 0x00230000.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "task/task.h"
#include "text_fixture.h"

namespace tx = game::text;
using test_support::double_bits;
using test_support::float_bits;
using test_support::TextFixture;

namespace {

class InGameFixture : public TextFixture {
  public:
    static constexpr xmem::GuestAddr kTable = 0x00230000;
    static constexpr xmem::GuestAddr kCheckpoints = 0x002E0000;
    static constexpr xmem::GuestAddr kEntries = 0x002E1000;   // four entries

    InGameFixture() {
        at<uint32_t>(game::task::kManagerPointer) = kTable;
        std::memset(xmem::host<uint8_t>(kEntries), 0, 4 * sizeof(tx::Checkpoint));
        tx::Checkpoints& c = checkpoints();
        c.entries = kEntries;
        c.count = 4;
        c.cursor = 1;
        const uint32_t keys[4][2] = {{7, 70}, {8, 70}, {7, 80}, {9, 70}};
        for (int i = 0; i < 4; ++i) {
            entry(i).key_a = keys[i][0];
            entry(i).key_b = keys[i][1];
            entry(i).position = {float(i), float(10 * i), float(100 * i)};
        }
        set_task(tx::kCheckpointsTask, kCheckpoints);
        set_task(tx::kTextPrinterTask, kPrinter);
    }
    void set_task(int32_t id, xmem::GuestAddr object) { at<uint32_t>(kTable + 0x98 + 4 * uint32_t(id)) = object; }
    tx::Checkpoints& checkpoints() { return at<tx::Checkpoints>(kCheckpoints); }
    tx::Checkpoint& entry(int i) { return at<tx::Checkpoint>(kEntries + 0x5C * uint32_t(i)); }
};

}  // namespace

TEST_CASE("text: take_checkpoint_in_game takes the game's checkpoint, or returns 0 without the task") {
    InGameFixture f;
    CHECK(tx::take_checkpoint_in_game(5, 6, 2) == 0);   // not the cursor
    CHECK(tx::take_checkpoint_in_game(5, 6, 1) == 1);
    CHECK(f.checkpoints().cursor == 2);
    CHECK(f.entry(1).key_a == 5);
    CHECK(f.entry(1).key_b == 6);
    CHECK(f.entry(1).state == tx::kCheckpointTaken);
    f.set_task(tx::kCheckpointsTask, 0);
    CHECK(tx::take_checkpoint_in_game(5, 6, 2) == 0);
    CHECK(f.checkpoints().cursor == 2);
}

TEST_CASE("text: the checkpoints counted by either key") {
    InGameFixture f;
    CHECK(tx::count_checkpoints_with_key_a(7) == 2);
    CHECK(tx::count_checkpoints_with_key_a(9) == 1);
    CHECK(tx::count_checkpoints_with_key_a(70) == 0);
    CHECK(tx::count_checkpoints_with_key_b(70) == 3);
    CHECK(tx::count_checkpoints_with_key_b(80) == 1);
    CHECK(tx::count_checkpoints_with_key_b(7) == 0);
    f.checkpoints().count = 0;
    CHECK(tx::count_checkpoints_with_key_a(7) == 0);
    f.checkpoints().count = 3;
    CHECK(tx::count_checkpoints_with_key_b(70) == 2);   // entry 3 is past the count
    f.set_task(tx::kCheckpointsTask, 0);
    CHECK(tx::count_checkpoints_with_key_a(7) == 0);
    CHECK(tx::count_checkpoints_with_key_b(70) == 0);
}

TEST_CASE("text: current_checkpoint_position copies the position of the entry at the cursor") {
    InGameFixture f;
    game::Vector3& out = f.at<game::Vector3>(TextFixture::kSpare);
    out = {-1, -1, -1};
    CHECK(tx::current_checkpoint_position(&out) == 1);
    CHECK(float_bits(out.x) == float_bits(1.0f));
    CHECK(float_bits(out.y) == float_bits(10.0f));
    CHECK(float_bits(out.z) == float_bits(100.0f));
    // None when every entry is taken, for a null output, or without the task.
    f.checkpoints().cursor = 4;
    out = {-1, -1, -1};
    CHECK(tx::current_checkpoint_position(&out) == 0);
    CHECK(out.x == -1.0f);
    f.checkpoints().cursor = 3;
    CHECK(tx::current_checkpoint_position(nullptr) == 0);
    f.set_task(tx::kCheckpointsTask, 0);
    CHECK(tx::current_checkpoint_position(&out) == 0);
    CHECK(out.x == -1.0f);
}

TEST_CASE("text: the cursor, whether every checkpoint is taken, how many are left, and an entry's first key") {
    InGameFixture f;
    CHECK(tx::checkpoint_cursor() == 1);
    CHECK(tx::all_checkpoints_taken() == 0);
    CHECK(tx::checkpoints_left() == 3);
    CHECK(tx::checkpoint_key_a(2) == 7);
    CHECK(tx::checkpoint_key_a(3) == 9);
    f.checkpoints().cursor = 4;
    CHECK(tx::all_checkpoints_taken() == 1);
    CHECK(tx::checkpoints_left() == 0);
    f.checkpoints().cursor = 5;   // past the count: unsigned compares
    CHECK(tx::all_checkpoints_taken() == 1);
    CHECK(tx::checkpoints_left() == 0xFFFFFFFF);
    f.set_task(tx::kCheckpointsTask, 0);
    CHECK(tx::checkpoint_cursor() == 0xFFFFFFFF);
    CHECK(tx::all_checkpoints_taken() == 0);
    CHECK(tx::checkpoints_left() == 0xFFFFFFFF);
    CHECK(tx::checkpoint_key_a(2) == 0xFFFFFFFF);
}

TEST_CASE("text: layout_glyph_in_game lays out through the game's printer, or does nothing without it") {
    InGameFixture f;
    tx::Glyph& out = f.at<tx::Glyph>(TextFixture::kSpare + 0x100);
    tx::layout_glyph_in_game(f.text("D"), &out);
    CHECK(out.font == 1);
    CHECK(float_bits(out.width) == 0x417F5C29);
    std::memset(&out, 0, sizeof out);
    f.set_task(tx::kTextPrinterTask, 0);
    tx::layout_glyph_in_game(f.text("D"), &out);
    CHECK(out.width == 0.0f);
}

TEST_CASE("text: measure_in_game measures with the game's printer, or is 0 without it") {
    InGameFixture f;
    f.printer().layer = 0;
    CHECK(double_bits(tx::measure_in_game(0.3f, f.text("D"))) == 0x400CB4396CBC6A80);
    f.set_task(tx::kTextPrinterTask, 0);
    CHECK(double_bits(tx::measure_in_game(0.3f, f.text("D"))) == 0);
}
