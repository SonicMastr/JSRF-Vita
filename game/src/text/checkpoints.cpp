// The checkpoints (game/src/text/text.h): entries taken strictly in order.
#include "text/text.h"

namespace game::text {
namespace {

// The entry at the cursor, found as the original finds it for each store: the cursor and the entries' address are
// read again every time (0x0003BD89-0x0003BDB2).
Checkpoint& entry_at_cursor(Checkpoints* self) {
    return *xmem::host<Checkpoint>(self->entries + self->cursor * uint32_t(sizeof(Checkpoint)));
}

}  // namespace

// 0x0003BD80 (thiscall, RET 0xC): when `index` is the cursor, the entry there records the two keys and is marked
// taken, the cursor moves on and the result is 1; otherwise 0 and nothing changes.
uint32_t take_checkpoint(Checkpoints* self, uint32_t key_a, uint32_t key_b, uint32_t index) {
    if (self->cursor != index) return 0;
    entry_at_cursor(self).key_a = key_a;
    entry_at_cursor(self).key_b = key_b;
    entry_at_cursor(self).state = kCheckpointTaken;
    self->cursor += 1;
    return 1;
}

}  // namespace game::text
