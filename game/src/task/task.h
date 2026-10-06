#pragma once
// The task table (spec M12; survey group 2): the object whose address is at 0x0022FCE0, through which game code finds
// a task object by its id. Only the lookup 0x000128C0 is decompiled; the rest of the object is padding until the
// functions that use it are (game/src/task/README.md).
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::task {

// The table's address (*0x0022FCE0): 1,405 of the lookup's 1,411 call sites load ECX from it just before the call.
constexpr xmem::GuestAddr kTaskTable = 0x0022FCE0;

struct TaskTable {
    uint8_t unknown_0x00[0x98];
    xmem::GuestAddr tasks[1];   // +0x98: a task's address by id, 0 for none; the lookup does not bound the id
};
static_assert(offsetof(TaskTable, tasks) == 0x98, "0x000128C8: [ECX + EAX * 4 + 0x98]");

// 0x000128C0 (thiscall, RET 4): the address of the task with id `id`, or 0 for a negative id (the guest address the
// original returns in EAX).
xmem::GuestAddr find(TaskTable* self, int32_t id);

// The task with id `id` in the game's table: find(*0x0022FCE0, id), as the game's callers make the call.
xmem::GuestAddr find_in_game(int32_t id);

}  // namespace game::task
