// The task table's lookup by id (game/src/task/task.cpp).
#include <doctest/doctest.h>

#include <cstdint>

#include "guest_memory.h"
#include "task/task.h"

namespace task = game::task;

TEST_CASE("task: find returns the address at +0x98 + id * 4, and 0 for a negative id without reading") {
    test_support::GuestMemory memory(0x00200000, 0x00240000);
    constexpr xmem::GuestAddr kTable = 0x00230000;
    memory.at<uint32_t>(kTable + 0x98) = 0x11111111;
    memory.at<uint32_t>(kTable + 0x98 + 4 * 0x1166) = 0x00456780;
    memory.at<uint32_t>(kTable + 0x94) = 0xBAD;   // what id -1 would read
    task::TaskTable* table = &memory.at<task::TaskTable>(kTable);
    CHECK(task::find(table, 0) == 0x11111111);
    CHECK(task::find(table, 0x1166) == 0x00456780);
    CHECK(task::find(table, 0x1167) == 0);
    CHECK(task::find(table, -1) == 0);
    CHECK(task::find(table, INT32_MIN) == 0);

    memory.at<uint32_t>(task::kTaskTable) = kTable;
    CHECK(task::find_in_game(0x1166) == 0x00456780);
}
