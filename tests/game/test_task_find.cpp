// The game's form of the task lookup (game/src/task/manager.cpp): find_task on the manager at *(0x0022FCE0).
#include <doctest/doctest.h>

#include <cstdint>

#include "guest_memory.h"
#include "task/task.h"

namespace task = game::task;

TEST_CASE("task: find_in_game reads the slot +0x98 + id * 4 of the manager at *(0x0022FCE0), and 0 for a negative id") {
    test_support::GuestMemory memory(0x00200000, 0x00240000);
    constexpr xmem::GuestAddr kManager = 0x00230000;
    memory.at<uint32_t>(task::kManagerPointer) = kManager;
    memory.at<uint32_t>(kManager + 0x98) = 0x11111111;
    memory.at<uint32_t>(kManager + 0x98 + 4 * 0x1166) = 0x00456780;
    memory.at<uint32_t>(kManager + 0x94) = 0xBAD;   // what id -1 would read
    CHECK(task::find_in_game(0) == 0x11111111u);
    CHECK(task::find_in_game(0x1166) == 0x00456780u);
    CHECK(task::find_in_game(0x1167) == 0u);
    CHECK(task::find_in_game(-1) == 0u);
    CHECK(task::find_in_game(INT32_MIN) == 0u);
}
