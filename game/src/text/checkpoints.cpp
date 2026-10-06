// The checkpoints (game/src/text/text.h): entries taken strictly in order.
#include <cstring>

#include "task/task.h"
#include "text/text.h"

namespace game::text {
namespace {

// The entry at the cursor, found as the original finds it for each store: the cursor and the entries' address are
// read again every time (0x0003BD89-0x0003BDB2).
Checkpoint& entry_at_cursor(Checkpoints* self) {
    return *xmem::host<Checkpoint>(self->entries + self->cursor * uint32_t(sizeof(Checkpoint)));
}

// The game's checkpoints: the task 0x19B5 (each function below starts with PUSH 0x19B5; CALL 0x000128C0), or null.
Checkpoints* game_checkpoints() {
    const xmem::GuestAddr address = task::find_in_game(kCheckpointsTask);
    return address != 0 ? xmem::host<Checkpoints>(address) : nullptr;
}

Checkpoint& entry_at(const Checkpoints* self, uint32_t index) {
    return *xmem::host<Checkpoint>(self->entries + index * uint32_t(sizeof(Checkpoint)));
}

// 0x0003BEC0 and 0x0003BF00: the entries (up to the count, read once: MOV EDX,[EAX+0x48]) whose key matches.
template <uint32_t Checkpoint::*Key>
uint32_t count_with_key(uint32_t key) {
    const Checkpoints* self = game_checkpoints();
    if (self == nullptr) return 0;
    const uint32_t count = self->count;
    uint32_t matches = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (entry_at(self, i).*Key == key) ++matches;
    }
    return matches;
}

constexpr uint32_t kNoTask = 0xFFFFFFFF;   // OR EAX,0xFFFFFFFF: what the getters return without the task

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

// 0x0003BE90 (cdecl): take_checkpoint on the game's checkpoints, with the same three arguments.
uint32_t take_checkpoint_in_game(uint32_t key_a, uint32_t key_b, uint32_t index) {
    Checkpoints* self = game_checkpoints();
    if (self == nullptr) return 0;
    return take_checkpoint(self, key_a, key_b, index);
}

uint32_t count_checkpoints_with_key_a(uint32_t key) {
    return count_with_key<&Checkpoint::key_a>(key);
}

uint32_t count_checkpoints_with_key_b(uint32_t key) {
    return count_with_key<&Checkpoint::key_b>(key);
}

// 0x0003BF40 (cdecl): the cursor's entry's position, three dwords copied in order, when the cursor is below the count
// (JAE, unsigned) and `out` is not null.
uint32_t current_checkpoint_position(Vector3* out) {
    const Checkpoints* self = game_checkpoints();
    if (self == nullptr || !(self->cursor < self->count) || out == nullptr) return 0;
    const Checkpoint& entry = entry_at(self, self->cursor);
    std::memcpy(&out->x, &entry.position.x, 4);
    std::memcpy(&out->y, &entry.position.y, 4);
    std::memcpy(&out->z, &entry.position.z, 4);
    return 1;
}

// 0x0003BF90 (cdecl).
uint32_t checkpoint_cursor() {
    const Checkpoints* self = game_checkpoints();
    return self != nullptr ? self->cursor : kNoTask;
}

// 0x0003BFB0 (cdecl): CMP cursor, count; SBB EAX,EAX; INC EAX: 1 unless the cursor is below the count.
uint32_t all_checkpoints_taken() {
    const Checkpoints* self = game_checkpoints();
    if (self == nullptr) return 0;
    return self->cursor < self->count ? 0 : 1;
}

// 0x0003BFE0 (cdecl): count - cursor, wrapping.
uint32_t checkpoints_left() {
    const Checkpoints* self = game_checkpoints();
    return self != nullptr ? self->count - self->cursor : kNoTask;
}

// 0x0003C010 (cdecl): entry `index`'s key_a, unchecked (IMUL ECX,ECX,0x5C).
uint32_t checkpoint_key_a(uint32_t index) {
    const Checkpoints* self = game_checkpoints();
    return self != nullptr ? entry_at(self, index).key_a : kNoTask;
}

}  // namespace game::text
