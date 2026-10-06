// The A/B footprints of the text area's second batch and of set_status_bit (game/hybrid/src/footprints_text.cpp,
// rows/text.cpp, rows/progress.cpp), each computed before the original runs.
#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>

#include "../game/task_fixture.h"
#include "../game/text_fixture.h"
#include "collision/collision.h"
#include "game/hybrid/replacements.h"
#include "progress/progress.h"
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

constexpr uint32_t kPrinter = test_support::TextFixture::kPrinter;

}  // namespace

TEST_CASE("text footprints: printing writes the current layer's glyph lists and its settings") {
    test_support::TextFixture f;   // layer 1 current
    for (const char* name : {"text::print_spots_left", "text::print_text", "text::print"}) {
        const game::Footprint p = footprint_of(name, kPrinter, {0x002F0000, 0, 0, 0, 0, 0, 0x002F0000});
        CHECK_MESSAGE(p.count == 2, name);
        check_region(p, 0, kPrinter + 0x48 + 0x25850, 0x25850);
        check_region(p, 1, kPrinter + 0x4B0F0, 0x40);
    }
    f.printer().layer = 0;
    check_region(footprint_of("text::print_text", kPrinter, {0x002F0000}), 0, kPrinter + 0x48, 0x25850);
}

TEST_CASE("text footprints: print_in_game writes the game's printer's layer, or nothing without it") {
    test_support::TextFixture f;
    constexpr uint32_t kTable = 0x00230000;
    f.at<uint32_t>(game::task::kManagerPointer) = kTable;
    f.at<uint32_t>(kTable + 0x98 + 4 * game::text::kTextPrinterTask) = kPrinter;
    const game::Footprint p = footprint_of("text::print_in_game", 0, {0, 0, 0, 0, 0, 0, 0x002F0000});
    CHECK(p.count == 2);
    check_region(p, 0, kPrinter + 0x48 + 0x25850, 0x25850);
    check_region(p, 1, kPrinter + 0x4B0F0, 0x40);
    f.at<uint32_t>(kTable + 0x98 + 4 * game::text::kTextPrinterTask) = 0;
    CHECK(footprint_of("text::print_in_game", 0, {0, 0, 0, 0, 0, 0, 0x002F0000}).count == 0);
}

TEST_CASE("text footprints: the checkpoints' update writes the entries, and the world's list for the cursor's entry") {
    test_support::TextFixture f;
    constexpr uint32_t kObject = 0x002E0000, kEntries = 0x002E1000;
    game::text::Checkpoints& c = f.at<game::text::Checkpoints>(kObject);
    c.entries = kEntries;
    c.count = 3;
    c.cursor = 1;
    f.at<game::collision::World>(game::collision::kWorld).first_list_last_link = 0x002E3020;
    // Waiting at the cursor: the entries, then the world, the collision entry (+0x38) and the dword it is linked into.
    const game::Footprint waiting = footprint_of("text::update_checkpoints", kObject);
    CHECK(waiting.count == 4);
    check_region(waiting, 0, kEntries, 3 * 0x5C);
    check_region(waiting, 1, game::collision::kWorld, sizeof(game::collision::World));
    check_region(waiting, 2, kEntries + 0x5C + 0x38, 0x24);
    check_region(waiting, 3, 0x002E3020, 4);
    f.at<game::text::Checkpoint>(kEntries + 0x5C).state = game::text::kCheckpointCurrent;
    CHECK(footprint_of("text::update_checkpoints", kObject).count == 4);
    // Taken or gone at the cursor, or the cursor past the entries: the entries only.
    f.at<game::text::Checkpoint>(kEntries + 0x5C).state = game::text::kCheckpointTaken;
    CHECK(footprint_of("text::update_checkpoints", kObject).count == 1);
    f.at<game::text::Checkpoint>(kEntries + 0x5C).state = game::text::kCheckpointGone;
    CHECK(footprint_of("text::update_checkpoints", kObject).count == 1);
    c.cursor = 3;
    CHECK(footprint_of("text::update_checkpoints", kObject).count == 1);
    // The animation step: the entries; with no entries, nothing.
    const game::Footprint animate = footprint_of("text::animate_checkpoints", kObject);
    CHECK(animate.count == 1);
    check_region(animate, 0, kEntries, 3 * 0x5C);
    c.count = 0;
    CHECK(footprint_of("text::update_checkpoints", kObject).count == 0);
    CHECK(footprint_of("text::animate_checkpoints", kObject).count == 0);
}

TEST_CASE("text footprints: the light's constructor and destructor write the task's links and the light") {
    test_support::TaskFixture f;
    constexpr uint32_t kLight = test_support::TaskFixture::kTasks + 0x100;
    const game::Footprint made = footprint_of("text::construct_light", kLight, {0, 0x55, 0x40000000});
    REQUIRE(made.count >= 2);
    check_region(made, 0, kLight, 0x40);                     // the task constructor's: the task first
    check_region(made, made.count - 1, kLight, 0x68);        // and the whole light last
    const game::Footprint gone = footprint_of("text::destroy_light", kLight);
    REQUIRE(gone.count >= 1);
    check_region(gone, 0, kLight, 0x40);
}

TEST_CASE("progress footprints: set_status_bit writes the object and the manager's game value of the bit") {
    test_support::TaskFixture f;   // the manager at 0x00280000
    constexpr uint32_t kObject = game::progress::kProgress;
    const game::Footprint set = footprint_of("progress::set_status_bit", kObject, {5});
    CHECK(set.count == 2);
    check_region(set, 0, kObject, sizeof(game::progress::Progress));
    check_region(set, 1, test_support::TaskFixture::kManager + 0x7868 + (0x151 + 5) * 4, 4);
    CHECK(footprint_of("progress::set_status_bit", kObject, {32}).count == 1);
}

TEST_CASE("text footprints: the drawing object's constructor writes its 0xA0 bytes") {
    const game::Footprint f = footprint_of("text::construct_phased_draw_object", 0x00500000);
    CHECK(f.count == 1);
    check_region(f, 0, 0x00500000, 0xA0);
}
