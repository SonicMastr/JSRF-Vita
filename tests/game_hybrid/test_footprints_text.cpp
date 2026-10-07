// The text area's A/B footprints (game/hybrid/src/footprints.cpp, rows/text.cpp): the printer's current layer, the
// checkpoints' cursor and the light's matrix slot and scene vectors, each computed before the original runs.
#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>

#include "../game/matrix_fixture.h"
#include "../game/text_fixture.h"
#include "game/hybrid/replacements.h"
#include "task/task.h"
#include "text/text.h"

namespace {

game::Footprint footprint_of(const char* name, uint32_t ecx, std::initializer_list<uint32_t> stack = {}) {
    const game::Replacement* row = game::find_replacement(name);
    REQUIRE_MESSAGE(row, name);
    REQUIRE_MESSAGE(row->footprint, name, " has no footprint");
    game::Footprint out;
    row->footprint(game::FootprintCall{ecx, 0, stack.begin(), uint32_t(stack.size())}, out);
    return out;
}

void check_region(const game::Footprint& f, uint32_t index, uint32_t address, uint32_t size) {
    REQUIRE(f.count > index);
    CHECK(f.regions[index].address == address);
    CHECK(f.regions[index].size == size);
}

}  // namespace

TEST_CASE("text footprints: the printer's current layer, the caller's glyph, layer 0's scale") {
    test_support::TextFixture f;
    constexpr uint32_t kPrinter = test_support::TextFixture::kPrinter;
    const game::Footprint colour = footprint_of("text::set_colour", kPrinter, {3});
    CHECK(colour.count == 1);
    check_region(colour, 0, kPrinter + 0x4B0FC, 4);   // layer 1's colour
    const game::Footprint lists = footprint_of("text::add_double_byte_glyph", kPrinter, {0x88FE});
    CHECK(lists.count == 1);
    check_region(lists, 0, kPrinter + 0x48 + 0x25850, 0x25850);
    f.printer().layer = 0;
    check_region(footprint_of("text::add_single_byte_glyph", kPrinter, {'A'}), 0, kPrinter + 0x48, 0x25850);
    check_region(footprint_of("text::set_colour", kPrinter, {3}), 0, kPrinter + 0x4B0F8, 4);
    check_region(footprint_of("text::layout_glyph", kPrinter, {0x002F0000, 0x002F0100}), 0, 0x002F0100, 0x30);
    check_region(footprint_of("text::measure", kPrinter, {0x3F800000, 0x002F0000}), 0, kPrinter + 0x4B100, 8);
    CHECK(footprint_of("text::single_byte_width", kPrinter, {'A'}).count == 0);
}

TEST_CASE("text footprints: the checkpoint at the cursor, and the cursor") {
    test_support::GuestMemory memory(0x00400000, 0x00402000);
    game::text::Checkpoints& c = memory.at<game::text::Checkpoints>(0x00400000);
    c.entries = 0x00401000;
    c.cursor = 3;
    const game::Footprint f = footprint_of("text::take_checkpoint", 0x00400000, {1, 2, 3});
    CHECK(f.count == 2);
    check_region(f, 0, 0x00400044, 4);
    check_region(f, 1, 0x00401000 + 3 * 0x5C, 0x5C);
}

TEST_CASE("text footprints: the light's matrix slot, the cell, and the scene's two vectors") {
    test_support::MatrixFixture f;
    f.at<uint32_t>(game::text::kSceneObject) = 0x0026E000;
    const game::Footprint light = footprint_of("text::update_light", 0x0026F800);
    CHECK(light.count == 3);
    check_region(light, 0, test_support::MatrixFixture::kFirst + 64, 64);
    check_region(light, 1, test_support::MatrixFixture::kCell, 4);
    check_region(light, 2, 0x0026E578, 0x1C);
}

TEST_CASE("text footprints: the folded setters' dwords") {
    check_region(footprint_of("common::set_dword_at_44", 0x00500000, {1}), 0, 0x00500044, 4);
    check_region(footprint_of("common::set_dword_at_48", 0x00500000, {1}), 0, 0x00500048, 4);
}

TEST_CASE("task footprints: the lookup by id writes nothing") {
    CHECK(footprint_of("task::find_task", 0x0022FCE0, {0x1166}).count == 0);
}

TEST_CASE("text footprints: the game's checkpoints and printer, found in the task table") {
    test_support::TextFixture f;
    constexpr uint32_t kTable = 0x00230000, kCheckpoints = 0x002E0000;
    f.at<uint32_t>(game::task::kManagerPointer) = kTable;
    f.at<uint32_t>(kTable + 0x98 + 4 * game::text::kCheckpointsTask) = kCheckpoints;
    f.at<uint32_t>(kTable + 0x98 + 4 * game::text::kTextPrinterTask) = test_support::TextFixture::kPrinter;
    game::text::Checkpoints& c = f.at<game::text::Checkpoints>(kCheckpoints);
    c.entries = 0x002E1000;
    c.cursor = 2;
    const game::Footprint take = footprint_of("text::take_checkpoint_in_game", 0, {1, 2, 2});
    CHECK(take.count == 2);
    check_region(take, 0, kCheckpoints + 0x44, 4);
    check_region(take, 1, 0x002E1000 + 2 * 0x5C, 0x5C);
    check_region(footprint_of("text::measure_in_game", 0, {0x3F800000, 0x002F0000}), 0,
                 test_support::TextFixture::kPrinter + 0x4B100, 8);
    check_region(footprint_of("text::current_checkpoint_position", 0, {0x002F0040}), 0, 0x002F0040, 12);
    check_region(footprint_of("text::layout_glyph_in_game", 0, {0x002F0000, 0x002F0100}), 0, 0x002F0100, 0x30);
    // Without the tasks: nothing.
    f.at<uint32_t>(kTable + 0x98 + 4 * game::text::kCheckpointsTask) = 0;
    f.at<uint32_t>(kTable + 0x98 + 4 * game::text::kTextPrinterTask) = 0;
    CHECK(footprint_of("text::take_checkpoint_in_game", 0, {1, 2, 2}).count == 0);
    CHECK(footprint_of("text::measure_in_game", 0, {0x3F800000, 0x002F0000}).count == 0);
}
