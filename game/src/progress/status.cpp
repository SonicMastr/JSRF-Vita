// The progress object's set_status_bit (0x00039CB0): a status bit (+0x14) and the task manager's game value that
// mirrors it. Clearing and testing a bit are in flags.cpp; this one waited for the manager's set_value (0x000127C0,
// game/src/task/).
#include "progress/progress.h"
#include "task/task.h"

namespace game::progress {

// 0x00039CB0: MOV EAX,ECX; CMP [ESP+4],0x20; JAE to the RET, so a bit of 32 or more returns `self`. Otherwise the bit is
// ORed in (MOV EDX,1; SHL EDX,CL) and set_value(manager, bit + 0x151, -1) runs (PUSH -1; PUSH ECX; MOV ECX,
// [0x0022FCE0]), whose EAX, the value, is returned.
uint32_t set_status_bit(Progress* self, uint32_t bit) {
    if (bit >= 32) return xmem::guest(self);
    self->status_bits |= 1u << bit;
    return task::set_value(&task::manager(), int32_t(bit + kStatusValueBase), 0xFFFFFFFFu);
}

}  // namespace game::progress
