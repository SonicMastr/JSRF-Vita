// The task table's lookup by id (game/src/task/task.h).
#include "task/task.h"

#include "game/global.h"

namespace game::task {

// 0x000128C0: MOV EAX,[ESP+4]; TEST EAX,EAX; JL (a negative id: XOR EAX,EAX); MOV EAX,[ECX+EAX*4+0x98]. The id has
// no upper bound; the address is computed in 32 bits, as the original's.
xmem::GuestAddr find(TaskTable* self, int32_t id) {
    if (id < 0) return 0;
    return *xmem::host<xmem::GuestAddr>(xmem::guest(self) + uint32_t(offsetof(TaskTable, tasks)) + uint32_t(id) * 4);
}

xmem::GuestAddr find_in_game(int32_t id) {
    return find(xmem::host<TaskTable>(global<xmem::GuestAddr>(kTaskTable)), id);
}

}  // namespace game::task
